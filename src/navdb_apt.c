/******************************************************************************
 * MIT License
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 ******************************************************************************/

/**
 * @file navdb_apt.c
 * @brief Implementation of the memory-mapped (@c dg_filemap) Airports
 *        (@c apts.txt) and Airport Communications (@c aptcomms.txt) handlers.
 */

#include "libnavdb.h"
#include "navdb_apt.h"

/* Airports (apts.txt) state */
static dg_filemap *g_apt_fm       = NULL;
static multimap   *g_apt_index    = NULL;
static parray     *g_apt_list     = NULL;

/* Airport Communications (aptcomms.txt) state */
static dg_filemap *g_comm_fm      = NULL;
static multimap   *g_comm_index   = NULL;
static size_t      g_comm_total   = 0;

typedef struct navdb_apt_tok {
    const char *ptr;
    size_t      len;
} navdb_apt_tok;

/* =========================================================================
 * Internal parsing helpers (zero-allocation, locale-independent)
 * ========================================================================= */

static size_t navdb_apt_split_ws(const char *line, size_t line_len,
                                 navdb_apt_tok *toks, size_t max_toks)
{
    size_t pos;
    size_t start;
    size_t count;

    pos   = 0;
    count = 0;
    while (pos < line_len) {
        while (pos < line_len && isspace((unsigned char)line[pos])) {
            pos++;
        }
        if (pos >= line_len) {
            break;
        }
        start = pos;
        while (pos < line_len && !isspace((unsigned char)line[pos])) {
            pos++;
        }
        if (count < max_toks) {
            toks[count].ptr = line + start;
            toks[count].len = pos - start;
        }
        count++;
    }
    return count;
}

static void navdb_apt_trim_slice(const char *src, size_t len,
                                 const char **out_ptr, size_t *out_len)
{
    while (len > 0 && isspace((unsigned char)*src)) {
        src++;
        len--;
    }
    while (len > 0 && isspace((unsigned char)src[len - 1])) {
        len--;
    }
    *out_ptr = src;
    *out_len = len;
}

static void navdb_apt_copy_str(char *dst, size_t dst_cap,
                               const char *src, size_t src_len,
                               int to_upper)
{
    size_t n;
    size_t i;

    if (dst == NULL || dst_cap == 0) {
        return;
    }
    if (src == NULL || src_len == 0) {
        dst[0] = '\0';
        return;
    }
    n = src_len;
    if (n >= dst_cap) {
        n = dst_cap - 1;
    }
    if (to_upper) {
        for (i = 0; i < n; i++) {
            dst[i] = (char)toupper((unsigned char)src[i]);
        }
    } else {
        memcpy(dst, src, n);
    }
    dst[n] = '\0';
}

/* Strict ASCII signed decimal integer parser (accepts leading '+'/'-' and zeros) */
static int navdb_apt_parse_int(const char *str, size_t len, int *out_val)
{
    size_t i;
    int neg;
    long v;

    if (str == NULL || len == 0 || out_val == NULL) {
        return -1;
    }
    i   = 0;
    neg = 0;
    if (str[i] == '-') {
        neg = 1;
        i++;
    } else if (str[i] == '+') {
        i++;
    }
    if (i >= len) {
        return -1;
    }

    v = 0;
    for (; i < len; i++) {
        if (str[i] < '0' || str[i] > '9') {
            return -1;
        }
        v = v * 10L + (long)(str[i] - '0');
        if (v > 2000000000L) {
            return -1;
        }
    }
    *out_val = neg ? (int)(-v) : (int)v;
    return 0;
}

static int navdb_apt_cmp_id(const void *a, const void *b, void *user_ctx)
{
    const navdb_node *na;
    const navdb_node *nb;
    int c;

    (void)user_ctx;
    na = (const navdb_node *)a;
    nb = (const navdb_node *)b;
    c = strcmp(na->id, nb->id);
    if (c != 0) {
        return c;
    }
    if (na->file_offset < nb->file_offset) {
        return -1;
    }
    if (na->file_offset > nb->file_offset) {
        return 1;
    }
    return 0;
}

/* Parse a single runway token: ID_LENGTHFT_LAT_LON_HDG_ILS */
static int navdb_apt_parse_runway_tok(const char *tok, size_t tok_len,
                                      navdb_runway *out_rwy)
{
    navdb_apt_tok parts[6];
    size_t pos;
    size_t start;
    size_t nparts;
    int length_ft;
    int heading;
    double lat;
    double lon;
    double ils_freq;
    int has_ils;

    if (tok == NULL || tok_len == 0) {
        return NAVDB_ERR_FORMAT;
    }

    pos    = 0;
    nparts = 0;
    while (pos <= tok_len) {
        start = pos;
        while (pos < tok_len && tok[pos] != '_') {
            pos++;
        }
        if (nparts < 6) {
            parts[nparts].ptr = tok + start;
            parts[nparts].len = pos - start;
        }
        nparts++;
        if (pos >= tok_len) {
            break;
        }
        pos++; /* skip '_' */
    }
    if (nparts != 6) {
        return NAVDB_ERR_FORMAT;
    }
    if (parts[0].len == 0 || parts[0].len >= NAVDB_RWY_ID_MAX) {
        return NAVDB_ERR_FORMAT;
    }

    if (navdb_apt_parse_int(parts[1].ptr, parts[1].len, &length_ft) != 0 ||
        navdb_parse_double_c(parts[2].ptr, parts[2].len, &lat) != 0 ||
        navdb_parse_double_c(parts[3].ptr, parts[3].len, &lon) != 0 ||
        navdb_apt_parse_int(parts[4].ptr, parts[4].len, &heading) != 0) {
        return NAVDB_ERR_FORMAT;
    }
    if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
        return NAVDB_ERR_FORMAT;
    }

    ils_freq = 0.0;
    has_ils  = 0;
    if (parts[5].len > 0 &&
        !(parts[5].len == 3 && memcmp(parts[5].ptr, "---", 3) == 0)) {
        if (navdb_parse_double_c(parts[5].ptr, parts[5].len, &ils_freq) != 0) {
            return NAVDB_ERR_FORMAT;
        }
        has_ils = 1;
    }

    if (out_rwy != NULL) {
        memset(out_rwy, 0, sizeof(*out_rwy));
        out_rwy->lat       = lat;
        out_rwy->lon       = lon;
        out_rwy->ils_freq  = ils_freq;
        out_rwy->length_ft = length_ft;
        out_rwy->heading   = heading;
        out_rwy->has_ils   = has_ils;
        navdb_apt_copy_str(out_rwy->id, sizeof(out_rwy->id),
                           parts[0].ptr, parts[0].len, 1);
    }
    return NAVDB_OK;
}

/* Parse the first 5 header columns of an apts.txt line; returns byte offset after token 4 */
static int navdb_apt_parse_header(const char *line, size_t line_len,
                                  char *out_id, size_t id_cap,
                                  char *out_name, size_t name_cap,
                                  int *out_elev,
                                  double *out_lat, double *out_lon,
                                  size_t *out_rwy_start)
{
    navdb_apt_tok toks[5];
    size_t pos;
    size_t start;
    size_t count;
    int elev;
    double lat;
    double lon;

    pos   = 0;
    count = 0;
    while (pos < line_len && count < 5) {
        while (pos < line_len && isspace((unsigned char)line[pos])) {
            pos++;
        }
        if (pos >= line_len) {
            break;
        }
        start = pos;
        while (pos < line_len && !isspace((unsigned char)line[pos])) {
            pos++;
        }
        toks[count].ptr = line + start;
        toks[count].len = pos - start;
        count++;
    }
    if (count < 5) {
        return NAVDB_ERR_FORMAT;
    }
    if (toks[0].len == 0 || toks[0].len >= NAVDB_ID_MAX) {
        return NAVDB_ERR_FORMAT;
    }

    if (navdb_apt_parse_int(toks[2].ptr, toks[2].len, &elev) != 0 ||
        navdb_parse_double_c(toks[3].ptr, toks[3].len, &lat) != 0 ||
        navdb_parse_double_c(toks[4].ptr, toks[4].len, &lon) != 0) {
        return NAVDB_ERR_FORMAT;
    }
    if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
        return NAVDB_ERR_FORMAT;
    }

    if (out_id != NULL) {
        navdb_apt_copy_str(out_id, id_cap, toks[0].ptr, toks[0].len, 1);
    }
    if (out_name != NULL) {
        navdb_apt_copy_str(out_name, name_cap, toks[1].ptr, toks[1].len, 0);
    }
    if (out_elev != NULL) {
        *out_elev = elev;
    }
    if (out_lat != NULL) {
        *out_lat = lat;
    }
    if (out_lon != NULL) {
        *out_lon = lon;
    }
    if (out_rwy_start != NULL) {
        *out_rwy_start = pos;
    }
    return NAVDB_OK;
}

/* =========================================================================
 * Airports (apts.txt) indexing & lifecycle
 * ========================================================================= */

static int navdb_apt_ensure_containers(void)
{
    if (g_apt_index == NULL) {
        g_apt_index = navdb_index_create();
    }
    if (g_apt_list == NULL) {
        g_apt_list = parray_init(NULL, PARRAY_DUP_ACCEPT);
    }
    if (g_apt_index == NULL || g_apt_list == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    return NAVDB_OK;
}

static int navdb_apt_index_filemap(dg_filemap *fm,
                                   navdb_node_added_cb on_node_added,
                                   void *user_ctx)
{
    const unsigned char *base;
    size_t total_size;
    size_t pos;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    const char *line_ptr;
    char id_buf[NAVDB_ID_MAX];
    double lat;
    double lon;
    int first_line;
    int need_sort;
    int rc;
    navdb_node *node;
    navdb_node *prev_node;
    navdb_node_added_cb active_cb;
    void *active_ctx;
    size_t i;
    size_t n;

    if (navdb_apt_ensure_containers() != NAVDB_OK) {
        return NAVDB_ERR_NOMEM;
    }
    if (navdb_get_graph() == NULL || navdb_get_global_index() == NULL) {
        return NAVDB_ERR_NOMEM;
    }

    if (on_node_added != NULL) {
        active_cb  = on_node_added;
        active_ctx = user_ctx;
    } else {
        active_cb = navdb_get_node_added_cb(&active_ctx);
    }

    base       = dg_mdata(fm);
    total_size = dg_msize(fm);
    pos        = 0;
    first_line = 1;
    need_sort  = 0;
    prev_node  = NULL;

    if (total_size > 0) {
        (void)parray_reserve(g_apt_list, (total_size / 140) + 16);
    }

    while (pos < total_size) {
        line_off = pos;
        nl = (const unsigned char *)memchr(base + pos, '\n', total_size - pos);
        if (nl != NULL) {
            line_len = (size_t)(nl - (base + pos));
            pos = (size_t)(nl - base) + 1;
        } else {
            line_len = total_size - pos;
            pos = total_size;
        }

        if (first_line) {
            first_line = 0;
            if (line_len >= 3 &&
                base[line_off] == 0xEF &&
                base[line_off + 1] == 0xBB &&
                base[line_off + 2] == 0xBF) {
                line_off += 3;
                line_len -= 3;
            }
        }

        while (line_len > 0 && base[line_off + line_len - 1] == '\r') {
            line_len--;
        }

        line_ptr = (const char *)(base + line_off);
        while (line_len > 0 && isspace((unsigned char)*line_ptr)) {
            line_ptr++;
            line_off++;
            line_len--;
        }
        if (line_len == 0 || *line_ptr == ';') {
            continue;
        }

        if (navdb_apt_parse_header(line_ptr, line_len,
                                   id_buf, sizeof(id_buf),
                                   NULL, 0, NULL,
                                   &lat, &lon, NULL) != NAVDB_OK) {
            continue;
        }

        node = navdb_graph_add_node(NAVDB_KIND_APT, id_buf, lat, lon,
                                    line_off, line_len);
        if (node == NULL) {
            return NAVDB_ERR_NOMEM;
        }
        if (prev_node != NULL && strcmp(prev_node->id, node->id) > 0) {
            need_sort = 1;
        }
        if (parray_add(g_apt_list, node, NULL) != PARRAY_OK) {
            return NAVDB_ERR_NOMEM;
        }
        prev_node = node;
    }

    if (need_sort) {
        if (parray_sort_by(g_apt_list, navdb_apt_cmp_id) != PARRAY_OK) {
            return NAVDB_ERR_NOMEM;
        }
    }

    rc = navdb_index_build_prefixes(g_apt_index, NAVDB_KIND_APT, g_apt_list, 1);
    if (rc != NAVDB_OK) {
        return rc;
    }

    if (active_cb != NULL) {
        n = parray_count(g_apt_list);
        for (i = 0; i < n; i++) {
            active_cb(parray_get(g_apt_list, i), active_ctx);
        }
    }

    return NAVDB_OK;
}

int EXPORT navdb_apt_load_from_file(const char *filename,
                                    navdb_node_added_cb on_node_added,
                                    void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == '\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_apt_unload();

    fm = dg_mopen(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_apt_fm = fm;

    rc = navdb_apt_index_filemap(fm, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_apt_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_apt_load_from_file_w(const wchar_t *filename,
                                      navdb_node_added_cb on_node_added,
                                      void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == L'\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_apt_unload();

    fm = dg_mopen_w(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_apt_fm = fm;

    rc = navdb_apt_index_filemap(fm, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_apt_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_apt_load_from_mem(const void *buf,
                                   size_t len,
                                   navdb_node_added_cb on_node_added,
                                   void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (buf == NULL && len > 0) {
        return NAVDB_ERR_INVALID;
    }

    navdb_apt_unload();

    fm = dg_mopen_mem(buf, len);
    if (fm == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    g_apt_fm = fm;

    rc = navdb_apt_index_filemap(fm, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_apt_unload();
        return rc;
    }
    return NAVDB_OK;
}

void EXPORT navdb_apt_unload(void)
{
    if (g_apt_index != NULL) {
        mmap_clear(g_apt_index);
    }
    if (g_apt_list != NULL) {
        parray_clear(g_apt_list, NULL);
    }

    (void)navdb_graph_remove_kind(NAVDB_KIND_APT);

    if (g_apt_fm != NULL) {
        dg_mclose(g_apt_fm);
        g_apt_fm = NULL;
    }
}

int EXPORT navdb_apt_is_loaded(void)
{
    return (g_apt_fm != NULL) ? 1 : 0;
}

const dg_filemap EXPORT *navdb_apt_get_filemap(void)
{
    return g_apt_fm;
}

int EXPORT navdb_apt_read_record(const navdb_node *node, navdb_airport *out_rec)
{
    const unsigned char *base;
    size_t fsize;
    const char *line_ptr;
    size_t rwy_pos;
    size_t pos;
    size_t start;
    size_t rwy_cnt;
    int rc;

    if (node == NULL || out_rec == NULL || node->kind != NAVDB_KIND_APT) {
        return NAVDB_ERR_INVALID;
    }
    if (g_apt_fm == NULL) {
        return NAVDB_ERR_IO;
    }

    base  = dg_mdata(g_apt_fm);
    fsize = dg_msize(g_apt_fm);
    if (base == NULL ||
        node->file_offset > fsize ||
        node->line_len > fsize - node->file_offset) {
        return NAVDB_ERR_IO;
    }

    memset(out_rec, 0, sizeof(*out_rec));
    line_ptr = (const char *)(base + node->file_offset);
    rwy_pos  = 0;

    rc = navdb_apt_parse_header(line_ptr, node->line_len,
                                out_rec->id, sizeof(out_rec->id),
                                out_rec->name, sizeof(out_rec->name),
                                &out_rec->elevation_ft,
                                &out_rec->lat, &out_rec->lon,
                                &rwy_pos);
    if (rc != NAVDB_OK) {
        return rc;
    }

    /* Count valid runway tokens remaining on this line */
    rwy_cnt = 0;
    pos     = rwy_pos;
    while (pos < node->line_len) {
        while (pos < node->line_len && isspace((unsigned char)line_ptr[pos])) {
            pos++;
        }
        if (pos >= node->line_len) {
            break;
        }
        start = pos;
        while (pos < node->line_len && !isspace((unsigned char)line_ptr[pos])) {
            pos++;
        }
        if (navdb_apt_parse_runway_tok(line_ptr + start, pos - start, NULL) == NAVDB_OK) {
            rwy_cnt++;
        }
    }

    out_rec->file_offset  = node->file_offset;
    out_rec->line_len     = node->line_len;
    out_rec->runway_count = rwy_cnt;
    return NAVDB_OK;
}

size_t EXPORT navdb_apt_read_runways(const navdb_node *node,
                                     navdb_runway *out_rwys,
                                     size_t max_rwys)
{
    const unsigned char *base;
    size_t fsize;
    const char *line_ptr;
    size_t pos;
    size_t start;
    size_t rwy_cnt;
    navdb_runway tmp;

    if (node == NULL || node->kind != NAVDB_KIND_APT || g_apt_fm == NULL) {
        return 0;
    }

    base  = dg_mdata(g_apt_fm);
    fsize = dg_msize(g_apt_fm);
    if (base == NULL ||
        node->file_offset > fsize ||
        node->line_len > fsize - node->file_offset) {
        return 0;
    }

    line_ptr = (const char *)(base + node->file_offset);
    pos      = 0;
    if (navdb_apt_parse_header(line_ptr, node->line_len,
                               NULL, 0, NULL, 0, NULL, NULL, NULL,
                               &pos) != NAVDB_OK) {
        return 0;
    }

    rwy_cnt = 0;
    while (pos < node->line_len) {
        while (pos < node->line_len && isspace((unsigned char)line_ptr[pos])) {
            pos++;
        }
        if (pos >= node->line_len) {
            break;
        }
        start = pos;
        while (pos < node->line_len && !isspace((unsigned char)line_ptr[pos])) {
            pos++;
        }
        if (navdb_apt_parse_runway_tok(line_ptr + start, pos - start, &tmp) == NAVDB_OK) {
            if (out_rwys != NULL && rwy_cnt < max_rwys) {
                out_rwys[rwy_cnt] = tmp;
            }
            rwy_cnt++;
        }
    }

    return rwy_cnt;
}

multimap EXPORT *navdb_apt_get_index(void)
{
    return g_apt_index;
}

size_t EXPORT navdb_apt_count(void)
{
    return parray_count(g_apt_list);
}

navdb_node EXPORT *navdb_apt_at(size_t index)
{
    return (navdb_node *)parray_get(g_apt_list, index);
}

const parray EXPORT *navdb_apt_array(void)
{
    return g_apt_list;
}

size_t EXPORT navdb_apt_find(const char *id,
                             int exact_match,
                             navdb_visit_fn visit,
                             void *user_ctx)
{
    return navdb_index_find(g_apt_index, id, exact_match,
                            NAVDB_KIND_APT, visit, user_ctx);
}

size_t EXPORT navdb_apt_search(const char *id,
                               int exact_match,
                               parray *out_nodes)
{
    return navdb_index_search(g_apt_index, id, exact_match,
                              NAVDB_KIND_APT, out_nodes);
}

static int navdb_apt_first_cb(navdb_node *node, void *user_ctx)
{
    navdb_node **out;

    out  = (navdb_node **)user_ctx;
    *out = node;
    return 1;
}

navdb_node EXPORT *navdb_apt_find_exact(const char *icao)
{
    navdb_node *found;

    if (icao == NULL || icao[0] == '\0') {
        return NULL;
    }
    found = NULL;
    (void)navdb_apt_find(icao, 1, navdb_apt_first_cb, &found);
    return found;
}

navdb_node EXPORT *navdb_apt_find_nearest(const char *id,
                                          double lat,
                                          double lon,
                                          int exact_match,
                                          double *out_dist_m)
{
    return navdb_index_find_nearest(g_apt_index, id, lat, lon,
                                    exact_match, NAVDB_KIND_APT, out_dist_m);
}

/* =========================================================================
 * Airport Communications (aptcomms.txt) parser, multimap & on-demand decode
 * ========================================================================= */

/*
 * Standard AIRAC aptcomms.txt fixed-width layout (57 chars per line):
 *   cols  0..3  (4): Airport ICAO
 *   col   4     (1): ' '
 *   cols  5..7  (3): Comm type (TWR, GND, APP, DEP, ATI, UNI, MUL, etc.)
 *   col   8     (1): ' '
 *   cols  9..16 (8): Frequency (VHF/UHF MHz or HF kHz, may abut col 17 e.g. 11339.00F)
 *   cols 17..19 (3): Optional ARINC 424 service indicator ("C", "CP", "F R", "I M")
 *   col  20     (1): ' '
 *   cols 21..31(11): Latitude
 *   cols 32..43(12): Longitude
 *   cols 44..49 (6): Magnetic variation
 *   cols 50..56 (7): Optional sectorization bearings (e.g. "011109")
 */
static int navdb_apt_comm_parse_fixed(const char *line, size_t line_len,
                                      size_t file_offset,
                                      navdb_apt_comm *out_comm)
{
    const char *p;
    size_t n;
    double freq;
    double lat;
    double lon;
    double mag_var;
    const char *icao_p;
    size_t icao_n;
    const char *type_p;
    size_t type_n;
    const char *svc_p;
    size_t svc_n;
    const char *sec_p;
    size_t sec_n;
    size_t lon_end;
    size_t mv_end;

    if (line_len < 40 || line[4] != ' ' || line[8] != ' ' || line[20] != ' ') {
        return NAVDB_ERR_FORMAT;
    }

    navdb_apt_trim_slice(line, 4, &icao_p, &icao_n);
    navdb_apt_trim_slice(line + 5, 3, &type_p, &type_n);
    if (icao_n == 0 || icao_n >= NAVDB_ID_MAX ||
        type_n == 0 || type_n >= NAVDB_COMM_TYPE_MAX) {
        return NAVDB_ERR_FORMAT;
    }

    navdb_apt_trim_slice(line + 9, 8, &p, &n);
    if (navdb_parse_double_c(p, n, &freq) != 0) {
        return NAVDB_ERR_FORMAT;
    }

    navdb_apt_trim_slice(line + 17, 3, &svc_p, &svc_n);

    navdb_apt_trim_slice(line + 21, 11, &p, &n);
    if (navdb_parse_double_c(p, n, &lat) != 0) {
        return NAVDB_ERR_FORMAT;
    }

    lon_end = (line_len < 44) ? line_len : 44;
    navdb_apt_trim_slice(line + 32, lon_end - 32, &p, &n);
    if (navdb_parse_double_c(p, n, &lon) != 0) {
        return NAVDB_ERR_FORMAT;
    }
    if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
        return NAVDB_ERR_FORMAT;
    }

    mag_var = 0.0;
    if (line_len > 44) {
        mv_end = (line_len < 50) ? line_len : 50;
        navdb_apt_trim_slice(line + 44, mv_end - 44, &p, &n);
        if (n > 0 && navdb_parse_double_c(p, n, &mag_var) != 0) {
            return NAVDB_ERR_FORMAT;
        }
    }

    sec_p = NULL;
    sec_n = 0;
    if (line_len > 50) {
        navdb_apt_trim_slice(line + 50, line_len - 50, &sec_p, &sec_n);
    }

    if (out_comm != NULL) {
        memset(out_comm, 0, sizeof(*out_comm));
        out_comm->freq        = freq;
        out_comm->lat         = lat;
        out_comm->lon         = lon;
        out_comm->mag_var     = mag_var;
        out_comm->file_offset = file_offset;
        out_comm->line_len    = line_len;
        navdb_apt_copy_str(out_comm->icao, sizeof(out_comm->icao), icao_p, icao_n, 1);
        navdb_apt_copy_str(out_comm->type, sizeof(out_comm->type), type_p, type_n, 1);
        navdb_apt_copy_str(out_comm->service, sizeof(out_comm->service), svc_p, svc_n, 1);
        navdb_apt_copy_str(out_comm->sector, sizeof(out_comm->sector), sec_p, sec_n, 1);
    }
    return NAVDB_OK;
}

/* Fallback whitespace parser for compact / hand-authored synthetic aptcomms lines */
static int navdb_apt_comm_parse_ws(const char *line, size_t line_len,
                                   size_t file_offset,
                                   navdb_apt_comm *out_comm)
{
    navdb_apt_tok toks[8];
    size_t ntok;
    double freq;
    double lat;
    double lon;
    double mag_var;
    size_t lat_idx;
    const char *svc_p;
    size_t svc_n;

    ntok = navdb_apt_split_ws(line, line_len, toks, 8);
    if (ntok != 6 && ntok != 7) {
        return NAVDB_ERR_FORMAT;
    }
    if (toks[0].len == 0 || toks[0].len >= NAVDB_ID_MAX ||
        toks[1].len == 0 || toks[1].len >= NAVDB_COMM_TYPE_MAX) {
        return NAVDB_ERR_FORMAT;
    }

    if (navdb_parse_double_c(toks[2].ptr, toks[2].len, &freq) != 0) {
        return NAVDB_ERR_FORMAT;
    }

    if (ntok == 6) {
        svc_p   = NULL;
        svc_n   = 0;
        lat_idx = 3;
    } else {
        svc_p   = toks[3].ptr;
        svc_n   = toks[3].len;
        lat_idx = 4;
    }

    if (navdb_parse_double_c(toks[lat_idx].ptr, toks[lat_idx].len, &lat) != 0 ||
        navdb_parse_double_c(toks[lat_idx + 1].ptr, toks[lat_idx + 1].len, &lon) != 0 ||
        navdb_parse_double_c(toks[lat_idx + 2].ptr, toks[lat_idx + 2].len, &mag_var) != 0) {
        return NAVDB_ERR_FORMAT;
    }
    if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
        return NAVDB_ERR_FORMAT;
    }

    if (out_comm != NULL) {
        memset(out_comm, 0, sizeof(*out_comm));
        out_comm->freq        = freq;
        out_comm->lat         = lat;
        out_comm->lon         = lon;
        out_comm->mag_var     = mag_var;
        out_comm->file_offset = file_offset;
        out_comm->line_len    = line_len;
        navdb_apt_copy_str(out_comm->icao, sizeof(out_comm->icao),
                           toks[0].ptr, toks[0].len, 1);
        navdb_apt_copy_str(out_comm->type, sizeof(out_comm->type),
                           toks[1].ptr, toks[1].len, 1);
        navdb_apt_copy_str(out_comm->service, sizeof(out_comm->service),
                           svc_p, svc_n, 1);
    }
    return NAVDB_OK;
}

static int navdb_apt_comm_parse_line(const char *line, size_t line_len,
                                     size_t file_offset,
                                     navdb_apt_comm *out_comm)
{
    if (line == NULL || line_len == 0) {
        return NAVDB_ERR_FORMAT;
    }
    if (navdb_apt_comm_parse_fixed(line, line_len, file_offset, out_comm) == NAVDB_OK) {
        return NAVDB_OK;
    }
    return navdb_apt_comm_parse_ws(line, line_len, file_offset, out_comm);
}

static int navdb_apt_comms_flush_block(const char *cur_icao,
                                       const navdb_comm_block *blk)
{
    size_t id_len;

    if (cur_icao == NULL || cur_icao[0] == '\0' || blk == NULL || blk->count == 0) {
        return NAVDB_OK;
    }
    id_len = strlen(cur_icao);
    if (mmap_insert_copy(g_comm_index, cur_icao, id_len + 1,
                         blk, sizeof(*blk)) == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    return NAVDB_OK;
}

static int navdb_apt_comms_index_filemap(dg_filemap *fm)
{
    const unsigned char *base;
    size_t total_size;
    size_t pos;
    size_t line_off;
    size_t line_len;
    size_t line_end;
    const unsigned char *nl;
    const char *line_ptr;
    int first_line;
    navdb_apt_comm rec;
    char cur_icao[NAVDB_ID_MAX];
    navdb_comm_block cur_blk;

    if (g_comm_index == NULL) {
        g_comm_index = navdb_index_create();
        if (g_comm_index == NULL) {
            return NAVDB_ERR_NOMEM;
        }
    }

    base          = dg_mdata(fm);
    total_size    = dg_msize(fm);
    pos           = 0;
    first_line    = 1;
    cur_icao[0]   = '\0';
    memset(&cur_blk, 0, sizeof(cur_blk));

    while (pos < total_size) {
        line_off = pos;
        nl = (const unsigned char *)memchr(base + pos, '\n', total_size - pos);
        if (nl != NULL) {
            line_len = (size_t)(nl - (base + pos));
            pos = (size_t)(nl - base) + 1;
        } else {
            line_len = total_size - pos;
            pos = total_size;
        }
        line_end = pos;

        if (first_line) {
            first_line = 0;
            if (line_len >= 3 &&
                base[line_off] == 0xEF &&
                base[line_off + 1] == 0xBB &&
                base[line_off + 2] == 0xBF) {
                line_off += 3;
                line_len -= 3;
            }
        }

        while (line_len > 0 && base[line_off + line_len - 1] == '\r') {
            line_len--;
        }

        line_ptr = (const char *)(base + line_off);
        if (line_len == 0 || *line_ptr == ';') {
            continue;
        }
        /* Skip blank/comment lines with leading whitespace */
        {
            size_t k;

            k = 0;
            while (k < line_len && isspace((unsigned char)line_ptr[k])) {
                k++;
            }
            if (k >= line_len || line_ptr[k] == ';') {
                continue;
            }
        }

        if (navdb_apt_comm_parse_line(line_ptr, line_len, line_off, &rec) != NAVDB_OK) {
            continue;
        }

        if (cur_icao[0] == '\0' || strcmp(cur_icao, rec.icao) != 0) {
            if (cur_icao[0] != '\0') {
                if (navdb_apt_comms_flush_block(cur_icao, &cur_blk) != NAVDB_OK) {
                    return NAVDB_ERR_NOMEM;
                }
            }
            strcpy(cur_icao, rec.icao);
            cur_blk.file_offset = line_off;
            cur_blk.block_len   = line_end - line_off;
            cur_blk.count       = 1;
        } else {
            cur_blk.block_len = line_end - cur_blk.file_offset;
            cur_blk.count++;
        }
        g_comm_total++;
    }

    if (cur_icao[0] != '\0') {
        if (navdb_apt_comms_flush_block(cur_icao, &cur_blk) != NAVDB_OK) {
            return NAVDB_ERR_NOMEM;
        }
    }

    return NAVDB_OK;
}

int EXPORT navdb_apt_comms_load_from_file(const char *filename)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == '\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_apt_comms_unload();

    fm = dg_mopen(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_comm_fm = fm;

    rc = navdb_apt_comms_index_filemap(fm);
    if (rc != NAVDB_OK) {
        navdb_apt_comms_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_apt_comms_load_from_file_w(const wchar_t *filename)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == L'\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_apt_comms_unload();

    fm = dg_mopen_w(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_comm_fm = fm;

    rc = navdb_apt_comms_index_filemap(fm);
    if (rc != NAVDB_OK) {
        navdb_apt_comms_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_apt_comms_load_from_mem(const void *buf, size_t len)
{
    dg_filemap *fm;
    int rc;

    if (buf == NULL && len > 0) {
        return NAVDB_ERR_INVALID;
    }

    navdb_apt_comms_unload();

    fm = dg_mopen_mem(buf, len);
    if (fm == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    g_comm_fm = fm;

    rc = navdb_apt_comms_index_filemap(fm);
    if (rc != NAVDB_OK) {
        navdb_apt_comms_unload();
        return rc;
    }
    return NAVDB_OK;
}

void EXPORT navdb_apt_comms_unload(void)
{
    if (g_comm_index != NULL) {
        mmap_clear(g_comm_index);
    }
    g_comm_total = 0;

    if (g_comm_fm != NULL) {
        dg_mclose(g_comm_fm);
        g_comm_fm = NULL;
    }
}

int EXPORT navdb_apt_comms_is_loaded(void)
{
    return (g_comm_fm != NULL) ? 1 : 0;
}

const dg_filemap EXPORT *navdb_apt_comms_get_filemap(void)
{
    return g_comm_fm;
}

multimap EXPORT *navdb_apt_comms_get_index(void)
{
    return g_comm_index;
}

const navdb_comm_block EXPORT *navdb_apt_comms_val_block(const void *mm_val)
{
    return (const navdb_comm_block *)mm_val;
}

size_t EXPORT navdb_apt_comms_count(void)
{
    return g_comm_total;
}

size_t EXPORT navdb_apt_comms_airport_count(void)
{
    return (g_comm_index != NULL) ? mmap_key_count(g_comm_index) : 0;
}

size_t EXPORT navdb_apt_read_comms(const char *icao,
                                   navdb_apt_comm *out_comms,
                                   size_t max_comms)
{
    char key_up[NAVDB_ID_MAX];
    size_t i;
    void *k;
    void *v;
    const navdb_comm_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    const char *line_ptr;
    navdb_apt_comm rec;
    size_t total;

    if (icao == NULL || icao[0] == '\0' || g_comm_fm == NULL || g_comm_index == NULL) {
        return 0;
    }

    for (i = 0; icao[i] != '\0' && i + 1 < sizeof(key_up); i++) {
        key_up[i] = (char)toupper((unsigned char)icao[i]);
    }
    key_up[i] = '\0';

    k = mmap_find(g_comm_index, key_up);
    if (k == NULL) {
        return 0;
    }

    /* Fast O(1) count-only path without touching mapped file pages */
    if (out_comms == NULL || max_comms == 0) {
        total = 0;
        for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
            blk = (const navdb_comm_block *)v;
            total += blk->count;
        }
        return total;
    }

    base  = dg_mdata(g_comm_fm);
    fsize = dg_msize(g_comm_fm);
    if (base == NULL) {
        return 0;
    }

    total = 0;
    for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
        blk = (const navdb_comm_block *)v;
        if (blk->file_offset > fsize || blk->block_len > fsize - blk->file_offset) {
            continue;
        }

        pos = blk->file_offset;
        end = blk->file_offset + blk->block_len;
        while (pos < end) {
            line_off = pos;
            nl = (const unsigned char *)memchr(base + pos, '\n', end - pos);
            if (nl != NULL) {
                line_len = (size_t)(nl - (base + pos));
                pos = (size_t)(nl - base) + 1;
            } else {
                line_len = end - pos;
                pos = end;
            }

            while (line_len > 0 && base[line_off + line_len - 1] == '\r') {
                line_len--;
            }
            line_ptr = (const char *)(base + line_off);
            if (line_len == 0 || *line_ptr == ';') {
                continue;
            }
            if (navdb_apt_comm_parse_line(line_ptr, line_len, line_off, &rec) != NAVDB_OK) {
                continue;
            }
            if (strcmp(rec.icao, key_up) != 0) {
                continue;
            }
            if (total < max_comms) {
                out_comms[total] = rec;
            }
            total++;
        }
    }

    return total;
}

size_t EXPORT navdb_apt_read_comms_node(const navdb_node *apt_node,
                                        navdb_apt_comm *out_comms,
                                        size_t max_comms)
{
    if (apt_node == NULL || apt_node->kind != NAVDB_KIND_APT) {
        return 0;
    }
    return navdb_apt_read_comms(apt_node->id, out_comms, max_comms);
}

void EXPORT navdb_apt_comms_shutdown(void)
{
    navdb_apt_comms_unload();

    if (g_comm_index != NULL) {
        mmap_kill(g_comm_index);
        g_comm_index = NULL;
    }
}

void EXPORT navdb_apt_shutdown(void)
{
    navdb_apt_unload();

    if (g_apt_index != NULL) {
        mmap_kill(g_apt_index);
        g_apt_index = NULL;
    }
    if (g_apt_list != NULL) {
        parray_kill(g_apt_list, NULL);
        g_apt_list = NULL;
    }

    navdb_apt_comms_shutdown();
}
