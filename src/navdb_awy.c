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
 * @file navdb_awy.c
 * @brief Implementation of the memory-mapped (@c dg_filemap) Airways / ATS
 *        Routes database handler (@c awys.txt).
 */

#include "libnavdb.h"
#include "navdb_awy.h"

static dg_filemap *g_awy_fm         = NULL;
static multimap   *g_awy_index      = NULL;
static parray     *g_awy_list       = NULL;
static parray     *g_awy_fix_list   = NULL;
static size_t      g_awy_edge_total = 0;

typedef struct navdb_awy_tok {
    const char *ptr;
    size_t      len;
} navdb_awy_tok;

typedef struct navdb_awy_row {
    char           awy_id[NAVDB_ID_MAX];
    char           wpt_id[NAVDB_ID_MAX];
    double         lat;
    double         lon;
    unsigned short seq;
    unsigned char  level;
    unsigned char  dir;
} navdb_awy_row;

/* Zero-allocation whitespace splitter extracting up to max_toks tokens */
static size_t navdb_awy_split_ws(const char *line, size_t line_len,
                                 navdb_awy_tok *toks, size_t max_toks)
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

static void navdb_awy_copy_upper(char *dst, size_t dst_cap, const navdb_awy_tok *tok)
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
    for (i = 0; i < n; i++) {
        dst[i] = (char)toupper((unsigned char)tok->ptr[i]);
    }
    dst[n] = '\0';
}

static int navdb_awy_parse_u16(const navdb_awy_tok *tok, unsigned short *out_val)
{
    size_t i;
    unsigned long v;

    if (tok == NULL || out_val == NULL || tok->len == 0) {
        return -1;
    }
    v = 0;
    for (i = 0; i < tok->len; i++) {
        if (tok->ptr[i] < '0' || tok->ptr[i] > '9') {
            return -1;
        }
        v = v * 10UL + (unsigned long)(tok->ptr[i] - '0');
        if (v > 65535UL) {
            return -1;
        }
    }
    *out_val = (unsigned short)v;
    return 0;
}

static unsigned char navdb_awy_parse_level(const navdb_awy_tok *tok)
{
    char c;

    if (tok == NULL || tok->len == 0) {
        return NAVDB_AWY_LEVEL_BOTH;
    }
    c = (char)toupper((unsigned char)tok->ptr[0]);
    if (c == 'L') {
        return NAVDB_AWY_LEVEL_LOW;
    }
    if (c == 'H') {
        return NAVDB_AWY_LEVEL_HIGH;
    }
    return NAVDB_AWY_LEVEL_BOTH;
}

static unsigned char navdb_awy_parse_dir(const navdb_awy_tok *tok)
{
    char c;

    if (tok == NULL || tok->len == 0) {
        return NAVDB_AWY_DIR_BOTH;
    }
    c = (char)toupper((unsigned char)tok->ptr[0]);
    if (c == 'F') {
        return NAVDB_AWY_DIR_FWD;
    }
    if (c == 'B') {
        return NAVDB_AWY_DIR_BWD;
    }
    return NAVDB_AWY_DIR_BOTH;
}

/* Parse a single 6- or 7-column awys.txt line slice */
static int navdb_awy_parse_line(const char *line, size_t line_len,
                                navdb_awy_row *out_row)
{
    navdb_awy_tok toks[8];
    size_t ntok;
    double lat;
    double lon;
    unsigned short seq;

    if (line == NULL || line_len == 0 || out_row == NULL) {
        return NAVDB_ERR_FORMAT;
    }

    ntok = navdb_awy_split_ws(line, line_len, toks, 8);
    if (ntok != 6 && ntok != 7) {
        return NAVDB_ERR_FORMAT;
    }
    if (toks[0].len == 0 || toks[0].len >= NAVDB_ID_MAX ||
        toks[2].len == 0 || toks[2].len >= NAVDB_ID_MAX) {
        return NAVDB_ERR_FORMAT;
    }

    if (navdb_awy_parse_u16(&toks[1], &seq) != 0 ||
        navdb_parse_double_c(toks[3].ptr, toks[3].len, &lat) != 0 ||
        navdb_parse_double_c(toks[4].ptr, toks[4].len, &lon) != 0) {
        return NAVDB_ERR_FORMAT;
    }
    if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
        return NAVDB_ERR_FORMAT;
    }

    navdb_awy_copy_upper(out_row->awy_id, sizeof(out_row->awy_id), &toks[0]);
    navdb_awy_copy_upper(out_row->wpt_id, sizeof(out_row->wpt_id), &toks[2]);
    out_row->lat   = lat;
    out_row->lon   = lon;
    out_row->seq   = seq;
    out_row->level = navdb_awy_parse_level(&toks[5]);
    out_row->dir   = (ntok == 7) ? navdb_awy_parse_dir(&toks[6]) : NAVDB_AWY_DIR_BOTH;
    return NAVDB_OK;
}

static int navdb_awy_cmp_id(const void *a, const void *b, void *user_ctx)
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

static int navdb_awy_strcasecmp(const char *a, const char *b)
{
    unsigned char ca;
    unsigned char cb;

    while (*a != '\0' && *b != '\0') {
        ca = (unsigned char)toupper((unsigned char)*a);
        cb = (unsigned char)toupper((unsigned char)*b);
        if (ca != cb) {
            return (int)ca - (int)cb;
        }
        a++;
        b++;
    }
    return (int)(unsigned char)toupper((unsigned char)*a) -
           (int)(unsigned char)toupper((unsigned char)*b);
}

/* Free a navdb_airway header using libdglib's active allocator */
static void navdb_awy_free_item(void *item, void *user_ctx)
{
    dg_allocator alloc;

    (void)user_ctx;
    if (item != NULL) {
        dg_alloc_get(&alloc);
        if (alloc.free_fn != NULL) {
            alloc.free_fn(item);
        }
    }
}

static navdb_airway *navdb_awy_alloc_header(void)
{
    dg_allocator alloc;

    dg_alloc_get(&alloc);
    if (alloc.calloc_fn == NULL) {
        return NULL;
    }
    return (navdb_airway *)alloc.calloc_fn(1, sizeof(navdb_airway));
}

/* Deduplicate synthetic fallback fixes via a temporary exact-ID multimap */
static navdb_node *navdb_awy_find_or_add_fix(multimap *fix_map,
                                             const char *wpt_id,
                                             double lat,
                                             double lon,
                                             size_t line_off,
                                             size_t line_len)
{
    void *k;
    void *v;
    navdb_node *cand;
    navdb_node *best;
    double best_d;
    double d;
    size_t id_len;

    best   = NULL;
    best_d = DBL_MAX;

    if (fix_map != NULL) {
        k = mmap_find(fix_map, wpt_id);
        if (k != NULL) {
            for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
                cand = *(navdb_node * const *)v;
                if (cand == NULL) {
                    continue;
                }
                d = e6b_gcdist(lat, lon, cand->lat, cand->lon, NULL);
                if (d >= 0.0 && d <= NAVDB_AWY_MATCH_TOL_M && d < best_d) {
                    best_d = d;
                    best   = cand;
                }
            }
        }
    }
    if (best != NULL) {
        return best;
    }

    cand = navdb_graph_add_node(NAVDB_KIND_FIX, wpt_id, lat, lon, line_off, line_len);
    if (cand == NULL) {
        return NULL;
    }
    if (parray_add(g_awy_fix_list, cand, NULL) != PARRAY_OK) {
        return NULL;
    }
    if (fix_map != NULL) {
        id_len = strlen(cand->id);
        if (mmap_insert_copy(fix_map, cand->id, id_len + 1,
                             &cand, sizeof(cand)) == NULL) {
            return NULL;
        }
    }
    return cand;
}

/* Allocate and link a directed airway edge in O(1) */
static navdb_awy_edge *navdb_awy_link_edge(navdb_node *from_node,
                                           navdb_node *to_node,
                                           double weight_nm,
                                           const char *awy_id,
                                           unsigned int awy_idx,
                                           unsigned short seq,
                                           unsigned char level,
                                           unsigned char dir,
                                           size_t file_offset,
                                           size_t line_len)
{
    navdb_awy_edge *e;
    size_t id_len;

    e = (navdb_awy_edge *)dg_newedge(sizeof(navdb_awy_edge));
    if (e == NULL) {
        return NULL;
    }
    e->file_offset = file_offset;
    e->line_len    = line_len;
    e->awy_index   = awy_idx;
    e->seq         = seq;
    e->level       = level;
    e->dir         = dir;

    id_len = strlen(awy_id);
    if (id_len >= sizeof(e->awy_id)) {
        id_len = sizeof(e->awy_id) - 1;
    }
    memcpy(e->awy_id, awy_id, id_len);
    e->awy_id[id_len] = '\0';

    if (navdb_graph_add_edge_fast(from_node, to_node, weight_nm, e) == NULL) {
        dg_freeedge(e);
        return NULL;
    }
    g_awy_edge_total++;
    return e;
}

static int navdb_awy_ensure_containers(void)
{
    if (g_awy_index == NULL) {
        g_awy_index = navdb_index_create();
    }
    if (g_awy_list == NULL) {
        g_awy_list = parray_init(NULL, PARRAY_DUP_ACCEPT);
    }
    if (g_awy_fix_list == NULL) {
        g_awy_fix_list = parray_init(NULL, PARRAY_DUP_ACCEPT);
    }
    if (g_awy_index == NULL || g_awy_list == NULL || g_awy_fix_list == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    return NAVDB_OK;
}

navdb_node EXPORT *navdb_awy_resolve_waypoint(const char *id,
                                              double lat,
                                              double lon,
                                              double max_dist_m,
                                              double *out_dist_m)
{
    navdb_node *n;
    double d;

    if (id == NULL || id[0] == '\0') {
        return NULL;
    }

    /* 1. ICAO priority 1: VOR */
    d = 0.0;
    n = navdb_vor_find_nearest(id, lat, lon, 1, &d);
    if (n != NULL && (max_dist_m <= 0.0 || d <= max_dist_m)) {
        if (out_dist_m != NULL) {
            *out_dist_m = d;
        }
        return n;
    }

    /* 2. ICAO priority 2: NDB */
    d = 0.0;
    n = navdb_ndb_find_nearest(id, lat, lon, 1, &d);
    if (n != NULL && (max_dist_m <= 0.0 || d <= max_dist_m)) {
        if (out_dist_m != NULL) {
            *out_dist_m = d;
        }
        return n;
    }

    /* 3. ICAO priority 3: Intersection / Waypoint */
    d = 0.0;
    n = navdb_int_find_nearest(id, lat, lon, 1, &d);
    if (n != NULL && (max_dist_m <= 0.0 || d <= max_dist_m)) {
        if (out_dist_m != NULL) {
            *out_dist_m = d;
        }
        return n;
    }

    return NULL;
}

/* Scan an open awys.txt dg_filemap, link graph edges, and build prefix multimaps */
static int navdb_awy_index_filemap(dg_filemap *fm,
                                   navdb_edge_added_cb on_edge_added,
                                   navdb_node_added_cb on_node_added,
                                   void *user_ctx)
{
    const unsigned char *base;
    size_t total_size;
    size_t pos;
    size_t line_off;
    size_t line_len;
    size_t line_end;
    const unsigned char *nl;
    const char *line_ptr;
    navdb_awy_row row;
    navdb_airway *cur_awy;
    navdb_airway *prev_awy;
    unsigned int cur_awy_idx;
    navdb_node *prev_node;
    navdb_node *curr_node;
    unsigned short prev_seq;
    unsigned char prev_level;
    unsigned char prev_dir;
    size_t prev_off;
    size_t prev_len;
    int first_line;
    int awy_need_sort;
    int rc;
    multimap *fix_map;
    navdb_edge_added_cb active_edge_cb;
    void *active_edge_ctx;
    navdb_node_added_cb active_node_cb;
    void *active_node_ctx;
    size_t i;
    size_t n;

    if (navdb_awy_ensure_containers() != NAVDB_OK) {
        return NAVDB_ERR_NOMEM;
    }
    if (navdb_get_graph() == NULL || navdb_get_global_index() == NULL) {
        return NAVDB_ERR_NOMEM;
    }

    if (on_edge_added != NULL) {
        active_edge_cb  = on_edge_added;
        active_edge_ctx = user_ctx;
    } else {
        active_edge_cb = navdb_get_edge_added_cb(&active_edge_ctx);
    }

    if (on_node_added != NULL) {
        active_node_cb  = on_node_added;
        active_node_ctx = user_ctx;
    } else {
        active_node_cb = navdb_get_node_added_cb(&active_node_ctx);
    }

    fix_map = navdb_index_create();
    if (fix_map == NULL) {
        return NAVDB_ERR_NOMEM;
    }

    base          = dg_mdata(fm);
    total_size    = dg_msize(fm);
    pos           = 0;
    first_line    = 1;
    cur_awy       = NULL;
    prev_awy      = NULL;
    cur_awy_idx   = 0;
    prev_node     = NULL;
    prev_seq      = 0;
    prev_level    = NAVDB_AWY_LEVEL_BOTH;
    prev_dir      = NAVDB_AWY_DIR_BOTH;
    prev_off      = 0;
    prev_len      = 0;
    awy_need_sort = 0;

    if (total_size > 0) {
        (void)parray_reserve(g_awy_list, (total_size / 700) + 16);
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
        line_end = pos;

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

        line_ptr = (const char *)(base + line_off);
        while (line_len > 0 && isspace((unsigned char)*line_ptr)) {
            line_ptr++;
            line_off++;
            line_len--;
        }
        if (line_len == 0 || *line_ptr == ';') {
            continue;
        }

        if (navdb_awy_parse_line(line_ptr, line_len, &row) != NAVDB_OK) {
            continue;
        }

        /* Resolve waypoint in ICAO priority order: VOR -> NDB -> INT -> FIX */
        curr_node = navdb_awy_resolve_waypoint(row.wpt_id, row.lat, row.lon,
                                               NAVDB_AWY_MATCH_TOL_M, NULL);
        if (curr_node == NULL) {
            curr_node = navdb_awy_find_or_add_fix(fix_map, row.wpt_id,
                                                  row.lat, row.lon,
                                                  line_off, line_len);
            if (curr_node == NULL) {
                mmap_kill(fix_map);
                return NAVDB_ERR_NOMEM;
            }
        }

        /* Start a new airway header whenever airway ID changes */
        if (cur_awy == NULL || strcmp(cur_awy->node.id, row.awy_id) != 0) {
            cur_awy = navdb_awy_alloc_header();
            if (cur_awy == NULL) {
                mmap_kill(fix_map);
                return NAVDB_ERR_NOMEM;
            }
            cur_awy->node.lat         = row.lat;
            cur_awy->node.lon         = row.lon;
            cur_awy->node.file_offset = line_off;
            cur_awy->node.line_len    = line_end - line_off;
            cur_awy->node.kind        = NAVDB_KIND_AWY;
            strcpy(cur_awy->node.id, row.awy_id);
            cur_awy->wpt_count        = 1;
            cur_awy->edge_count       = 0;
            cur_awy->level_mask       = row.level;

            if (prev_awy != NULL && strcmp(prev_awy->node.id, cur_awy->node.id) > 0) {
                awy_need_sort = 1;
            }
            cur_awy_idx = (unsigned int)parray_count(g_awy_list);
            if (parray_add(g_awy_list, cur_awy, NULL) != PARRAY_OK) {
                navdb_awy_free_item(cur_awy, NULL);
                mmap_kill(fix_map);
                return NAVDB_ERR_NOMEM;
            }
            prev_awy   = cur_awy;
            prev_node  = curr_node;
            prev_seq   = row.seq;
            prev_level = row.level;
            prev_dir   = row.dir;
            prev_off   = line_off;
            prev_len   = line_len;
            continue;
        }

        /* Extend the current airway's contiguous file block span */
        cur_awy->node.line_len = line_end - cur_awy->node.file_offset;
        cur_awy->wpt_count++;
        cur_awy->level_mask |= row.level;

        /* Link consecutive waypoint pair as directed graph edge(s) */
        if (prev_node != NULL && prev_node != curr_node && row.seq > prev_seq) {
            double dist_m;
            double dist_nm;
            navdb_awy_edge *e_fwd;
            navdb_awy_edge *e_bwd;

            dist_m  = e6b_gcdist(prev_node->lat, prev_node->lon,
                                 curr_node->lat, curr_node->lon, NULL);
            dist_nm = (dist_m >= 0.0) ? E6B_M_TO_NM(dist_m) : 0.0;

            if (prev_dir == NAVDB_AWY_DIR_FWD) {
                e_fwd = navdb_awy_link_edge(prev_node, curr_node, dist_nm,
                                            cur_awy->node.id, cur_awy_idx,
                                            prev_seq, prev_level, NAVDB_AWY_DIR_FWD,
                                            prev_off, prev_len);
                if (e_fwd == NULL) {
                    mmap_kill(fix_map);
                    return NAVDB_ERR_NOMEM;
                }
                cur_awy->edge_count++;
                if (active_edge_cb != NULL) {
                    active_edge_cb(e_fwd, prev_node, curr_node, active_edge_ctx);
                }
            } else if (prev_dir == NAVDB_AWY_DIR_BWD) {
                e_bwd = navdb_awy_link_edge(curr_node, prev_node, dist_nm,
                                            cur_awy->node.id, cur_awy_idx,
                                            row.seq, prev_level, NAVDB_AWY_DIR_BWD,
                                            line_off, line_len);
                if (e_bwd == NULL) {
                    mmap_kill(fix_map);
                    return NAVDB_ERR_NOMEM;
                }
                cur_awy->edge_count++;
                if (active_edge_cb != NULL) {
                    active_edge_cb(e_bwd, curr_node, prev_node, active_edge_ctx);
                }
            } else {
                e_fwd = navdb_awy_link_edge(prev_node, curr_node, dist_nm,
                                            cur_awy->node.id, cur_awy_idx,
                                            prev_seq, prev_level, NAVDB_AWY_DIR_BOTH,
                                            prev_off, prev_len);
                e_bwd = navdb_awy_link_edge(curr_node, prev_node, dist_nm,
                                            cur_awy->node.id, cur_awy_idx,
                                            row.seq, prev_level, NAVDB_AWY_DIR_BOTH,
                                            line_off, line_len);
                if (e_fwd == NULL || e_bwd == NULL) {
                    mmap_kill(fix_map);
                    return NAVDB_ERR_NOMEM;
                }
                cur_awy->edge_count += 2;
                if (active_edge_cb != NULL) {
                    active_edge_cb(e_fwd, prev_node, curr_node, active_edge_ctx);
                }
            }
        }

        prev_node  = curr_node;
        prev_seq   = row.seq;
        prev_level = row.level;
        prev_dir   = row.dir;
        prev_off   = line_off;
        prev_len   = line_len;
    }

    mmap_kill(fix_map);

    /* Ensure airway list is sorted for 1-/2-char prefix anchoring */
    if (awy_need_sort) {
        digraph *g;
        void *v;
        void *ep;
        navdb_awy_edge *ae;
        size_t lo;
        size_t hi;
        size_t mid;
        size_t awy_n;
        int cmp;
        const navdb_airway *ma;

        if (parray_sort_by(g_awy_list, navdb_awy_cmp_id) != PARRAY_OK) {
            return NAVDB_ERR_NOMEM;
        }
        /* Keep edge->awy_index aligned with sorted g_awy_list positions */
        g     = navdb_get_graph();
        awy_n = parray_count(g_awy_list);
        for (v = dg_getfirst(g); v != NULL; v = dg_getnext(v)) {
            for (ep = dg_first_out(v); ep != NULL; ep = dg_next_out(ep)) {
                ae = (navdb_awy_edge *)ep;
                lo = 0;
                hi = awy_n;
                while (lo < hi) {
                    mid = lo + (hi - lo) / 2;
                    ma  = (const navdb_airway *)parray_get(g_awy_list, mid);
                    cmp = strcmp(ma->node.id, ae->awy_id);
                    if (cmp < 0) {
                        lo = mid + 1;
                    } else if (cmp > 0) {
                        hi = mid;
                    } else {
                        ae->awy_index = (unsigned int)mid;
                        break;
                    }
                }
            }
        }
    }

    /* Build compact 1-/2-char prefix multimaps (local airway + global index) */
    rc = navdb_index_build_prefixes(g_awy_index, NAVDB_KIND_AWY, g_awy_list, 1);
    if (rc != NAVDB_OK) {
        return rc;
    }

    /* Index any synthetic fallback FIX vertices in global_index too */
    if (parray_count(g_awy_fix_list) > 0) {
        if (parray_sort_by(g_awy_fix_list, navdb_awy_cmp_id) != PARRAY_OK) {
            return NAVDB_ERR_NOMEM;
        }
        rc = navdb_index_build_prefixes(NULL, NAVDB_KIND_FIX, g_awy_fix_list, 1);
        if (rc != NAVDB_OK) {
            return rc;
        }
    }

    /* Fire GUI node-added callback for synthetic fixes and indexed airways */
    if (active_node_cb != NULL) {
        n = parray_count(g_awy_fix_list);
        for (i = 0; i < n; i++) {
            active_node_cb(parray_get(g_awy_fix_list, i), active_node_ctx);
        }
        n = parray_count(g_awy_list);
        for (i = 0; i < n; i++) {
            active_node_cb(parray_get(g_awy_list, i), active_node_ctx);
        }
    }

    return NAVDB_OK;
}

int EXPORT navdb_awy_load_from_file(const char *filename,
                                    navdb_edge_added_cb on_edge_added,
                                    navdb_node_added_cb on_node_added,
                                    void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == '\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_awy_unload();

    fm = dg_mopen(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_awy_fm = fm;

    rc = navdb_awy_index_filemap(fm, on_edge_added, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_awy_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_awy_load_from_file_w(const wchar_t *filename,
                                      navdb_edge_added_cb on_edge_added,
                                      navdb_node_added_cb on_node_added,
                                      void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == L'\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_awy_unload();

    fm = dg_mopen_w(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_awy_fm = fm;

    rc = navdb_awy_index_filemap(fm, on_edge_added, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_awy_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_awy_load_from_mem(const void *buf,
                                   size_t len,
                                   navdb_edge_added_cb on_edge_added,
                                   navdb_node_added_cb on_node_added,
                                   void *user_ctx)
{
    dg_filemap *fm;
    int rc;

    if (buf == NULL && len > 0) {
        return NAVDB_ERR_INVALID;
    }

    navdb_awy_unload();

    fm = dg_mopen_mem(buf, len);
    if (fm == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    g_awy_fm = fm;

    rc = navdb_awy_index_filemap(fm, on_edge_added, on_node_added, user_ctx);
    if (rc != NAVDB_OK) {
        navdb_awy_unload();
        return rc;
    }
    return NAVDB_OK;
}

void EXPORT navdb_awy_unload(void)
{
    if (g_awy_index != NULL) {
        mmap_clear(g_awy_index);
    }
    if (g_awy_list != NULL) {
        parray_clear(g_awy_list, navdb_awy_free_item);
    }
    if (g_awy_fix_list != NULL) {
        parray_clear(g_awy_fix_list, NULL);
    }

    (void)navdb_global_unregister_kind(NAVDB_KIND_AWY);
    (void)navdb_graph_clear_edges();
    (void)navdb_graph_remove_kind(NAVDB_KIND_FIX);
    g_awy_edge_total = 0;

    if (g_awy_fm != NULL) {
        dg_mclose(g_awy_fm);
        g_awy_fm = NULL;
    }
}

int EXPORT navdb_awy_is_loaded(void)
{
    return (g_awy_fm != NULL) ? 1 : 0;
}

const dg_filemap EXPORT *navdb_awy_get_filemap(void)
{
    return g_awy_fm;
}

multimap EXPORT *navdb_awy_get_index(void)
{
    return g_awy_index;
}

size_t EXPORT navdb_awy_count(void)
{
    return parray_count(g_awy_list);
}

navdb_airway EXPORT *navdb_awy_at(size_t index)
{
    return (navdb_airway *)parray_get(g_awy_list, index);
}

const parray EXPORT *navdb_awy_array(void)
{
    return g_awy_list;
}

size_t EXPORT navdb_awy_edge_count(void)
{
    return g_awy_edge_total;
}

size_t EXPORT navdb_awy_fix_count(void)
{
    return parray_count(g_awy_fix_list);
}

size_t EXPORT navdb_awy_find(const char *id,
                             int exact_match,
                             navdb_visit_fn visit,
                             void *user_ctx)
{
    return navdb_index_find(g_awy_index, id, exact_match,
                            NAVDB_KIND_AWY, visit, user_ctx);
}

size_t EXPORT navdb_awy_search(const char *id,
                               int exact_match,
                               parray *out_nodes)
{
    return navdb_index_search(g_awy_index, id, exact_match,
                              NAVDB_KIND_AWY, out_nodes);
}

size_t EXPORT navdb_awy_read_waypoints(const navdb_node *awy_node,
                                       navdb_awy_wpt *out_wpts,
                                       size_t max_wpts)
{
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    const char *line_ptr;
    navdb_awy_row row;
    size_t count;
    navdb_node *resolved;

    if (awy_node == NULL || awy_node->kind != NAVDB_KIND_AWY || g_awy_fm == NULL) {
        return 0;
    }

    base  = dg_mdata(g_awy_fm);
    fsize = dg_msize(g_awy_fm);
    if (base == NULL ||
        awy_node->file_offset > fsize ||
        awy_node->line_len > fsize - awy_node->file_offset) {
        return 0;
    }

    pos   = awy_node->file_offset;
    end   = awy_node->file_offset + awy_node->line_len;
    count = 0;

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
        while (line_len > 0 && isspace((unsigned char)*line_ptr)) {
            line_ptr++;
            line_off++;
            line_len--;
        }
        if (line_len == 0 || *line_ptr == ';') {
            continue;
        }
        if (navdb_awy_parse_line(line_ptr, line_len, &row) != NAVDB_OK) {
            continue;
        }
        if (strcmp(row.awy_id, awy_node->id) != 0) {
            break;
        }

        if (out_wpts != NULL && count < max_wpts) {
            resolved = navdb_awy_resolve_waypoint(row.wpt_id, row.lat, row.lon,
                                                  NAVDB_AWY_MATCH_TOL_M, NULL);
            if (resolved == NULL) {
                resolved = navdb_global_find_nearest(row.wpt_id, row.lat, row.lon,
                                                     1, NAVDB_KIND_FIX, NULL);
            }
            out_wpts[count].lat   = row.lat;
            out_wpts[count].lon   = row.lon;
            out_wpts[count].node  = resolved;
            out_wpts[count].seq   = row.seq;
            out_wpts[count].level = row.level;
            out_wpts[count].dir   = row.dir;
            strcpy(out_wpts[count].id, row.wpt_id);
        }
        count++;
    }

    return count;
}

static int navdb_awy_first_cb(navdb_node *node, void *user_ctx)
{
    navdb_node **out;

    out  = (navdb_node **)user_ctx;
    *out = node;
    return 1;
}

size_t EXPORT navdb_awy_get_segment(const char *awy_id,
                                    const char *from_id,
                                    const char *to_id,
                                    parray *out_nodes)
{
    navdb_node *awy_node;
    navdb_airway *awy;
    dg_allocator alloc;
    navdb_awy_wpt *wpts;
    size_t total;
    size_t i;
    size_t from_idx;
    size_t to_idx;
    int found_from;
    int found_to;
    size_t added;

    if (out_nodes == NULL) {
        return 0;
    }
    parray_clear(out_nodes, NULL);

    if (awy_id == NULL || from_id == NULL || to_id == NULL ||
        awy_id[0] == '\0' || from_id[0] == '\0' || to_id[0] == '\0') {
        return 0;
    }

    awy_node = NULL;
    (void)navdb_awy_find(awy_id, 1, navdb_awy_first_cb, &awy_node);
    if (awy_node == NULL) {
        return 0;
    }

    awy = (navdb_airway *)awy_node;
    if (awy->wpt_count == 0) {
        return 0;
    }

    dg_alloc_get(&alloc);
    if (alloc.malloc_fn == NULL || alloc.free_fn == NULL) {
        return 0;
    }
    wpts = (navdb_awy_wpt *)alloc.malloc_fn(awy->wpt_count * sizeof(navdb_awy_wpt));
    if (wpts == NULL) {
        return 0;
    }

    total = navdb_awy_read_waypoints(awy_node, wpts, awy->wpt_count);
    if (total > awy->wpt_count) {
        total = awy->wpt_count;
    }

    found_from = 0;
    found_to   = 0;
    from_idx   = 0;
    to_idx     = 0;

    for (i = 0; i < total; i++) {
        if (!found_from && navdb_awy_strcasecmp(wpts[i].id, from_id) == 0) {
            from_idx   = i;
            found_from = 1;
        }
        if (!found_to && navdb_awy_strcasecmp(wpts[i].id, to_id) == 0) {
            to_idx   = i;
            found_to = 1;
        }
    }

    added = 0;
    if (found_from && found_to) {
        if (from_idx <= to_idx) {
            for (i = from_idx; i <= to_idx; i++) {
                if (wpts[i].node != NULL) {
                    if (parray_add(out_nodes, wpts[i].node, NULL) != PARRAY_OK) {
                        break;
                    }
                    added++;
                }
            }
        } else {
            i = from_idx;
            for (;;) {
                if (wpts[i].node != NULL) {
                    if (parray_add(out_nodes, wpts[i].node, NULL) != PARRAY_OK) {
                        break;
                    }
                    added++;
                }
                if (i == to_idx) {
                    break;
                }
                i--;
            }
        }
    }

    alloc.free_fn(wpts);
    return added;
}

void EXPORT navdb_awy_shutdown(void)
{
    navdb_awy_unload();

    if (g_awy_index != NULL) {
        mmap_kill(g_awy_index);
        g_awy_index = NULL;
    }
    if (g_awy_list != NULL) {
        parray_kill(g_awy_list, navdb_awy_free_item);
        g_awy_list = NULL;
    }
    if (g_awy_fix_list != NULL) {
        parray_kill(g_awy_fix_list, NULL);
        g_awy_fix_list = NULL;
    }
}
