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
 * @file navdb_navaid.c
 * @brief Implementation of the memory-mapped (@c dg_filemap) VOR and NDB
 *        database handler (@c navs.txt).
 */

#include "libnavdb.h"
#include "navdb_navaid.h"

#define NAVDB_NAV_MASK (NAVDB_KIND_VOR | NAVDB_KIND_NDB)

static dg_filemap *g_nav_fm    = NULL;
static multimap   *g_vor_index = NULL;
static multimap   *g_ndb_index = NULL;
static parray     *g_vor_list  = NULL;
static parray     *g_ndb_list  = NULL;

typedef struct navdb_tok {
    const char *ptr;
    size_t      len;
} navdb_tok;

/* Zero-allocation whitespace splitter extracting up to max_toks tokens */
static size_t navdb_split_ws(const char *line, size_t line_len,
                             navdb_tok *toks, size_t max_toks)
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

/* Locale-independent double parser over a non-NUL-terminated token span */
static int navdb_parse_double_tok(const navdb_tok *tok, double *out_val)
{
    if (tok == NULL || out_val == NULL || tok->len == 0) {
        return -1;
    }
    return navdb_parse_double_c(tok->ptr, tok->len, out_val);
}

/* Copy token span into fixed buffer (optionally uppercasing ASCII) */
static void navdb_copy_tok_str(char *dst, size_t dst_cap,
                               const navdb_tok *tok, int to_upper)
{
    size_t n;
    size_t i;

    if (dst == NULL || dst_cap == 0) {
        return;
    }
    if (tok == NULL || tok->ptr == NULL || tok->len == 0) {
        dst[0] = '\0';
        return;
    }
    n = tok->len;
    if (n >= dst_cap) {
        n = dst_cap - 1;
    }
    if (to_upper) {
        for (i = 0; i < n; i++) {
            dst[i] = (char)toupper((unsigned char)tok->ptr[i]);
        }
    } else {
        memcpy(dst, tok->ptr, n);
    }
    dst[n] = '\0';
}

/* Classify 3-character navaid type token ("VOR" or "NDB", case-insensitive) */
static unsigned int navdb_parse_kind_tok(const navdb_tok *tok)
{
    char c0;
    char c1;
    char c2;

    if (tok == NULL || tok->len != 3) {
        return NAVDB_KIND_NONE;
    }
    c0 = (char)toupper((unsigned char)tok->ptr[0]);
    c1 = (char)toupper((unsigned char)tok->ptr[1]);
    c2 = (char)toupper((unsigned char)tok->ptr[2]);

    if (c0 == 'V' && c1 == 'O' && c2 == 'R') {
        return NAVDB_KIND_VOR;
    }
    if (c0 == 'N' && c1 == 'D' && c2 == 'B') {
        return NAVDB_KIND_NDB;
    }
    return NAVDB_KIND_NONE;
}

/* Parse a single navs.txt line slice into either header fields or full record */
static int navdb_parse_navaid_line(const char *line, size_t line_len,
                                   navdb_navaid *out_rec, int full_copy)
{
    navdb_tok toks[8];
    size_t ntok;
    unsigned int kind;
    double lat;
    double lon;
    double freq;

    if (line == NULL || line_len == 0 || out_rec == NULL) {
        return NAVDB_ERR_FORMAT;
    }

    ntok = navdb_split_ws(line, line_len, toks, 8);
    if (ntok != 7) {
        return NAVDB_ERR_FORMAT;
    }
    if (toks[0].len == 0 || toks[0].len >= NAVDB_ID_MAX) {
        return NAVDB_ERR_FORMAT;
    }

    kind = navdb_parse_kind_tok(&toks[4]);
    if (kind == NAVDB_KIND_NONE) {
        return NAVDB_ERR_FORMAT;
    }

    if (navdb_parse_double_tok(&toks[2], &lat) != 0 ||
        navdb_parse_double_tok(&toks[3], &lon) != 0 ||
        navdb_parse_double_tok(&toks[5], &freq) != 0) {
        return NAVDB_ERR_FORMAT;
    }
    if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0 || freq < 0.0) {
        return NAVDB_ERR_FORMAT;
    }

    out_rec->kind = kind;
    out_rec->lat  = lat;
    out_rec->lon  = lon;
    out_rec->freq = freq;
    out_rec->alt  = 0.0;
    navdb_copy_tok_str(out_rec->id, sizeof(out_rec->id), &toks[0], 1);

    if (full_copy) {
        navdb_copy_tok_str(out_rec->name, sizeof(out_rec->name), &toks[1], 0);
        navdb_copy_tok_str(out_rec->region, sizeof(out_rec->region), &toks[6], 1);
    } else {
        out_rec->name[0]   = '\0';
        out_rec->region[0] = '\0';
    }

    return NAVDB_OK;
}

/* Lazily allocate per-category multimaps and GUI parrays */
static int navdb_nav_ensure_containers(void)
{
    if (g_vor_index == NULL) {
        g_vor_index = navdb_index_create();
    }
    if (g_ndb_index == NULL) {
        g_ndb_index = navdb_index_create();
    }
    if (g_vor_list == NULL) {
        g_vor_list = parray_init(NULL, PARRAY_DUP_ACCEPT);
    }
    if (g_ndb_list == NULL) {
        g_ndb_list = parray_init(NULL, PARRAY_DUP_ACCEPT);
    }
    if (g_vor_index == NULL || g_ndb_index == NULL ||
        g_vor_list == NULL || g_ndb_list == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    return NAVDB_OK;
}

/* Tie-breaking ID comparator for sorting out-of-order custom navs.txt files */
static int navdb_node_id_cmp(const void *a, const void *b, void *user_ctx)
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

/* Scan an open dg_filemap, build 1-/2-char prefix multimaps, and fire GUI callback */
static int navdb_nav_index_filemap(dg_filemap *fm,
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
    navdb_navaid parsed;
    navdb_node *node;
    const navdb_node *prev_vor;
    const navdb_node *prev_ndb;
    int vor_need_sort;
    int ndb_need_sort;
    int first_line;
    int rc;
    size_t i;
    size_t n;
    navdb_node_added_cb active_cb;
    void *active_ctx;

    if (navdb_nav_ensure_containers() != NAVDB_OK) {
        return NAVDB_ERR_NOMEM;
    }
    if (navdb_get_graph() == NULL || navdb_get_global_index() == NULL) {
        return NAVDB_ERR_NOMEM;
    }

    base          = dg_mdata(fm);
    total_size    = dg_msize(fm);
    pos           = 0;
    first_line    = 1;
    prev_vor      = NULL;
    prev_ndb      = NULL;
    vor_need_sort = 0;
    ndb_need_sort = 0;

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

        /* Strip optional UTF-8 BOM on the very first line */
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

        /* Strip trailing CR characters */
        while (line_len > 0 && base[line_off + line_len - 1] == '\r') {
            line_len--;
        }

        /* Skip leading whitespace to detect blank and ';' comment lines */
        line_ptr = (const char *)(base + line_off);
        while (line_len > 0 && isspace((unsigned char)*line_ptr)) {
            line_ptr++;
            line_off++;
            line_len--;
        }
        if (line_len == 0 || *line_ptr == ';') {
            continue;
        }

        if (navdb_parse_navaid_line(line_ptr, line_len, &parsed, 0) != NAVDB_OK) {
            continue;
        }

        node = navdb_graph_add_node(parsed.kind, parsed.id,
                                    parsed.lat, parsed.lon,
                                    line_off, line_len);
        if (node == NULL) {
            return NAVDB_ERR_NOMEM;
        }

        if (node->kind == NAVDB_KIND_VOR) {
            if (prev_vor != NULL && strcmp(prev_vor->id, node->id) > 0) {
                vor_need_sort = 1;
            }
            if (parray_add(g_vor_list, node, NULL) != PARRAY_OK) {
                return NAVDB_ERR_NOMEM;
            }
            prev_vor = node;
        } else if (node->kind == NAVDB_KIND_NDB) {
            if (prev_ndb != NULL && strcmp(prev_ndb->id, node->id) > 0) {
                ndb_need_sort = 1;
            }
            if (parray_add(g_ndb_list, node, NULL) != PARRAY_OK) {
                return NAVDB_ERR_NOMEM;
            }
            prev_ndb = node;
        }
    }

    /* Guarantee sorted order for prefix-anchor slicing (no-op on sorted AIRAC files) */
    if (vor_need_sort) {
        if (parray_sort_by(g_vor_list, navdb_node_id_cmp) != PARRAY_OK) {
            return NAVDB_ERR_NOMEM;
        }
    }
    if (ndb_need_sort) {
        if (parray_sort_by(g_ndb_list, navdb_node_id_cmp) != PARRAY_OK) {
            return NAVDB_ERR_NOMEM;
        }
    }

    /* Build compact 1-/2-char prefix multimaps (category + global) */
    rc = navdb_index_build_prefixes(g_vor_index, NAVDB_KIND_VOR, g_vor_list, 1);
    if (rc != NAVDB_OK) {
        return rc;
    }
    rc = navdb_index_build_prefixes(g_ndb_index, NAVDB_KIND_NDB, g_ndb_list, 1);
    if (rc != NAVDB_OK) {
        return rc;
    }

    /* Notify GUI callback now that digraph + all prefix multimaps are complete */
    if (on_node_added != NULL) {
        active_cb  = on_node_added;
        active_ctx = user_ctx;
    } else {
        active_cb = navdb_get_node_added_cb(&active_ctx);
    }

    if (active_cb != NULL) {
        n = parray_count(g_vor_list);
        for (i = 0; i < n; i++) {
            active_cb(parray_get(g_vor_list, i), active_ctx);
        }
        n = parray_count(g_ndb_list);
        for (i = 0; i < n; i++) {
            active_cb(parray_get(g_ndb_list, i), active_ctx);
        }
    }

    return NAVDB_OK;
}

int EXPORT navdb_nav_load_from_file(const char *filename,
                                    navdb_node_added_cb on_node_added,
                                    void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == '\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_nav_unload();

    fm = dg_mopen(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_nav_fm = fm;

    rc = navdb_nav_index_filemap(fm, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_nav_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_nav_load_from_file_w(const wchar_t *filename,
                                      navdb_node_added_cb on_node_added,
                                      void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == L'\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_nav_unload();

    fm = dg_mopen_w(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_nav_fm = fm;

    rc = navdb_nav_index_filemap(fm, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_nav_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_nav_load_from_mem(const void *buf,
                                   size_t len,
                                   navdb_node_added_cb on_node_added,
                                   void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (buf == NULL && len > 0) {
        return NAVDB_ERR_INVALID;
    }

    navdb_nav_unload();

    fm = dg_mopen_mem(buf, len);
    if (fm == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    g_nav_fm = fm;

    rc = navdb_nav_index_filemap(fm, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_nav_unload();
        return rc;
    }
    return NAVDB_OK;
}

void EXPORT navdb_nav_unload(void)
{
    if (g_vor_index != NULL) {
        mmap_clear(g_vor_index);
    }
    if (g_ndb_index != NULL) {
        mmap_clear(g_ndb_index);
    }
    if (g_vor_list != NULL) {
        parray_clear(g_vor_list, NULL);
    }
    if (g_ndb_list != NULL) {
        parray_clear(g_ndb_list, NULL);
    }

    (void)navdb_graph_remove_kind(NAVDB_NAV_MASK);

    if (g_nav_fm != NULL) {
        dg_mclose(g_nav_fm);
        g_nav_fm = NULL;
    }
}

int EXPORT navdb_nav_is_loaded(void)
{
    return (g_nav_fm != NULL) ? 1 : 0;
}

const dg_filemap EXPORT *navdb_nav_get_filemap(void)
{
    return g_nav_fm;
}

int EXPORT navdb_nav_read_record(const navdb_node *node, navdb_navaid *out_rec)
{
    const unsigned char *base;
    size_t fsize;

    if (node == NULL || out_rec == NULL) {
        return NAVDB_ERR_INVALID;
    }
    if ((node->kind & NAVDB_NAV_MASK) == 0) {
        return NAVDB_ERR_INVALID;
    }
    if (g_nav_fm == NULL) {
        return NAVDB_ERR_IO;
    }

    base  = dg_mdata(g_nav_fm);
    fsize = dg_msize(g_nav_fm);
    if (base == NULL ||
        node->file_offset > fsize ||
        node->line_len > fsize - node->file_offset) {
        return NAVDB_ERR_IO;
    }

    return navdb_parse_navaid_line((const char *)(base + node->file_offset),
                                   node->line_len, out_rec, 1);
}

multimap EXPORT *navdb_vor_get_index(void)
{
    return g_vor_index;
}

multimap EXPORT *navdb_ndb_get_index(void)
{
    return g_ndb_index;
}

size_t EXPORT navdb_vor_count(void)
{
    return parray_count(g_vor_list);
}

navdb_node EXPORT *navdb_vor_at(size_t index)
{
    return (navdb_node *)parray_get(g_vor_list, index);
}

const parray EXPORT *navdb_vor_array(void)
{
    return g_vor_list;
}

size_t EXPORT navdb_ndb_count(void)
{
    return parray_count(g_ndb_list);
}

navdb_node EXPORT *navdb_ndb_at(size_t index)
{
    return (navdb_node *)parray_get(g_ndb_list, index);
}

const parray EXPORT *navdb_ndb_array(void)
{
    return g_ndb_list;
}

size_t EXPORT navdb_nav_count(void)
{
    return parray_count(g_vor_list) + parray_count(g_ndb_list);
}

size_t EXPORT navdb_vor_find(const char *id,
                             int exact_match,
                             navdb_visit_fn visit,
                             void *user_ctx)
{
    return navdb_index_find(g_vor_index, id, exact_match,
                            NAVDB_KIND_VOR, visit, user_ctx);
}

size_t EXPORT navdb_vor_search(const char *id,
                               int exact_match,
                               parray *out_nodes)
{
    return navdb_index_search(g_vor_index, id, exact_match,
                              NAVDB_KIND_VOR, out_nodes);
}

navdb_node EXPORT *navdb_vor_find_nearest(const char *id,
                                          double lat,
                                          double lon,
                                          int exact_match,
                                          double *out_dist_m)
{
    return navdb_index_find_nearest(g_vor_index, id, lat, lon,
                                    exact_match, NAVDB_KIND_VOR, out_dist_m);
}

size_t EXPORT navdb_ndb_find(const char *id,
                             int exact_match,
                             navdb_visit_fn visit,
                             void *user_ctx)
{
    return navdb_index_find(g_ndb_index, id, exact_match,
                            NAVDB_KIND_NDB, visit, user_ctx);
}

size_t EXPORT navdb_ndb_search(const char *id,
                               int exact_match,
                               parray *out_nodes)
{
    return navdb_index_search(g_ndb_index, id, exact_match,
                              NAVDB_KIND_NDB, out_nodes);
}

navdb_node EXPORT *navdb_ndb_find_nearest(const char *id,
                                          double lat,
                                          double lon,
                                          int exact_match,
                                          double *out_dist_m)
{
    return navdb_index_find_nearest(g_ndb_index, id, lat, lon,
                                    exact_match, NAVDB_KIND_NDB, out_dist_m);
}

size_t EXPORT navdb_nav_find(const char *id,
                             int exact_match,
                             unsigned int wanted_flags,
                             navdb_visit_fn visit,
                             void *user_ctx)
{
    unsigned int mask;

    mask = wanted_flags & NAVDB_NAV_MASK;
    if (mask == NAVDB_KIND_NONE) {
        return 0;
    }
    if (mask == NAVDB_KIND_VOR) {
        return navdb_index_find(g_vor_index, id, exact_match,
                                NAVDB_KIND_VOR, visit, user_ctx);
    }
    if (mask == NAVDB_KIND_NDB) {
        return navdb_index_find(g_ndb_index, id, exact_match,
                                NAVDB_KIND_NDB, visit, user_ctx);
    }
    return navdb_global_find(id, exact_match, mask, visit, user_ctx);
}

size_t EXPORT navdb_nav_search(const char *id,
                               int exact_match,
                               unsigned int wanted_flags,
                               parray *out_nodes)
{
    unsigned int mask;

    if (out_nodes == NULL) {
        return 0;
    }
    mask = wanted_flags & NAVDB_NAV_MASK;
    if (mask == NAVDB_KIND_NONE) {
        parray_clear(out_nodes, NULL);
        return 0;
    }
    if (mask == NAVDB_KIND_VOR) {
        return navdb_index_search(g_vor_index, id, exact_match,
                                  NAVDB_KIND_VOR, out_nodes);
    }
    if (mask == NAVDB_KIND_NDB) {
        return navdb_index_search(g_ndb_index, id, exact_match,
                                  NAVDB_KIND_NDB, out_nodes);
    }
    return navdb_global_search(id, exact_match, mask, out_nodes);
}

navdb_node EXPORT *navdb_nav_find_nearest(const char *id,
                                          double lat,
                                          double lon,
                                          int exact_match,
                                          unsigned int wanted_flags,
                                          double *out_dist_m)
{
    unsigned int mask;

    mask = wanted_flags & NAVDB_NAV_MASK;
    if (mask == NAVDB_KIND_NONE) {
        return NULL;
    }
    if (mask == NAVDB_KIND_VOR) {
        return navdb_index_find_nearest(g_vor_index, id, lat, lon,
                                        exact_match, NAVDB_KIND_VOR, out_dist_m);
    }
    if (mask == NAVDB_KIND_NDB) {
        return navdb_index_find_nearest(g_ndb_index, id, lat, lon,
                                        exact_match, NAVDB_KIND_NDB, out_dist_m);
    }
    return navdb_global_find_nearest(id, lat, lon, exact_match, mask, out_dist_m);
}

void EXPORT navdb_nav_shutdown(void)
{
    navdb_nav_unload();

    if (g_vor_index != NULL) {
        mmap_kill(g_vor_index);
        g_vor_index = NULL;
    }
    if (g_ndb_index != NULL) {
        mmap_kill(g_ndb_index);
        g_ndb_index = NULL;
    }
    if (g_vor_list != NULL) {
        parray_kill(g_vor_list, NULL);
        g_vor_list = NULL;
    }
    if (g_ndb_list != NULL) {
        parray_kill(g_ndb_list, NULL);
        g_ndb_list = NULL;
    }
}
