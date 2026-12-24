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
 * @file sample_apt.c
 * @brief Standalone memory-mapped (@c dg_filemap) Airports (@c apts.txt) +
 *        runways and Airport Communications (@c aptcomms.txt) multimap
 *        on-demand retrieval, GUI callback, global indexer, and independent
 *        reload test suite.
 */

#include "libnavdb.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct gui_apt_state {
    navdb_node *first_apt;
    size_t      apt_count;
} gui_apt_state;

static void gui_on_apt_added(void *node, void *user_ctx)
{
    navdb_node *n;
    gui_apt_state *gui;

    n   = (navdb_node *)node;
    gui = (gui_apt_state *)user_ctx;
    if (n == NULL || gui == NULL) {
        return;
    }
    if (n->kind == NAVDB_KIND_APT) {
        if (gui->first_apt == NULL) {
            gui->first_apt = n;
        }
        gui->apt_count++;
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

static int write_temp_fixtures(const char *apts_path, const char *comms_path)
{
    static const char * const apts_rows[] = {
        ";Synthetic apts.txt fixture\r\n",
        "EGLL  HEATHROW                                   83 51.477500    -0.461389     "
            "09L_12799_51.477500_-0.484992_088_110.30 09R_12001_51.464792_-0.482314_088_109.50 "
            "27L_12001_51.464950_-0.434100_268_109.50 27R_12799_51.477675_-0.433283_268_110.30 \r\n",
        "EHAM  SCHIPHOL                                -0011 52.308056    4.764167      "
            "06_11283_52.289106_4.737225_056_110.55 18R_12467_52.360258_4.711725_181_110.10 \r\n",
        "VTBD  DON_MUEANG_INTL                             9 13.914444    100.605556    "
            "03L_12139_13.897011_100.595939_030_109.70 21R_12139_13.926353_100.612394_210_109.30 \r\n",
        "VTBS  SUVARNABHUMI_INTL                           8 13.685833    100.748889    "
            "01_13123_13.656697_100.751831_015_110.10 02L_13123_13.665175_100.729244_015_--- "
            "02R_12139_13.671278_100.734664_015_109.10 19_13123_13.691714_100.761033_195_110.50 "
            "20L_12139_13.703669_100.743178_195_109.50 20R_13123_13.700189_100.738447_195_--- \r\n"
    };
    static const char * const comms_rows[] = {
        ";Synthetic aptcomms.txt fixture\r\n",
        "AGAT RDO 11339.00F R -9.430000  160.048333  9.0          \r\n",
        "EGLL ATI 128.08      51.477500  -0.461389   1.0          \r\n",
        "EGLL TWR 118.51      51.477500  -0.461389   1.0          \r\n",
        "KSAV APP 371.90  I M 32.127583  -81.202139  -6.0  011109 \r\n",
        "VTBS APP 119.10      13.914444  100.605556  -0.7         \r\n",
        "VTBS TWR 118.20      13.685833  100.748889  -0.7         \r\n"
    };

    if (write_lines_file(apts_path, apts_rows,
                         sizeof(apts_rows) / sizeof(apts_rows[0])) != 0) {
        return -1;
    }
    if (write_lines_file(comms_path, comms_rows,
                         sizeof(comms_rows) / sizeof(comms_rows[0])) != 0) {
        remove(apts_path);
        return -1;
    }
    return 0;
}

static int add_gc_edge(navdb_node *a, navdb_node *b)
{
    double dist_nm;
    double *edge_w;

    dist_nm = E6B_M_TO_NM(e6b_gcdist(a->lat, a->lon, b->lat, b->lon, NULL));
    edge_w  = (double *)dg_newedge(sizeof(double));
    if (edge_w == NULL) {
        return -1;
    }
    *edge_w = dist_nm;
    if (navdb_graph_add_edge_fast(a, b, dist_nm, edge_w) == NULL) {
        dg_freeedge(edge_w);
        return -1;
    }
    return 0;
}

static int apt_test(int argc, char *argv[])
{
    const char *default_apts  = "../navdata/apts.txt";
    const char *default_comms = "../navdata/aptcomms.txt";
    const char *tmp_apts      = "_sample_apt_apts.txt";
    const char *tmp_comms     = "_sample_apt_comms.txt";
    const char *tmp_wide_apt  = "_sample_apt_wide.txt";
    const char *tmp_wide_com  = "_sample_apt_wide_comms.txt";
    const char *apts_path;
    const char *comms_path;
    int using_real;
    int using_temp;
    int rc;
    dg_dt_u64 t0_us;
    dg_dt_u64 dt_us;
    gui_apt_state gui;
    parray *hits;
    navdb_node *vtbs;
    navdb_node *vtbd;
    navdb_node *eham;
    navdb_node *egll;
    navdb_node *bkk_vor;
    navdb_node *nearest;
    navdb_airport apt_rec;
    navdb_runway rwys[32];
    navdb_apt_comm comms[64];
    size_t rwy_n;
    size_t comm_n;
    size_t comm_cnt;
    size_t n;
    size_t i;
    size_t path_len;
    int found_hf;
    int found_sec;
    double dist_m;
    digraph *g;
    dg_path sp;
    wchar_t wide_path[512];

    const char *mem_navs =
        ";Synthetic BKK VOR for airport->VOR->airport digraph test\n"
        "BKK       BANGKOK                                 13.893528    100.596194    VOR 117.70 PAC\n";

    const char *mem_unsorted_apts =
        ";Unsorted reload fixture (including 0-runway airstrip)\n"
        "ZZZZ  ZULU_STRIP                                100 10.000000    100.000000\n"
        "AAAA  ALPHA_AIRPORT                             -15 11.000000    101.000000    09_5000_11.000000_101.000000_090_109.90\n";

    const char *mem_scattered_comms =
        ";Non-contiguous multi-block aptcomms reload test\n"
        "VTBS TWR 118.20      13.685833  100.748889  -0.7         \n"
        "EGLL TWR 118.51      51.477500  -0.461389   1.0          \n"
        "VTBS GND 121.65      13.685833  100.748889  -0.7         \n"
        "VTBS ATI 127.80 13.685833 100.748889 -0.7\n";

    static const char * const wide_apt_rows[] = {
        ";Wide-path airport fixture\r\n",
        "LIRF  FIUMICINO                                  14 41.800278    12.238889     16R_12802_41.815517_12.226364_159_109.75\r\n"
    };
    static const char * const wide_comm_rows[] = {
        ";Wide-path aptcomms fixture\r\n",
        "LIRF TWR 118.70      41.800278  12.238889   3.0          \r\n",
        "LIRF GND 121.80      41.800278  12.238889   3.0          \r\n"
    };

    printf("=== %s v%s - Airports (apts.txt) & Comms (aptcomms.txt) Suite ===\n",
           libnavdb_getname(NULL), libnavdb_getversion(NULL));

    using_real = 0;
    using_temp = 0;
    if (argc >= 3) {
        apts_path  = argv[1];
        comms_path = argv[2];
    } else if (file_exists(default_apts) && file_exists(default_comms)) {
        apts_path  = default_apts;
        comms_path = default_comms;
        using_real = 1;
    } else {
        if (write_temp_fixtures(tmp_apts, tmp_comms) != 0) {
            fprintf(stderr, "[FAIL] Could not create temporary fixtures\n");
            return -1;
        }
        apts_path  = tmp_apts;
        comms_path = tmp_comms;
        using_temp = 1;
    }

    hits = parray_init_pooled(NULL, PARRAY_DUP_ACCEPT);
    if (hits == NULL) {
        fprintf(stderr, "[FAIL] parray_init_pooled failed\n");
        if (using_temp) {
            remove(tmp_apts);
            remove(tmp_comms);
        }
        return -1;
    }

    /* 1. Load & memory-map apts.txt with single-pass GUI callback */
    printf("\n[1] Loading & indexing %s via dg_filemap (with on_node_added_cb):\n", apts_path);
    memset(&gui, 0, sizeof(gui));
    t0_us = dg_dt_tick_us64();
    rc = navdb_apt_load_from_file(apts_path, gui_on_apt_added, &gui);
    dt_us = dg_dt_tick_us64() - t0_us;
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] navdb_apt_load_from_file(\"%s\") returned %d\n",
                apts_path, rc);
        goto fail;
    }
    printf("  [OK] Indexed %lu airports in %.3f ms (filemap open=%d, size=%lu bytes)\n",
           (unsigned long)navdb_apt_count(),
           (double)dt_us / 1000.0,
           navdb_apt_is_loaded(),
           (unsigned long)dg_msize(navdb_apt_get_filemap()));
    printf("  [OK] Compact 1-/2-char multimap keys: APT=%lu  Global=%lu (anchors=%lu)\n",
           (unsigned long)mmap_key_count(navdb_apt_get_index()),
           (unsigned long)navdb_global_key_count(),
           (unsigned long)navdb_global_anchor_count());

    if (!navdb_apt_is_loaded() ||
        gui.apt_count != navdb_apt_count() ||
        gui.first_apt != navdb_apt_at(0) ||
        navdb_global_key_count() > 1332) {
        fprintf(stderr, "[FAIL] Airport count, callback, or prefix key cap check failed\n");
        goto fail;
    }
    if (using_real && navdb_apt_count() != 15834) {
        fprintf(stderr, "[FAIL] Expected 15834 AIRAC 2612 airports, got %lu\n",
                (unsigned long)navdb_apt_count());
        goto fail;
    }

    /* 2. Load & index aptcomms.txt independently in its own multimap */
    printf("\n[2] Loading & indexing %s into on-demand multimap:\n", comms_path);
    t0_us = dg_dt_tick_us64();
    rc = navdb_apt_comms_load_from_file(comms_path);
    dt_us = dg_dt_tick_us64() - t0_us;
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] navdb_apt_comms_load_from_file(\"%s\") returned %d\n",
                comms_path, rc);
        goto fail;
    }
    printf("  [OK] Indexed %lu comm entries across %lu airports in %.3f ms (size=%lu bytes)\n",
           (unsigned long)navdb_apt_comms_count(),
           (unsigned long)navdb_apt_comms_airport_count(),
           (double)dt_us / 1000.0,
           (unsigned long)dg_msize(navdb_apt_comms_get_filemap()));

    if (using_real &&
        (navdb_apt_comms_count() != 52624 || navdb_apt_comms_airport_count() != 12221)) {
        fprintf(stderr, "[FAIL] Expected 52624 comms across 12221 airports\n");
        goto fail;
    }

    /* 3. On-demand O(1) airport & runway decoding (VTBS, EHAM negative elev, EGLL) */
    printf("\n[3] On-demand airport header & runway decoding from dg_filemap:\n");
    vtbs = navdb_apt_find_exact("vtbs");
    vtbd = navdb_apt_find_exact("VTBD");
    eham = navdb_apt_find_exact("EHAM");
    egll = navdb_apt_find_exact("EGLL");
    if (vtbs == NULL || vtbd == NULL || eham == NULL || egll == NULL) {
        fprintf(stderr, "[FAIL] Exact lookup for VTBS/VTBD/EHAM/EGLL failed\n");
        goto fail;
    }

    if (navdb_apt_read_record(vtbs, &apt_rec) != NAVDB_OK ||
        strcmp(apt_rec.name, "SUVARNABHUMI_INTL") != 0 ||
        apt_rec.elevation_ft != 8 ||
        apt_rec.runway_count != 6) {
        fprintf(stderr, "[FAIL] VTBS airport decode mismatch\n");
        goto fail;
    }
    rwy_n = navdb_apt_read_runways(vtbs, rwys, sizeof(rwys) / sizeof(rwys[0]));
    if (rwy_n != 6 ||
        strcmp(rwys[0].id, "01") != 0 || rwys[0].length_ft != 13123 ||
        !rwys[0].has_ils || fabs(rwys[0].ils_freq - 110.10) > 1e-3 ||
        strcmp(rwys[1].id, "02L") != 0 || rwys[1].has_ils != 0) {
        fprintf(stderr, "[FAIL] VTBS runway decode mismatch\n");
        goto fail;
    }
    printf("  [OK] %s (%s) elev=%d ft  rwys=%lu [0]=%s %dft HDG %03d ILS %.2f  [1]=%s (no ILS)\n",
           apt_rec.id, apt_rec.name, apt_rec.elevation_ft, (unsigned long)rwy_n,
           rwys[0].id, rwys[0].length_ft, rwys[0].heading, rwys[0].ils_freq, rwys[1].id);

    if (navdb_apt_read_record(eham, &apt_rec) != NAVDB_OK || apt_rec.elevation_ft != -11) {
        fprintf(stderr, "[FAIL] EHAM negative elevation (-11 ft) decode failed\n");
        goto fail;
    }
    printf("  [OK] %s (%s) elev=%d ft  rwys=%lu (negative elevation verified)\n",
           apt_rec.id, apt_rec.name, apt_rec.elevation_ft,
           (unsigned long)apt_rec.runway_count);

    /* 4. On-demand O(log N) airport comm retrieval from multimap */
    printf("\n[4] On-demand airport communication retrieval via multimap:\n");
    comm_cnt = navdb_apt_read_comms_node(egll, NULL, 0);
    t0_us    = dg_dt_tick_us64();
    comm_n   = navdb_apt_read_comms_node(egll, comms, sizeof(comms) / sizeof(comms[0]));
    dt_us    = dg_dt_tick_us64() - t0_us;
    if (comm_cnt == 0 || comm_n != comm_cnt) {
        fprintf(stderr, "[FAIL] EGLL comm count/decode mismatch (%lu vs %lu)\n",
                (unsigned long)comm_cnt, (unsigned long)comm_n);
        goto fail;
    }
    printf("  [OK] EGLL: %lu comms decoded in %.3f ms (sample: %s %.2f MHz)\n",
           (unsigned long)comm_n, (double)dt_us / 1000.0,
           comms[0].type, comms[0].freq);

    /* Verify abutted HF frequency (11339.00F R) on AGAT */
    comm_n   = navdb_apt_read_comms("agat", comms, sizeof(comms) / sizeof(comms[0]));
    found_hf = 0;
    for (i = 0; i < comm_n; i++) {
        if (strcmp(comms[i].type, "RDO") == 0 &&
            fabs(comms[i].freq - 11339.00) < 1e-2 &&
            strcmp(comms[i].service, "F R") == 0) {
            found_hf = 1;
            break;
        }
    }
    if (!found_hf) {
        fprintf(stderr, "[FAIL] Fixed-width abutted HF freq (AGAT 11339.00 'F R') check failed\n");
        goto fail;
    }
    printf("  [OK] AGAT abutted HF comm verified: RDO 11339.00 kHz service=\"F R\"\n");

    /* Verify sectorization bearings (011109) + service ("I M") on KSAV */
    comm_n    = navdb_apt_read_comms("KSAV", comms, sizeof(comms) / sizeof(comms[0]));
    found_sec = 0;
    for (i = 0; i < comm_n; i++) {
        if (strcmp(comms[i].type, "APP") == 0 &&
            strcmp(comms[i].service, "I M") == 0 &&
            strcmp(comms[i].sector, "011109") == 0) {
            found_sec = 1;
            break;
        }
    }
    if (!found_sec) {
        fprintf(stderr, "[FAIL] Fixed-width sectorization (KSAV APP 'I M' 011109) check failed\n");
        goto fail;
    }
    printf("  [OK] KSAV sectorized comm verified: APP 371.90 MHz service=\"I M\" sector=\"011109\"\n");

    /* 5. Prefix search, nearest airport & digraph airport->VOR->airport routing */
    printf("\n[5] Prefix search, nearest airport & shared digraph routing:\n");
    n = navdb_apt_search("VT", 0, hits);
    if (n < 2) {
        fprintf(stderr, "[FAIL] Expected >= 2 Thailand airports under prefix 'VT'\n");
        goto fail;
    }
    dist_m  = 0.0;
    nearest = navdb_apt_find_nearest("VT", 13.70, 100.75, 0, &dist_m);
    if (nearest != vtbs) {
        fprintf(stderr, "[FAIL] Expected VTBS nearest to (13.70, 100.75)\n");
        goto fail;
    }
    printf("  [OK] Prefix 'VT' -> %lu airports; nearest to (13.70, 100.75) = %s (%.2f NM)\n",
           (unsigned long)n, nearest->id, E6B_M_TO_NM(dist_m));

    /* Load BKK VOR alongside airports and route VTBS -> BKK -> VTBD in shared digraph */
    rc = navdb_nav_load_from_mem(mem_navs, strlen(mem_navs), NULL, NULL);
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] Synthetic navs load failed (%d)\n", rc);
        goto fail;
    }
    g       = navdb_get_graph();
    bkk_vor = navdb_vor_find_nearest("BKK", 13.89, 100.60, 1, NULL);
    if (bkk_vor == NULL ||
        add_gc_edge(vtbs, bkk_vor) != 0 ||
        add_gc_edge(bkk_vor, vtbd) != 0) {
        fprintf(stderr, "[FAIL] Failed linking VTBS -> BKK -> VTBD in shared digraph\n");
        goto fail;
    }
    memset(&sp, 0, sizeof(sp));
    if (dg_shortest_path(g, vtbs, vtbd, &sp) != DG_OK || sp.vertex_count != 3) {
        fprintf(stderr, "[FAIL] Dijkstra VTBS -> BKK -> VTBD failed\n");
        goto fail;
    }
    printf("  [OK] Shared digraph route: %s -> %s -> %s (%.2f NM)\n",
           ((const navdb_node *)sp.vertices[0])->id,
           ((const navdb_node *)sp.vertices[1])->id,
           ((const navdb_node *)sp.vertices[2])->id,
           sp.total_cost);
    dg_path_free(&sp);

    /* 6. Independent wide-path & unsorted memory reloads */
    printf("\n[6] Independent wide-path & unsorted memory reloads:\n");
    if (write_lines_file(tmp_wide_com, wide_comm_rows,
                         sizeof(wide_comm_rows) / sizeof(wide_comm_rows[0])) != 0) {
        fprintf(stderr, "[FAIL] Could not create wide comms fixture\n");
        goto fail;
    }
    path_len = strlen(tmp_wide_com);
    for (i = 0; i <= path_len; i++) {
        wide_path[i] = (wchar_t)(unsigned char)tmp_wide_com[i];
    }
    rc = navdb_apt_comms_load_from_file_w(wide_path);
    remove(tmp_wide_com);
    if (rc != NAVDB_OK || navdb_apt_comms_count() != 2 ||
        navdb_apt_read_comms("LIRF", NULL, 0) != 2 ||
        navdb_apt_count() < 4) {
        fprintf(stderr, "[FAIL] Independent wide aptcomms reload failed\n");
        goto fail;
    }
    printf("  [OK] Wide aptcomms reload: 2 comms for LIRF, preserved %lu airports\n",
           (unsigned long)navdb_apt_count());

    /* Multi-block scattered aptcomms reload from memory */
    rc = navdb_apt_comms_load_from_mem(mem_scattered_comms, strlen(mem_scattered_comms));
    comm_n = navdb_apt_read_comms("vtbs", comms, sizeof(comms) / sizeof(comms[0]));
    if (rc != NAVDB_OK || comm_n != 3 ||
        strcmp(comms[0].type, "TWR") != 0 ||
        strcmp(comms[1].type, "GND") != 0 ||
        strcmp(comms[2].type, "ATI") != 0) {
        fprintf(stderr, "[FAIL] Scattered multi-block aptcomms reload failed (%lu)\n",
                (unsigned long)comm_n);
        goto fail;
    }
    printf("  [OK] Scattered multi-block aptcomms reload: VTBS -> %lu comms (TWR, GND, ATI)\n",
           (unsigned long)comm_n);

    /* Wide-path & unsorted memory reload of apts.txt preserving VOR + aptcomms */
    if (write_lines_file(tmp_wide_apt, wide_apt_rows,
                         sizeof(wide_apt_rows) / sizeof(wide_apt_rows[0])) != 0) {
        fprintf(stderr, "[FAIL] Could not create wide apt fixture\n");
        goto fail;
    }
    path_len = strlen(tmp_wide_apt);
    for (i = 0; i <= path_len; i++) {
        wide_path[i] = (wchar_t)(unsigned char)tmp_wide_apt[i];
    }
    rc = navdb_apt_load_from_file_w(wide_path, NULL, NULL);
    remove(tmp_wide_apt);
    if (rc != NAVDB_OK || navdb_apt_count() != 1 ||
        navdb_vor_count() != 1 || navdb_apt_comms_count() != 4) {
        fprintf(stderr, "[FAIL] Wide apts reload failed\n");
        goto fail;
    }
    rc = navdb_apt_load_from_mem(mem_unsorted_apts, strlen(mem_unsorted_apts), NULL, NULL);
    if (rc != NAVDB_OK || navdb_apt_count() != 2 ||
        strcmp(navdb_apt_at(0)->id, "AAAA") != 0 ||
        strcmp(navdb_apt_at(1)->id, "ZZZZ") != 0 ||
        navdb_apt_read_runways(navdb_apt_at(1), NULL, 0) != 0 ||
        navdb_apt_read_runways(navdb_apt_at(0), NULL, 0) != 1 ||
        navdb_vor_count() != 1 || navdb_apt_comms_count() != 4) {
        fprintf(stderr, "[FAIL] Unsorted memory apts reload failed\n");
        goto fail;
    }
    printf("  [OK] Unsorted apts reload: 2 airports (AAAA, ZZZZ), VOR=1 & comms=4 preserved\n");

    /* 7. Clean zero-leak teardown */
    parray_kill(hits, NULL);
    navdb_shutdown();
    navdb_shutdown();
    parray_pool_shutdown();
    sbuf_pool_shutdown();
    if (using_temp) {
        remove(tmp_apts);
        remove(tmp_comms);
    }

    printf("\nAll Airports & Airport Communications tests passed!\n");
    return 0;

fail:
    parray_kill(hits, NULL);
    navdb_shutdown();
    parray_pool_shutdown();
    sbuf_pool_shutdown();
    if (using_temp) {
        remove(tmp_apts);
        remove(tmp_comms);
    }
    return -1;
}

#ifndef MODULE
int main(int argc, char *argv[])
{
    dg_alloc_init();
    return apt_test(argc, argv);
}
#endif
