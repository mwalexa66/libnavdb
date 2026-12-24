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
 * @file sample_int.c
 * @brief Standalone memory-mapped (@c dg_filemap) Intersections / Fixes
 *        (@c ints.txt), combined VOR+NDB+INT global prefix indexer, single-pass
 *        GUI callback, @c digraph routing, and selective reload test suite.
 */

#include "libnavdb.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct gui_int_state {
    navdb_node *first_fix;
    size_t      fix_count;
} gui_int_state;

static void gui_on_fix_added(void *node, void *user_ctx)
{
    navdb_node *n;
    gui_int_state *gui;

    n   = (navdb_node *)node;
    gui = (gui_int_state *)user_ctx;
    if (n == NULL || gui == NULL) {
        return;
    }
    if (n->kind == NAVDB_KIND_INT) {
        if (gui->first_fix == NULL) {
            gui->first_fix = n;
        }
        gui->fix_count++;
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

static int write_temp_ints_file(const char *path)
{
    static const char * const rows[] = {
        ";AIRAC Cycle : 2612 (26/NOV/2026 - 24/DEC/2026) - Ver.1\r\n",
        "0000E     0000E                                   0.000000     0.000000         \r\n",
        "002HP     BKK036004                               30.909892    -85.556089    USA\r\n",
        "5050N     5050N                                   50.000000    -50.000000       \r\n",
        "ABABA     ABABA                                   56.641286    3.325492      EUR\r\n",
        "GOMES     GOMES                                   13.401694    101.584917    PAC\r\n",
        "GOMES     GOMES                                   27.271167    128.698781    PAC\r\n"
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
    double *edge_w;

    dist_nm = E6B_M_TO_NM(e6b_gcdist(a->lat, a->lon, b->lat, b->lon, NULL));
    edge_w  = (double *)dg_newedge(sizeof(double));
    if (edge_w == NULL) {
        return -1;
    }
    *edge_w = dist_nm;
    if (dg_add_edge(g, a, b, dist_nm, edge_w) == NULL) {
        dg_freeedge(edge_w);
        return -1;
    }
    return 0;
}

static int int_test(int argc, char *argv[])
{
    const char *default_ints = "../navdata/ints.txt";
    const char *default_navs = "../navdata/navs.txt";
    const char *temp_ints    = "_sample_ints_tmp.txt";
    const char *load_path;
    int using_temp;
    int using_real;
    int rc;
    dg_dt_u64 t0_us;
    dg_dt_u64 dt_us;
    gui_int_state gui;
    parray *hits;
    size_t n;
    size_t i;
    size_t path_len;
    navdb_node *node;
    navdb_node *gomes_th;
    navdb_node *gomes_jp;
    navdb_node *bkk_vor;
    navdb_node *srt_vor;
    navdb_intersection irec;
    double dist_m;
    digraph *g;
    dg_path sp;
    wchar_t wide_path[512];

    const char *mem_navs =
        ";Synthetic navs for combined graph & global index test\n"
        "ABA       ALBANY                                  -34.949956   117.809867    VOR 109.70 SPA\n"
        "BKK       BANGKOK                                 13.893500    100.596167    VOR 117.70 PAC\n"
        "SRT       SURAT_THANI                             9.131944     99.135556     VOR 110.60 PAC\n";

    const char *mem_ints_reload =
        ";Unsorted reload fixture (4-col & 5-col)\n"
        "ZULU1     ZULU_ONE                                10.000000    100.000000    PAC\n"
        "ALPHA     ALPHA_FIX                               11.000000    101.000000\n"
        "ALPHB     ALPHB_FIX                               12.000000    102.000000    EUR\n";

    printf("=== %s v%s - Intersections / Fixes (ints.txt) Suite ===\n",
           libnavdb_getname(NULL), libnavdb_getversion(NULL));

    using_temp = 0;
    using_real = 0;
    if (argc >= 2 && argv[1] != NULL && argv[1][0] != '\0') {
        load_path = argv[1];
    } else if (file_exists(default_ints)) {
        load_path  = default_ints;
        using_real = 1;
    } else {
        if (write_temp_ints_file(temp_ints) != 0) {
            fprintf(stderr, "[FAIL] Could not create temporary ints fixture\n");
            return -1;
        }
        load_path  = temp_ints;
        using_temp = 1;
    }

    /* 1. Load & memory-map ints.txt with single-pass GUI callback */
    printf("\n[1] Loading & indexing %s via dg_filemap (with on_node_added_cb):\n", load_path);
    memset(&gui, 0, sizeof(gui));
    t0_us = dg_dt_tick_us64();
    rc = navdb_int_load_from_file(load_path, gui_on_fix_added, &gui);
    dt_us = dg_dt_tick_us64() - t0_us;
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] navdb_int_load_from_file(\"%s\") returned %d\n",
                load_path, rc);
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }
    printf("  [OK] Indexed %lu fixes in %.3f ms (filemap open=%d, size=%lu bytes)\n",
           (unsigned long)navdb_int_count(),
           (double)dt_us / 1000.0,
           navdb_int_is_loaded(),
           (unsigned long)dg_msize(navdb_int_get_filemap()));
    printf("  [OK] Compact 1-/2-char multimap keys: INT=%lu  Global=%lu (anchors=%lu)\n",
           (unsigned long)mmap_key_count(navdb_int_get_index()),
           (unsigned long)navdb_global_key_count(),
           (unsigned long)navdb_global_anchor_count());

    if (!navdb_int_is_loaded() || gui.fix_count != navdb_int_count() ||
        gui.first_fix != navdb_int_at(0) ||
        navdb_global_key_count() > 1332) {
        fprintf(stderr, "[FAIL] Count, callback, or prefix key cap check failed\n");
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }
    if (using_real && navdb_int_count() != 311409) {
        fprintf(stderr, "[FAIL] Expected 311409 AIRAC 2612 fixes, got %lu\n",
                (unsigned long)navdb_int_count());
        return -1;
    }

    hits = parray_init_pooled(NULL, PARRAY_DUP_ACCEPT);
    if (hits == NULL) {
        fprintf(stderr, "[FAIL] parray_init_pooled failed\n");
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }

    /* 2. Decode 4-col oceanic fixes & 5-col regional fixes on demand from dg_filemap */
    printf("\n[2] On-demand O(1) decoding of 4-col and 5-col fixes:\n");
    node = navdb_int_find_nearest("5050N", 50.0, -50.0, 1, NULL);
    if (node == NULL || navdb_int_read_record(node, &irec) != NAVDB_OK ||
        strcmp(irec.id, "5050N") != 0 || irec.region[0] != '\0') {
        fprintf(stderr, "[FAIL] 4-col fix '5050N' decode failed\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }
    printf("  [OK] 4-col fix: id=%-5s name=%-12s lat=%9.6f lon=%10.6f reg=\"%s\"\n",
           irec.id, irec.name, irec.lat, irec.lon, irec.region);

    node = navdb_int_find_nearest("002hp", 30.9, -85.5, 1, NULL);
    if (node == NULL || navdb_int_read_record(node, &irec) != NAVDB_OK ||
        strcmp(irec.name, "BKK036004") != 0 || strcmp(irec.region, "USA") != 0) {
        fprintf(stderr, "[FAIL] 5-col fix '002HP' decode failed\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }
    printf("  [OK] 5-col fix: id=%-5s name=%-12s lat=%9.6f lon=%10.6f reg=\"%s\"\n",
           irec.id, irec.name, irec.lat, irec.lon, irec.region);

    /* 3. Nearest fix disambiguation (GOMES Thailand vs GOMES Okinawa) */
    printf("\n[3] Nearest-fix lookup (GOMES Thailand vs Okinawa):\n");
    dist_m = 0.0;
    gomes_th = navdb_int_find_nearest("GOMES", 13.7, 100.7, 1, &dist_m);
    if (gomes_th == NULL || fabs(gomes_th->lat - 13.401694) > 1e-4) {
        fprintf(stderr, "[FAIL] Nearest GOMES to Bangkok failed\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }
    printf("  [OK] Nearest GOMES to Bangkok (13.7, 100.7) -> (%.6f, %.6f) [%.2f NM]\n",
           gomes_th->lat, gomes_th->lon, E6B_M_TO_NM(dist_m));

    gomes_jp = navdb_int_find_nearest("GOMES", 26.5, 128.0, 1, &dist_m);
    if (gomes_jp == NULL || fabs(gomes_jp->lat - 27.271167) > 1e-4) {
        fprintf(stderr, "[FAIL] Nearest GOMES to Okinawa failed\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }
    printf("  [OK] Nearest GOMES to Okinawa (26.5, 128.0) -> (%.6f, %.6f) [%.2f NM]\n",
           gomes_jp->lat, gomes_jp->lon, E6B_M_TO_NM(dist_m));

    /* 4. Load VOR+NDB alongside all intersections -> combined global search & digraph! */
    printf("\n[4] Combined VOR + NDB + INT global search & digraph routing:\n");
    if (using_real && file_exists(default_navs)) {
        rc = navdb_nav_load_from_file(default_navs, NULL, NULL);
    } else {
        rc = navdb_nav_load_from_mem(mem_navs, strlen(mem_navs), NULL, NULL);
    }
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] Loading navs alongside ints failed (%d)\n", rc);
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }
    printf("  [OK] Combined DB: GraphV=%lu (VOR=%lu NDB=%lu INT=%lu) GlobalKeys=%lu Anchors=%lu\n",
           (unsigned long)navdb_global_node_count(),
           (unsigned long)navdb_vor_count(),
           (unsigned long)navdb_ndb_count(),
           (unsigned long)navdb_int_count(),
           (unsigned long)navdb_global_key_count(),
           (unsigned long)navdb_global_anchor_count());

    t0_us = dg_dt_tick_us64();
    n = navdb_global_search("A", 0, NAVDB_KIND_ALL, hits);
    dt_us = dg_dt_tick_us64() - t0_us;
    printf("  [OK] Global prefix 'A' across ALL %lu nodes -> %lu hits in %.3f ms\n",
           (unsigned long)navdb_global_node_count(),
           (unsigned long)n,
           (double)dt_us / 1000.0);

    t0_us = dg_dt_tick_us64();
    n = navdb_global_search("ABAB", 0, NAVDB_KIND_ALL, hits);
    dt_us = dg_dt_tick_us64() - t0_us;
    printf("  [OK] Global prefix 'ABAB' -> %lu hits in %.3f ms\n",
           (unsigned long)n, (double)dt_us / 1000.0);
    if (n == 0) {
        fprintf(stderr, "[FAIL] Expected at least 'ABABA' for global prefix 'ABAB'\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }

    /* Connect real VOR (BKK) -> INT (GOMES) -> VOR (SRT) in shared digraph */
    g       = navdb_get_graph();
    bkk_vor = navdb_vor_find_nearest("BKK", 13.8, 100.6, 1, NULL);
    srt_vor = navdb_vor_find_nearest("SRT", 9.1, 99.1, 1, NULL);
    if (bkk_vor == NULL || srt_vor == NULL) {
        fprintf(stderr, "[FAIL] Could not locate BKK / SRT VORs\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }
    if (add_gc_edge(g, bkk_vor, gomes_th) != 0 ||
        add_gc_edge(g, gomes_th, srt_vor) != 0) {
        fprintf(stderr, "[FAIL] Failed to add VOR->INT->VOR airway legs\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }
    memset(&sp, 0, sizeof(sp));
    if (dg_shortest_path(g, bkk_vor, srt_vor, &sp) != DG_OK || sp.vertex_count != 3) {
        fprintf(stderr, "[FAIL] Dijkstra BKK -> GOMES -> SRT failed\n");
        parray_kill(hits, NULL);
        if (using_temp) {
            remove(temp_ints);
        }
        return -1;
    }
    printf("  [OK] Mixed VOR->INT->VOR Dijkstra route: %s -> %s -> %s (%.1f NM)\n",
           ((navdb_node *)sp.vertices[0])->id,
           ((navdb_node *)sp.vertices[1])->id,
           ((navdb_node *)sp.vertices[2])->id,
           sp.total_cost);
    dg_path_free(&sp);

    /* 5. Wide-path reload + selective reload preserving all VOR/NDB nodes */
    printf("\n[5] Selective ints.txt reload (preserving all VOR/NDB nodes):\n");
    if (using_temp) {
        path_len = strlen(load_path);
        for (i = 0; i <= path_len; i++) {
            wide_path[i] = (wchar_t)(unsigned char)load_path[i];
        }
        rc = navdb_int_load_from_file_w(wide_path, NULL, NULL);
        remove(temp_ints);
        if (rc != NAVDB_OK) {
            fprintf(stderr, "[FAIL] Wide reload failed (%d)\n", rc);
            parray_kill(hits, NULL);
            return -1;
        }
    } else {
        /* Test wide-path API on a tiny temp file so we don't reload 311k twice */
        if (write_temp_ints_file(temp_ints) == 0) {
            path_len = strlen(temp_ints);
            for (i = 0; i <= path_len; i++) {
                wide_path[i] = (wchar_t)(unsigned char)temp_ints[i];
            }
            rc = navdb_int_load_from_file_w(wide_path, NULL, NULL);
            remove(temp_ints);
            if (rc != NAVDB_OK || navdb_int_count() != 6) {
                fprintf(stderr, "[FAIL] Wide reload of temp ints failed (%d)\n", rc);
                parray_kill(hits, NULL);
                return -1;
            }
            printf("  [OK] Wide-path reload succeeded (INT=%lu, preserved VOR=%lu NDB=%lu)\n",
                   (unsigned long)navdb_int_count(),
                   (unsigned long)navdb_vor_count(),
                   (unsigned long)navdb_ndb_count());
        }
    }

    /* Selective reload from unsorted memory buffer */
    rc = navdb_int_load_from_mem(mem_ints_reload, strlen(mem_ints_reload), NULL, NULL);
    if (rc != NAVDB_OK || navdb_int_count() != 3 ||
        dg_vertex_count(g) != navdb_nav_count() + 3) {
        fprintf(stderr, "[FAIL] Selective memory reload failed\n");
        parray_kill(hits, NULL);
        return -1;
    }
    n = navdb_int_search("AL", 0, hits);
    if (n != 2 || navdb_vor_find("BKK", 1, NULL, NULL) == 0) {
        fprintf(stderr, "[FAIL] Post-reload prefix search or VOR preservation failed\n");
        parray_kill(hits, NULL);
        return -1;
    }
    printf("  [OK] Unsorted memory reload: INT=3, prefix 'AL'=%lu, VOR+NDB preserved=%lu\n",
           (unsigned long)n, (unsigned long)navdb_nav_count());

    /* 6. Clean zero-leak shutdown */
    parray_kill(hits, NULL);
    navdb_shutdown();
    navdb_shutdown();
    parray_pool_shutdown();
    sbuf_pool_shutdown();

    printf("\nAll Intersections / Fixes tests passed!\n");
    return 0;
}

#ifndef MODULE
int main(int argc, char *argv[])
{
    dg_alloc_init();
    return int_test(argc, argv);
}
#endif
