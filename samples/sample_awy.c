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
 * @file sample_awy.c
 * @brief Standalone memory-mapped (@c dg_filemap) Airways / ATS Routes
 *        (@c awys.txt), ICAO VOR->NDB->INT vertex resolution, ARINC 424
 *        directed graph edges, global IFR Dijkstra & TSP routing, and GUI
 *        callbacks test suite.
 */

#include "libnavdb.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct gui_awy_state {
    size_t edge_cb_count;
    size_t awy_cb_count;
    size_t fix_cb_count;
    const navdb_awy_edge *first_edge;
    const navdb_airway   *first_awy;
} gui_awy_state;

static void gui_on_edge_added(void *edge, void *from_node, void *to_node, void *user_ctx)
{
    gui_awy_state *gui;

    gui = (gui_awy_state *)user_ctx;
    if (gui == NULL || edge == NULL || from_node == NULL || to_node == NULL) {
        return;
    }
    if (gui->first_edge == NULL) {
        gui->first_edge = (const navdb_awy_edge *)edge;
    }
    gui->edge_cb_count++;
}

static void gui_on_node_added(void *node, void *user_ctx)
{
    navdb_node *n;
    gui_awy_state *gui;

    n   = (navdb_node *)node;
    gui = (gui_awy_state *)user_ctx;
    if (n == NULL || gui == NULL) {
        return;
    }
    if (n->kind == NAVDB_KIND_AWY) {
        if (gui->first_awy == NULL) {
            gui->first_awy = (const navdb_airway *)n;
        }
        gui->awy_cb_count++;
    } else if (n->kind == NAVDB_KIND_FIX) {
        gui->fix_cb_count++;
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

static int write_lines_file(const char *path, const char * const *rows, size_t count)
{
    FILE *fp;
    size_t i;

    fp = fopen(path, "wb");
    if (fp == NULL) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        fputs(rows[i], fp);
    }
    fclose(fp);
    return 0;
}

static int write_temp_fixtures(const char *navs_path,
                               const char *ints_path,
                               const char *awys_path)
{
    static const char * const navs_rows[] = {
        ";Synthetic navs.txt fixture\r\n",
        "ABA       ALBANY_VOR                              -34.949956   117.809867    VOR 109.70 SPA\r\n",
        "ABA       ALBANY_NDB                              -34.950100   117.809900    NDB 240.00 SPA\r\n",
        "BKK       BANGKOK                                 13.893528    100.596194    VOR 117.70 PAC\r\n",
        "KEC       KUSHIMOTO                               33.447742    135.794494    VOR 112.90 PAC\r\n",
        "UBL       UBON                                    15.245167    104.865889    VOR 112.70 PAC\r\n"
    };
    static const char * const ints_rows[] = {
        ";Synthetic ints.txt fixture\r\n",
        "PASAT     PASAT                                   14.957500    103.790556    PAC\r\n",
        "POTEV     POTEV                                   15.364597    105.368411    PAC\r\n",
        "ROBKA     ROBKA                                   14.178597    101.418875    PAC\r\n",
        "SANOT     SANOT                                   14.859444    103.430000    PAC\r\n",
        "SELKA     SELKA                                   14.338906    101.886314    PAC\r\n",
        "TOPER     TOPER                                   14.635556    102.760556    PAC\r\n",
        "VENPO     VENPO                                   15.112494    104.367272    PAC\r\n"
    };
    static const char * const awys_rows[] = {
        ";Synthetic awys.txt fixture\r\n",
        "A1      0001 KEC                 33.447742     135.794494    B    \r\n",
        "A1      0002 POTEV               15.364597     105.368411    B    \r\n",
        "A1      0003 UBL                 15.245167     104.865889    B   B\r\n",
        "A1      0004 VENPO               15.112494     104.367272    B   B\r\n",
        "A1      0005 PASAT               14.957500     103.790556    B   B\r\n",
        "A1      0006 SANOT               14.859444     103.430000    B   B\r\n",
        "A1      0007 TOPER               14.635556     102.760556    B   B\r\n",
        "A1      0008 SELKA               14.338906     101.886314    B   B\r\n",
        "A1      0009 ROBKA               14.178597     101.418875    B   B\r\n",
        "A1      0010 BKK                 13.893528     100.596194    B   B\r\n",
        "A248    0001 BKK                 13.893528     100.596194    H   F\r\n",
        "A248    0002 SYNTH1              14.500000     103.000000    H   F\r\n",
        "A248    0003 UBL                 15.245167     104.865889    H    \r\n",
        "R468    0001 UBL                 15.245167     104.865889    B    \r\n",
        "R468    0002 SYNTH1              14.500000     103.000000    B    \r\n",
        "R468    0003 BKK                 13.893528     100.596194    B    \r\n"
    };

    if (write_lines_file(navs_path, navs_rows,
                         sizeof(navs_rows) / sizeof(navs_rows[0])) != 0) {
        return -1;
    }
    if (write_lines_file(ints_path, ints_rows,
                         sizeof(ints_rows) / sizeof(ints_rows[0])) != 0) {
        remove(navs_path);
        return -1;
    }
    if (write_lines_file(awys_path, awys_rows,
                         sizeof(awys_rows) / sizeof(awys_rows[0])) != 0) {
        remove(navs_path);
        remove(ints_path);
        return -1;
    }
    return 0;
}

static int has_awy_edge_between(const navdb_node *from_n,
                                const navdb_node *to_n,
                                const char *awy_id)
{
    void *ep;
    const navdb_awy_edge *ae;

    if (from_n == NULL || to_n == NULL || awy_id == NULL) {
        return 0;
    }
    for (ep = dg_first_out(from_n); ep != NULL; ep = dg_next_out(ep)) {
        if (dg_edge_to(ep) == to_n) {
            ae = (const navdb_awy_edge *)ep;
            if (strcmp(ae->awy_id, awy_id) == 0) {
                return 1;
            }
        }
    }
    return 0;
}

static int awy_test(int argc, char *argv[])
{
    const char *default_navs = "../navdata/navs.txt";
    const char *default_ints = "../navdata/ints.txt";
    const char *default_awys = "../navdata/awys.txt";
    const char *tmp_navs     = "_sample_awy_navs.txt";
    const char *tmp_ints     = "_sample_awy_ints.txt";
    const char *tmp_awys     = "_sample_awy_awys.txt";
    const char *tmp_wide     = "_sample_awy_wide.txt";
    const char *navs_path;
    const char *ints_path;
    const char *awys_path;
    int using_real;
    int using_temp;
    int rc;
    dg_dt_u64 t0_us;
    dg_dt_u64 dt_us;
    gui_awy_state gui;
    parray *hits;
    parray *seg;
    size_t n;
    size_t i;
    size_t base_vcount;
    size_t path_len;
    navdb_node *resolved;
    navdb_node *bkk_vor;
    navdb_node *ubl_vor;
    navdb_node *venpo_int;
    navdb_node *potev_int;
    navdb_node *awy_a1;
    navdb_awy_wpt wpts[64];
    double dist_m;
    digraph *g;
    dg_path sp;
    dg_tsp_result tsp;
    void *tsp_stops[3];
    wchar_t wide_path[512];

    const char *mem_unsorted =
        ";Unsorted reload test with mixed directions\n"
        "Z99     0001 BKK                 13.893528     100.596194    H   F\n"
        "Z99     0002 UBL                 15.245167     104.865889    H    \n"
        "A5      0001 UBL                 15.245167     104.865889    L    \n"
        "A5      0002 BKK                 13.893528     100.596194    L    \n";

    static const char * const wide_rows[] = {
        ";Wide-path reload fixture\r\n",
        "W10     0001 BKK                 13.893528     100.596194    B    \r\n",
        "W10     0002 UBL                 15.245167     104.865889    B    \r\n"
    };

    printf("=== %s v%s - Airways / ATS Routes (awys.txt) Suite ===\n",
           libnavdb_getname(NULL), libnavdb_getversion(NULL));

    using_real = 0;
    using_temp = 0;
    if (argc >= 4) {
        navs_path = argv[1];
        ints_path = argv[2];
        awys_path = argv[3];
    } else if (file_exists(default_navs) &&
               file_exists(default_ints) &&
               file_exists(default_awys)) {
        navs_path  = default_navs;
        ints_path  = default_ints;
        awys_path  = default_awys;
        using_real = 1;
    } else {
        if (write_temp_fixtures(tmp_navs, tmp_ints, tmp_awys) != 0) {
            fprintf(stderr, "[FAIL] Could not create temporary fixtures\n");
            return -1;
        }
        navs_path  = tmp_navs;
        ints_path  = tmp_ints;
        awys_path  = tmp_awys;
        using_temp = 1;
    }

    /* 1. Load prerequisite VOR/NDB and Intersection databases */
    printf("\n[1] Loading prerequisite VOR/NDB (%s) and Intersections (%s):\n",
           navs_path, ints_path);
    t0_us = dg_dt_tick_us64();
    rc = navdb_nav_load_from_file(navs_path, NULL, NULL);
    if (rc == NAVDB_OK) {
        rc = navdb_int_load_from_file(ints_path, NULL, NULL);
    }
    dt_us = dg_dt_tick_us64() - t0_us;
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] Prerequisite navs/ints load failed (%d)\n", rc);
        if (using_temp) {
            remove(tmp_navs);
            remove(tmp_ints);
            remove(tmp_awys);
        }
        return -1;
    }
    base_vcount = navdb_global_node_count();
    printf("  [OK] Loaded VOR=%lu NDB=%lu INT=%lu (GraphV=%lu) in %.3f ms\n",
           (unsigned long)navdb_vor_count(),
           (unsigned long)navdb_ndb_count(),
           (unsigned long)navdb_int_count(),
           (unsigned long)base_vcount,
           (double)dt_us / 1000.0);

    /* 2. Load & link airways via dg_filemap with GUI edge + node callbacks */
    printf("\n[2] Loading & linking %s via dg_filemap (with edge + node callbacks):\n",
           awys_path);
    memset(&gui, 0, sizeof(gui));
    t0_us = dg_dt_tick_us64();
    rc = navdb_awy_load_from_file(awys_path, gui_on_edge_added, gui_on_node_added, &gui);
    dt_us = dg_dt_tick_us64() - t0_us;
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] navdb_awy_load_from_file(\"%s\") returned %d\n",
                awys_path, rc);
        if (using_temp) {
            remove(tmp_navs);
            remove(tmp_ints);
            remove(tmp_awys);
        }
        return -1;
    }

    g = navdb_get_graph();
    printf("  [OK] Indexed %lu airways, %lu directed edges (%lu GUI segments), %lu synthetic fixes in %.3f ms\n",
           (unsigned long)navdb_awy_count(),
           (unsigned long)navdb_awy_edge_count(),
           (unsigned long)gui.edge_cb_count,
           (unsigned long)navdb_awy_fix_count(),
           (double)dt_us / 1000.0);
    printf("  [OK] Compact 1-/2-char multimap keys: AWY=%lu  Global=%lu (anchors=%lu)\n",
           (unsigned long)mmap_key_count(navdb_awy_get_index()),
           (unsigned long)navdb_global_key_count(),
           (unsigned long)navdb_global_anchor_count());

    if (!navdb_awy_is_loaded() ||
        navdb_awy_edge_count() != dg_edge_count(g) ||
        gui.awy_cb_count != navdb_awy_count() ||
        gui.fix_cb_count != navdb_awy_fix_count() ||
        gui.edge_cb_count == 0 ||
        navdb_global_key_count() > 1332) {
        fprintf(stderr, "[FAIL] Airway counts, callbacks, or prefix key cap check failed\n");
        if (using_temp) {
            remove(tmp_navs);
            remove(tmp_ints);
            remove(tmp_awys);
        }
        return -1;
    }
    if (using_real && navdb_awy_count() != 9846) {
        fprintf(stderr, "[FAIL] Expected 9846 AIRAC 2612 airways, got %lu\n",
                (unsigned long)navdb_awy_count());
        return -1;
    }

    hits = parray_init_pooled(NULL, PARRAY_DUP_ACCEPT);
    seg  = parray_init_pooled(NULL, PARRAY_DUP_ACCEPT);
    if (hits == NULL || seg == NULL) {
        fprintf(stderr, "[FAIL] parray_init_pooled failed\n");
        parray_kill(hits, NULL);
        parray_kill(seg, NULL);
        if (using_temp) {
            remove(tmp_navs);
            remove(tmp_ints);
            remove(tmp_awys);
        }
        return -1;
    }

    /* 3. Verify strict ICAO precedence: VOR -> NDB -> INT */
    printf("\n[3] Verifying strict ICAO waypoint resolution (VOR -> NDB -> INT):\n");
    dist_m   = 0.0;
    resolved = navdb_awy_resolve_waypoint("ABA", -34.95, 117.81,
                                          NAVDB_AWY_MATCH_TOL_M, &dist_m);
    if (resolved == NULL || resolved->kind != NAVDB_KIND_VOR) {
        fprintf(stderr, "[FAIL] Expected ABA near Albany (-34.95, 117.81) to resolve to VOR\n");
        goto fail;
    }
    printf("  [OK] Resolve 'ABA' near (-34.95, 117.81) -> VOR (dist=%.1f m, beats colocated NDB)\n",
           dist_m);

    resolved = navdb_awy_resolve_waypoint("VENPO", 15.1125, 104.3673,
                                          NAVDB_AWY_MATCH_TOL_M, &dist_m);
    if (resolved == NULL || resolved->kind != NAVDB_KIND_INT) {
        fprintf(stderr, "[FAIL] Expected VENPO to resolve to INT\n");
        goto fail;
    }
    printf("  [OK] Resolve 'VENPO' -> INT (dist=%.1f m)\n", dist_m);

    /* 4. Local & global prefix search + on-demand O(W) waypoint decoding & segment extraction */
    printf("\n[4] Local & global prefix searches, O(W) waypoint decoding & segment extraction:\n");
    n = navdb_awy_search("A1", 1, hits);
    if (n != 1) {
        fprintf(stderr, "[FAIL] Expected exact airway 'A1' (got %lu)\n", (unsigned long)n);
        goto fail;
    }
    awy_a1 = (navdb_node *)parray_get(hits, 0);
    if (awy_a1->kind != NAVDB_KIND_AWY) {
        fprintf(stderr, "[FAIL] Airway node kind mismatch\n");
        goto fail;
    }

    n = navdb_awy_read_waypoints(awy_a1, wpts, sizeof(wpts) / sizeof(wpts[0]));
    if (using_real && n != 55) {
        fprintf(stderr, "[FAIL] Expected 55 waypoints on AIRAC 2612 A1, got %lu\n",
                (unsigned long)n);
        goto fail;
    }
    if (n < 10 || strcmp(wpts[0].id, "KEC") != 0 || strcmp(wpts[n - 1].id, "BKK") != 0) {
        fprintf(stderr, "[FAIL] Unexpected A1 endpoints (%s .. %s)\n",
                wpts[0].id, (n > 0) ? wpts[n - 1].id : "");
        goto fail;
    }
    printf("  [OK] On-demand navdb_awy_read_waypoints(A1): %lu waypoints (%s -> ... -> %s)\n",
           (unsigned long)n, wpts[0].id, wpts[n - 1].id);

    n = navdb_awy_get_segment("A1", "BKK", "UBL", seg);
    if (n != 8 ||
        strcmp(((navdb_node *)parray_get(seg, 0))->id, "BKK") != 0 ||
        strcmp(((navdb_node *)parray_get(seg, n - 1))->id, "UBL") != 0) {
        fprintf(stderr, "[FAIL] Expected 8-waypoint segment A1 BKK->UBL, got %lu\n",
                (unsigned long)n);
        goto fail;
    }
    printf("  [OK] navdb_awy_get_segment(\"A1\", \"BKK\", \"UBL\"): %lu nodes [",
           (unsigned long)n);
    for (i = 0; i < n; i++) {
        printf("%s%s", (i > 0) ? " -> " : "", ((navdb_node *)parray_get(seg, i))->id);
    }
    printf("]\n");

    n = navdb_global_search("A1", 0, NAVDB_KIND_ALL, hits);
    if (n == 0) {
        fprintf(stderr, "[FAIL] Global prefix 'A1' returned 0 matches\n");
        goto fail;
    }
    printf("  [OK] Global prefix 'A1' across ALL kinds -> %lu matches\n", (unsigned long)n);

    /* 5. Real live IFR routing & ARINC 424 direction enforcement on global digraph */
    printf("\n[5] Live IFR Dijkstra routing, ARINC 424 direction check & TSP:\n");
    bkk_vor   = navdb_vor_find_nearest("BKK", 13.89, 100.60, 1, NULL);
    ubl_vor   = navdb_vor_find_nearest("UBL", 15.25, 104.87, 1, NULL);
    venpo_int = navdb_int_find_nearest("VENPO", 15.11, 104.37, 1, NULL);
    potev_int = navdb_int_find_nearest("POTEV", 15.36, 105.37, 1, NULL);
    if (bkk_vor == NULL || ubl_vor == NULL || venpo_int == NULL || potev_int == NULL) {
        fprintf(stderr, "[FAIL] Could not locate BKK/UBL/VENPO/POTEV vertices\n");
        goto fail;
    }

    /* On A1, seq 0048 UBL .. 0055 BKK has dir='B' => VENPO -> UBL exists, UBL -> VENPO does NOT */
    if (!has_awy_edge_between(venpo_int, ubl_vor, "A1") ||
        has_awy_edge_between(ubl_vor, venpo_int, "A1")) {
        fprintf(stderr, "[FAIL] ARINC 424 backward one-way restriction on A1 (VENPO -> UBL) failed\n");
        goto fail;
    }
    printf("  [OK] ARINC 424 one-way verified on A1: VENPO -> UBL present, UBL -> VENPO blocked\n");

    /* Bidirectional check on A1 seq 0047 POTEV <-> 0048 UBL */
    if (!has_awy_edge_between(potev_int, ubl_vor, "A1") ||
        !has_awy_edge_between(ubl_vor, potev_int, "A1")) {
        fprintf(stderr, "[FAIL] Bidirectional A1 leg POTEV <-> UBL missing\n");
        goto fail;
    }
    printf("  [OK] Bidirectional verified on A1: POTEV <-> UBL both linked\n");

    /* Dijkstra BKK -> UBL across full live digraph */
    memset(&sp, 0, sizeof(sp));
    t0_us = dg_dt_tick_us64();
    rc = dg_shortest_path(g, bkk_vor, ubl_vor, &sp);
    dt_us = dg_dt_tick_us64() - t0_us;
    if (rc != DG_OK || sp.edge_count == 0) {
        fprintf(stderr, "[FAIL] dg_shortest_path(BKK -> UBL) failed (%d)\n", rc);
        goto fail;
    }
    printf("  [OK] Dijkstra BKK -> UBL (%.1f NM, %lu legs) in %.3f ms:\n      ",
           sp.total_cost, (unsigned long)sp.edge_count, (double)dt_us / 1000.0);
    for (i = 0; i < sp.vertex_count; i++) {
        if (i > 0) {
            printf(" -(%s)-> ", ((const navdb_awy_edge *)sp.edges[i - 1])->awy_id);
        }
        printf("%s", ((const navdb_node *)sp.vertices[i])->id);
    }
    printf("\n");
    dg_path_free(&sp);

    /* Multi-stop IFR TSP: BKK -> UBL -> POTEV (open tour) */
    tsp_stops[0] = bkk_vor;
    tsp_stops[1] = potev_int;
    tsp_stops[2] = ubl_vor;
    memset(&tsp, 0, sizeof(tsp));
    t0_us = dg_dt_tick_us64();
    rc = dg_tsp_solve(g, tsp_stops, 3, DG_TSP_OPEN_ANY_END, &tsp);
    dt_us = dg_dt_tick_us64() - t0_us;
    if (rc != DG_OK || tsp.stop_count != 3 || tsp.route_edge_count == 0) {
        fprintf(stderr, "[FAIL] dg_tsp_solve(BKK, POTEV, UBL) failed (%d)\n", rc);
        goto fail;
    }
    printf("  [OK] IFR TSP (exact=%d, %.1f NM, %lu legs) in %.3f ms: %s -> %s -> %s\n",
           tsp.exact, tsp.total_cost, (unsigned long)tsp.route_edge_count,
           (double)dt_us / 1000.0,
           ((const navdb_node *)tsp.ordered_stops[0])->id,
           ((const navdb_node *)tsp.ordered_stops[1])->id,
           ((const navdb_node *)tsp.ordered_stops[2])->id);
    dg_tsp_free(&tsp);

    /* 6. Wide-path reload + unsorted memory reload preserving VOR/NDB/INT vertices */
    printf("\n[6] Wide-path & unsorted memory reload (preserving VOR/NDB/INT vertices):\n");
    if (write_lines_file(tmp_wide, wide_rows,
                         sizeof(wide_rows) / sizeof(wide_rows[0])) != 0) {
        fprintf(stderr, "[FAIL] Could not create wide temp fixture\n");
        goto fail;
    }
    path_len = strlen(tmp_wide);
    for (i = 0; i <= path_len; i++) {
        wide_path[i] = (wchar_t)(unsigned char)tmp_wide[i];
    }
    rc = navdb_awy_load_from_file_w(wide_path, NULL, NULL, NULL);
    remove(tmp_wide);
    if (rc != NAVDB_OK || navdb_awy_count() != 1 ||
        navdb_awy_edge_count() != 2 ||
        dg_vertex_count(g) != base_vcount) {
        fprintf(stderr, "[FAIL] Wide-path airway reload check failed (%d)\n", rc);
        goto fail;
    }
    printf("  [OK] Wide-path reload: AWY=1, edges=2, preserved GraphV=%lu\n",
           (unsigned long)dg_vertex_count(g));

    rc = navdb_awy_load_from_mem(mem_unsorted, strlen(mem_unsorted), NULL, NULL, NULL);
    if (rc != NAVDB_OK || navdb_awy_count() != 2 ||
        navdb_awy_edge_count() != 3 ||
        dg_vertex_count(g) != base_vcount ||
        strcmp(navdb_awy_at(0)->node.id, "A5") != 0 ||
        strcmp(navdb_awy_at(1)->node.id, "Z99") != 0) {
        fprintf(stderr, "[FAIL] Unsorted memory reload check failed (%d)\n", rc);
        goto fail;
    }
    /* Verify Z99 forward one-way BKK -> UBL only, and aligned awy_index after sort */
    if (!has_awy_edge_between(bkk_vor, ubl_vor, "Z99") ||
        has_awy_edge_between(ubl_vor, bkk_vor, "Z99")) {
        fprintf(stderr, "[FAIL] Forward one-way Z99 (BKK -> UBL) check failed\n");
        goto fail;
    }
    {
        void *ep;
        const navdb_awy_edge *ae;
        int checked;

        checked = 0;
        for (ep = dg_first_out(bkk_vor); ep != NULL; ep = dg_next_out(ep)) {
            ae = (const navdb_awy_edge *)ep;
            if (strcmp(ae->awy_id, "Z99") == 0) {
                if (navdb_awy_at(ae->awy_index) == NULL ||
                    strcmp(navdb_awy_at(ae->awy_index)->node.id, "Z99") != 0) {
                    fprintf(stderr, "[FAIL] Post-sort edge->awy_index misaligned\n");
                    goto fail;
                }
                checked = 1;
            }
        }
        if (!checked) {
            fprintf(stderr, "[FAIL] Missing Z99 edge from BKK\n");
            goto fail;
        }
    }
    printf("  [OK] Unsorted memory reload: AWY=2 (A5, Z99), edges=3, GraphV preserved=%lu\n",
           (unsigned long)dg_vertex_count(g));

    /* 7. Clean zero-leak teardown */
    parray_kill(hits, NULL);
    parray_kill(seg, NULL);
    navdb_shutdown();
    navdb_shutdown();
    parray_pool_shutdown();
    sbuf_pool_shutdown();
    if (using_temp) {
        remove(tmp_navs);
        remove(tmp_ints);
        remove(tmp_awys);
    }

    printf("\nAll Airways / ATS Routes tests passed!\n");
    return 0;

fail:
    parray_kill(hits, NULL);
    parray_kill(seg, NULL);
    navdb_shutdown();
    parray_pool_shutdown();
    sbuf_pool_shutdown();
    if (using_temp) {
        remove(tmp_navs);
        remove(tmp_ints);
        remove(tmp_awys);
    }
    return -1;
}

#ifndef MODULE
int main(int argc, char *argv[])
{
    dg_alloc_init();
    return awy_test(argc, argv);
}
#endif
