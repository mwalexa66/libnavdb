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
 * @file navdb_proc.c
 * @brief Implementation of the memory-mapped (@c dg_filemap) on-demand SIDs
 *        (@c sids.txt), STARs (@c stars.txt), and Approaches (@c apps.txt)
 *        multimap indexer and full route chain builders.
 */

#include "libnavdb.h"
#include "navdb_proc.h"

typedef struct navdb_proc_store {
    dg_filemap *fm;
    multimap   *idx;
} navdb_proc_store;

static navdb_proc_store g_sid_store  = { NULL, NULL };
static navdb_proc_store g_star_store = { NULL, NULL };
static navdb_proc_store g_app_store  = { NULL, NULL };

/* =========================================================================
 * Internal string, altitude & fixed-width parsing helpers
 * ========================================================================= */

static void navdb_proc_trim_slice(const char *src, size_t len,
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

static void navdb_proc_copy_upper(char *dst, size_t dst_cap,
                                  const char *src, size_t src_len)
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
    for (i = 0; i < n; i++) {
        dst[i] = (char)toupper((unsigned char)src[i]);
    }
    dst[n] = '\0';
}

static void navdb_proc_copy_cstr_upper(char *dst, size_t dst_cap, const char *src)
{
    if (src == NULL) {
        if (dst != NULL && dst_cap > 0) {
            dst[0] = '\0';
        }
        return;
    }
    navdb_proc_copy_upper(dst, dst_cap, src, strlen(src));
}

static int navdb_proc_join_pair(char *dst, size_t dst_cap,
                                const char *a, char sep, const char *b)
{
    size_t la;
    size_t lb;

    if (dst == NULL || dst_cap == 0 || a == NULL || b == NULL) {
        return 0;
    }
    la = strlen(a);
    lb = strlen(b);
    if (la + 1 + lb >= dst_cap) {
        dst[0] = '\0';
        return 0;
    }
    memcpy(dst, a, la);
    dst[la] = sep;
    memcpy(dst + la + 1, b, lb);
    dst[la + 1 + lb] = '\0';
    return 1;
}

static int navdb_proc_is_dash(const char *s, size_t len)
{
    size_t i;

    if (len == 0) {
        return 1;
    }
    for (i = 0; i < len; i++) {
        if (s[i] != '-') {
            return 0;
        }
    }
    return 1;
}

/* Parse altitude token such as "6142+", "18000-", "9000", or "---" */
static void navdb_proc_parse_alt(const char *tok, size_t len,
                                 int *out_alt_ft, unsigned int *io_flags)
{
    size_t i;
    long v;
    unsigned int flag;

    *out_alt_ft = 0;
    if (tok == NULL || len == 0 || navdb_proc_is_dash(tok, len)) {
        return;
    }

    flag = NAVDB_LEG_ALT_AT;
    if (tok[len - 1] == '+') {
        flag = NAVDB_LEG_ALT_ABOVE;
        len--;
    } else if (tok[len - 1] == '-') {
        flag = NAVDB_LEG_ALT_BELOW;
        len--;
    }
    if (len == 0) {
        return;
    }

    v = 0;
    for (i = 0; i < len; i++) {
        if (tok[i] < '0' || tok[i] > '9') {
            return;
        }
        v = v * 10L + (long)(tok[i] - '0');
        if (v > 200000L) {
            return;
        }
    }
    *out_alt_ft = (int)v;
    *io_flags  |= flag;
}

/* Check whether comma-separated runway list (e.g. "09L,09R,27L") contains exact runway */
static int navdb_proc_rwy_list_contains(const char *csv, const char *rwy_up)
{
    const char *p;
    const char *start;
    size_t tok_len;
    size_t rwy_len;
    size_t i;

    if (rwy_up == NULL || rwy_up[0] == '\0') {
        return 1;
    }
    if (csv == NULL || csv[0] == '\0') {
        return 0;
    }

    rwy_len = strlen(rwy_up);
    p       = csv;
    while (*p != '\0') {
        while (*p == ',' || isspace((unsigned char)*p)) {
            p++;
        }
        start = p;
        while (*p != '\0' && *p != ',' && !isspace((unsigned char)*p)) {
            p++;
        }
        tok_len = (size_t)(p - start);
        if (tok_len == rwy_len) {
            for (i = 0; i < tok_len; i++) {
                if ((char)toupper((unsigned char)start[i]) != rwy_up[i]) {
                    break;
                }
            }
            if (i == tok_len) {
                return 1;
            }
        }
    }
    return 0;
}

/* Resolve a procedure leg fix against loaded DB in strict ICAO order (VOR->NDB->INT->APT) */
static navdb_node *navdb_proc_resolve_node(const navdb_proc_leg *leg)
{
    navdb_node *n;
    double d;

    if (leg == NULL || leg->wpt_id[0] == '\0' ||
        (leg->flags & NAVDB_LEG_HAS_COORDS) == 0) {
        return NULL;
    }

    n = navdb_awy_resolve_waypoint(leg->wpt_id, leg->lat, leg->lon,
                                   NAVDB_AWY_MATCH_TOL_M, NULL);
    if (n != NULL) {
        return n;
    }

    d = 0.0;
    n = navdb_apt_find_nearest(leg->wpt_id, leg->lat, leg->lon, 1, &d);
    if (n != NULL && d <= NAVDB_AWY_MATCH_TOL_M) {
        return n;
    }

    return NULL;
}

/* Parse a T-header line: "T    PROC_ID    PROC_ID    RWY1,RWY2,..." */
static int navdb_proc_parse_t_header(const char *line, size_t line_len,
                                     navdb_proc_info *out_info)
{
    size_t pos;
    size_t start;
    size_t count;
    const char *toks[4];
    size_t lens[4];

    if (line_len < 4 || line[0] != 'T' || !isspace((unsigned char)line[1])) {
        return 0;
    }

    pos   = 0;
    count = 0;
    while (pos < line_len && count < 4) {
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
        toks[count] = line + start;
        lens[count] = pos - start;
        count++;
    }
    if (count < 3) {
        return 0;
    }

    if (out_info != NULL) {
        memset(out_info, 0, sizeof(*out_info));
        navdb_proc_copy_upper(out_info->name, sizeof(out_info->name),
                              toks[1], lens[1]);
        if (count >= 4) {
            navdb_proc_copy_upper(out_info->runways, sizeof(out_info->runways),
                                  toks[3], lens[3]);
        }
    }
    return 1;
}

/*
 * Parse one SID/STAR fixed-width leg line (83..85 chars):
 *   cols  0..15 (16): PROC_KEY (SID / SID.TRANS / TRANS.STAR / STAR)
 *   cols 16..21  (6): WPT_ID
 *   cols 22..37 (16): INSTR (/H113/UA, /RT/H153/IC123, etc.)
 *   cols 38..44  (7): ALT (6142+, 18000-, 9000, ---)
 *   cols 45..57 (13): RWY (06L, 25C, ---)
 *   cols 58..69 (12): LAT (or ---)
 *   cols 70..82 (13): LON (or ---)
 *   cols 83..end    : optional FO (fly-over)
 */
typedef struct navdb_sidstar_raw {
    char         proc_key[NAVDB_PROC_ID_MAX];
    char         wpt_id[NAVDB_ID_MAX];
    char         instr[NAVDB_PROC_INSTR_MAX];
    char         rwy[NAVDB_RWY_ID_MAX];
    double       lat;
    double       lon;
    int          alt_ft;
    unsigned int flags;
} navdb_sidstar_raw;

static int navdb_proc_parse_sidstar_line(const char *line, size_t line_len,
                                         navdb_sidstar_raw *out_raw)
{
    const char *p;
    size_t n;
    size_t lon_len;
    double lat;
    double lon;

    if (line == NULL || line_len < 72 || out_raw == NULL) {
        return 0;
    }
    if (line[0] == ';' || line[0] == '[' ||
        (line[0] == 'T' && isspace((unsigned char)line[1]))) {
        return 0;
    }

    memset(out_raw, 0, sizeof(*out_raw));

    navdb_proc_trim_slice(line, 16, &p, &n);
    if (n == 0 || n >= sizeof(out_raw->proc_key)) {
        return 0;
    }
    navdb_proc_copy_upper(out_raw->proc_key, sizeof(out_raw->proc_key), p, n);

    navdb_proc_trim_slice(line + 16, 6, &p, &n);
    if (n > 0 && !navdb_proc_is_dash(p, n)) {
        navdb_proc_copy_upper(out_raw->wpt_id, sizeof(out_raw->wpt_id), p, n);
    }

    navdb_proc_trim_slice(line + 22, 16, &p, &n);
    if (n > 0 && !navdb_proc_is_dash(p, n)) {
        navdb_proc_copy_upper(out_raw->instr, sizeof(out_raw->instr), p, n);
        out_raw->flags |= NAVDB_LEG_VECTOR;
    }

    navdb_proc_trim_slice(line + 38, 7, &p, &n);
    navdb_proc_parse_alt(p, n, &out_raw->alt_ft, &out_raw->flags);

    navdb_proc_trim_slice(line + 45, 13, &p, &n);
    if (n > 0 && !navdb_proc_is_dash(p, n)) {
        navdb_proc_copy_upper(out_raw->rwy, sizeof(out_raw->rwy), p, n);
    }

    navdb_proc_trim_slice(line + 58, 12, &p, &n);
    lon_len = (line_len >= 83) ? 13 : (line_len - 70);
    if (!navdb_proc_is_dash(p, n)) {
        const char *lp;
        size_t ln;

        navdb_proc_trim_slice(line + 70, lon_len, &lp, &ln);
        if (!navdb_proc_is_dash(lp, ln) &&
            navdb_parse_double_c(p, n, &lat) == 0 &&
            navdb_parse_double_c(lp, ln, &lon) == 0 &&
            lat >= -90.0 && lat <= 90.0 &&
            lon >= -180.0 && lon <= 180.0) {
            out_raw->lat    = lat;
            out_raw->lon    = lon;
            out_raw->flags |= NAVDB_LEG_HAS_COORDS;
        }
    }

    if (line_len > 83) {
        navdb_proc_trim_slice(line + 83, line_len - 83, &p, &n);
        if (n >= 2 &&
            toupper((unsigned char)p[0]) == 'F' &&
            toupper((unsigned char)p[1]) == 'O') {
            out_raw->flags |= NAVDB_LEG_FLYOVER;
        }
    }

    return 1;
}

/*
 * Parse one Approach fixed-width leg line (77..92 chars):
 *   cols  0..4  (5): RWY
 *   cols  5..9  (5): APP_TYPE
 *   cols 10..15 (6): WPT_ID
 *   cols 16..31(16): INSTR
 *   cols 32..38 (7): ROLE (IAF, FAF, MAP, ---, or trans name)
 *   cols 39..45 (7): ALT
 *   cols 46..57(12): LAT (or ---)
 *   cols 58..70(13): LON (or ---)
 *   cols 71..76 (6): TRANS_KEY ("----" for final+missed, or IAF transition ID)
 *   cols 77..end   : optional FREQ, extra, FO
 */
typedef struct navdb_app_raw {
    char         rwy[NAVDB_RWY_ID_MAX];
    char         app_type[NAVDB_PROC_TYPE_MAX];
    char         wpt_id[NAVDB_ID_MAX];
    char         instr[NAVDB_PROC_INSTR_MAX];
    char         trans_key[NAVDB_ID_MAX];
    double       lat;
    double       lon;
    double       navaid_freq;
    int          alt_ft;
    unsigned int flags;
} navdb_app_raw;

static int navdb_proc_parse_app_line(const char *line, size_t line_len,
                                     navdb_app_raw *out_raw)
{
    const char *p;
    size_t n;
    size_t tr_len;
    double lat;
    double lon;

    if (line == NULL || line_len < 72 || out_raw == NULL) {
        return 0;
    }
    if (line[0] == ';' || line[0] == '[') {
        return 0;
    }

    memset(out_raw, 0, sizeof(*out_raw));

    navdb_proc_trim_slice(line, 5, &p, &n);
    if (n == 0 || n >= sizeof(out_raw->rwy)) {
        return 0;
    }
    navdb_proc_copy_upper(out_raw->rwy, sizeof(out_raw->rwy), p, n);

    navdb_proc_trim_slice(line + 5, 5, &p, &n);
    if (n == 0 || n >= sizeof(out_raw->app_type)) {
        return 0;
    }
    navdb_proc_copy_upper(out_raw->app_type, sizeof(out_raw->app_type), p, n);

    navdb_proc_trim_slice(line + 10, 6, &p, &n);
    if (n > 0 && !navdb_proc_is_dash(p, n)) {
        navdb_proc_copy_upper(out_raw->wpt_id, sizeof(out_raw->wpt_id), p, n);
    }

    navdb_proc_trim_slice(line + 16, 16, &p, &n);
    if (n > 0 && !navdb_proc_is_dash(p, n)) {
        navdb_proc_copy_upper(out_raw->instr, sizeof(out_raw->instr), p, n);
        out_raw->flags |= NAVDB_LEG_VECTOR;
    }

    navdb_proc_trim_slice(line + 32, 7, &p, &n);
    if (n == 3) {
        if (toupper((unsigned char)p[0]) == 'I' &&
            toupper((unsigned char)p[1]) == 'A' &&
            toupper((unsigned char)p[2]) == 'F') {
            out_raw->flags |= NAVDB_LEG_IAF;
        } else if (toupper((unsigned char)p[0]) == 'F' &&
                   toupper((unsigned char)p[1]) == 'A' &&
                   toupper((unsigned char)p[2]) == 'F') {
            out_raw->flags |= NAVDB_LEG_FAF;
        } else if (toupper((unsigned char)p[0]) == 'M' &&
                   toupper((unsigned char)p[1]) == 'A' &&
                   toupper((unsigned char)p[2]) == 'P') {
            out_raw->flags |= NAVDB_LEG_MAP;
        }
    }

    navdb_proc_trim_slice(line + 39, 7, &p, &n);
    navdb_proc_parse_alt(p, n, &out_raw->alt_ft, &out_raw->flags);

    navdb_proc_trim_slice(line + 46, 12, &p, &n);
    if (!navdb_proc_is_dash(p, n)) {
        const char *lp;
        size_t ln;

        navdb_proc_trim_slice(line + 58, 13, &lp, &ln);
        if (!navdb_proc_is_dash(lp, ln) &&
            navdb_parse_double_c(p, n, &lat) == 0 &&
            navdb_parse_double_c(lp, ln, &lon) == 0 &&
            lat >= -90.0 && lat <= 90.0 &&
            lon >= -180.0 && lon <= 180.0) {
            out_raw->lat    = lat;
            out_raw->lon    = lon;
            out_raw->flags |= NAVDB_LEG_HAS_COORDS;
        }
    }

    tr_len = (line_len >= 77) ? 6 : (line_len - 71);
    navdb_proc_trim_slice(line + 71, tr_len, &p, &n);
    if (n > 0 && !navdb_proc_is_dash(p, n)) {
        navdb_proc_copy_upper(out_raw->trans_key, sizeof(out_raw->trans_key), p, n);
    }

    /* Optional tail past col 77: frequency token + extra + FO */
    if (line_len > 77) {
        size_t pos;
        size_t start;
        size_t tlen;
        double f;

        pos = 77;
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
            tlen = pos - start;
            if (tlen == 2 &&
                toupper((unsigned char)line[start]) == 'F' &&
                toupper((unsigned char)line[start + 1]) == 'O') {
                out_raw->flags |= NAVDB_LEG_FLYOVER;
            } else if (out_raw->navaid_freq == 0.0 &&
                       !navdb_proc_is_dash(line + start, tlen) &&
                       navdb_parse_double_c(line + start, tlen, &f) == 0 &&
                       f > 0.0) {
                out_raw->navaid_freq = f;
            }
        }
    }

    return 1;
}

/* =========================================================================
 * Generic [ICAO] section indexer & lifecycle (shared by SID, STAR, APP)
 * ========================================================================= */

static int navdb_proc_index_sections(navdb_proc_store *st, dg_filemap *fm)
{
    const unsigned char *base;
    size_t total_size;
    size_t pos;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    int first_line;
    char cur_icao[NAVDB_ID_MAX];
    navdb_proc_block cur_blk;
    size_t id_len;

    if (st->idx == NULL) {
        st->idx = navdb_index_create();
        if (st->idx == NULL) {
            return NAVDB_ERR_NOMEM;
        }
    }

    base        = dg_mdata(fm);
    total_size  = dg_msize(fm);
    pos         = 0;
    first_line  = 1;
    cur_icao[0] = '\0';
    cur_blk.file_offset = 0;
    cur_blk.block_len   = 0;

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

        if (line_len == 0 || base[line_off] != '[') {
            continue;
        }

        while (line_len > 0 &&
               (base[line_off + line_len - 1] == '\r' ||
                isspace((unsigned char)base[line_off + line_len - 1]))) {
            line_len--;
        }

        if (line_len >= 3 && base[line_off + line_len - 1] == ']') {
            const char *id_p;
            size_t id_n;

            /* Flush previous airport section */
            if (cur_icao[0] != '\0') {
                cur_blk.block_len = (line_off > cur_blk.file_offset)
                                    ? (line_off - cur_blk.file_offset)
                                    : 0;
                id_len = strlen(cur_icao);
                if (mmap_insert_copy(st->idx, cur_icao, id_len + 1,
                                     &cur_blk, sizeof(cur_blk)) == NULL) {
                    return NAVDB_ERR_NOMEM;
                }
            }

            navdb_proc_trim_slice((const char *)(base + line_off + 1),
                                  line_len - 2, &id_p, &id_n);
            if (id_n > 0 && id_n < sizeof(cur_icao)) {
                navdb_proc_copy_upper(cur_icao, sizeof(cur_icao), id_p, id_n);
                cur_blk.file_offset = pos;
                cur_blk.block_len   = 0;
            } else {
                cur_icao[0] = '\0';
            }
        }
    }

    /* Flush final airport section */
    if (cur_icao[0] != '\0') {
        cur_blk.block_len = (total_size > cur_blk.file_offset)
                            ? (total_size - cur_blk.file_offset)
                            : 0;
        id_len = strlen(cur_icao);
        if (mmap_insert_copy(st->idx, cur_icao, id_len + 1,
                             &cur_blk, sizeof(cur_blk)) == NULL) {
            return NAVDB_ERR_NOMEM;
        }
    }

    return NAVDB_OK;
}

static void navdb_proc_store_unload(navdb_proc_store *st)
{
    if (st->idx != NULL) {
        mmap_clear(st->idx);
    }
    if (st->fm != NULL) {
        dg_mclose(st->fm);
        st->fm = NULL;
    }
}

static void navdb_proc_store_shutdown(navdb_proc_store *st)
{
    navdb_proc_store_unload(st);
    if (st->idx != NULL) {
        mmap_kill(st->idx);
        st->idx = NULL;
    }
}

static int navdb_proc_store_load_file(navdb_proc_store *st, const char *filename)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == '\0') {
        return NAVDB_ERR_INVALID;
    }
    navdb_proc_store_unload(st);
    fm = dg_mopen(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    st->fm = fm;
    rc = navdb_proc_index_sections(st, fm);
    if (rc != NAVDB_OK) {
        navdb_proc_store_unload(st);
        return rc;
    }
    return NAVDB_OK;
}

static int navdb_proc_store_load_file_w(navdb_proc_store *st, const wchar_t *filename)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == L'\0') {
        return NAVDB_ERR_INVALID;
    }
    navdb_proc_store_unload(st);
    fm = dg_mopen_w(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    st->fm = fm;
    rc = navdb_proc_index_sections(st, fm);
    if (rc != NAVDB_OK) {
        navdb_proc_store_unload(st);
        return rc;
    }
    return NAVDB_OK;
}

static int navdb_proc_store_load_mem(navdb_proc_store *st, const void *buf, size_t len)
{
    dg_filemap *fm;
    int rc;

    if (buf == NULL && len > 0) {
        return NAVDB_ERR_INVALID;
    }
    navdb_proc_store_unload(st);
    fm = dg_mopen_mem(buf, len);
    if (fm == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    st->fm = fm;
    rc = navdb_proc_index_sections(st, fm);
    if (rc != NAVDB_OK) {
        navdb_proc_store_unload(st);
        return rc;
    }
    return NAVDB_OK;
}

static void *navdb_proc_find_airport(const navdb_proc_store *st, const char *icao)
{
    char key_up[NAVDB_ID_MAX];

    if (st == NULL || st->fm == NULL || st->idx == NULL ||
        icao == NULL || icao[0] == '\0') {
        return NULL;
    }
    navdb_proc_copy_cstr_upper(key_up, sizeof(key_up), icao);
    return mmap_find(st->idx, key_up);
}

/* =========================================================================
 * Leg accumulator with junction deduplication & option filtering
 * ========================================================================= */

typedef struct navdb_leg_sink {
    navdb_proc_leg *out_legs;
    size_t          max_legs;
    size_t          total;
    unsigned int    options;
    int             has_last;
    char            last_wpt_id[NAVDB_ID_MAX];
    char            last_nonvec_wpt[NAVDB_ID_MAX];
} navdb_leg_sink;

static void navdb_leg_sink_init(navdb_leg_sink *sink,
                                navdb_proc_leg *out_legs,
                                size_t max_legs,
                                unsigned int options)
{
    memset(sink, 0, sizeof(*sink));
    sink->out_legs = out_legs;
    sink->max_legs = max_legs;
    sink->options  = options;
}

static void navdb_leg_sink_push(navdb_leg_sink *sink,
                                const navdb_proc_leg *leg,
                                int check_dedup)
{
    navdb_proc_leg copy;

    if ((sink->options & NAVDB_PROC_OPT_COORDS_ONLY) != 0 &&
        (leg->flags & NAVDB_LEG_HAS_COORDS) == 0) {
        return;
    }

    if (check_dedup &&
        (sink->options & NAVDB_PROC_OPT_NO_DEDUP) == 0 &&
        sink->has_last &&
        leg->wpt_id[0] != '\0' &&
        sink->last_wpt_id[0] != '\0' &&
        strcmp(sink->last_wpt_id, leg->wpt_id) == 0) {
        return;
    }

    copy = *leg;
    if ((sink->options & NAVDB_PROC_OPT_RESOLVE_NODES) != 0) {
        copy.node = navdb_proc_resolve_node(&copy);
    }

    if (sink->out_legs != NULL && sink->total < sink->max_legs) {
        sink->out_legs[sink->total] = copy;
    }
    sink->total++;

    sink->has_last = 1;
    strcpy(sink->last_wpt_id, copy.wpt_id);
    if (copy.wpt_id[0] != '\0' && (copy.flags & NAVDB_LEG_VECTOR) == 0) {
        strcpy(sink->last_nonvec_wpt, copy.wpt_id);
    }
}

/* =========================================================================
 * SID & STAR shared section scanners
 * ========================================================================= */

static size_t navdb_sidstar_list_impl(const navdb_proc_store *st,
                                      const char *icao,
                                      navdb_proc_info *out_infos,
                                      size_t max_infos)
{
    void *k;
    void *v;
    const navdb_proc_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    navdb_proc_info info;
    size_t count;

    k = navdb_proc_find_airport(st, icao);
    if (k == NULL) {
        return 0;
    }

    base  = dg_mdata(st->fm);
    fsize = dg_msize(st->fm);
    count = 0;

    for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
        blk = (const navdb_proc_block *)v;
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
            if (line_len == 0) {
                continue;
            }
            if (navdb_proc_parse_t_header((const char *)(base + line_off),
                                          line_len, &info)) {
                if (out_infos != NULL && count < max_infos) {
                    out_infos[count] = info;
                }
                count++;
            }
        }
    }
    return count;
}

static size_t navdb_sidstar_list_transitions_impl(const navdb_proc_store *st,
                                                  const char *icao,
                                                  const char *proc_id,
                                                  int is_sid,
                                                  navdb_proc_trans *out_trans,
                                                  size_t max_trans)
{
    void *k;
    void *v;
    const navdb_proc_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    char proc_up[NAVDB_PROC_ID_MAX];
    size_t proc_len;
    char prev_trans[NAVDB_ID_MAX];
    char cur_trans[NAVDB_ID_MAX];
    navdb_sidstar_raw raw;
    const char *dot;
    size_t count;

    if (proc_id == NULL || proc_id[0] == '\0') {
        return 0;
    }
    k = navdb_proc_find_airport(st, icao);
    if (k == NULL) {
        return 0;
    }

    navdb_proc_copy_cstr_upper(proc_up, sizeof(proc_up), proc_id);
    proc_len      = strlen(proc_up);
    prev_trans[0] = '\0';
    base          = dg_mdata(st->fm);
    fsize         = dg_msize(st->fm);
    count         = 0;

    for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
        blk = (const navdb_proc_block *)v;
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
            if (!navdb_proc_parse_sidstar_line((const char *)(base + line_off),
                                               line_len, &raw)) {
                continue;
            }
            dot = strchr(raw.proc_key, '.');
            if (dot == NULL) {
                continue;
            }
            if (is_sid) {
                /* SID.TRANS */
                if ((size_t)(dot - raw.proc_key) != proc_len ||
                    memcmp(raw.proc_key, proc_up, proc_len) != 0) {
                    continue;
                }
                navdb_proc_copy_cstr_upper(cur_trans, sizeof(cur_trans), dot + 1);
            } else {
                /* TRANS.STAR */
                if (strcmp(dot + 1, proc_up) != 0) {
                    continue;
                }
                navdb_proc_copy_upper(cur_trans, sizeof(cur_trans),
                                      raw.proc_key, (size_t)(dot - raw.proc_key));
            }
            if (cur_trans[0] != '\0' && strcmp(cur_trans, prev_trans) != 0) {
                if (out_trans != NULL && count < max_trans) {
                    strcpy(out_trans[count].id, cur_trans);
                }
                strcpy(prev_trans, cur_trans);
                count++;
            }
        }
    }
    return count;
}

/* Emit legs for one exact proc_key (SID/STAR trunk or transition) into sink */
static size_t navdb_sidstar_emit_key(const navdb_proc_store *st,
                                     void *apt_key,
                                     const char *match_key,
                                     const char *proc_label,
                                     const char *trans_label,
                                     const char *rwy_up,
                                     int is_sid,
                                     int is_trans,
                                     navdb_leg_sink *sink)
{
    void *v;
    const navdb_proc_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    navdb_sidstar_raw raw;
    navdb_proc_leg leg;
    char auto_rwy[NAVDB_RWY_ID_MAX];
    size_t emitted;

    base        = dg_mdata(st->fm);
    fsize       = dg_msize(st->fm);
    auto_rwy[0] = '\0';
    emitted     = 0;

    for (v = mmap_getfirstchild(apt_key); v != NULL; v = mmap_getnextchild(v)) {
        blk = (const navdb_proc_block *)v;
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
            if (!navdb_proc_parse_sidstar_line((const char *)(base + line_off),
                                               line_len, &raw)) {
                continue;
            }
            if (strcmp(raw.proc_key, match_key) != 0) {
                continue;
            }

            /* Runway filtering for trunk legs (rwy_up == "" picks first runway cleanly) */
            if (!is_trans && raw.rwy[0] != '\0') {
                if (rwy_up[0] != '\0') {
                    if (strcmp(raw.rwy, rwy_up) != 0) {
                        continue;
                    }
                } else {
                    if (auto_rwy[0] == '\0') {
                        strcpy(auto_rwy, raw.rwy);
                    } else if (strcmp(raw.rwy, auto_rwy) != 0) {
                        continue;
                    }
                }
            }

            memset(&leg, 0, sizeof(leg));
            leg.lat     = raw.lat;
            leg.lon     = raw.lon;
            leg.alt_ft  = raw.alt_ft;
            leg.flags   = raw.flags;
            if (is_sid) {
                if (is_trans) {
                    leg.segment = NAVDB_PROC_SEG_SID_TRANS;
                } else if (raw.rwy[0] != '\0') {
                    leg.segment = NAVDB_PROC_SEG_SID_RWY;
                } else {
                    leg.segment = NAVDB_PROC_SEG_SID_COMMON;
                }
            } else {
                if (is_trans) {
                    leg.segment = NAVDB_PROC_SEG_STAR_TRANS;
                } else if (raw.rwy[0] != '\0') {
                    leg.segment = NAVDB_PROC_SEG_STAR_RWY;
                } else {
                    leg.segment = NAVDB_PROC_SEG_STAR_COMMON;
                }
            }
            strcpy(leg.wpt_id, raw.wpt_id);
            strcpy(leg.proc_id, proc_label);
            if (trans_label != NULL) {
                strcpy(leg.trans_id, trans_label);
            }
            strcpy(leg.runway, (raw.rwy[0] != '\0') ? raw.rwy : rwy_up);
            strcpy(leg.instr, raw.instr);

            /* Only deduplicate at the boundary of a new segment (first emitted leg) */
            navdb_leg_sink_push(sink, &leg, (emitted == 0) ? 1 : 0);
            emitted++;
        }
    }
    return emitted;
}

/* Check whether a procedure's T-header allows runway (or returns 1 if no T-header found) */
static int navdb_sidstar_rwy_allowed(const navdb_proc_store *st,
                                     void *apt_key,
                                     const char *proc_up,
                                     const char *rwy_up)
{
    void *v;
    const navdb_proc_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    navdb_proc_info info;
    int saw_proc;

    if (rwy_up == NULL || rwy_up[0] == '\0') {
        return 1;
    }

    base     = dg_mdata(st->fm);
    fsize    = dg_msize(st->fm);
    saw_proc = 0;

    for (v = mmap_getfirstchild(apt_key); v != NULL; v = mmap_getnextchild(v)) {
        blk = (const navdb_proc_block *)v;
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
            if (navdb_proc_parse_t_header((const char *)(base + line_off),
                                          line_len, &info)) {
                if (strcmp(info.name, proc_up) == 0) {
                    saw_proc = 1;
                    if (navdb_proc_rwy_list_contains(info.runways, rwy_up)) {
                        return 1;
                    }
                }
            }
        }
    }

    return saw_proc ? 0 : 1;
}

/* =========================================================================
 * Public shared helper
 * ========================================================================= */

const navdb_proc_block EXPORT *navdb_proc_val_block(const void *mm_val)
{
    return (const navdb_proc_block *)mm_val;
}

/* =========================================================================
 * SIDs (sids.txt) public API
 * ========================================================================= */

int EXPORT navdb_sid_load_from_file(const char *filename)
{
    return navdb_proc_store_load_file(&g_sid_store, filename);
}

int EXPORT navdb_sid_load_from_file_w(const wchar_t *filename)
{
    return navdb_proc_store_load_file_w(&g_sid_store, filename);
}

int EXPORT navdb_sid_load_from_mem(const void *buf, size_t len)
{
    return navdb_proc_store_load_mem(&g_sid_store, buf, len);
}

void EXPORT navdb_sid_unload(void)
{
    navdb_proc_store_unload(&g_sid_store);
}

int EXPORT navdb_sid_is_loaded(void)
{
    return (g_sid_store.fm != NULL) ? 1 : 0;
}

const dg_filemap EXPORT *navdb_sid_get_filemap(void)
{
    return g_sid_store.fm;
}

multimap EXPORT *navdb_sid_get_index(void)
{
    return g_sid_store.idx;
}

size_t EXPORT navdb_sid_airport_count(void)
{
    return (g_sid_store.idx != NULL) ? mmap_key_count(g_sid_store.idx) : 0;
}

int EXPORT navdb_sid_exists(const char *icao, const char *sid_id)
{
    navdb_leg_sink sink;
    char base_sid[NAVDB_PROC_ID_MAX];
    char trans[NAVDB_ID_MAX];
    const char *dot;
    void *k;
    char full_key[NAVDB_PROC_ID_MAX];

    if (sid_id == NULL || sid_id[0] == '\0') {
        return 0;
    }
    k = navdb_proc_find_airport(&g_sid_store, icao);
    if (k == NULL) {
        return 0;
    }

    dot = strchr(sid_id, '.');
    if (dot != NULL) {
        navdb_proc_copy_upper(base_sid, sizeof(base_sid), sid_id, (size_t)(dot - sid_id));
        navdb_proc_copy_cstr_upper(trans, sizeof(trans), dot + 1);
        if (!navdb_proc_join_pair(full_key, sizeof(full_key), base_sid, '.', trans)) {
            return 0;
        }
        navdb_leg_sink_init(&sink, NULL, 0, NAVDB_PROC_OPT_DEFAULT);
        return (navdb_sidstar_emit_key(&g_sid_store, k, full_key,
                                       base_sid, trans, "", 1, 1, &sink) > 0) ? 1 : 0;
    }

    navdb_proc_copy_cstr_upper(base_sid, sizeof(base_sid), sid_id);
    navdb_leg_sink_init(&sink, NULL, 0, NAVDB_PROC_OPT_DEFAULT);
    return (navdb_sidstar_emit_key(&g_sid_store, k, base_sid,
                                   base_sid, "", "", 1, 0, &sink) > 0) ? 1 : 0;
}

size_t EXPORT navdb_sid_list(const char *icao,
                             navdb_proc_info *out_infos,
                             size_t max_infos)
{
    return navdb_sidstar_list_impl(&g_sid_store, icao, out_infos, max_infos);
}

size_t EXPORT navdb_sid_list_transitions(const char *icao,
                                         const char *sid_id,
                                         navdb_proc_trans *out_trans,
                                         size_t max_trans)
{
    return navdb_sidstar_list_transitions_impl(&g_sid_store, icao, sid_id, 1,
                                               out_trans, max_trans);
}

int EXPORT navdb_sid_find_for_fix(const char *icao,
                                  const char *fix_id,
                                  const char *runway,
                                  char *out_sid,
                                  size_t sid_cap,
                                  char *out_trans,
                                  size_t trans_cap)
{
    void *k;
    void *v;
    const navdb_proc_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    char fix_up[NAVDB_ID_MAX];
    char rwy_up[NAVDB_RWY_ID_MAX];
    char cur_key[NAVDB_PROC_ID_MAX];
    char cur_last_wpt[NAVDB_ID_MAX];
    char match_sid[NAVDB_PROC_ID_MAX];
    char match_trans[NAVDB_ID_MAX];
    int found_direct;
    int found_trans;
    navdb_sidstar_raw raw;

    if (out_sid != NULL && sid_cap > 0) {
        out_sid[0] = '\0';
    }
    if (out_trans != NULL && trans_cap > 0) {
        out_trans[0] = '\0';
    }
    if (fix_id == NULL || fix_id[0] == '\0') {
        return 0;
    }

    k = navdb_proc_find_airport(&g_sid_store, icao);
    if (k == NULL) {
        return 0;
    }

    navdb_proc_copy_cstr_upper(fix_up, sizeof(fix_up), fix_id);
    navdb_proc_copy_cstr_upper(rwy_up, sizeof(rwy_up), runway);

    base            = dg_mdata(g_sid_store.fm);
    fsize           = dg_msize(g_sid_store.fm);
    cur_key[0]      = '\0';
    cur_last_wpt[0] = '\0';
    match_sid[0]    = '\0';
    match_trans[0]  = '\0';
    found_direct    = 0;
    found_trans     = 0;

    for (v = mmap_getfirstchild(k); v != NULL && !found_direct; v = mmap_getnextchild(v)) {
        blk = (const navdb_proc_block *)v;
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

            if (!navdb_proc_parse_sidstar_line((const char *)(base + line_off),
                                               line_len, &raw)) {
                continue;
            }

            /* Evaluate finished proc_key group when key changes */
            if (cur_key[0] != '\0' && strcmp(cur_key, raw.proc_key) != 0) {
                const char *dot;

                dot = strchr(cur_key, '.');
                if (dot == NULL) {
                    if (strcmp(cur_last_wpt, fix_up) == 0 &&
                        navdb_sidstar_rwy_allowed(&g_sid_store, k, cur_key, rwy_up)) {
                        strcpy(match_sid, cur_key);
                        match_trans[0] = '\0';
                        found_direct   = 1;
                        break;
                    }
                } else if (!found_trans) {
                    char cand_sid[NAVDB_PROC_ID_MAX];
                    char cand_tr[NAVDB_ID_MAX];

                    navdb_proc_copy_upper(cand_sid, sizeof(cand_sid),
                                          cur_key, (size_t)(dot - cur_key));
                    navdb_proc_copy_cstr_upper(cand_tr, sizeof(cand_tr), dot + 1);
                    if ((strcmp(cur_last_wpt, fix_up) == 0 ||
                         strcmp(cand_tr, fix_up) == 0) &&
                        navdb_sidstar_rwy_allowed(&g_sid_store, k, cand_sid, rwy_up)) {
                        strcpy(match_sid, cand_sid);
                        strcpy(match_trans, cand_tr);
                        found_trans = 1;
                    }
                }
                cur_last_wpt[0] = '\0';
            }

            strcpy(cur_key, raw.proc_key);
            if (rwy_up[0] == '\0' || raw.rwy[0] == '\0' || strcmp(raw.rwy, rwy_up) == 0) {
                if (raw.wpt_id[0] != '\0') {
                    strcpy(cur_last_wpt, raw.wpt_id);
                }
            }
        }

        /* Evaluate final group in block */
        if (!found_direct && cur_key[0] != '\0') {
            const char *dot;

            dot = strchr(cur_key, '.');
            if (dot == NULL) {
                if (strcmp(cur_last_wpt, fix_up) == 0 &&
                    navdb_sidstar_rwy_allowed(&g_sid_store, k, cur_key, rwy_up)) {
                    strcpy(match_sid, cur_key);
                    match_trans[0] = '\0';
                    found_direct   = 1;
                }
            } else if (!found_trans) {
                char cand_sid[NAVDB_PROC_ID_MAX];
                char cand_tr[NAVDB_ID_MAX];

                navdb_proc_copy_upper(cand_sid, sizeof(cand_sid),
                                      cur_key, (size_t)(dot - cur_key));
                navdb_proc_copy_cstr_upper(cand_tr, sizeof(cand_tr), dot + 1);
                if ((strcmp(cur_last_wpt, fix_up) == 0 ||
                     strcmp(cand_tr, fix_up) == 0) &&
                    navdb_sidstar_rwy_allowed(&g_sid_store, k, cand_sid, rwy_up)) {
                    strcpy(match_sid, cand_sid);
                    strcpy(match_trans, cand_tr);
                    found_trans = 1;
                }
            }
            cur_key[0]      = '\0';
            cur_last_wpt[0] = '\0';
        }
    }

    if (!found_direct && !found_trans) {
        return 0;
    }

    if (out_sid != NULL && sid_cap > 0) {
        navdb_proc_copy_cstr_upper(out_sid, sid_cap, match_sid);
    }
    if (out_trans != NULL && trans_cap > 0) {
        navdb_proc_copy_cstr_upper(out_trans, trans_cap, match_trans);
    }
    return 1;
}

size_t EXPORT navdb_sid_build_route(const char *icao,
                                    const char *sid_id,
                                    const char *runway,
                                    const char *trans_id,
                                    unsigned int options,
                                    navdb_proc_leg *out_legs,
                                    size_t max_legs)
{
    void *k;
    char base_sid[NAVDB_PROC_ID_MAX];
    char trans_up[NAVDB_ID_MAX];
    char rwy_up[NAVDB_RWY_ID_MAX];
    char trans_key[NAVDB_PROC_ID_MAX];
    const char *dot;
    navdb_leg_sink sink;

    if (sid_id == NULL || sid_id[0] == '\0') {
        return 0;
    }
    k = navdb_proc_find_airport(&g_sid_store, icao);
    if (k == NULL) {
        return 0;
    }

    /* Support dot-notation "SID.TRANS" directly in sid_id */
    dot = strchr(sid_id, '.');
    if (dot != NULL) {
        navdb_proc_copy_upper(base_sid, sizeof(base_sid), sid_id, (size_t)(dot - sid_id));
        if (trans_id != NULL && trans_id[0] != '\0') {
            navdb_proc_copy_cstr_upper(trans_up, sizeof(trans_up), trans_id);
        } else {
            navdb_proc_copy_cstr_upper(trans_up, sizeof(trans_up), dot + 1);
        }
    } else {
        navdb_proc_copy_cstr_upper(base_sid, sizeof(base_sid), sid_id);
        navdb_proc_copy_cstr_upper(trans_up, sizeof(trans_up), trans_id);
    }
    navdb_proc_copy_cstr_upper(rwy_up, sizeof(rwy_up), runway);

    navdb_leg_sink_init(&sink, out_legs, max_legs, options);

    /* 1. SID runway + common trunk legs */
    (void)navdb_sidstar_emit_key(&g_sid_store, k, base_sid,
                                 base_sid, "", rwy_up, 1, 0, &sink);

    /* 2. Optional enroute transition (SID.TRANS) */
    if (trans_up[0] != '\0' &&
        navdb_proc_join_pair(trans_key, sizeof(trans_key), base_sid, '.', trans_up)) {
        (void)navdb_sidstar_emit_key(&g_sid_store, k, trans_key,
                                     base_sid, trans_up, rwy_up, 1, 1, &sink);
    }

    return sink.total;
}

void EXPORT navdb_sid_shutdown(void)
{
    navdb_proc_store_shutdown(&g_sid_store);
}

/* =========================================================================
 * STARs (stars.txt) public API
 * ========================================================================= */

int EXPORT navdb_star_load_from_file(const char *filename)
{
    return navdb_proc_store_load_file(&g_star_store, filename);
}

int EXPORT navdb_star_load_from_file_w(const wchar_t *filename)
{
    return navdb_proc_store_load_file_w(&g_star_store, filename);
}

int EXPORT navdb_star_load_from_mem(const void *buf, size_t len)
{
    return navdb_proc_store_load_mem(&g_star_store, buf, len);
}

void EXPORT navdb_star_unload(void)
{
    navdb_proc_store_unload(&g_star_store);
}

int EXPORT navdb_star_is_loaded(void)
{
    return (g_star_store.fm != NULL) ? 1 : 0;
}

const dg_filemap EXPORT *navdb_star_get_filemap(void)
{
    return g_star_store.fm;
}

multimap EXPORT *navdb_star_get_index(void)
{
    return g_star_store.idx;
}

size_t EXPORT navdb_star_airport_count(void)
{
    return (g_star_store.idx != NULL) ? mmap_key_count(g_star_store.idx) : 0;
}

int EXPORT navdb_star_exists(const char *icao, const char *star_id)
{
    navdb_leg_sink sink;
    char base_star[NAVDB_PROC_ID_MAX];
    char trans[NAVDB_ID_MAX];
    const char *dot;
    void *k;
    char full_key[NAVDB_PROC_ID_MAX];

    if (star_id == NULL || star_id[0] == '\0') {
        return 0;
    }
    k = navdb_proc_find_airport(&g_star_store, icao);
    if (k == NULL) {
        return 0;
    }

    dot = strchr(star_id, '.');
    if (dot != NULL) {
        navdb_proc_copy_upper(trans, sizeof(trans), star_id, (size_t)(dot - star_id));
        navdb_proc_copy_cstr_upper(base_star, sizeof(base_star), dot + 1);
        if (!navdb_proc_join_pair(full_key, sizeof(full_key), trans, '.', base_star)) {
            return 0;
        }
        navdb_leg_sink_init(&sink, NULL, 0, NAVDB_PROC_OPT_DEFAULT);
        return (navdb_sidstar_emit_key(&g_star_store, k, full_key,
                                       base_star, trans, "", 0, 1, &sink) > 0) ? 1 : 0;
    }

    navdb_proc_copy_cstr_upper(base_star, sizeof(base_star), star_id);
    navdb_leg_sink_init(&sink, NULL, 0, NAVDB_PROC_OPT_DEFAULT);
    return (navdb_sidstar_emit_key(&g_star_store, k, base_star,
                                   base_star, "", "", 0, 0, &sink) > 0) ? 1 : 0;
}

size_t EXPORT navdb_star_list(const char *icao,
                              navdb_proc_info *out_infos,
                              size_t max_infos)
{
    return navdb_sidstar_list_impl(&g_star_store, icao, out_infos, max_infos);
}

size_t EXPORT navdb_star_list_transitions(const char *icao,
                                          const char *star_id,
                                          navdb_proc_trans *out_trans,
                                          size_t max_trans)
{
    return navdb_sidstar_list_transitions_impl(&g_star_store, icao, star_id, 0,
                                               out_trans, max_trans);
}

int EXPORT navdb_star_find_for_fix(const char *icao,
                                   const char *fix_id,
                                   const char *runway,
                                   char *out_star,
                                   size_t star_cap,
                                   char *out_trans,
                                   size_t trans_cap)
{
    void *k;
    void *v;
    const navdb_proc_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    char fix_up[NAVDB_ID_MAX];
    char rwy_up[NAVDB_RWY_ID_MAX];
    char cur_key[NAVDB_PROC_ID_MAX];
    char match_star[NAVDB_PROC_ID_MAX];
    char match_trans[NAVDB_ID_MAX];
    int saw_first_wpt;
    int found_direct;
    int found_trans;
    navdb_sidstar_raw raw;

    if (out_star != NULL && star_cap > 0) {
        out_star[0] = '\0';
    }
    if (out_trans != NULL && trans_cap > 0) {
        out_trans[0] = '\0';
    }
    if (fix_id == NULL || fix_id[0] == '\0') {
        return 0;
    }

    k = navdb_proc_find_airport(&g_star_store, icao);
    if (k == NULL) {
        return 0;
    }

    navdb_proc_copy_cstr_upper(fix_up, sizeof(fix_up), fix_id);
    navdb_proc_copy_cstr_upper(rwy_up, sizeof(rwy_up), runway);

    base           = dg_mdata(g_star_store.fm);
    fsize          = dg_msize(g_star_store.fm);
    cur_key[0]     = '\0';
    match_star[0]  = '\0';
    match_trans[0] = '\0';
    saw_first_wpt  = 0;
    found_direct   = 0;
    found_trans    = 0;

    for (v = mmap_getfirstchild(k); v != NULL && !found_direct; v = mmap_getnextchild(v)) {
        blk = (const navdb_proc_block *)v;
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

            if (!navdb_proc_parse_sidstar_line((const char *)(base + line_off),
                                               line_len, &raw)) {
                continue;
            }

            if (strcmp(cur_key, raw.proc_key) != 0) {
                strcpy(cur_key, raw.proc_key);
                saw_first_wpt = 0;
            }

            if (!saw_first_wpt && raw.wpt_id[0] != '\0') {
                const char *dot;

                saw_first_wpt = 1;
                dot = strchr(raw.proc_key, '.');
                if (dot == NULL) {
                    if (strcmp(raw.wpt_id, fix_up) == 0 &&
                        navdb_sidstar_rwy_allowed(&g_star_store, k, raw.proc_key, rwy_up)) {
                        strcpy(match_star, raw.proc_key);
                        match_trans[0] = '\0';
                        found_direct   = 1;
                        break;
                    }
                } else if (!found_trans) {
                    char cand_tr[NAVDB_ID_MAX];
                    char cand_star[NAVDB_PROC_ID_MAX];

                    navdb_proc_copy_upper(cand_tr, sizeof(cand_tr),
                                          raw.proc_key, (size_t)(dot - raw.proc_key));
                    navdb_proc_copy_cstr_upper(cand_star, sizeof(cand_star), dot + 1);
                    if ((strcmp(raw.wpt_id, fix_up) == 0 ||
                         strcmp(cand_tr, fix_up) == 0) &&
                        navdb_sidstar_rwy_allowed(&g_star_store, k, cand_star, rwy_up)) {
                        strcpy(match_star, cand_star);
                        strcpy(match_trans, cand_tr);
                        found_trans = 1;
                    }
                }
            }
        }
    }

    if (!found_direct && !found_trans) {
        return 0;
    }

    if (out_star != NULL && star_cap > 0) {
        navdb_proc_copy_cstr_upper(out_star, star_cap, match_star);
    }
    if (out_trans != NULL && trans_cap > 0) {
        navdb_proc_copy_cstr_upper(out_trans, trans_cap, match_trans);
    }
    return 1;
}

static size_t navdb_star_build_into_sink(const char *icao,
                                         const char *star_id,
                                         const char *trans_id,
                                         const char *runway,
                                         navdb_leg_sink *sink)
{
    void *k;
    char base_star[NAVDB_PROC_ID_MAX];
    char trans_up[NAVDB_ID_MAX];
    char rwy_up[NAVDB_RWY_ID_MAX];
    char trans_key[NAVDB_PROC_ID_MAX];
    const char *dot;
    size_t start_total;

    if (star_id == NULL || star_id[0] == '\0') {
        return 0;
    }
    k = navdb_proc_find_airport(&g_star_store, icao);
    if (k == NULL) {
        return 0;
    }

    /* Support dot-notation "TRANS.STAR" directly in star_id */
    dot = strchr(star_id, '.');
    if (dot != NULL) {
        navdb_proc_copy_cstr_upper(base_star, sizeof(base_star), dot + 1);
        if (trans_id != NULL && trans_id[0] != '\0') {
            navdb_proc_copy_cstr_upper(trans_up, sizeof(trans_up), trans_id);
        } else {
            navdb_proc_copy_upper(trans_up, sizeof(trans_up),
                                  star_id, (size_t)(dot - star_id));
        }
    } else {
        navdb_proc_copy_cstr_upper(base_star, sizeof(base_star), star_id);
        navdb_proc_copy_cstr_upper(trans_up, sizeof(trans_up), trans_id);
    }
    navdb_proc_copy_cstr_upper(rwy_up, sizeof(rwy_up), runway);

    start_total = sink->total;

    /* 1. Optional enroute transition (TRANS.STAR) */
    if (trans_up[0] != '\0' &&
        navdb_proc_join_pair(trans_key, sizeof(trans_key), trans_up, '.', base_star)) {
        (void)navdb_sidstar_emit_key(&g_star_store, k, trans_key,
                                     base_star, trans_up, rwy_up, 0, 1, sink);
    }

    /* 2. Common + runway-specific STAR legs */
    (void)navdb_sidstar_emit_key(&g_star_store, k, base_star,
                                 base_star, "", rwy_up, 0, 0, sink);

    return sink->total - start_total;
}

size_t EXPORT navdb_star_build_route(const char *icao,
                                     const char *star_id,
                                     const char *trans_id,
                                     const char *runway,
                                     unsigned int options,
                                     navdb_proc_leg *out_legs,
                                     size_t max_legs)
{
    navdb_leg_sink sink;

    navdb_leg_sink_init(&sink, out_legs, max_legs, options);
    (void)navdb_star_build_into_sink(icao, star_id, trans_id, runway, &sink);
    return sink.total;
}

void EXPORT navdb_star_shutdown(void)
{
    navdb_proc_store_shutdown(&g_star_store);
}

/* =========================================================================
 * Approaches (apps.txt) public API
 * ========================================================================= */

int EXPORT navdb_app_load_from_file(const char *filename)
{
    return navdb_proc_store_load_file(&g_app_store, filename);
}

int EXPORT navdb_app_load_from_file_w(const wchar_t *filename)
{
    return navdb_proc_store_load_file_w(&g_app_store, filename);
}

int EXPORT navdb_app_load_from_mem(const void *buf, size_t len)
{
    return navdb_proc_store_load_mem(&g_app_store, buf, len);
}

void EXPORT navdb_app_unload(void)
{
    navdb_proc_store_unload(&g_app_store);
}

int EXPORT navdb_app_is_loaded(void)
{
    return (g_app_store.fm != NULL) ? 1 : 0;
}

const dg_filemap EXPORT *navdb_app_get_filemap(void)
{
    return g_app_store.fm;
}

multimap EXPORT *navdb_app_get_index(void)
{
    return g_app_store.idx;
}

size_t EXPORT navdb_app_airport_count(void)
{
    return (g_app_store.idx != NULL) ? mmap_key_count(g_app_store.idx) : 0;
}

size_t EXPORT navdb_app_list(const char *icao,
                             const char *runway_filter,
                             navdb_app_info *out_infos,
                             size_t max_infos)
{
    void *k;
    void *v;
    const navdb_proc_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    char rwy_up[NAVDB_RWY_ID_MAX];
    char cur_rwy[NAVDB_RWY_ID_MAX];
    char cur_type[NAVDB_PROC_TYPE_MAX];
    char last_trans[NAVDB_ID_MAX];
    size_t cur_trans_cnt;
    size_t count;
    navdb_app_raw raw;

    k = navdb_proc_find_airport(&g_app_store, icao);
    if (k == NULL) {
        return 0;
    }

    navdb_proc_copy_cstr_upper(rwy_up, sizeof(rwy_up), runway_filter);

    base          = dg_mdata(g_app_store.fm);
    fsize         = dg_msize(g_app_store.fm);
    cur_rwy[0]    = '\0';
    cur_type[0]   = '\0';
    last_trans[0] = '\0';
    cur_trans_cnt = 0;
    count         = 0;

    for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
        blk = (const navdb_proc_block *)v;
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
            if (!navdb_proc_parse_app_line((const char *)(base + line_off),
                                           line_len, &raw)) {
                continue;
            }
            if (rwy_up[0] != '\0' && strcmp(raw.rwy, rwy_up) != 0) {
                continue;
            }

            if (cur_rwy[0] == '\0' ||
                strcmp(cur_rwy, raw.rwy) != 0 ||
                strcmp(cur_type, raw.app_type) != 0) {
                /* Flush previous approach entry */
                if (cur_rwy[0] != '\0') {
                    if (out_infos != NULL && count < max_infos) {
                        memset(&out_infos[count], 0, sizeof(out_infos[count]));
                        out_infos[count].trans_count = cur_trans_cnt;
                        strcpy(out_infos[count].runway, cur_rwy);
                        strcpy(out_infos[count].type, cur_type);
                    }
                    count++;
                }
                strcpy(cur_rwy, raw.rwy);
                strcpy(cur_type, raw.app_type);
                last_trans[0] = '\0';
                cur_trans_cnt = 0;
            }

            if (raw.trans_key[0] != '\0' && strcmp(raw.trans_key, last_trans) != 0) {
                strcpy(last_trans, raw.trans_key);
                cur_trans_cnt++;
            }
        }
    }

    if (cur_rwy[0] != '\0') {
        if (out_infos != NULL && count < max_infos) {
            memset(&out_infos[count], 0, sizeof(out_infos[count]));
            out_infos[count].trans_count = cur_trans_cnt;
            strcpy(out_infos[count].runway, cur_rwy);
            strcpy(out_infos[count].type, cur_type);
        }
        count++;
    }

    return count;
}

size_t EXPORT navdb_app_list_transitions(const char *icao,
                                         const char *runway,
                                         const char *app_type,
                                         navdb_proc_trans *out_trans,
                                         size_t max_trans)
{
    void *k;
    void *v;
    const navdb_proc_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    char rwy_up[NAVDB_RWY_ID_MAX];
    char type_up[NAVDB_PROC_TYPE_MAX];
    char last_trans[NAVDB_ID_MAX];
    size_t count;
    navdb_app_raw raw;

    if (runway == NULL || runway[0] == '\0' ||
        app_type == NULL || app_type[0] == '\0') {
        return 0;
    }
    k = navdb_proc_find_airport(&g_app_store, icao);
    if (k == NULL) {
        return 0;
    }

    navdb_proc_copy_cstr_upper(rwy_up, sizeof(rwy_up), runway);
    navdb_proc_copy_cstr_upper(type_up, sizeof(type_up), app_type);

    base          = dg_mdata(g_app_store.fm);
    fsize         = dg_msize(g_app_store.fm);
    last_trans[0] = '\0';
    count         = 0;

    for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
        blk = (const navdb_proc_block *)v;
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
            if (!navdb_proc_parse_app_line((const char *)(base + line_off),
                                           line_len, &raw)) {
                continue;
            }
            if (strcmp(raw.rwy, rwy_up) != 0 || strcmp(raw.app_type, type_up) != 0) {
                continue;
            }
            if (raw.trans_key[0] != '\0' && strcmp(raw.trans_key, last_trans) != 0) {
                if (out_trans != NULL && count < max_trans) {
                    strcpy(out_trans[count].id, raw.trans_key);
                }
                strcpy(last_trans, raw.trans_key);
                count++;
            }
        }
    }

    return count;
}

/* Auto-match a candidate STAR exit fix against an approach's transitions */
static int navdb_app_match_transition_for_fix(const char *icao,
                                              const char *rwy_up,
                                              const char *type_up,
                                              const char *fix_up,
                                              char *out_trans,
                                              size_t trans_cap)
{
    void *k;
    void *v;
    const navdb_proc_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    char prev_trans[NAVDB_ID_MAX];
    navdb_app_raw raw;

    if (fix_up == NULL || fix_up[0] == '\0') {
        return 0;
    }
    k = navdb_proc_find_airport(&g_app_store, icao);
    if (k == NULL) {
        return 0;
    }

    base          = dg_mdata(g_app_store.fm);
    fsize         = dg_msize(g_app_store.fm);
    prev_trans[0] = '\0';

    for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
        blk = (const navdb_proc_block *)v;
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
            if (!navdb_proc_parse_app_line((const char *)(base + line_off),
                                           line_len, &raw)) {
                continue;
            }
            if (strcmp(raw.rwy, rwy_up) != 0 || strcmp(raw.app_type, type_up) != 0) {
                continue;
            }
            if (raw.trans_key[0] == '\0') {
                continue;
            }

            /* Direct match on transition name OR first IAF fix of transition */
            if (strcmp(raw.trans_key, prev_trans) != 0) {
                strcpy(prev_trans, raw.trans_key);
                if (strcmp(raw.trans_key, fix_up) == 0 ||
                    (raw.wpt_id[0] != '\0' && strcmp(raw.wpt_id, fix_up) == 0)) {
                    navdb_proc_copy_cstr_upper(out_trans, trans_cap, raw.trans_key);
                    return 1;
                }
            }
        }
    }
    return 0;
}

static size_t navdb_app_build_into_sink(const char *icao,
                                        const char *runway,
                                        const char *app_type,
                                        const char *app_trans,
                                        navdb_leg_sink *sink)
{
    void *k;
    void *v;
    const navdb_proc_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    char rwy_up[NAVDB_RWY_ID_MAX];
    char type_up[NAVDB_PROC_TYPE_MAX];
    char trans_up[NAVDB_ID_MAX];
    char proc_label[NAVDB_PROC_ID_MAX];
    navdb_app_raw raw;
    navdb_proc_leg leg;
    size_t start_total;
    size_t trans_emitted;
    size_t final_emitted;
    int seen_map;
    int want_missed;

    if (runway == NULL || runway[0] == '\0' ||
        app_type == NULL || app_type[0] == '\0') {
        return 0;
    }
    k = navdb_proc_find_airport(&g_app_store, icao);
    if (k == NULL) {
        return 0;
    }

    navdb_proc_copy_cstr_upper(rwy_up, sizeof(rwy_up), runway);
    navdb_proc_copy_cstr_upper(type_up, sizeof(type_up), app_type);
    navdb_proc_copy_cstr_upper(trans_up, sizeof(trans_up), app_trans);

    if (!navdb_proc_join_pair(proc_label, sizeof(proc_label), rwy_up, '/', type_up)) {
        navdb_proc_copy_cstr_upper(proc_label, sizeof(proc_label), type_up);
    }

    base          = dg_mdata(g_app_store.fm);
    fsize         = dg_msize(g_app_store.fm);
    start_total   = sink->total;
    trans_emitted = 0;
    final_emitted = 0;
    seen_map      = 0;
    want_missed   = ((sink->options & NAVDB_PROC_OPT_INCLUDE_MISSED) != 0) ? 1 : 0;

    /* Pass 1: Approach Transition (if requested) */
    if (trans_up[0] != '\0') {
        for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
            blk = (const navdb_proc_block *)v;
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
                if (!navdb_proc_parse_app_line((const char *)(base + line_off),
                                               line_len, &raw)) {
                    continue;
                }
                if (strcmp(raw.rwy, rwy_up) != 0 ||
                    strcmp(raw.app_type, type_up) != 0 ||
                    strcmp(raw.trans_key, trans_up) != 0) {
                    continue;
                }

                memset(&leg, 0, sizeof(leg));
                leg.lat         = raw.lat;
                leg.lon         = raw.lon;
                leg.navaid_freq = raw.navaid_freq;
                leg.alt_ft      = raw.alt_ft;
                leg.flags       = raw.flags;
                leg.segment     = NAVDB_PROC_SEG_APP_TRANS;
                strcpy(leg.wpt_id, raw.wpt_id);
                strcpy(leg.proc_id, proc_label);
                strcpy(leg.trans_id, trans_up);
                strcpy(leg.runway, rwy_up);
                strcpy(leg.instr, raw.instr);

                navdb_leg_sink_push(sink, &leg, (trans_emitted == 0) ? 1 : 0);
                trans_emitted++;
            }
        }
    }

    /* Pass 2: Final Approach ("----" up to MAP) + optional Missed Approach (after MAP) */
    for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
        blk = (const navdb_proc_block *)v;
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
            if (!navdb_proc_parse_app_line((const char *)(base + line_off),
                                           line_len, &raw)) {
                continue;
            }
            if (strcmp(raw.rwy, rwy_up) != 0 ||
                strcmp(raw.app_type, type_up) != 0 ||
                raw.trans_key[0] != '\0') {
                continue;
            }

            if (seen_map && !want_missed) {
                continue;
            }

            memset(&leg, 0, sizeof(leg));
            leg.lat         = raw.lat;
            leg.lon         = raw.lon;
            leg.navaid_freq = raw.navaid_freq;
            leg.alt_ft      = raw.alt_ft;
            leg.flags       = raw.flags;
            if (seen_map) {
                leg.flags  |= NAVDB_LEG_MISSED;
                leg.segment = NAVDB_PROC_SEG_APP_MISSED;
            } else {
                leg.segment = NAVDB_PROC_SEG_APP_FINAL;
            }
            strcpy(leg.wpt_id, raw.wpt_id);
            strcpy(leg.proc_id, proc_label);
            strcpy(leg.runway, rwy_up);
            strcpy(leg.instr, raw.instr);

            navdb_leg_sink_push(sink, &leg, (final_emitted == 0) ? 1 : 0);
            final_emitted++;

            if ((raw.flags & NAVDB_LEG_MAP) != 0) {
                seen_map = 1;
            }
        }
    }

    return sink->total - start_total;
}

size_t EXPORT navdb_app_build_route(const char *icao,
                                    const char *runway,
                                    const char *app_type,
                                    const char *app_trans,
                                    unsigned int options,
                                    navdb_proc_leg *out_legs,
                                    size_t max_legs)
{
    navdb_leg_sink sink;

    navdb_leg_sink_init(&sink, out_legs, max_legs, options);
    (void)navdb_app_build_into_sink(icao, runway, app_type, app_trans, &sink);
    return sink.total;
}

void EXPORT navdb_app_shutdown(void)
{
    navdb_proc_store_shutdown(&g_app_store);
}

/* =========================================================================
 * Complete Arrival Chain & Unified Shutdown
 * ========================================================================= */

size_t EXPORT navdb_arrival_build_route(const char *icao,
                                        const char *star_id,
                                        const char *star_trans,
                                        const char *runway,
                                        const char *app_type,
                                        const char *app_trans,
                                        unsigned int options,
                                        navdb_proc_leg *out_legs,
                                        size_t max_legs)
{
    navdb_leg_sink sink;
    char auto_app_trans[NAVDB_ID_MAX];
    char rwy_up[NAVDB_RWY_ID_MAX];
    char type_up[NAVDB_PROC_TYPE_MAX];
    const char *use_app_trans;

    if (icao == NULL || icao[0] == '\0') {
        return 0;
    }

    navdb_leg_sink_init(&sink, out_legs, max_legs, options);

    /* 1. Enroute Transition -> STAR (common + runway legs) */
    if (star_id != NULL && star_id[0] != '\0') {
        (void)navdb_star_build_into_sink(icao, star_id, star_trans, runway, &sink);
    }

    /* 2. Approach Transition (explicit or auto-matched from STAR exit fix) -> Final Approach */
    if (app_type != NULL && app_type[0] != '\0' &&
        runway != NULL && runway[0] != '\0') {
        use_app_trans     = app_trans;
        auto_app_trans[0] = '\0';

        if ((use_app_trans == NULL || use_app_trans[0] == '\0') &&
            (sink.last_nonvec_wpt[0] != '\0' || sink.last_wpt_id[0] != '\0')) {
            navdb_proc_copy_cstr_upper(rwy_up, sizeof(rwy_up), runway);
            navdb_proc_copy_cstr_upper(type_up, sizeof(type_up), app_type);

            if (sink.last_nonvec_wpt[0] != '\0' &&
                navdb_app_match_transition_for_fix(icao, rwy_up, type_up,
                                                   sink.last_nonvec_wpt,
                                                   auto_app_trans,
                                                   sizeof(auto_app_trans))) {
                use_app_trans = auto_app_trans;
            } else if (sink.last_wpt_id[0] != '\0' &&
                       navdb_app_match_transition_for_fix(icao, rwy_up, type_up,
                                                          sink.last_wpt_id,
                                                          auto_app_trans,
                                                          sizeof(auto_app_trans))) {
                use_app_trans = auto_app_trans;
            }
        }

        (void)navdb_app_build_into_sink(icao, runway, app_type, use_app_trans, &sink);
    }

    return sink.total;
}

void EXPORT navdb_proc_shutdown(void)
{
    navdb_sid_shutdown();
    navdb_star_shutdown();
    navdb_app_shutdown();
}
