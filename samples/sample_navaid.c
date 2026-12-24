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
 * @file sample_navaid.c
 * @brief Standalone memory-mapped (@c dg_filemap) VOR & NDB database, global
 *        @c multimap indexer, GUI array binding, @c digraph/TSP routing, and
 *        runtime reload verification suite.
 */

#include "libnavdb.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct gui_map_item {
    double      screen_lat;
    double      screen_lon;
    navdb_node *data;
} gui_map_item;

typedef struct gui_planner_state {
    gui_map_item first_vor;
    gui_map_item first_ndb;
    size_t       vor_count;
    size_t       ndb_count;
    int          first_vor_set;
    int          first_ndb_set;
} gui_planner_state;

static void gui_on_node_added(void *node, void *user_ctx)
{
    navdb_node *n;
    gui_planner_state *gui;

    n   = (navdb_node *)node;
    gui = (gui_planner_state *)user_ctx;
    if (n == NULL || gui == NULL) {
        return;
    }
    if (n->kind == NAVDB_KIND_VOR) {
        if (!gui->first_vor_set) {
            gui->first_vor.screen_lat = n->lat;
            gui->first_vor.screen_lon = n->lon;
            gui->first_vor.data       = n;
            gui->first_vor_set        = 1;
        }
        gui->vor_count++;
    } else if (n->kind == NAVDB_KIND_NDB) {
        if (!gui->first_ndb_set) {
            gui->first_ndb.screen_lat = n->lat;
            gui->first_ndb.screen_lon = n->lon;
            gui->first_ndb.data       = n;
            gui->first_ndb_set        = 1;
        }
        gui->ndb_count++;
    }
}

static int file_exists(const char *path)
{
    FILE *fp;

    fp = fopen(path, "rb");
    if (fp == NULL) {
        return 0;
    }
    fclose(fp);
    return 1;
}

static int write_temp_navs_file(const char *path)
{
    static const char * const rows[] = {
        ";AIRAC Cycle : 2612 (26/NOV/2026 - 24/DEC/2026) - Ver.1\r\n",
        "1L        FORT_MACKAY/FIREBAG                     57.280661    -110.972233   NDB 400.00 CAN\r\n",
        "6G        RED_DEER                                52.181186    -113.882658   VOR 113.80 CAN\r\n",
        "AA        AUCKLAND                                -37.004639   174.813639    VOR 114.80 SPA\r\n",
        "AA        ANAA                                    -17.356389   -145.509111   NDB 332.50 SPA\r\n",
        "ABA       ALBANY                                  -34.952167   117.810528    NDB 240.00 SPA\r\n",
        "ABA       ALBANY                                  -34.949956   117.809867    VOR 109.70 SPA\r\n",
        "ABA       ARUBA                                   12.505667    -69.943111    VOR 112.50 LAM\r\n",
        "ABB       ABBEVILLE                               50.135139    1.854694      VOR 108.45 EUR\r\n",
        "ABQ       ALBUQUERQUE                             35.043794    -106.816311   VOR 113.20 USA\r\n",
        "ACK       NANTUCKET                               41.281875    -70.026703    VOR 116.20 USA\r\n"
    };
    FILE *fp;
    size_t i;

    fp = fopen(path, "wb");
    if (fp == NULL) {
        return -1;
    }
    for (i = 0; i < (sizeof(rows) / sizeof(rows[0])); i++) {
        fputs(rows[i], fp);
    }
    fclose(fp);
    return 0;
}

static int add_gc_edge(digraph *g, navdb_node *a, navdb_node *b)
{
    double dist_nm;
    double *edge_dist;

    dist_nm = E6B_M_TO_NM(e6b_gcdist(a->lat, a->lon, b->lat, b->lon, NULL));
    edge_dist = (double *)dg_newedge(sizeof(double));
    if (edge_dist == NULL) {
        return -1;
    }
    *edge_dist = dist_nm;
    if (dg_add_edge(g, a, b, dist_nm, edge_dist) == NULL) {
        dg_freeedge(edge_dist);
        return -1;
    }
    return 0;
}

static int count_visit_cb(navdb_node *node, void *user_ctx)
{
    size_t *counter;

    (void)node;
    counter = (size_t *)user_ctx;
    (*counter)++;
    return 0;
}

static int navaid_test(int argc, char *argv[])
{
    const char *default_path = "../navdata/navs.txt";
    const char *temp_path    = "_sample_navs_tmp.txt";
    const char *load_path;
    int using_temp;
    int using_real;
    int rc;
    dg_dt_u64 t0_us;
    dg_dt_u64 dt_us;
    parray *hits;
    size_t i;
    size_t n;
    size_t cb_hits;
    navdb_node *node;
    navdb_node *near_albany;
    navdb_node *near_aruba;
    navdb_navaid rec;
    double dist_m;
    gui_planner_state gui;
    digraph *g;
    navdb_node *v1;
    navdb_node *v2;
    navdb_node *v3;
    void *stops[3];
    dg_path sp;
    dg_tsp_result tsp;
    navdb_node *apt_node;
    parray *apt_list;
    wchar_t wide_path[512];
    size_t path_len;

    const char *mem_reload_data =
        ";Synthetic reload dataset\n"
        "BKK       BANGKOK                                 13.893500    100.596167    VOR 117.70 PAC\n"
        "SRT       SURAT_THANI                             9.131944     99.135556     VOR 110.60 PAC\n"
        "BK        BANGKOK_NDB                             13.913000    100.607000    NDB 293.00 PAC\n";

    printf("=== %s v%s - VOR & NDB + Global Indexer + Digraph Suite ===\n",
           libnavdb_getname(NULL), libnavdb_getversion(NULL));

    using_temp = 0;
    using_real = 0;
    if (argc >= 2 && argv[1] != NULL && argv[1][0] != '\0') {
        load_path = argv[1];
    } else if (file_exists(default_path)) {
        load_path  = default_path;
        using_real = 1;
    } else {
        if (write_temp_navs_file(temp_path) != 0) {
            fprintf(stderr, "[FAIL] Could not create temporary navs fixture\n");
            return -1;
        }
        load_path  = temp_path;
        using_temp = 1;
    }

    /* 1. Load & memory-map navs.txt via dg_filemap + single-pass GUI callback */
    printf("\n[1] Loading & indexing %s via dg_filemap (with on_node_added_cb):\n", load_path);
    memset(&gui, 0, sizeof(gui));
    t0_us = dg_dt_tick_us64();
    rc = navdb_nav_load_from_file(load_path, gui_on_node_added, &gui);
    dt_us = dg_dt_tick_us64() - t0_us;
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] navdb_nav_load_from_file(\"%s\") returned %d\n",
                load_path, rc);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    printf("  [OK] Indexed in %.3f ms (filemap open=%d, size=%lu bytes)\n",
           (double)dt_us / 1000.0,
           navdb_nav_is_loaded(),
           (unsigned long)dg_msize(navdb_nav_get_filemap()));
    printf("  [OK] VOR=%lu  NDB=%lu  Total=%lu  GraphV=%lu  GlobalNodes=%lu\n",
           (unsigned long)navdb_vor_count(),
           (unsigned long)navdb_ndb_count(),
           (unsigned long)navdb_nav_count(),
           (unsigned long)dg_vertex_count(navdb_get_graph()),
           (unsigned long)navdb_global_node_count());
    printf("  [OK] Compact 1-/2-char multimap keys: VOR=%lu  NDB=%lu  Global=%lu (anchors=%lu)\n",
           (unsigned long)mmap_key_count(navdb_vor_get_index()),
           (unsigned long)mmap_key_count(navdb_ndb_get_index()),
           (unsigned long)navdb_global_key_count(),
           (unsigned long)navdb_global_anchor_count());

    if (!navdb_nav_is_loaded() || navdb_nav_get_filemap() == NULL) {
        fprintf(stderr, "[FAIL] dg_filemap must remain open after load\n");
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    if (navdb_nav_count() != dg_vertex_count(navdb_get_graph()) ||
        navdb_nav_count() != navdb_global_node_count() ||
        navdb_global_key_count() > 1332) {
        fprintf(stderr, "[FAIL] Graph / prefix-index counts invalid\n");
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    if (using_real) {
        if (navdb_vor_count() != 4881 || navdb_ndb_count() != 3036) {
            fprintf(stderr, "[FAIL] Unexpected AIRAC 2612 navs.txt counts\n");
            return -1;
        }
    }

    /* 2. Per-category VOR / NDB multimap searches + global search + O(1) decode */
    hits = parray_init_pooled(NULL, PARRAY_DUP_ACCEPT);
    if (hits == NULL) {
        fprintf(stderr, "[FAIL] parray_init_pooled failed\n");
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }

    printf("\n[2] Instant 1-char, 2-char, and exact searches (VOR, NDB, global):\n");
    t0_us = dg_dt_tick_us64();
    n = navdb_global_search("A", 0, NAVDB_KIND_ALL, hits);
    dt_us = dg_dt_tick_us64() - t0_us;
    printf("  [OK] Prefix 'A' (all starting with A) -> %lu hits in %.3f ms\n",
           (unsigned long)n, (double)dt_us / 1000.0);
    if (n == 0) {
        fprintf(stderr, "[FAIL] Expected >0 matches for prefix 'A'\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    if (using_real) {
        n = navdb_ndb_search("A", 1, hits);
        printf("  [OK] NDB exact 'A'      -> %lu hits\n", (unsigned long)n);
        if (n != 14) {
            fprintf(stderr, "[FAIL] Expected 14 exact NDBs for 'A', got %lu\n",
                    (unsigned long)n);
            parray_kill(hits, NULL);
            return -1;
        }
    }

    n = navdb_vor_search("aba", 1, hits);
    printf("  [OK] VOR exact 'aba'    -> %lu hits\n", (unsigned long)n);
    if (n != 2) {
        fprintf(stderr, "[FAIL] Expected 2 VORs for 'ABA', got %lu\n", (unsigned long)n);
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }

    n = navdb_ndb_search("ABA", 1, hits);
    printf("  [OK] NDB exact 'ABA'    -> %lu hits\n", (unsigned long)n);
    if (n != 1) {
        fprintf(stderr, "[FAIL] Expected 1 NDB for 'ABA', got %lu\n", (unsigned long)n);
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }

    n = navdb_global_search("ABA", 1, NAVDB_KIND_ALL, hits);
    printf("  [OK] Global exact 'ABA' -> %lu hits (on-demand decode from dg_filemap):\n",
           (unsigned long)n);
    if (n != 3) {
        fprintf(stderr, "[FAIL] Expected 3 global hits for 'ABA', got %lu\n",
                (unsigned long)n);
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    for (i = 0; i < parray_count(hits); i++) {
        node = (navdb_node *)parray_get(hits, i);
        if (navdb_nav_read_record(node, &rec) != NAVDB_OK) {
            fprintf(stderr, "[FAIL] navdb_nav_read_record failed\n");
            parray_kill(hits, NULL);
            if (using_temp) {
                remove(temp_path);
            }
            return -1;
        }
        printf("       [%lu] %-4s %-3s %-24s lat=%10.6f lon=%11.6f freq=%6.2f reg=%s (off=%lu)\n",
               (unsigned long)i,
               rec.id,
               (rec.kind == NAVDB_KIND_VOR) ? "VOR" : "NDB",
               rec.name,
               rec.lat, rec.lon, rec.freq, rec.region,
               (unsigned long)node->file_offset);
    }

    cb_hits = 0;
    n = navdb_nav_find("AA", 0, NAVDB_KIND_VOR | NAVDB_KIND_NDB, count_visit_cb, &cb_hits);
    printf("  [OK] Prefix 'AA' (VOR|NDB callback) -> %lu hits\n", (unsigned long)cb_hits);
    if (n == 0 || n != cb_hits) {
        fprintf(stderr, "[FAIL] Prefix search mismatch\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }

    /* 3. Nearest station lookup via e6b_gcdist */
    printf("\n[3] Nearest-navaid lookup (e6b_gcdist):\n");
    dist_m = 0.0;
    near_albany = navdb_vor_find_nearest("ABA", -35.0, 117.8, 1, &dist_m);
    if (near_albany == NULL || navdb_nav_read_record(near_albany, &rec) != NAVDB_OK ||
        strcmp(rec.region, "SPA") != 0) {
        fprintf(stderr, "[FAIL] Nearest ABA VOR to Albany Australia failed\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    printf("  [OK] Nearest VOR 'ABA' to (-35.0, 117.8)  -> %s (%s) %.2f MHz [%.2f NM]\n",
           rec.name, rec.region, rec.freq, E6B_M_TO_NM(dist_m));

    near_aruba = navdb_global_find_nearest("ABA", 12.5, -70.0, 1, NAVDB_KIND_ALL, &dist_m);
    if (near_aruba == NULL || navdb_nav_read_record(near_aruba, &rec) != NAVDB_OK ||
        strcmp(rec.region, "LAM") != 0) {
        fprintf(stderr, "[FAIL] Nearest ABA global to Aruba failed\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    printf("  [OK] Nearest ALL 'ABA' to ( 12.5, -70.0)  -> %s (%s) %.2f MHz [%.2f NM]\n",
           rec.name, rec.region, rec.freq, E6B_M_TO_NM(dist_m));

    /* 4. Verify GUI array .data pointers populated during single-pass load callback */
    printf("\n[4] Single-pass GUI callback .data pointer binding:\n");
    if (gui.vor_count != navdb_vor_count() || gui.ndb_count != navdb_ndb_count() ||
        !gui.first_vor_set || !gui.first_ndb_set ||
        gui.first_vor.data != navdb_vor_at(0) || gui.first_ndb.data != navdb_ndb_at(0)) {
        fprintf(stderr, "[FAIL] GUI on_node_added_cb counts or pointers mismatch\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    if (navdb_nav_read_record(gui.first_vor.data, &rec) != NAVDB_OK) {
        fprintf(stderr, "[FAIL] GUI VOR record decode failed\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    printf("  [OK] Callback received VOR=%lu NDB=%lu directly during load\n",
           (unsigned long)gui.vor_count, (unsigned long)gui.ndb_count);
    printf("  [OK] GUI VOR[0]: id=%s name=%s freq=%.2f MHz @ (%.4f, %.4f)\n",
           rec.id, rec.name, rec.freq, gui.first_vor.screen_lat, gui.first_vor.screen_lon);
    if (navdb_nav_read_record(gui.first_ndb.data, &rec) != NAVDB_OK) {
        fprintf(stderr, "[FAIL] GUI NDB record decode failed\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    printf("  [OK] GUI NDB[0]: id=%s name=%s freq=%.2f kHz @ (%.4f, %.4f)\n",
           rec.id, rec.name, rec.freq, gui.first_ndb.screen_lat, gui.first_ndb.screen_lon);

    /* 5. Direct digraph shortest path & TSP on loaded VOR vertices */
    printf("\n[5] Direct digraph Dijkstra & TSP routing on live VOR vertices:\n");
    g  = navdb_get_graph();
    v1 = navdb_vor_find_nearest("6G", 52.0, -114.0, 1, NULL);
    v2 = navdb_vor_find_nearest("ABQ", 35.0, -106.8, 1, NULL);
    v3 = navdb_vor_find_nearest("ACK", 41.2, -70.0, 1, NULL);
    if (v1 == NULL || v2 == NULL || v3 == NULL) {
        fprintf(stderr, "[FAIL] Could not locate sample VORs 6G/ABQ/ACK\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    if (add_gc_edge(g, v1, v2) != 0 || add_gc_edge(g, v2, v3) != 0 ||
        add_gc_edge(g, v3, v1) != 0 || add_gc_edge(g, v1, v3) != 0 ||
        add_gc_edge(g, v3, v2) != 0 || add_gc_edge(g, v2, v1) != 0) {
        fprintf(stderr, "[FAIL] Failed to add airway edges to shared digraph\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    memset(&sp, 0, sizeof(sp));
    if (dg_shortest_path(g, v1, v3, &sp) != DG_OK) {
        fprintf(stderr, "[FAIL] dg_shortest_path failed\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    printf("  [OK] Dijkstra %s -> %s: %lu hops, total=%.1f NM\n",
           v1->id, v3->id, (unsigned long)sp.edge_count, sp.total_cost);
    dg_path_free(&sp);

    stops[0] = v1;
    stops[1] = v2;
    stops[2] = v3;
    memset(&tsp, 0, sizeof(tsp));
    if (dg_tsp_solve(g, stops, 3, DG_TSP_CLOSED, &tsp) != DG_OK) {
        fprintf(stderr, "[FAIL] dg_tsp_solve failed\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    printf("  [OK] TSP round-trip (%lu stops, exact=%d): total=%.1f NM\n",
           (unsigned long)tsp.stop_count, tsp.exact, tsp.total_cost);
    dg_tsp_free(&tsp);

    /* 6. Selective reload: preserve a non-VOR/NDB node (e.g. Airport) across navs reload */
    printf("\n[6] Wide-path reload & selective cross-category preservation:\n");
    apt_list = parray_init(NULL, PARRAY_DUP_ACCEPT);
    apt_node = navdb_graph_add_node(NAVDB_KIND_APT, "VTBS", 13.681108, 100.747283, 0, 0);
    if (apt_list == NULL || apt_node == NULL ||
        parray_add(apt_list, apt_node, NULL) != PARRAY_OK ||
        navdb_index_build_prefixes(NULL, NAVDB_KIND_APT, apt_list, 1) != NAVDB_OK) {
        fprintf(stderr, "[FAIL] Could not add test airport vertex\n");
        parray_kill(apt_list, NULL);
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }

    path_len = strlen(load_path);
    for (i = 0; i <= path_len; i++) {
        wide_path[i] = (wchar_t)(unsigned char)load_path[i];
    }
    /* Test global node-added hook during wide-path reload (passing NULL per-call cb) */
    memset(&gui, 0, sizeof(gui));
    navdb_set_node_added_cb(gui_on_node_added, &gui);
    t0_us = dg_dt_tick_us64();
    rc = navdb_nav_load_from_file_w(wide_path, NULL, NULL);
    dt_us = dg_dt_tick_us64() - t0_us;
    navdb_set_node_added_cb(NULL, NULL);
    if (using_temp) {
        remove(temp_path);
    }
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] navdb_nav_load_from_file_w returned %d\n", rc);
        parray_kill(apt_list, NULL);
        parray_kill(hits, NULL);
        return -1;
    }
    if (gui.vor_count != navdb_vor_count() || gui.ndb_count != navdb_ndb_count()) {
        fprintf(stderr, "[FAIL] Global node-added hook count mismatch on wide reload\n");
        parray_kill(apt_list, NULL);
        parray_kill(hits, NULL);
        return -1;
    }
    printf("  [OK] Wide-path reload completed in %.3f ms (GraphV=%lu, GlobalKeys=%lu, hook=%lu+%lu)\n",
           (double)dt_us / 1000.0,
           (unsigned long)dg_vertex_count(g),
           (unsigned long)navdb_global_key_count(),
           (unsigned long)gui.vor_count,
           (unsigned long)gui.ndb_count);
    if (navdb_global_find("VTBS", 1, NAVDB_KIND_ALL, NULL, NULL) != 1 ||
        dg_vertex_count(g) != navdb_nav_count() + 1) {
        fprintf(stderr, "[FAIL] Airport node was not preserved across navaid reload\n");
        parray_kill(apt_list, NULL);
        parray_kill(hits, NULL);
        return -1;
    }
    printf("  [OK] Preserved non-navaid node 'VTBS' across selective navs.txt reload\n");

    /* 7. Runtime reload with NULL callback (verify callback is NOT called when NULL) */
    printf("\n[7] Runtime reload with new dataset (unsorted input + NULL callback check):\n");
    memset(&gui, 0, sizeof(gui));
    rc = navdb_nav_load_from_mem(mem_reload_data, strlen(mem_reload_data), NULL, &gui);
    if (rc != NAVDB_OK || navdb_vor_count() != 2 || navdb_ndb_count() != 1 ||
        dg_vertex_count(g) != 4 || navdb_global_node_count() != 4 ||
        gui.vor_count != 0 || gui.ndb_count != 0) {
        fprintf(stderr, "[FAIL] Reload to new dataset failed (vor=%lu ndb=%lu gv=%lu)\n",
                (unsigned long)navdb_vor_count(),
                (unsigned long)navdb_ndb_count(),
                (unsigned long)dg_vertex_count(g));
        parray_kill(apt_list, NULL);
        parray_kill(hits, NULL);
        return -1;
    }
    n = navdb_global_search("B", 0, NAVDB_KIND_ALL, hits);
    printf("  [OK] Reloaded VOR=2, NDB=1 (+1 APT=4 total); global prefix 'B' -> %lu hits\n",
           (unsigned long)n);
    if (n != 2) {
        fprintf(stderr, "[FAIL] Expected 2 global matches for prefix 'B' (BK + BKK)\n");
        parray_kill(apt_list, NULL);
        parray_kill(hits, NULL);
        return -1;
    }
    node = navdb_vor_find_nearest("BKK", 13.7, 100.7, 1, NULL);
    if (node == NULL || navdb_nav_read_record(node, &rec) != NAVDB_OK ||
        strcmp(rec.name, "BANGKOK") != 0 || fabs(rec.freq - 117.70) > 1e-6) {
        fprintf(stderr, "[FAIL] Decoded reloaded BKK VOR mismatch\n");
        parray_kill(apt_list, NULL);
        parray_kill(hits, NULL);
        return -1;
    }
    printf("  [OK] Decoded reloaded VOR: %s (%s) %.2f MHz [%s]\n",
           rec.id, rec.name, rec.freq, rec.region);

    /* 8. Clean zero-leak shutdown */
    parray_kill(apt_list, NULL);
    parray_kill(hits, NULL);
    navdb_shutdown();
    navdb_shutdown();
    parray_pool_shutdown();
    sbuf_pool_shutdown();

    printf("\nAll VOR/NDB, global indexer, digraph & reload tests passed!\n");
    return 0;
}

#ifndef MODULE
int main(int argc, char *argv[])
{
    dg_alloc_init();
    return navaid_test(argc, argv);
}
#endif
