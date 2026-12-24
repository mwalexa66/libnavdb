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
 * @file sample_proc.c
 * @brief Standalone memory-mapped (@c dg_filemap) Terminal Procedures
 *        (@c sids.txt, @c stars.txt, @c apps.txt) multimap indexer,
 *        `SID -> Transition` and `Transition -> STAR -> Approach` chain
 *        builders, auto-router fix matching, node resolution, and independent
 *        reload test suite.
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

static int write_temp_fixtures(const char *sids_path,
                               const char *stars_path,
                               const char *apps_path)
{
    static const char * const sids_rows[] = {
        ";Synthetic sids.txt fixture\r\n",
        "\r\n",
        "[KLAX]\r\n",
        "T    CHATY5       CHATY5       06L,06R\r\n",
        "\r\n",
        "CHATY5                /H071/UA        530+   06L          ---         ---          \r\n",
        "CHATY5                /H041/VT        ---    06L          ---         ---          \r\n",
        "CHATY5          CHATY                 5400+  06L          34.242414   -118.583375  \r\n",
        "CHATY5                /H071/UA        530+   06R          ---         ---          \r\n",
        "CHATY5          CHATY                 5400+  06R          34.242414   -118.583375  \r\n",
        "CHATY5.GMN      CASTA                 8300+  ---          34.532797   -118.726592  \r\n",
        "CHATY5.GMN      GMN                   ---    ---          34.804028   -118.861361  \r\n",
        "CHATY5.RZS      FIM                   ---    ---          34.356694   -118.881292  \r\n",
        "CHATY5.RZS      RZS                   ---    ---          34.509533   -119.770989  \r\n"
    };
    static const char * const stars_rows[] = {
        ";Synthetic stars.txt fixture\r\n",
        "\r\n",
        "[EGLL]\r\n",
        "T    LOGA2H       LOGA2H       09L,09R,27L,27R\r\n",
        "\r\n",
        "LOGA2H          LOGAN                 25000  ---          51.747589   1.611828     \r\n",
        "LOGA2H          SABER                 16000  ---          51.703822   0.949497     \r\n",
        "LOGA2H          BRASO                 ---    ---          51.685158   0.683342     \r\n",
        "LOGA2H          WESUL                 ---    ---          51.670914   0.485908     \r\n",
        "LOGA2H          LAM                   7000   ---          51.646025   0.151703     \r\n",
        "\r\n",
        "[KLAX]\r\n",
        "T    ANJLL4       ANJLL4       24L,24R\r\n",
        "\r\n",
        "HAKMN.ANJLL4    HAKMN                 ---    ---          35.507864   -115.079733  \r\n",
        "HAKMN.ANJLL4    SHTNR                 ---    ---          35.124686   -115.577839  \r\n",
        "HAKMN.ANJLL4    SMASH                 ---    ---          34.774319   -116.023872  \r\n",
        "HAKMN.ANJLL4    SALYY                 ---    ---          34.416858   -116.477039  \r\n",
        "HAKMN.ANJLL4    GLESN                 30000+ ---          34.334733   -116.676381  \r\n",
        "ANJLL4          ANJLL                 24000+ ---          34.211203   -116.982778  \r\n",
        "ANJLL4          CAANN                 17000+ ---          34.165803   -117.150572  \r\n",
        "ANJLL4          BOYEL                 14000+ ---          34.105300   -117.370244  \r\n",
        "ANJLL4          CRCUS                 14000+ ---          34.073203   -117.498439  \r\n",
        "\r\n",
        "[VTBS]\r\n",
        "T    EAST2C       EAST2C       19,20L,20R\r\n",
        "\r\n",
        "RUKSA.EAST2C    RUKSA                 ---    ---          14.564167   101.920094   \r\n",
        "EAST2C          EASTE                 18000- ---          14.309667   101.286244   \r\n",
        "EAST2C          ESGEN                 5000+  ---          13.996256   100.931039   \r\n",
        "EAST2C          VTBS  /H015/VT        ---    19           13.685833   100.748889   \r\n",
        "EAST2C          VTBS  /H015/VT        ---    20L          13.685833   100.748889   \r\n"
    };
    static const char * const apps_rows[] = {
        ";Synthetic apps.txt fixture\r\n",
        "\r\n",
        "[EGLL]\r\n",
        "09L  ILS  LAM                   IAF    7000   51.646025   0.151703     LAM   \r\n",
        "09L  ILS  LAM30                 LAM    7000   51.599781   -0.647131    LAM   \r\n",
        "09L  ILS  LA34A                 LAM    6000+  51.593206   -0.753517    LAM    ------ --- FO\r\n",
        "09L  ILS  GWC40                 LAM    3500+  51.512372   -0.793511    LAM    ------ --- FO\r\n",
        "09L  ILS  CF09L                 LAM    3000   51.476222   -0.751481    LAM   \r\n",
        "09L  ILS  CF09L                 IAF    3000   51.476222   -0.751481    ----  \r\n",
        "09L  ILS  FF09L                 FAF    2500   51.476600   -0.684842    ----  \r\n",
        "09L  ILS  RW09L                 MAP    130    51.477500   -0.484992    ----  \r\n",
        "09L  ILS        /T088/UA        ---    1580+  ---         ---          ----  \r\n",
        "09L  ILS  LAM                   ---    3000+  51.646025   0.151703     ----  \r\n",
        "\r\n",
        "[VTBS]\r\n",
        "19   ILSZ LETMA                 IAF    4000+  14.016108   100.846425   LETMA \r\n",
        "19   ILSZ LAVOG                 LETMA  3000+  13.935053   100.825064   LETMA \r\n",
        "19   ILSZ LOTMU                 LETMA  2000+  13.853997   100.803717   LETMA \r\n",
        "19   ILSZ LOTMU                 IAF    2000+  13.853997   100.803717   ----  \r\n",
        "19   ILSZ BS790                 FAF    1600   13.770669   100.781792   ----  \r\n",
        "19   ILSZ RW19                  MAP    54     13.691714   100.761033   ----   ------ --- FO\r\n",
        "19   ILSZ DE019                 ---    ---    13.656697   100.751831   ----   ------ --- FO\r\n"
    };

    if (write_lines_file(sids_path, sids_rows,
                         sizeof(sids_rows) / sizeof(sids_rows[0])) != 0) {
        return -1;
    }
    if (write_lines_file(stars_path, stars_rows,
                         sizeof(stars_rows) / sizeof(stars_rows[0])) != 0) {
        remove(sids_path);
        return -1;
    }
    if (write_lines_file(apps_path, apps_rows,
                         sizeof(apps_rows) / sizeof(apps_rows[0])) != 0) {
        remove(sids_path);
        remove(stars_path);
        return -1;
    }
    return 0;
}

static void print_leg_chain(const char *label, const navdb_proc_leg *legs, size_t n)
{
    size_t i;

    printf("  [OK] %s (%lu legs):\n      ", label, (unsigned long)n);
    for (i = 0; i < n; i++) {
        if (i > 0) {
            printf(" -> ");
        }
        if (legs[i].wpt_id[0] != '\0') {
            printf("%s", legs[i].wpt_id);
        } else if (legs[i].instr[0] != '\0') {
            printf("(%s)", legs[i].instr);
        } else {
            printf("(?)");
        }
        if ((legs[i].flags & NAVDB_LEG_FAF) != 0) {
            printf("[FAF]");
        } else if ((legs[i].flags & NAVDB_LEG_MAP) != 0) {
            printf("[MAP]");
        }
    }
    printf("\n");
}

static int proc_test(int argc, char *argv[])
{
    const char *default_sids  = "../navdata/sids.txt";
    const char *default_stars = "../navdata/stars.txt";
    const char *default_apps  = "../navdata/apps.txt";
    const char *default_navs  = "../navdata/navs.txt";
    const char *default_ints  = "../navdata/ints.txt";
    const char *tmp_sids      = "_sample_proc_sids.txt";
    const char *tmp_stars     = "_sample_proc_stars.txt";
    const char *tmp_apps      = "_sample_proc_apps.txt";
    const char *tmp_wide      = "_sample_proc_wide.txt";
    const char *sids_path;
    const char *stars_path;
    const char *apps_path;
    int using_real;
    int using_temp;
    int rc;
    dg_dt_u64 t0_us;
    dg_dt_u64 dt_us;
    navdb_proc_info infos[32];
    navdb_app_info app_infos[32];
    navdb_proc_trans trans[16];
    navdb_proc_leg legs[64];
    size_t n;
    size_t n_miss;
    size_t i;
    size_t path_len;
    char matched_proc[NAVDB_PROC_ID_MAX];
    char matched_trans[NAVDB_ID_MAX];
    int found_lam_vor;
    int found_logan_int;
    wchar_t wide_path[512];

    const char *mem_navs =
        ";Synthetic EGLL LAM VOR\n"
        "LAM       LAMBOURNE                               51.646025    0.151703      VOR 115.60 EUR\n";
    const char *mem_ints =
        ";Synthetic EGLL LOGAN INT\n"
        "LOGAN     LOGAN                                   51.747589    1.611828      EUR\n";

    static const char * const wide_sid_rows[] = {
        ";Wide SID reload\r\n",
        "[LIRF]\r\n",
        "T    GILIO5A      GILIO5A      16R\r\n",
        "GILIO5A         GILIO                 5000+  16R          41.700000   12.100000    \r\n"
    };
    const char *mem_app_reload =
        ";In-memory APP reload\n"
        "[LIRF]\n"
        "16R  ILS  TAQ                   IAF    4000+  42.200000   11.730000    TAQ   \n"
        "16R  ILS  CI16R                 TAQ    3000   41.950000   12.160000    TAQ   \n"
        "16R  ILS  CI16R                 IAF    3000   41.950000   12.160000    ----  \n"
        "16R  ILS  FI16R                 FAF    2000   41.890000   12.190000    ----  \n"
        "16R  ILS  RW16R                 MAP    60     41.815517   12.226364    ----  \n";

    printf("=== %s v%s - Terminal Procedures (SID / STAR / APP) Suite ===\n",
           libnavdb_getname(NULL), libnavdb_getversion(NULL));

    using_real = 0;
    using_temp = 0;
    if (argc >= 4) {
        sids_path  = argv[1];
        stars_path = argv[2];
        apps_path  = argv[3];
    } else if (file_exists(default_sids) &&
               file_exists(default_stars) &&
               file_exists(default_apps)) {
        sids_path  = default_sids;
        stars_path = default_stars;
        apps_path  = default_apps;
        using_real = 1;
    } else {
        if (write_temp_fixtures(tmp_sids, tmp_stars, tmp_apps) != 0) {
            fprintf(stderr, "[FAIL] Could not create temporary procedure fixtures\n");
            return -1;
        }
        sids_path  = tmp_sids;
        stars_path = tmp_stars;
        apps_path  = tmp_apps;
        using_temp = 1;
    }

    /* 1. Memory-map & [ICAO]-index all three procedure files */
    printf("\n[1] Indexing %s, %s, %s via dg_filemap + multimap:\n",
           sids_path, stars_path, apps_path);
    t0_us = dg_dt_tick_us64();
    rc = navdb_sid_load_from_file(sids_path);
    if (rc == NAVDB_OK) {
        rc = navdb_star_load_from_file(stars_path);
    }
    if (rc == NAVDB_OK) {
        rc = navdb_app_load_from_file(apps_path);
    }
    dt_us = dg_dt_tick_us64() - t0_us;
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] Loading SID/STAR/APP files failed (%d)\n", rc);
        goto fail;
    }
    printf("  [OK] Indexed ALL 3 files in %.3f ms: SID apts=%lu  STAR apts=%lu  APP apts=%lu\n",
           (double)dt_us / 1000.0,
           (unsigned long)navdb_sid_airport_count(),
           (unsigned long)navdb_star_airport_count(),
           (unsigned long)navdb_app_airport_count());

    if (using_real &&
        (navdb_sid_airport_count() != 2937 || navdb_star_airport_count() != 2223)) {
        fprintf(stderr, "[FAIL] Expected 2937 SID and 2223 STAR airports on AIRAC 2612\n");
        goto fail;
    }

    /* 2. On-demand enumeration of procedures & transitions */
    printf("\n[2] On-demand procedure & transition enumeration:\n");
    n = navdb_sid_list("KLAX", infos, sizeof(infos) / sizeof(infos[0]));
    if (n == 0 || !navdb_sid_exists("KLAX", "CHATY5") ||
        !navdb_sid_exists("KLAX", "CHATY5.GMN")) {
        fprintf(stderr, "[FAIL] KLAX CHATY5 SID listing/existence check failed\n");
        goto fail;
    }
    n = navdb_sid_list_transitions("KLAX", "CHATY5", trans, sizeof(trans) / sizeof(trans[0]));
    if (n < 2) {
        fprintf(stderr, "[FAIL] Expected >= 2 transitions for KLAX CHATY5\n");
        goto fail;
    }
    printf("  [OK] KLAX CHATY5 transitions (%lu): first=%s\n",
           (unsigned long)n, trans[0].id);

    n = navdb_app_list("EGLL", "09L", app_infos, sizeof(app_infos) / sizeof(app_infos[0]));
    if (n == 0) {
        fprintf(stderr, "[FAIL] EGLL 09L approach listing failed\n");
        goto fail;
    }
    n = navdb_app_list_transitions("EGLL", "09L", "ILS", trans, sizeof(trans) / sizeof(trans[0]));
    if (n == 0) {
        fprintf(stderr, "[FAIL] EGLL 09L ILS transitions listing failed\n");
        goto fail;
    }
    printf("  [OK] EGLL 09L ILS transitions (%lu): first=%s\n",
           (unsigned long)n, trans[0].id);

    /* 3. Full Departure Chain: SID -> Enroute Transition */
    printf("\n[3] Full Departure chain (SID -> Transition):\n");
    n = navdb_sid_build_route("KLAX", "CHATY5", "06L", "GMN",
                              NAVDB_PROC_OPT_DEFAULT, legs, sizeof(legs) / sizeof(legs[0]));
    if (n != 5 || strcmp(legs[2].wpt_id, "CHATY") != 0 ||
        strcmp(legs[4].wpt_id, "GMN") != 0 ||
        legs[4].segment != NAVDB_PROC_SEG_SID_TRANS) {
        fprintf(stderr, "[FAIL] KLAX CHATY5 (06L) -> GMN build failed (n=%lu)\n",
                (unsigned long)n);
        goto fail;
    }
    print_leg_chain("KLAX CHATY5 (06L) -> GMN [all legs]", legs, n);

    n = navdb_sid_build_route("KLAX", "CHATY5.GMN", "06L", NULL,
                              NAVDB_PROC_OPT_COORDS_ONLY, legs, sizeof(legs) / sizeof(legs[0]));
    if (n != 3 || strcmp(legs[0].wpt_id, "CHATY") != 0 ||
        strcmp(legs[1].wpt_id, "CASTA") != 0 ||
        strcmp(legs[2].wpt_id, "GMN") != 0) {
        fprintf(stderr, "[FAIL] Dot-notation CHATY5.GMN COORDS_ONLY failed (n=%lu)\n",
                (unsigned long)n);
        goto fail;
    }
    print_leg_chain("KLAX CHATY5.GMN (06L) [coords only]", legs, n);

    /* 4. Full STAR Chain: Transition -> STAR (+ runway filtering) */
    printf("\n[4] Full STAR chain (Transition -> STAR + runway filter):\n");
    n = navdb_star_build_route("KLAX", "HAKMN.ANJLL4", NULL, "24R",
                               NAVDB_PROC_OPT_COORDS_ONLY, legs, sizeof(legs) / sizeof(legs[0]));
    if (n != 9 || strcmp(legs[0].wpt_id, "HAKMN") != 0 ||
        legs[0].segment != NAVDB_PROC_SEG_STAR_TRANS ||
        strcmp(legs[5].wpt_id, "ANJLL") != 0 ||
        strcmp(legs[8].wpt_id, "CRCUS") != 0) {
        fprintf(stderr, "[FAIL] KLAX HAKMN.ANJLL4 build failed (n=%lu)\n",
                (unsigned long)n);
        goto fail;
    }
    print_leg_chain("KLAX HAKMN -> ANJLL4", legs, n);

    if (using_real) {
        n = navdb_star_build_route("EDDF", "DEBH2A", NULL, "25C",
                                   NAVDB_PROC_OPT_COORDS_ONLY, legs,
                                   sizeof(legs) / sizeof(legs[0]));
        if (n < 10 || strcmp(legs[n - 1].wpt_id, "DF526") != 0 ||
            legs[n - 1].segment != NAVDB_PROC_SEG_STAR_RWY) {
            fprintf(stderr, "[FAIL] EDDF DEBH2A runway 25C filter failed\n");
            goto fail;
        }
        printf("  [OK] EDDF DEBH2A (RWY 25C) filtered cleanly to exit fix %s (%lu legs)\n",
               legs[n - 1].wpt_id, (unsigned long)n);
    }

    /* 5. Complete Arrival Chain: Enroute Trans -> STAR -> App Trans -> Final [+ Missed] */
    printf("\n[5] Complete Arrival chains (Trans -> STAR -> Auto/Explicit App -> Final):\n");
    t0_us = dg_dt_tick_us64();
    n = navdb_arrival_build_route("EGLL", "LOGA2H", NULL, "09L", "ILS", NULL,
                                  NAVDB_PROC_OPT_COORDS_ONLY, legs,
                                  sizeof(legs) / sizeof(legs[0]));
    dt_us = dg_dt_tick_us64() - t0_us;
    if (n != 11 || strcmp(legs[0].wpt_id, "LOGAN") != 0 ||
        strcmp(legs[4].wpt_id, "LAM") != 0 ||
        strcmp(legs[5].wpt_id, "LAM30") != 0 ||
        strcmp(legs[8].wpt_id, "CF09L") != 0 ||
        strcmp(legs[9].wpt_id, "FF09L") != 0 ||
        (legs[9].flags & NAVDB_LEG_FAF) == 0 ||
        strcmp(legs[10].wpt_id, "RW09L") != 0 ||
        (legs[10].flags & NAVDB_LEG_MAP) == 0) {
        fprintf(stderr, "[FAIL] Auto-stitched EGLL LOGA2H -> 09L ILS failed (n=%lu)\n",
                (unsigned long)n);
        goto fail;
    }
    printf("  [OK] Auto-matched LAM transition in %.3f ms (junctions LAM & CF09L deduplicated)\n",
           (double)dt_us / 1000.0);
    print_leg_chain("EGLL LOGA2H -> [auto LAM] -> 09L ILS", legs, n);

    n_miss = navdb_arrival_build_route("EGLL", "LOGA2H", NULL, "09L", "ILS", NULL,
                                       NAVDB_PROC_OPT_INCLUDE_MISSED, legs,
                                       sizeof(legs) / sizeof(legs[0]));
    if (n_miss <= n || (legs[n_miss - 1].flags & NAVDB_LEG_MISSED) == 0) {
        fprintf(stderr, "[FAIL] Missed approach inclusion check failed (%lu vs %lu)\n",
                (unsigned long)n_miss, (unsigned long)n);
        goto fail;
    }
    printf("  [OK] With INCLUDE_MISSED: %lu total legs (missed segment flagged)\n",
           (unsigned long)n_miss);

    /* 4-stage arrival at VTBS: RUKSA -> EAST2C (19) -> LETMA -> 19 ILSZ */
    n = navdb_arrival_build_route("VTBS", "EAST2C", "RUKSA", "19", "ILSZ", "LETMA",
                                  NAVDB_PROC_OPT_COORDS_ONLY, legs,
                                  sizeof(legs) / sizeof(legs[0]));
    if (n < 8 || strcmp(legs[0].wpt_id, "RUKSA") != 0 ||
        legs[0].segment != NAVDB_PROC_SEG_STAR_TRANS ||
        strcmp(legs[n - 1].wpt_id, "RW19") != 0 ||
        (legs[n - 1].flags & NAVDB_LEG_MAP) == 0) {
        fprintf(stderr, "[FAIL] VTBS 4-stage arrival chain failed (n=%lu)\n",
                (unsigned long)n);
        goto fail;
    }
    print_leg_chain("VTBS RUKSA -> EAST2C (19) -> LETMA -> 19 ILSZ", legs, n);

    /* 6. Auto-Router Fix Matching & ICAO navdb_node Resolution */
    printf("\n[6] Auto-router fix matching & ICAO navdb_node resolution:\n");
    if (!navdb_sid_find_for_fix("KLAX", "GMN", "06L",
                                matched_proc, sizeof(matched_proc),
                                matched_trans, sizeof(matched_trans))) {
        fprintf(stderr, "[FAIL] navdb_sid_find_for_fix(KLAX, GMN, 06L) failed\n");
        goto fail;
    }
    n = navdb_sid_build_route("KLAX", matched_proc, "06L", matched_trans,
                              NAVDB_PROC_OPT_COORDS_ONLY, legs,
                              sizeof(legs) / sizeof(legs[0]));
    if (n == 0 || strcmp(legs[n - 1].wpt_id, "GMN") != 0) {
        fprintf(stderr, "[FAIL] Auto-SID for KLAX 06L -> GMN did not end at GMN\n");
        goto fail;
    }
    printf("  [OK] Auto-SID for KLAX 06L -> GMN : %s%s%s (%lu fixes)\n",
           matched_proc,
           (matched_trans[0] != '\0') ? "." : " (direct)",
           matched_trans,
           (unsigned long)n);

    if (!navdb_sid_find_for_fix("KLAX", "RZS", "06L",
                                matched_proc, sizeof(matched_proc),
                                matched_trans, sizeof(matched_trans)) ||
        matched_trans[0] == '\0') {
        fprintf(stderr, "[FAIL] navdb_sid_find_for_fix(KLAX, RZS, 06L) failed\n");
        goto fail;
    }
    n = navdb_sid_build_route("KLAX", matched_proc, "06L", matched_trans,
                              NAVDB_PROC_OPT_COORDS_ONLY, legs,
                              sizeof(legs) / sizeof(legs[0]));
    if (n == 0 || strcmp(legs[n - 1].wpt_id, "RZS") != 0) {
        fprintf(stderr, "[FAIL] Auto-SID transition for KLAX 06L -> RZS did not end at RZS\n");
        goto fail;
    }
    printf("  [OK] Auto-SID transition for KLAX 06L -> RZS : %s.%s (%lu fixes)\n",
           matched_proc, matched_trans, (unsigned long)n);

    if (!navdb_star_find_for_fix("KLAX", "HAKMN", "24R",
                                 matched_proc, sizeof(matched_proc),
                                 matched_trans, sizeof(matched_trans)) ||
        strcmp(matched_proc, "ANJLL4") != 0 ||
        strcmp(matched_trans, "HAKMN") != 0) {
        fprintf(stderr, "[FAIL] navdb_star_find_for_fix(KLAX, HAKMN, 24R) failed\n");
        goto fail;
    }
    printf("  [OK] Auto-STAR for KLAX 24R <- HAKMN : %s.%s\n", matched_trans, matched_proc);

    if (!navdb_star_find_for_fix("EGLL", "LOGAN", "09L",
                                 matched_proc, sizeof(matched_proc),
                                 matched_trans, sizeof(matched_trans)) ||
        strcmp(matched_proc, "LOGA2H") != 0 ||
        matched_trans[0] != '\0') {
        fprintf(stderr, "[FAIL] navdb_star_find_for_fix(EGLL, LOGAN, 09L) failed\n");
        goto fail;
    }
    printf("  [OK] Auto-STAR for EGLL 09L <- LOGAN : %s (direct)\n", matched_proc);

    /* Load navs & ints and verify NAVDB_PROC_OPT_RESOLVE_NODES */
    if (using_real && file_exists(default_navs) && file_exists(default_ints)) {
        rc = navdb_nav_load_from_file(default_navs, NULL, NULL);
        if (rc == NAVDB_OK) {
            rc = navdb_int_load_from_file(default_ints, NULL, NULL);
        }
    } else {
        rc = navdb_nav_load_from_mem(mem_navs, strlen(mem_navs), NULL, NULL);
        if (rc == NAVDB_OK) {
            rc = navdb_int_load_from_mem(mem_ints, strlen(mem_ints), NULL, NULL);
        }
    }
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] Loading navs/ints for node resolution failed (%d)\n", rc);
        goto fail;
    }

    n = navdb_arrival_build_route("EGLL", "LOGA2H", NULL, "09L", "ILS", NULL,
                                  NAVDB_PROC_OPT_COORDS_ONLY | NAVDB_PROC_OPT_RESOLVE_NODES,
                                  legs, sizeof(legs) / sizeof(legs[0]));
    found_lam_vor   = 0;
    found_logan_int = 0;
    for (i = 0; i < n; i++) {
        if (strcmp(legs[i].wpt_id, "LAM") == 0 &&
            legs[i].node != NULL && legs[i].node->kind == NAVDB_KIND_VOR) {
            found_lam_vor = 1;
        }
        if (strcmp(legs[i].wpt_id, "LOGAN") == 0 &&
            legs[i].node != NULL && legs[i].node->kind == NAVDB_KIND_INT) {
            found_logan_int = 1;
        }
    }
    if (!found_lam_vor || !found_logan_int) {
        fprintf(stderr, "[FAIL] Procedure leg node resolution (LOGAN=INT, LAM=VOR) failed\n");
        goto fail;
    }
    printf("  [OK] RESOLVE_NODES verified: LOGAN -> INT node, LAM -> VOR node\n");

    /* 7. Independent wide-path & in-memory reloads */
    printf("\n[7] Independent wide-path & in-memory reloads:\n");
    if (write_lines_file(tmp_wide, wide_sid_rows,
                         sizeof(wide_sid_rows) / sizeof(wide_sid_rows[0])) != 0) {
        fprintf(stderr, "[FAIL] Could not write wide SID fixture\n");
        goto fail;
    }
    path_len = strlen(tmp_wide);
    for (i = 0; i <= path_len; i++) {
        wide_path[i] = (wchar_t)(unsigned char)tmp_wide[i];
    }
    rc = navdb_sid_load_from_file_w(wide_path);
    remove(tmp_wide);
    if (rc != NAVDB_OK || navdb_sid_airport_count() != 1 ||
        !navdb_sid_exists("LIRF", "GILIO5A") ||
        !navdb_star_is_loaded() || !navdb_app_is_loaded()) {
        fprintf(stderr, "[FAIL] Independent wide SID reload failed\n");
        goto fail;
    }
    rc = navdb_app_load_from_mem(mem_app_reload, strlen(mem_app_reload));
    n  = navdb_app_build_route("LIRF", "16R", "ILS", "TAQ",
                               NAVDB_PROC_OPT_COORDS_ONLY, legs,
                               sizeof(legs) / sizeof(legs[0]));
    if (rc != NAVDB_OK || navdb_app_airport_count() != 1 || n != 4 ||
        strcmp(legs[0].wpt_id, "TAQ") != 0 ||
        strcmp(legs[1].wpt_id, "CI16R") != 0 ||
        strcmp(legs[3].wpt_id, "RW16R") != 0) {
        fprintf(stderr, "[FAIL] Independent in-memory APP reload failed (n=%lu)\n",
                (unsigned long)n);
        goto fail;
    }
    printf("  [OK] Wide SID reload (LIRF=1) & memory APP reload (LIRF 16R ILS TAQ=%lu legs) preserved STARs (%lu apts)\n",
           (unsigned long)n, (unsigned long)navdb_star_airport_count());

    /* 8. Clean zero-leak teardown */
    navdb_shutdown();
    navdb_shutdown();
    parray_pool_shutdown();
    sbuf_pool_shutdown();
    if (using_temp) {
        remove(tmp_sids);
        remove(tmp_stars);
        remove(tmp_apps);
    }

    printf("\nAll Terminal Procedures (SID / STAR / APP) tests passed!\n");
    return 0;

fail:
    navdb_shutdown();
    parray_pool_shutdown();
    sbuf_pool_shutdown();
    if (using_temp) {
        remove(tmp_sids);
        remove(tmp_stars);
        remove(tmp_apps);
    }
    return -1;
}

#ifndef MODULE
int main(int argc, char *argv[])
{
    dg_alloc_init();
    return proc_test(argc, argv);
}
#endif
