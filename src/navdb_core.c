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
 * @file navdb_core.c
 * @brief Implementation of the shared ::digraph, ::navdb_node registration,
 *        compact 1-/2-character prefix-anchor ::multimap builder & search
 *        engine, and O(V + E) selective removal.
 */

#include "libnavdb.h"
#include "navdb_core.h"

static digraph             *g_navdb_graph        = NULL;
static multimap            *g_navdb_global_index = NULL;
static navdb_node_added_cb  g_node_added_cb      = NULL;
static void                *g_node_added_ctx     = NULL;
static navdb_edge_added_cb  g_edge_added_cb      = NULL;
static void                *g_edge_added_ctx     = NULL;

typedef struct navdb_nearest_ctx {
    double      ref_lat;
    double      ref_lon;
    double      best_dist;
    navdb_node *best_node;
    int         found;
} navdb_nearest_ctx;

/* Case-insensitive ASCII key comparator for dg_search() on navdb_node vertices */
static int navdb_graph_vertex_cmp(const void *key, const void *vdata, void *user_ctx)
{
    const char *a;
    const char *b;
    unsigned char ca;
    unsigned char cb;

    (void)user_ctx;
    if (key == NULL || vdata == NULL) {
        return -1;
    }
    a = (const char *)key;
    b = ((const navdb_node *)vdata)->id;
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

/* Lexicographical comparator for NUL-terminated uppercase prefix keys in multimap */
static int navdb_mm_key_cmp(const void *a, const void *b, void *user_ctx)
{
    (void)user_ctx;
    return strcmp((const char *)a, (const char *)b);
}

/* Uppercase copy into fixed buffer; returns length or 0 if invalid/too long */
static size_t navdb_copy_upper_id(char *dst, size_t dst_cap, const char *src)
{
    size_t i;

    if (dst == NULL || dst_cap < 2 || src == NULL || src[0] == '\0') {
        return 0;
    }
    i = 0;
    while (src[i] != '\0') {
        if (i + 1 >= dst_cap) {
            return 0;
        }
        dst[i] = (char)toupper((unsigned char)src[i]);
        i++;
    }
    dst[i] = '\0';
    return i;
}

/* Insert one prefix anchor into cat_idx (optional) and global_idx (optional) */
static int navdb_insert_anchor(multimap *cat_idx,
                               multimap *global_idx,
                               const char *key,
                               size_t key_len,
                               unsigned int kind,
                               const parray *list,
                               size_t start_index,
                               size_t count,
                               size_t file_offset)
{
    navdb_prefix_anchor anchor;

    anchor.list        = list;
    anchor.start_index = start_index;
    anchor.count       = count;
    anchor.file_offset = file_offset;
    anchor.kind        = kind;

    if (cat_idx != NULL) {
        if (mmap_insert_copy(cat_idx, key, key_len + 1,
                             &anchor, sizeof(anchor)) == NULL) {
            return NAVDB_ERR_NOMEM;
        }
    }
    if (global_idx != NULL) {
        if (mmap_insert_copy(global_idx, key, key_len + 1,
                             &anchor, sizeof(anchor)) == NULL) {
            return NAVDB_ERR_NOMEM;
        }
    }
    return NAVDB_OK;
}

/* Binary search inside [lo, hi) for first node with id >= key_up */
static size_t navdb_slice_lower_bound(const parray *list,
                                      size_t lo,
                                      size_t hi,
                                      const char *key_up)
{
    size_t mid;
    const navdb_node *node;

    while (lo < hi) {
        mid  = lo + ((hi - lo) >> 1);
        node = (const navdb_node *)parray_get(list, mid);
        if (node != NULL && strcmp(node->id, key_up) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

/* O(1) internal edge unlinking preserving all digraph invariants */
static void navdb_unlink_edge(digraph *g, dg_edge *e)
{
    dg_vertex *from;
    dg_vertex *to;

    from = e->from;
    to   = e->to;

    if (from != NULL) {
        if (e->prev_out != NULL) {
            e->prev_out->next_out = e->next_out;
        } else {
            from->out_head = e->next_out;
        }
        if (e->next_out != NULL) {
            e->next_out->prev_out = e->prev_out;
        } else {
            from->out_tail = e->prev_out;
        }
        if (from->out_degree > 0) {
            from->out_degree--;
        }
    }

    if (to != NULL) {
        if (e->prev_in != NULL) {
            e->prev_in->next_in = e->next_in;
        } else {
            to->in_head = e->next_in;
        }
        if (e->next_in != NULL) {
            e->next_in->prev_in = e->prev_in;
        } else {
            to->in_tail = e->prev_in;
        }
        if (to->in_degree > 0) {
            to->in_degree--;
        }
    }

    e->from     = NULL;
    e->to       = NULL;
    e->prev_out = NULL;
    e->next_out = NULL;
    e->prev_in  = NULL;
    e->next_in  = NULL;

    if (g->e_count > 0) {
        g->e_count--;
    }
}

static int navdb_collect_parray_cb(navdb_node *node, void *user_ctx)
{
    parray *arr;

    arr = (parray *)user_ctx;
    if (parray_add(arr, node, NULL) != PARRAY_OK) {
        return 1;
    }
    return 0;
}

static int navdb_nearest_cb(navdb_node *node, void *user_ctx)
{
    navdb_nearest_ctx *ctx;
    double dist;

    ctx  = (navdb_nearest_ctx *)user_ctx;
    dist = e6b_gcdist(ctx->ref_lat, ctx->ref_lon, node->lat, node->lon, NULL);
    if (dist < 0.0) {
        return 0;
    }
    if (!ctx->found || dist < ctx->best_dist) {
        ctx->best_dist = dist;
        ctx->best_node = node;
        ctx->found     = 1;
    }
    return 0;
}

digraph EXPORT *navdb_get_graph(void)
{
    if (g_navdb_graph == NULL) {
        g_navdb_graph = dg_init(navdb_graph_vertex_cmp);
    }
    return g_navdb_graph;
}

multimap EXPORT *navdb_index_create(void)
{
    return mmap_init(navdb_mm_key_cmp, NULL, NULL);
}

multimap EXPORT *navdb_get_global_index(void)
{
    if (g_navdb_global_index == NULL) {
        g_navdb_global_index = navdb_index_create();
    }
    return g_navdb_global_index;
}

const navdb_prefix_anchor EXPORT *navdb_mm_val_anchor(const void *mm_val)
{
    if (mm_val == NULL) {
        return NULL;
    }
    return (const navdb_prefix_anchor *)mm_val;
}

size_t EXPORT navdb_global_node_count(void)
{
    if (g_navdb_graph == NULL) {
        return 0;
    }
    return dg_vertex_count(g_navdb_graph);
}

size_t EXPORT navdb_global_key_count(void)
{
    if (g_navdb_global_index == NULL) {
        return 0;
    }
    return mmap_key_count(g_navdb_global_index);
}

size_t EXPORT navdb_global_anchor_count(void)
{
    if (g_navdb_global_index == NULL) {
        return 0;
    }
    return mmap_count(g_navdb_global_index);
}

navdb_node EXPORT *navdb_graph_add_node(unsigned int kind,
                                        const char *id,
                                        double lat,
                                        double lon,
                                        size_t file_offset,
                                        size_t line_len)
{
    digraph *g;
    navdb_node *node;
    char id_up[NAVDB_ID_MAX];
    size_t id_len;

    id_len = navdb_copy_upper_id(id_up, sizeof(id_up), id);
    if (id_len == 0) {
        return NULL;
    }

    g = navdb_get_graph();
    if (g == NULL) {
        return NULL;
    }

    node = (navdb_node *)dg_newvertex(sizeof(navdb_node));
    if (node == NULL) {
        return NULL;
    }

    node->lat         = lat;
    node->lon         = lon;
    node->file_offset = file_offset;
    node->line_len    = line_len;
    node->kind        = kind;
    memcpy(node->id, id_up, id_len + 1);

    if (dg_add_vertex(g, node) == NULL) {
        dg_freevertex(node);
        return NULL;
    }

    return node;
}

int EXPORT navdb_index_build_prefixes(multimap *cat_idx,
                                      unsigned int kind,
                                      const parray *sorted_list,
                                      int register_global)
{
    multimap *global_idx;
    size_t n;
    size_t i;
    char cur1;
    size_t start1;
    size_t off1;
    char cur2_0;
    char cur2_1;
    size_t start2;
    size_t off2;
    int have2;
    char key1[2];
    char key2[3];
    const navdb_node *node;
    char c0;
    char c1;
    int rc;

    if (sorted_list == NULL || kind == NAVDB_KIND_NONE) {
        return NAVDB_ERR_INVALID;
    }

    if (cat_idx != NULL) {
        mmap_clear(cat_idx);
    }

    global_idx = NULL;
    if (register_global) {
        global_idx = navdb_get_global_index();
        if (global_idx == NULL) {
            return NAVDB_ERR_NOMEM;
        }
        (void)navdb_global_unregister_kind(kind);
    }

    n = parray_count(sorted_list);
    if (n == 0) {
        return NAVDB_OK;
    }

    cur1   = '\0';
    start1 = 0;
    off1   = 0;
    cur2_0 = '\0';
    cur2_1 = '\0';
    start2 = 0;
    off2   = 0;
    have2  = 0;

    for (i = 0; i < n; i++) {
        node = (const navdb_node *)parray_get(sorted_list, i);
        if (node == NULL || node->id[0] == '\0') {
            continue;
        }
        c0 = node->id[0];
        c1 = node->id[1];

        if (c0 != cur1) {
            if (cur1 != '\0') {
                key1[0] = cur1;
                key1[1] = '\0';
                rc = navdb_insert_anchor(cat_idx, global_idx, key1, 1,
                                         kind, sorted_list, start1, i - start1, off1);
                if (rc != NAVDB_OK) {
                    return rc;
                }
            }
            if (have2) {
                key2[0] = cur2_0;
                key2[1] = cur2_1;
                key2[2] = '\0';
                rc = navdb_insert_anchor(cat_idx, global_idx, key2, 2,
                                         kind, sorted_list, start2, i - start2, off2);
                if (rc != NAVDB_OK) {
                    return rc;
                }
                have2 = 0;
            }

            cur1   = c0;
            start1 = i;
            off1   = node->file_offset;

            if (c1 != '\0') {
                cur2_0 = c0;
                cur2_1 = c1;
                start2 = i;
                off2   = node->file_offset;
                have2  = 1;
            }
        } else if (c1 != '\0') {
            if (!have2) {
                cur2_0 = c0;
                cur2_1 = c1;
                start2 = i;
                off2   = node->file_offset;
                have2  = 1;
            } else if (c1 != cur2_1) {
                key2[0] = cur2_0;
                key2[1] = cur2_1;
                key2[2] = '\0';
                rc = navdb_insert_anchor(cat_idx, global_idx, key2, 2,
                                         kind, sorted_list, start2, i - start2, off2);
                if (rc != NAVDB_OK) {
                    return rc;
                }
                cur2_0 = c0;
                cur2_1 = c1;
                start2 = i;
                off2   = node->file_offset;
            }
        }
    }

    if (have2) {
        key2[0] = cur2_0;
        key2[1] = cur2_1;
        key2[2] = '\0';
        rc = navdb_insert_anchor(cat_idx, global_idx, key2, 2,
                                 kind, sorted_list, start2, n - start2, off2);
        if (rc != NAVDB_OK) {
            return rc;
        }
    }
    if (cur1 != '\0') {
        key1[0] = cur1;
        key1[1] = '\0';
        rc = navdb_insert_anchor(cat_idx, global_idx, key1, 1,
                                 kind, sorted_list, start1, n - start1, off1);
        if (rc != NAVDB_OK) {
            return rc;
        }
    }

    return NAVDB_OK;
}

size_t EXPORT navdb_global_unregister_kind(unsigned int kind_mask)
{
    void *k;
    void *next_k;
    void *v;
    void *next_v;
    const navdb_prefix_anchor *anchor;
    size_t removed;

    if (g_navdb_global_index == NULL || kind_mask == NAVDB_KIND_NONE) {
        return 0;
    }

    if (kind_mask == NAVDB_KIND_ALL) {
        removed = mmap_count(g_navdb_global_index);
        mmap_clear(g_navdb_global_index);
        return removed;
    }

    removed = 0;
    k = mmap_getfirst(g_navdb_global_index);
    while (k != NULL) {
        next_k = mmap_getnext(k);
        v = mmap_getfirstchild(k);
        while (v != NULL) {
            next_v = mmap_getnextchild(v);
            anchor = (const navdb_prefix_anchor *)v;
            if ((anchor->kind & kind_mask) != 0) {
                (void)mmap_erase_val(g_navdb_global_index, v);
                removed++;
            }
            v = next_v;
        }
        k = next_k;
    }

    return removed;
}

size_t EXPORT navdb_graph_remove_kind(unsigned int kind_mask)
{
    dg_vertex *v;
    dg_vertex *next_v;
    dg_edge *e;
    dg_edge *next_e;
    navdb_node *node;
    size_t removed;
    size_t idx;

    if (kind_mask == NAVDB_KIND_NONE) {
        return 0;
    }

    (void)navdb_global_unregister_kind(kind_mask);

    if (g_navdb_graph == NULL) {
        return 0;
    }

    /* Fast path when removing every vertex in the graph */
    if (kind_mask == NAVDB_KIND_ALL) {
        removed = dg_vertex_count(g_navdb_graph);
        dg_clear(g_navdb_graph, dg_freevertex_cb, dg_freeedge_cb);
        return removed;
    }

    removed = 0;
    v = g_navdb_graph->v_head;
    while (v != NULL) {
        next_v = v->next;
        node = (navdb_node *)DG_V_USERSPACE(v);
        if ((node->kind & kind_mask) != 0) {
            /* Unlink and free outgoing edges (also removes self-loops from in_head) */
            e = v->out_head;
            while (e != NULL) {
                next_e = e->next_out;
                navdb_unlink_edge(g_navdb_graph, e);
                dg_freeedge(DG_E_USERSPACE(e));
                e = next_e;
            }

            /* Unlink and free remaining incoming edges */
            e = v->in_head;
            while (e != NULL) {
                next_e = e->next_in;
                navdb_unlink_edge(g_navdb_graph, e);
                dg_freeedge(DG_E_USERSPACE(e));
                e = next_e;
            }

            /* Unlink vertex header from graph doubly-linked vertex list */
            if (v->prev != NULL) {
                v->prev->next = v->next;
            } else {
                g_navdb_graph->v_head = v->next;
            }
            if (v->next != NULL) {
                v->next->prev = v->prev;
            } else {
                g_navdb_graph->v_tail = v->prev;
            }
            if (g_navdb_graph->v_count > 0) {
                g_navdb_graph->v_count--;
            }

            dg_freevertex(node);
            removed++;
        }
        v = next_v;
    }

    /* Restore contiguous dense indices in a single O(V) pass */
    if (removed > 0) {
        idx = 0;
        for (v = g_navdb_graph->v_head; v != NULL; v = v->next) {
            v->index = idx++;
        }
    }

    return removed;
}

void EXPORT *navdb_graph_add_edge_fast(navdb_node *from_node,
                                       navdb_node *to_node,
                                       double weight,
                                       void *edata)
{
    digraph *g;
    dg_vertex *from;
    dg_vertex *to;
    dg_edge *e;

    g = g_navdb_graph;
    if (g == NULL || from_node == NULL || to_node == NULL ||
        edata == NULL || !(weight >= 0.0)) {
        return NULL;
    }

    from = DG_V_HEADER(from_node);
    to   = DG_V_HEADER(to_node);
    e    = DG_E_HEADER(edata);

    if (e->from != NULL || e->to != NULL ||
        e->prev_out != NULL || e->next_out != NULL ||
        e->prev_in != NULL || e->next_in != NULL) {
        return NULL;
    }

    e->from   = from;
    e->to     = to;
    e->weight = weight;

    e->prev_out = from->out_tail;
    e->next_out = NULL;
    if (from->out_tail != NULL) {
        from->out_tail->next_out = e;
    } else {
        from->out_head = e;
    }
    from->out_tail = e;
    from->out_degree++;

    e->prev_in = to->in_tail;
    e->next_in = NULL;
    if (to->in_tail != NULL) {
        to->in_tail->next_in = e;
    } else {
        to->in_head = e;
    }
    to->in_tail = e;
    to->in_degree++;

    g->e_count++;
    return edata;
}

size_t EXPORT navdb_graph_clear_edges(void)
{
    dg_vertex *v;
    dg_edge *e;
    dg_edge *next_e;
    size_t removed;

    if (g_navdb_graph == NULL) {
        return 0;
    }

    removed = 0;
    for (v = g_navdb_graph->v_head; v != NULL; v = v->next) {
        e = v->out_head;
        while (e != NULL) {
            next_e = e->next_out;
            dg_freeedge(DG_E_USERSPACE(e));
            removed++;
            e = next_e;
        }
        v->out_head   = NULL;
        v->out_tail   = NULL;
        v->out_degree = 0;
        v->in_head    = NULL;
        v->in_tail    = NULL;
        v->in_degree  = 0;
    }
    g_navdb_graph->e_count = 0;
    return removed;
}

size_t EXPORT navdb_index_find(const multimap *idx,
                               const char *id,
                               int exact_match,
                               unsigned int kind_mask,
                               navdb_visit_fn visit,
                               void *user_ctx)
{
    char key_up[NAVDB_ID_MAX];
    char pfx[3];
    size_t key_len;
    void *k;
    void *v;
    const navdb_prefix_anchor *a;
    size_t start;
    size_t end;
    size_t list_len;
    size_t i;
    navdb_node *node;
    size_t matched;

    if (idx == NULL || kind_mask == NAVDB_KIND_NONE) {
        return 0;
    }

    key_len = navdb_copy_upper_id(key_up, sizeof(key_up), id);
    if (key_len == 0) {
        return 0;
    }

    /* Build 1-char or 2-char lookup key */
    pfx[0] = key_up[0];
    if (key_len >= 2) {
        pfx[1] = key_up[1];
        pfx[2] = '\0';
    } else {
        pfx[1] = '\0';
    }

    k = mmap_find(idx, pfx);
    if (k == NULL) {
        return 0;
    }

    matched = 0;
    for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
        a = (const navdb_prefix_anchor *)v;
        if (a->list == NULL || (a->kind & kind_mask) == 0 || a->count == 0) {
            continue;
        }

        list_len = parray_count(a->list);
        if (a->start_index >= list_len) {
            continue;
        }
        end = a->start_index + a->count;
        if (end > list_len) {
            end = list_len;
        }

        /*
         * Fast path: 1- or 2-char prefix query ("A" or "AB") with exact_match==0.
         * Every entry in [a->start_index, end) is already guaranteed to match.
         */
        if (!exact_match && key_len <= 2) {
            if (visit == NULL) {
                matched += (end - a->start_index);
                continue;
            }
            for (i = a->start_index; i < end; i++) {
                node = (navdb_node *)parray_get(a->list, i);
                if (node == NULL) {
                    continue;
                }
                matched++;
                if (visit(node, user_ctx) != 0) {
                    return matched;
                }
            }
            continue;
        }

        /* Exact match or 3+ char prefix: binary-search to first candidate in slice */
        start = navdb_slice_lower_bound(a->list, a->start_index, end, key_up);
        for (i = start; i < end; i++) {
            node = (navdb_node *)parray_get(a->list, i);
            if (node == NULL) {
                continue;
            }
            if (exact_match) {
                if (strcmp(node->id, key_up) != 0) {
                    break;
                }
            } else {
                if (strncmp(node->id, key_up, key_len) != 0) {
                    break;
                }
            }
            matched++;
            if (visit != NULL && visit(node, user_ctx) != 0) {
                return matched;
            }
        }
    }

    return matched;
}

size_t EXPORT navdb_index_search(const multimap *idx,
                                 const char *id,
                                 int exact_match,
                                 unsigned int kind_mask,
                                 parray *out_nodes)
{
    if (out_nodes == NULL) {
        return 0;
    }
    parray_clear(out_nodes, NULL);
    if (idx == NULL) {
        return 0;
    }
    return navdb_index_find(idx, id, exact_match, kind_mask,
                            navdb_collect_parray_cb, out_nodes);
}

navdb_node EXPORT *navdb_index_find_nearest(const multimap *idx,
                                            const char *id,
                                            double lat,
                                            double lon,
                                            int exact_match,
                                            unsigned int kind_mask,
                                            double *out_dist_m)
{
    navdb_nearest_ctx ctx;

    if (idx == NULL) {
        return NULL;
    }
    ctx.ref_lat   = lat;
    ctx.ref_lon   = lon;
    ctx.best_dist = DBL_MAX;
    ctx.best_node = NULL;
    ctx.found     = 0;

    (void)navdb_index_find(idx, id, exact_match, kind_mask,
                           navdb_nearest_cb, &ctx);

    if (ctx.found && out_dist_m != NULL) {
        *out_dist_m = ctx.best_dist;
    }
    return ctx.best_node;
}

size_t EXPORT navdb_global_find(const char *id,
                                int exact_match,
                                unsigned int kind_mask,
                                navdb_visit_fn visit,
                                void *user_ctx)
{
    return navdb_index_find(g_navdb_global_index, id, exact_match,
                            kind_mask, visit, user_ctx);
}

size_t EXPORT navdb_global_search(const char *id,
                                  int exact_match,
                                  unsigned int kind_mask,
                                  parray *out_nodes)
{
    return navdb_index_search(g_navdb_global_index, id, exact_match,
                              kind_mask, out_nodes);
}

navdb_node EXPORT *navdb_global_find_nearest(const char *id,
                                             double lat,
                                             double lon,
                                             int exact_match,
                                             unsigned int kind_mask,
                                             double *out_dist_m)
{
    return navdb_index_find_nearest(g_navdb_global_index, id, lat, lon,
                                    exact_match, kind_mask, out_dist_m);
}

void EXPORT navdb_set_node_added_cb(navdb_node_added_cb cb, void *user_ctx)
{
    g_node_added_cb  = cb;
    g_node_added_ctx = (cb != NULL) ? user_ctx : NULL;
}

navdb_node_added_cb EXPORT navdb_get_node_added_cb(void **out_user_ctx)
{
    if (out_user_ctx != NULL) {
        *out_user_ctx = g_node_added_ctx;
    }
    return g_node_added_cb;
}

void EXPORT navdb_notify_node_added(void *node)
{
    if (g_node_added_cb != NULL && node != NULL) {
        g_node_added_cb(node, g_node_added_ctx);
    }
}

void EXPORT navdb_set_edge_added_cb(navdb_edge_added_cb cb, void *user_ctx)
{
    g_edge_added_cb  = cb;
    g_edge_added_ctx = (cb != NULL) ? user_ctx : NULL;
}

navdb_edge_added_cb EXPORT navdb_get_edge_added_cb(void **out_user_ctx)
{
    if (out_user_ctx != NULL) {
        *out_user_ctx = g_edge_added_ctx;
    }
    return g_edge_added_cb;
}

void EXPORT navdb_notify_edge_added(void *edge, void *from_node, void *to_node)
{
    if (g_edge_added_cb != NULL && edge != NULL) {
        g_edge_added_cb(edge, from_node, to_node, g_edge_added_ctx);
    }
}

int EXPORT navdb_parse_double_c(const char *str, size_t len, double *out_val)
{
    size_t i;
    int neg;
    int has_digits;
    double val;
    double scale;
    int exp_neg;
    int exp_val;
    int exp_digits;
    double pow10;

    if (str == NULL || out_val == NULL || len == 0) {
        return -1;
    }

    i          = 0;
    neg        = 0;
    has_digits = 0;
    val        = 0.0;

    if (str[i] == '-') {
        neg = 1;
        i++;
    } else if (str[i] == '+') {
        i++;
    }

    while (i < len && str[i] >= '0' && str[i] <= '9') {
        val = val * 10.0 + (double)(str[i] - '0');
        has_digits = 1;
        i++;
    }

    if (i < len && str[i] == '.') {
        i++;
        scale = 0.1;
        while (i < len && str[i] >= '0' && str[i] <= '9') {
            val += (double)(str[i] - '0') * scale;
            scale *= 0.1;
            has_digits = 1;
            i++;
        }
    }

    if (!has_digits) {
        return -1;
    }

    if (i < len && (str[i] == 'e' || str[i] == 'E')) {
        i++;
        exp_neg    = 0;
        exp_val    = 0;
        exp_digits = 0;
        if (i < len && str[i] == '-') {
            exp_neg = 1;
            i++;
        } else if (i < len && str[i] == '+') {
            i++;
        }
        while (i < len && str[i] >= '0' && str[i] <= '9') {
            if (exp_val < 1000) {
                exp_val = exp_val * 10 + (int)(str[i] - '0');
            }
            exp_digits = 1;
            i++;
        }
        if (!exp_digits || exp_val > 308) {
            return -1;
        }
        pow10 = 1.0;
        while (exp_val > 0) {
            pow10 *= 10.0;
            exp_val--;
        }
        if (exp_neg) {
            val /= pow10;
        } else {
            val *= pow10;
        }
    }

    if (i != len) {
        return -1;
    }
    if (neg) {
        val = -val;
    }
    if (!(val >= -DBL_MAX && val <= DBL_MAX)) {
        return -1;
    }

    *out_val = val;
    return 0;
}

void EXPORT navdb_core_shutdown(void)
{
    g_node_added_cb  = NULL;
    g_node_added_ctx = NULL;
    g_edge_added_cb  = NULL;
    g_edge_added_ctx = NULL;
    if (g_navdb_global_index != NULL) {
        mmap_kill(g_navdb_global_index);
        g_navdb_global_index = NULL;
    }
    if (g_navdb_graph != NULL) {
        dg_kill(g_navdb_graph, dg_freevertex_cb, dg_freeedge_cb);
        g_navdb_graph = NULL;
    }
}
