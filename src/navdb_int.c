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
 * @file navdb_int.c
 * @brief Implementation of the memory-mapped (@c dg_filemap) Intersections /
 *        Fixes database handler (@c ints.txt).
 */

#include "libnavdb.h"
#include "navdb_int.h"

static dg_filemap *g_int_fm    = NULL;
static multimap   *g_int_index = NULL;
static parray     *g_int_list  = NULL;

typedef struct navdb_int_tok {
    const char *ptr;
    size_t      len;
} navdb_int_tok;

/* Zero-allocation whitespace splitter extracting up to max_toks tokens */
static size_t navdb_int_split_ws(const char *line, size_t line_len,
                                 navdb_int_tok *toks, size_t max_toks)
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

/* Copy token span into fixed buffer (optionally uppercasing ASCII) */
static void navdb_int_copy_tok(char *dst, size_t dst_cap,
                               const navdb_int_tok *tok, int to_upper)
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

/* Parse a single ints.txt line slice (4 or 5 whitespace-separated fields) */
static int navdb_parse_int_line(const char *line, size_t line_len,
                                navdb_intersection *out_rec, int full_copy)
{
    navdb_int_tok toks[6];
    size_t ntok;
    double lat;
    double lon;

    if (line == NULL || line_len == 0 || out_rec == NULL) {
        return NAVDB_ERR_FORMAT;
    }

    ntok = navdb_int_split_ws(line, line_len, toks, 6);
    if (ntok != 4 && ntok != 5) {
        return NAVDB_ERR_FORMAT;
    }
    if (toks[0].len == 0 || toks[0].len >= NAVDB_ID_MAX) {
        return NAVDB_ERR_FORMAT;
    }

    if (navdb_parse_double_c(toks[2].ptr, toks[2].len, &lat) != 0 ||
        navdb_parse_double_c(toks[3].ptr, toks[3].len, &lon) != 0) {
        return NAVDB_ERR_FORMAT;
    }
    if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
        return NAVDB_ERR_FORMAT;
    }

    out_rec->kind = NAVDB_KIND_INT;
    out_rec->lat  = lat;
    out_rec->lon  = lon;
    navdb_int_copy_tok(out_rec->id, sizeof(out_rec->id), &toks[0], 1);

    if (full_copy) {
        navdb_int_copy_tok(out_rec->name, sizeof(out_rec->name), &toks[1], 0);
        if (ntok == 5) {
            navdb_int_copy_tok(out_rec->region, sizeof(out_rec->region), &toks[4], 1);
        } else {
            out_rec->region[0] = '\0';
        }
    } else {
        out_rec->name[0]   = '\0';
        out_rec->region[0] = '\0';
    }

    return NAVDB_OK;
}

/* Tie-breaking ID comparator for sorting out-of-order custom ints.txt files */
static int navdb_int_node_cmp(const void *a, const void *b, void *user_ctx)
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

static int navdb_int_ensure_containers(void)
{
    if (g_int_index == NULL) {
        g_int_index = navdb_index_create();
    }
    if (g_int_list == NULL) {
        g_int_list = parray_init(NULL, PARRAY_DUP_ACCEPT);
    }
    if (g_int_index == NULL || g_int_list == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    return NAVDB_OK;
}

/* Scan an open dg_filemap, build 1-/2-char prefix multimaps, and fire GUI callback */
static int navdb_int_index_filemap(dg_filemap *fm,
                                   navdb_node_added_cb on_node_added,
                                   void *user_ctx)
{
    const unsigned char *base;
    size_t total_size;
    size_t pos;
    size_t line_off;
    size_t line_len;
    size_t est_rows;
    const unsigned char *nl;
    const char *line_ptr;
    navdb_intersection parsed;
    navdb_node *node;
    const navdb_node *prev_node;
    int need_sort;
    int first_line;
    int rc;
    size_t i;
    size_t n;
    navdb_node_added_cb active_cb;
    void *active_ctx;

    if (navdb_int_ensure_containers() != NAVDB_OK) {
        return NAVDB_ERR_NOMEM;
    }
    if (navdb_get_graph() == NULL || navdb_get_global_index() == NULL) {
        return NAVDB_ERR_NOMEM;
    }

    base       = dg_mdata(fm);
    total_size = dg_msize(fm);

    /* Pre-reserve parray to avoid repeated reallocations on 300k+ fix files */
    if (total_size > 0) {
        est_rows = (total_size / 80) + 16;
        (void)parray_reserve(g_int_list, est_rows);
    }

    pos        = 0;
    first_line = 1;
    prev_node  = NULL;
    need_sort  = 0;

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

        if (navdb_parse_int_line(line_ptr, line_len, &parsed, 0) != NAVDB_OK) {
            continue;
        }

        node = navdb_graph_add_node(NAVDB_KIND_INT, parsed.id,
                                    parsed.lat, parsed.lon,
                                    line_off, line_len);
        if (node == NULL) {
            return NAVDB_ERR_NOMEM;
        }

        if (prev_node != NULL && strcmp(prev_node->id, node->id) > 0) {
            need_sort = 1;
        }
        if (parray_add(g_int_list, node, NULL) != PARRAY_OK) {
            return NAVDB_ERR_NOMEM;
        }
        prev_node = node;
    }

    /* Guarantee sorted order for prefix-anchor slicing (no-op on sorted AIRAC files) */
    if (need_sort) {
        if (parray_sort_by(g_int_list, navdb_int_node_cmp) != PARRAY_OK) {
            return NAVDB_ERR_NOMEM;
        }
    }

    /* Build compact 1-/2-char prefix multimaps (intersection + global) */
    rc = navdb_index_build_prefixes(g_int_index, NAVDB_KIND_INT, g_int_list, 1);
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
        n = parray_count(g_int_list);
        for (i = 0; i < n; i++) {
            active_cb(parray_get(g_int_list, i), active_ctx);
        }
    }

    return NAVDB_OK;
}

int EXPORT navdb_int_load_from_file(const char *filename,
                                    navdb_node_added_cb on_node_added,
                                    void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == '\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_int_unload();

    fm = dg_mopen(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_int_fm = fm;

    rc = navdb_int_index_filemap(fm, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_int_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_int_load_from_file_w(const wchar_t *filename,
                                      navdb_node_added_cb on_node_added,
                                      void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == L'\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_int_unload();

    fm = dg_mopen_w(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_int_fm = fm;

    rc = navdb_int_index_filemap(fm, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_int_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_int_load_from_mem(const void *buf,
                                   size_t len,
                                   navdb_node_added_cb on_node_added,
                                   void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (buf == NULL && len > 0) {
        return NAVDB_ERR_INVALID;
    }

    navdb_int_unload();

    fm = dg_mopen_mem(buf, len);
    if (fm == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    g_int_fm = fm;

    rc = navdb_int_index_filemap(fm, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_int_unload();
        return rc;
    }
    return NAVDB_OK;
}

void EXPORT navdb_int_unload(void)
{
    if (g_int_index != NULL) {
        mmap_clear(g_int_index);
    }
    if (g_int_list != NULL) {
        parray_clear(g_int_list, NULL);
    }

    (void)navdb_graph_remove_kind(NAVDB_KIND_INT);

    if (g_int_fm != NULL) {
        dg_mclose(g_int_fm);
        g_int_fm = NULL;
    }
}

int EXPORT navdb_int_is_loaded(void)
{
    return (g_int_fm != NULL) ? 1 : 0;
}

const dg_filemap EXPORT *navdb_int_get_filemap(void)
{
    return g_int_fm;
}

int EXPORT navdb_int_read_record(const navdb_node *node, navdb_intersection *out_rec)
{
    const unsigned char *base;
    size_t fsize;

    if (node == NULL || out_rec == NULL) {
        return NAVDB_ERR_INVALID;
    }
    if (node->kind != NAVDB_KIND_INT) {
        return NAVDB_ERR_INVALID;
    }
    if (g_int_fm == NULL) {
        return NAVDB_ERR_IO;
    }

    base  = dg_mdata(g_int_fm);
    fsize = dg_msize(g_int_fm);
    if (base == NULL ||
        node->file_offset > fsize ||
        node->line_len > fsize - node->file_offset) {
        return NAVDB_ERR_IO;
    }

    return navdb_parse_int_line((const char *)(base + node->file_offset),
                                node->line_len, out_rec, 1);
}

multimap EXPORT *navdb_int_get_index(void)
{
    return g_int_index;
}

size_t EXPORT navdb_int_count(void)
{
    return parray_count(g_int_list);
}

navdb_node EXPORT *navdb_int_at(size_t index)
{
    return (navdb_node *)parray_get(g_int_list, index);
}

const parray EXPORT *navdb_int_array(void)
{
    return g_int_list;
}

size_t EXPORT navdb_int_find(const char *id,
                             int exact_match,
                             navdb_visit_fn visit,
                             void *user_ctx)
{
    return navdb_index_find(g_int_index, id, exact_match,
                            NAVDB_KIND_INT, visit, user_ctx);
}

size_t EXPORT navdb_int_search(const char *id,
                               int exact_match,
                               parray *out_nodes)
{
    return navdb_index_search(g_int_index, id, exact_match,
                              NAVDB_KIND_INT, out_nodes);
}

navdb_node EXPORT *navdb_int_find_nearest(const char *id,
                                          double lat,
                                          double lon,
                                          int exact_match,
                                          double *out_dist_m)
{
    return navdb_index_find_nearest(g_int_index, id, lat, lon,
                                    exact_match, NAVDB_KIND_INT, out_dist_m);
}

void EXPORT navdb_int_shutdown(void)
{
    navdb_int_unload();

    if (g_int_index != NULL) {
        mmap_kill(g_int_index);
        g_int_index = NULL;
    }
    if (g_int_list != NULL) {
        parray_kill(g_int_list, NULL);
        g_int_list = NULL;
    }
}
