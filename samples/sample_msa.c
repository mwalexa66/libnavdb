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
 * @file sample_msa.c
 * @brief Standalone memory-mapped (@c dg_filemap) Minimum Sector Altitude
 *        (@c msa.txt) multimap indexer, clockwise sector evaluation, point and
 *        route-leg auto-router clearance checks, and runtime reload test suite.
 */

#include "libnavdb.h"
#include <stdio.h>
#include <string.h>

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

static int write_temp_msa_file(const char *path)
{
    static const char * const rows[] = {
        ";Synthetic msa.txt fixture\r\n",
        "ABQ   D 200    119 25 290    109 020    90  \r\n",
        "ABQ   D 200    119 25 290    109 020    91  \r\n",
        "ABQ   D 180    119 25                       \r\n",
        "ACHES E 180    156 25                       \r\n",
        "EDDT  P 180    24                           \r\n",
        "EGLL  P 180    21  25 270    23  360    21  \r\n",
        "KLAX  P 180    78  25                       \r\n",
        "LXGB  P 270    90     039    250 902    700 \r\n",
        "VTBS  P 310    39  25 342    18  050    23  \r\n"
    };

    return write_lines_file(path, rows, sizeof(rows) / sizeof(rows[0]));
}

static int msa_test(int argc, char *argv[])
{
    const char *default_msa  = "../navdata/msa.txt";
    const char *default_apts = "../navdata/apts.txt";
    const char *tmp_msa      = "_sample_msa_tmp.txt";
    const char *tmp_wide     = "_sample_msa_wide.txt";
    const char *msa_path;
    int using_real;
    int using_temp;
    int rc;
    dg_dt_u64 t0_us;
    dg_dt_u64 dt_us;
    navdb_msa recs[8];
    size_t n;
    size_t i;
    size_t path_len;
    int alt;
    navdb_node *vtbs;
    navdb_node *bkk;
    double q_lat;
    double q_lon;
    wchar_t wide_path[512];

    const char *mem_apts =
        ";Synthetic VTBS airport\n"
        "VTBS  SUVARNABHUMI_INTL                           8 13.685833    100.748889    "
            "01_13123_13.656697_100.751831_015_110.10\n";
    const char *mem_navs =
        ";Synthetic BKK VOR\n"
        "BKK       BANGKOK                                 13.893528    100.596194    VOR 117.70 PAC\n";

    static const char * const wide_rows[] = {
        ";Wide MSA reload fixture\r\n",
        "LIRF  P 180    58  25                       \r\n"
    };
    const char *mem_scattered =
        ";Unsorted multi-block MSA memory reload\n"
        "VTBS P 310 39 25 342 18 050 23\n"
        "EGLL P 180 21 25\n"
        "VTBS P 180 42 30\n";

    printf("=== %s v%s - Minimum Sector Altitudes (msa.txt) Suite ===\n",
           libnavdb_getname(NULL), libnavdb_getversion(NULL));

    using_real = 0;
    using_temp = 0;
    if (argc >= 2 && argv[1] != NULL && argv[1][0] != '\0') {
        msa_path = argv[1];
    } else if (file_exists(default_msa)) {
        msa_path   = default_msa;
        using_real = 1;
    } else {
        if (write_temp_msa_file(tmp_msa) != 0) {
            fprintf(stderr, "[FAIL] Could not create temporary msa fixture\n");
            return -1;
        }
        msa_path   = tmp_msa;
        using_temp = 1;
    }

    /* 1. Memory-map & index msa.txt via multimap */
    printf("\n[1] Loading & indexing %s via dg_filemap + multimap:\n", msa_path);
    t0_us = dg_dt_tick_us64();
    rc = navdb_msa_load_from_file(msa_path);
    dt_us = dg_dt_tick_us64() - t0_us;
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] navdb_msa_load_from_file(\"%s\") returned %d\n",
                msa_path, rc);
        goto fail;
    }
    printf("  [OK] Indexed %lu MSA rows across %lu centers in %.3f ms (size=%lu bytes)\n",
           (unsigned long)navdb_msa_count(),
           (unsigned long)navdb_msa_center_count(),
           (double)dt_us / 1000.0,
           (unsigned long)dg_msize(navdb_msa_get_filemap()));

    if (using_real && (navdb_msa_count() != 14686 || navdb_msa_center_count() != 7008)) {
        fprintf(stderr, "[FAIL] Expected 14686 MSA rows across 7008 centers on AIRAC 2612\n");
        goto fail;
    }

    /* 2. On-demand decoding across sections P, D, E + blank radius & malformed 3rd sector */
    printf("\n[2] On-demand decoding across sections P/D/E & edge cases:\n");
    t0_us = dg_dt_tick_us64();
    n = navdb_msa_read("vtbs", NAVDB_MSA_SEC_AIRPORT, recs, 8);
    dt_us = dg_dt_tick_us64() - t0_us;
    if (n != 1 || recs[0].sector_count != 3 || recs[0].radius_nm != 25 ||
        recs[0].sectors[0].bearing_from != 310 || recs[0].sectors[0].alt_ft != 3900 ||
        recs[0].sectors[1].bearing_from != 342 || recs[0].sectors[1].alt_ft != 1800 ||
        recs[0].sectors[2].bearing_from != 50  || recs[0].sectors[2].alt_ft != 2300) {
        fprintf(stderr, "[FAIL] VTBS MSA decode mismatch\n");
        goto fail;
    }
    printf("  [OK] VTBS (P, r=%d NM) decoded in %.3f ms: 310-342=%dft  342-050=%dft  050-310=%dft\n",
           recs[0].radius_nm, (double)dt_us / 1000.0,
           recs[0].sectors[0].alt_ft, recs[0].sectors[1].alt_ft, recs[0].sectors[2].alt_ft);

    /* Navaid ('D') multi-row MSA (ABQ) & Enroute ('E') MSA (ACHES) */
    n = navdb_msa_read("ABQ", NAVDB_MSA_SEC_NAVAID, recs, 8);
    if (n < 3 || recs[0].max_alt_ft != 11900) {
        fprintf(stderr, "[FAIL] ABQ (D) multi-row MSA decode failed\n");
        goto fail;
    }
    printf("  [OK] ABQ (D): %lu MSA records, max=%d ft\n",
           (unsigned long)n, recs[0].max_alt_ft);

    n = navdb_msa_read("ACHES", NAVDB_MSA_SEC_ENROUTE, recs, 8);
    if (n != 1 || recs[0].sectors[0].alt_ft != 15600) {
        fprintf(stderr, "[FAIL] ACHES (E) enroute MSA decode failed\n");
        goto fail;
    }
    printf("  [OK] ACHES (E): 1 sector 360 deg = %d ft\n", recs[0].sectors[0].alt_ft);

    /* Blank radius default (EDDT -> 25 NM) & graceful recovery on LXGB malformed 3rd sector */
    n = navdb_msa_read("EDDT", NAVDB_MSA_SEC_AIRPORT, recs, 8);
    if (n != 1 || recs[0].radius_nm != 25 || recs[0].sectors[0].alt_ft != 2400) {
        fprintf(stderr, "[FAIL] EDDT default radius (25 NM) check failed\n");
        goto fail;
    }
    n = navdb_msa_read("LXGB", NAVDB_MSA_SEC_AIRPORT, recs, 8);
    if (n != 1 || recs[0].sector_count != 2 || recs[0].sectors[0].alt_ft != 9000) {
        fprintf(stderr, "[FAIL] LXGB graceful 2-sector recovery check failed\n");
        goto fail;
    }
    printf("  [OK] Edge cases verified: EDDT default r=%d NM (%d ft), LXGB recovered %u sectors\n",
           25, 2400, recs[0].sector_count);

    /* 3. Clockwise wrap-around bearing evaluation */
    printf("\n[3] Clockwise inbound-bearing sector evaluation:\n");
    if (navdb_msa_altitude_for_bearing("VTBS", 'P', 320.0) != 3900 ||
        navdb_msa_altitude_for_bearing("VTBS", 'P', 10.0)  != 1800 ||
        navdb_msa_altitude_for_bearing("VTBS", 'P', 355.0) != 1800 ||
        navdb_msa_altitude_for_bearing("VTBS", 'P', 180.0) != 2300 ||
        navdb_msa_altitude_for_bearing("EGLL", 'P', 210.0) != 2100 ||
        navdb_msa_altitude_for_bearing("EGLL", 'P', 300.0) != 2300 ||
        navdb_msa_altitude_for_bearing("EGLL", 'P', 90.0)  != 2100 ||
        navdb_msa_altitude_for_bearing("KLAX", 'P', 42.0)  != 7800) {
        fprintf(stderr, "[FAIL] Sector bearing altitude check failed\n");
        goto fail;
    }
    printf("  [OK] VTBS: 320->3900ft, 355/010 (360 wrap)->1800ft, 180->2300ft\n");
    printf("  [OK] EGLL: 210->2100ft, 300->2300ft, 090->2100ft | KLAX(360): 7800ft\n");

    /* 4. Geographic point-in-radius & route-leg auto-router clearance checks */
    printf("\n[4] Auto-router geographic point & route-leg MSA clearance:\n");
    if (using_real && file_exists(default_apts)) {
        rc = navdb_apt_load_from_file(default_apts, NULL, NULL);
    } else {
        rc = navdb_apt_load_from_mem(mem_apts, strlen(mem_apts), NULL, NULL);
    }
    if (rc == NAVDB_OK) {
        rc = navdb_nav_load_from_mem(mem_navs, strlen(mem_navs), NULL, NULL);
    }
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] Loading airport/VOR nodes for point MSA check failed\n");
        goto fail;
    }

    vtbs = navdb_apt_find_exact("VTBS");
    bkk  = navdb_vor_find_nearest("BKK", 13.89, 100.60, 1, NULL);
    if (vtbs == NULL || bkk == NULL) {
        fprintf(stderr, "[FAIL] Could not locate VTBS / BKK nodes\n");
        goto fail;
    }

    /* 10 NM south of VTBS => inbound bearing ~000 deg => sector 342-050 => 1800 ft */
    q_lat = vtbs->lat - (10.0 / 60.0);
    q_lon = vtbs->lon;
    alt   = navdb_msa_altitude_at_point(vtbs, q_lat, q_lon);
    if (alt != 1800) {
        fprintf(stderr, "[FAIL] Point 10 NM S of VTBS expected 1800 ft, got %d\n", alt);
        goto fail;
    }

    /* 10 NM SE of VTBS => inbound bearing ~325 deg => sector 310-342 => 3900 ft */
    q_lat = vtbs->lat - 0.13;
    q_lon = vtbs->lon + 0.09;
    alt   = navdb_msa_altitude_at_point(vtbs, q_lat, q_lon);
    if (alt != 3900) {
        fprintf(stderr, "[FAIL] Point 10 NM SE of VTBS expected 3900 ft, got %d\n", alt);
        goto fail;
    }

    /* 10 NM west of VTBS => inbound bearing ~090 deg => sector 050-310 => 2300 ft */
    q_lat = vtbs->lat;
    q_lon = vtbs->lon - 0.17;
    alt   = navdb_msa_altitude_at_point(vtbs, q_lat, q_lon);
    if (alt != 2300) {
        fprintf(stderr, "[FAIL] Point 10 NM W of VTBS expected 2300 ft, got %d\n", alt);
        goto fail;
    }

    /* Overhead VTBS => conservative max_alt_ft (3900 ft); 40 NM away => 0 (outside 25 NM) */
    if (navdb_msa_altitude_at_point(vtbs, vtbs->lat, vtbs->lon) != 3900 ||
        navdb_msa_altitude_at_point(vtbs, vtbs->lat + 1.0, vtbs->lon) != 0) {
        fprintf(stderr, "[FAIL] Overhead or outside-radius MSA check failed\n");
        goto fail;
    }

    /* Route leg VTBS -> BKK (NW outbound => inbound back to VTBS ~144 deg => 2300 ft) */
    alt = navdb_msa_leg_min_altitude(vtbs, bkk);
    if (alt < 2300) {
        fprintf(stderr, "[FAIL] Leg MSA VTBS -> BKK expected >= 2300 ft, got %d\n", alt);
        goto fail;
    }
    printf("  [OK] VTBS point MSA: 10NM S=1800ft, 10NM SE=3900ft, 10NM W=2300ft, Ovhd=3900ft, 60NM=0ft\n");
    printf("  [OK] Leg MSA VTBS -> BKK = %d ft\n", alt);

    /* 5. Wide-path & unsorted multi-block memory reloads */
    printf("\n[5] Wide-path & unsorted multi-block reloads:\n");
    if (write_lines_file(tmp_wide, wide_rows,
                         sizeof(wide_rows) / sizeof(wide_rows[0])) != 0) {
        fprintf(stderr, "[FAIL] Could not create wide MSA fixture\n");
        goto fail;
    }
    path_len = strlen(tmp_wide);
    for (i = 0; i <= path_len; i++) {
        wide_path[i] = (wchar_t)(unsigned char)tmp_wide[i];
    }
    rc = navdb_msa_load_from_file_w(wide_path);
    remove(tmp_wide);
    if (rc != NAVDB_OK || navdb_msa_count() != 1 ||
        navdb_msa_altitude_for_bearing("LIRF", 'P', 90.0) != 5800) {
        fprintf(stderr, "[FAIL] Wide-path MSA reload failed\n");
        goto fail;
    }

    rc = navdb_msa_load_from_mem(mem_scattered, strlen(mem_scattered));
    if (rc != NAVDB_OK || navdb_msa_count() != 3 ||
        navdb_msa_read("VTBS", 'P', NULL, 0) != 2 ||
        navdb_msa_altitude_for_bearing("VTBS", 'P', 10.0) != 4200) {
        fprintf(stderr, "[FAIL] Unsorted multi-block MSA reload failed\n");
        goto fail;
    }
    printf("  [OK] Wide reload (LIRF=5800ft) & multi-block memory reload (VTBS max=4200ft)\n");

    /* 6. Clean zero-leak teardown */
    navdb_shutdown();
    navdb_shutdown();
    parray_pool_shutdown();
    sbuf_pool_shutdown();
    if (using_temp) {
        remove(tmp_msa);
    }

    printf("\nAll Minimum Sector Altitude (MSA) tests passed!\n");
    return 0;

fail:
    navdb_shutdown();
    parray_pool_shutdown();
    sbuf_pool_shutdown();
    if (using_temp) {
        remove(tmp_msa);
    }
    return -1;
}

#ifndef MODULE
int main(int argc, char *argv[])
{
    dg_alloc_init();
    return msa_test(argc, argv);
}
#endif
