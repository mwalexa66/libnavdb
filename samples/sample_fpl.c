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
 * @file sample_fpl.c
 * @brief Standalone test & demonstration suite for the Flight Plan, strict
 *        AIRAC-validated ICAO route tokenizer (@c dg_regexp), NAT/PACOT track
 *        parsers, and IFR TSP auto-router (@c dg_tsp_solve).
 *
 * Uses live AIRAC data under @c ../navdata/ when present (running full
 * @c VTBS -> @c VTSP auto-routing, multi-stop TSP, round-trip ICAO parsing,
 * oceanic NAT/PACOT expansion, and strict rejection tests), or falls back to
 * an in-memory synthetic mini-AIRAC dataset for standalone/CI Valgrind runs.
 */

#include "libnavdb.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [line %d]: %s\n", __LINE__, (msg)); \
        g_failures++; \
    } \
} while (0)

static int file_exists(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (fp != NULL) {
        fclose(fp);
        return 1;
    }
    return 0;
}

static const char *phase_label(unsigned int phase)
{
    switch (phase) {
        case NAVDB_FPL_PHASE_DEP:        return "DEP";
        case NAVDB_FPL_PHASE_SID:        return "SID";
        case NAVDB_FPL_PHASE_SID_TRANS:  return "SIDTR";
        case NAVDB_FPL_PHASE_ENROUTE:    return "ENRT";
        case NAVDB_FPL_PHASE_OCEANIC:    return "OCN";
        case NAVDB_FPL_PHASE_STAR_TRANS: return "STRTR";
        case NAVDB_FPL_PHASE_STAR:       return "STAR";
        case NAVDB_FPL_PHASE_APP_TRANS:  return "APPTR";
        case NAVDB_FPL_PHASE_APP_FINAL:  return "APP";
        case NAVDB_FPL_PHASE_APP_MISSED: return "MISS";
        case NAVDB_FPL_PHASE_DEST:       return "DEST";
        default:                         return "???";
    }
}

static void print_flight_plan(const char *title, const navdb_fpl *fpl)
{
    size_t i;
    size_t n;
    size_t an;
    char icao_str[1024];

    printf("\n=== %s ===\n", title);
    printf("Route   : %s (rwy %s, %.1fm) -> %s (rwy %s, %.1fm)\n",
           fpl->dep_icao, fpl->dep_rwy[0] ? fpl->dep_rwy : "-", fpl->dep_elev_m,
           fpl->dest_icao, fpl->dest_rwy[0] ? fpl->dest_rwy : "-", fpl->dest_elev_m);
    printf("Procs   : SID=%s%s%s  STAR=%s%s%s  APP=%s%s%s\n",
           fpl->sid_id[0] ? fpl->sid_id : "-",
           fpl->sid_trans[0] ? "." : "", fpl->sid_trans,
           fpl->star_trans[0] ? fpl->star_trans : "",
           fpl->star_trans[0] ? "." : "",
           fpl->star_id[0] ? fpl->star_id : "-",
           fpl->app_type[0] ? fpl->app_type : "-",
           fpl->app_trans[0] ? " via " : "", fpl->app_trans);
    printf("Summary : %.1f NM | Cruise %d ft (%c%d) | Max MSA %d ft | Legs %lu\n",
           fpl->total_dist_nm, fpl->cruise_alt_ft,
           fpl->cruise_speed_unit ? fpl->cruise_speed_unit : '-',
           fpl->cruise_speed, fpl->max_msa_ft,
           (unsigned long)navdb_fpl_leg_count(fpl));

    an = navdb_fpl_alt_count(fpl);
    if (an > 0) {
        printf("Altns   :");
        for (i = 0; i < an; i++) {
            const navdb_fpl_alt *a = navdb_fpl_alt_at(fpl, i);
            printf(" %s (%.1f NM, %.1fm)", a->icao, a->dist_from_dest_nm, a->elevation_m);
        }
        printf("\n");
    }

    (void)navdb_fpl_to_icao_string(fpl, icao_str, sizeof(icao_str));
    printf("ICAO    : %s\n", icao_str);
    printf("%-3s %-5s %-11s %-10s %-4s %6s %6s %7s %7s %5s %5s %6s %7s\n",
           "#", "Phase", "ID", "Via", "Reg", "ElevM", "Dist", "CumNM",
           "TrkT/M", "MV", "MSA", "AltFt", "Freq");

    n = navdb_fpl_leg_count(fpl);
    for (i = 0; i < n; i++) {
        const navdb_fpl_leg *lg = navdb_fpl_leg_at(fpl, i);
        printf("%-3u %-5s %-11s %-10s %-4s %6.1f %6.1f %7.1f %03.0f/%03.0f %+5.1f %5d %6d %7.2f\n",
               lg->seq,
               phase_label(lg->phase),
               lg->id[0] ? lg->id : "(VEC)",
               lg->via[0] ? lg->via : "-",
               lg->region[0] ? lg->region : "-",
               lg->elevation_m,
               lg->dist_nm,
               lg->cum_dist_nm,
               lg->true_track,
               lg->mag_track,
               lg->mag_var,
               lg->msa_ft,
               lg->planned_alt_ft,
               lg->freq);
    }
}

typedef struct leg_cb_state {
    size_t count;
    double last_cum_nm;
    void  *tag_ptr;
} leg_cb_state;

static void on_leg_found_cb(navdb_fpl_leg *leg, size_t idx, void *user_ctx)
{
    leg_cb_state *st = (leg_cb_state *)user_ctx;
    if (st != NULL && leg != NULL) {
        if (leg->seq == (unsigned int)idx) {
            st->count++;
        }
        st->last_cum_nm = leg->cum_dist_nm;
        if (st->tag_ptr != NULL) {
            leg->user_data = st->tag_ptr;
        }
    }
}

static void on_tok_count_cb(const char *token, size_t idx, void *user_ctx)
{
    size_t *cnt = (size_t *)user_ctx;
    (void)token;
    (void)idx;
    if (cnt != NULL) {
        (*cnt)++;
    }
}

static void on_auto_stage_cb(const char *stage, void *user_ctx)
{
    leg_cb_state *st = (leg_cb_state *)user_ctx;
    (void)stage;
    if (st != NULL) {
        st->last_cum_nm += 0.0; /* keep pointer valid */
    }
}

/* Synthetic fallback mini-AIRAC (used only if ../navdata/ is not installed) */
static const char g_syn_navs[] =
    "BKK  BANGKOK                    117.70   13.912500  100.606667 PAC\n"
    "CPN  CHUMPHON                   110.00   10.711389   99.361667 PAC\n"
    "RAN  RANONG                     113.40    9.776944   98.584444 PAC\n"
    "PUT  PHUKET                     116.90    8.113611   98.306389 PAC\n";

static const char g_syn_ints[] =
    "UKERA UKERA                       12.200000  100.200000 PAC\n"
    "MENEX MENEX                       11.141944   99.761944 PAC\n"
    "IGEVI IGEVI                        8.600000   98.400000 PAC\n"
    "MALOT MALOT                       53.000000  -15.000000 EUR\n"
    "TUDEP TUDEP                       51.166667  -53.233333 CAN\n"
    "LILIA LILIA                       22.507700 -161.583183 PAC\n"
    "ADNAP ADNAP                       37.197467  145.666311 PAC\n";

static const char g_syn_awys[] =
    "G458   1 UKERA  12.200000  100.200000 B \n"
    "G458   2 MENEX  11.141944   99.761944 B \n"
    "W34    1 MENEX  11.141944   99.761944 B \n"
    "W34    2 CPN    10.711389   99.361667 B \n"
    "W34    3 RAN     9.776944   98.584444 B \n"
    "W34    4 IGEVI   8.600000   98.400000 B \n";

static const char * const g_syn_apts_rows[] = {
    "VTBS SUVARNABHUMI_INTL     13.685833  100.748889     8 19L 13.7000 100.7500 13123 195 110.10\n",
    "VTSP PHUKET_INTL            8.112500   98.309167    84 27   8.1130  98.3200  9843 270 109.90\n",
    "VTBD DON_MUEANG_INTL       13.912500  100.606667     9 21R 13.9200 100.6100 12139 210 109.30\n",
    "EGLL HEATHROW              51.477500   -0.461389    83 09L 51.4775  -0.4850 12802 090 110.30\n",
    "KJFK KENNEDY_INTL          40.639751  -73.778925    13 31L 40.6250 -73.7600 14511 310 111.35\n",
    "PHNL HONOLULU              21.318681 -157.922428    13 08L 21.3200 -157.9400 12312 080 111.70\n",
    "RJAA NARITA_INTL           35.764722  140.386389   141 34L 35.7500  140.3900 13123 340 111.90\n",
    NULL
};

static const char g_syn_sids[] =
    "[VTBS]\n"
    "T UKER3E 19L\n"
    "19L UKERA  12.200000 100.200000\n";

static const char g_syn_stars[] =
    "[VTSP]\n"
    "T IGEV1C 27\n"
    "27 IGEVI  8.600000  98.400000\n"
    "27 PUT    8.113611  98.306389\n";

static const char g_syn_apps[] =
    "[VTSP]\n"
    "27 ILS 109.90\n"
    "PUT  8.113611 98.306389 IAF\n"
    "RW27 8.113000 98.320000 MAP\n";

static const char g_syn_msa[] =
    "VTBS P 25 000 360 039\n"
    "VTSP P 25 000 360 046\n"
    "CPN  D 25 000 360 114\n";

static void run_oceanic_track_tests(navdb_fpl *fpl)
{
    static const char nat_txt[] =
        "TMI IS 122\n"
        "A MALOT 52/20 51/30 51/40 51/50 TUDEP\n"
        "EAST LVLS NIL\n"
        "WEST LVLS 320 330 340 350 360 370\n"
        "B RESNO 55/20 54/30 53/40 51/50 JANJO\n"
        "EAST LVLS 340 350 360 370\n"
        "WEST LVLS NIL\n";

    static const char nat_json[] =
        "[{\"ident\":\"C\",\"route\":{\"nodes\":["
        "{\"ident\":\"MALOT\"},{\"ident\":\"52/20\"},{\"ident\":\"TUDEP\"}"
        "]},\"eastLevels\":[\"350\",\"370\"],\"westLevels\":[]}]";

    static const char pacot_tdm[] =
        "(TDM TRK A 260614124001\n"
        "2606141900 2606150800\n"
        "LILIA 27N170W 29N180E 32N170E 35N160E ADNAP\n"
        "RTS/ PHNL KEOLA2 LILIA.\n"
        "RMK/0)\n";

    const navdb_oceanic_track *ta;
    const navdb_oceanic_track *tc;
    const navdb_oceanic_track *pa;
    navdb_fpl_diag diag;
    int cnt;
    int rc;

    printf("\n--- Oceanic NAT & PACOT Track Parsing & Expansion ---\n");
    navdb_track_clear();

    cnt = navdb_track_parse_nat(nat_txt, strlen(nat_txt));
    CHECK(cnt == 2, "Expected 2 NAT tracks from FAA NMS text");

    ta = navdb_track_find("NATA");
    CHECK(ta != NULL, "NATA lookup failed");
    CHECK(navdb_track_find("TRACKA") == ta, "TRACKA alias lookup failed");
    if (ta != NULL) {
        CHECK(ta->kind == 'N', "NATA kind must be 'N'");
        CHECK(ta->direction == 'W', "NATA direction must be 'W'");
        CHECK(ta->min_fl == 320 && ta->max_fl == 370, "NATA FL bounds mismatch");
        CHECK(strcmp(ta->tmi, "122") == 0, "NATA TMI must be 122");
        printf("Parsed %s (%c, FL%d-%d, TMI %s): %s\n",
               ta->id, ta->direction, ta->min_fl, ta->max_fl, ta->tmi, ta->route_str);
    }

    cnt = navdb_track_parse_nat(nat_json, strlen(nat_json));
    CHECK(cnt == 1, "Expected 1 NAT track from JSON feed");
    tc = navdb_track_find("NATC");
    CHECK(tc != NULL && tc->direction == 'E' && tc->min_fl == 350, "NATC JSON parse failed");

    cnt = navdb_track_parse_pacot(pacot_tdm, strlen(pacot_tdm));
    CHECK(cnt == 1, "Expected 1 PACOT track from FAA TDM text");
    pa = navdb_track_find("PACOTA");
    CHECK(pa != NULL, "PACOTA lookup failed");
    CHECK(navdb_track_find("TRKA") == pa, "TRKA alias lookup failed");
    if (pa != NULL) {
        CHECK(pa->kind == 'P', "PACOTA kind must be 'P'");
        printf("Parsed %s (%c, FL%d-%d, TMI %s): %s\n",
               pa->id, pa->direction, pa->min_fl, pa->max_fl, pa->tmi, pa->route_str);
    }

    /* Expand NAT track inside an EGLL -> KJFK route */
    rc = navdb_fpl_parse_icao(fpl,
                              "EGLL M084F360 DCT MALOT NATA TUDEP DCT KJFK",
                              NULL, &diag);
    CHECK(rc == NAVDB_OK, "EGLL -> KJFK via NATA failed");
    CHECK(navdb_fpl_leg_count(fpl) >= 8, "NATA expansion must produce >= 8 legs");
    CHECK(fpl->total_dist_nm > 2800.0 && fpl->total_dist_nm < 3600.0,
          "EGLL -> KJFK via NATA distance sanity check (expected 2800..3600 NM)");
    CHECK((fpl->flags & NAVDB_FPL_FLAG_HAS_OCEANIC) != 0U, "HAS_OCEANIC flag expected");
    printf("EGLL -> KJFK via NATA: %lu legs, %.1f NM\n",
           (unsigned long)navdb_fpl_leg_count(fpl), fpl->total_dist_nm);

    /* Expand PACOT track inside a PHNL -> RJAA route */
    rc = navdb_fpl_parse_icao(fpl,
                              "PHNL M083F360 DCT LILIA PACOTA ADNAP DCT RJAA",
                              NULL, &diag);
    CHECK(rc == NAVDB_OK, "PHNL -> RJAA via PACOTA failed");
    CHECK(navdb_fpl_leg_count(fpl) >= 8, "PACOTA expansion must produce >= 8 legs");
    CHECK(fpl->total_dist_nm > 3000.0 && fpl->total_dist_nm < 4200.0,
          "PHNL -> RJAA via PACOTA distance sanity check (expected 3000..4200 NM)");
    printf("PHNL -> RJAA via PACOTA: %lu legs, %.1f NM\n",
           (unsigned long)navdb_fpl_leg_count(fpl), fpl->total_dist_nm);

    /* Explicit lat/lon coordinate formats (DDMMNDDDMMW, DDNDDDW, DD/DD, DDMM/DD, ARINC5) */
    rc = navdb_fpl_parse_icao(
        fpl,
        "EGLL M082F370 DCT 5230N02015W 52N030W 51/40 5030/50 5050N DCT KJFK",
        NULL, &diag);
    CHECK(rc == NAVDB_OK, "Coordinate formats ICAO route failed");
    CHECK(navdb_fpl_leg_count(fpl) == 7, "Coordinate route expected 7 legs");
    if (navdb_fpl_leg_count(fpl) == 7) {
        const navdb_fpl_leg *c1 = navdb_fpl_leg_at(fpl, 1);
        CHECK(fabs(c1->lat - 52.5) < 1e-4 && fabs(c1->lon - (-20.25)) < 1e-4,
              "5230N02015W coordinate decode mismatch");
    }
}

static void run_strict_rejection_tests(navdb_fpl *fpl)
{
    navdb_fpl_diag diag;
    int rc;

    printf("\n--- Strict AIRAC Consistency Rejection Tests ---\n");

    rc = navdb_fpl_parse_icao(fpl, "   ", NULL, &diag);
    CHECK(rc == NAVDB_ERR_ROUTE_EMPTY, "Empty route must return NAVDB_ERR_ROUTE_EMPTY");
    CHECK(navdb_fpl_leg_count(fpl) == 0, "Failed parse must leave fpl empty");

    rc = navdb_fpl_parse_icao(fpl, "ZZZZ DCT VTSP", NULL, &diag);
    CHECK(rc == NAVDB_ERR_ROUTE_AIRPORT, "Unknown dep airport must fail");
    CHECK(strcmp(diag.bad_token, "ZZZZ") == 0, "diag.bad_token must name ZZZZ");
    CHECK(navdb_fpl_leg_count(fpl) == 0, "Failed parse must leave fpl empty");

    rc = navdb_fpl_parse_icao(fpl, "VTBS DCT ZZZZ", NULL, &diag);
    CHECK(rc == NAVDB_ERR_ROUTE_AIRPORT, "Unknown dest airport must fail");

    rc = navdb_fpl_parse_icao(fpl, "VTBS/99 DCT VTSP", NULL, &diag);
    CHECK(rc == NAVDB_ERR_ROUTE_AIRPORT, "Bogus departure runway must fail");

    rc = navdb_fpl_parse_icao(fpl, "VTBS DCT NO_SUCH_FIX DCT VTSP", NULL, &diag);
    CHECK(rc == NAVDB_ERR_ROUTE_TOKEN, "Unknown waypoint must fail");
    CHECK(strcmp(diag.bad_token, "NO_SUCH_FIX") == 0, "diag.bad_token must name NO_SUCH_FIX");
    CHECK(navdb_fpl_leg_count(fpl) == 0, "Failed parse must leave fpl empty");

    rc = navdb_fpl_parse_icao(fpl, "VTBS BKK W34 NONEXIST VTSP", NULL, &diag);
    CHECK(rc == NAVDB_ERR_ROUTE_AIRWAY, "Disconnected airway must return NAVDB_ERR_ROUTE_AIRWAY");
    CHECK(navdb_fpl_leg_count(fpl) == 0, "Failed airway parse must leave fpl empty");

    rc = navdb_fpl_parse_icao(fpl, "VTBS NOSID.NOTRANS VTSP", NULL, &diag);
    CHECK(rc == NAVDB_ERR_ROUTE_PROC, "Invalid dotted procedure must return NAVDB_ERR_ROUTE_PROC");

    rc = navdb_fpl_parse_icao(fpl, "EGLL DCT NATZ DCT KJFK", NULL, &diag);
    CHECK(rc == NAVDB_ERR_ROUTE_TRACK, "Unloaded NATZ must return NAVDB_ERR_ROUTE_TRACK");

    rc = navdb_fpl_validate_icao("VTBS X9Q8Z VTSP", NULL, &diag);
    CHECK(rc == NAVDB_ERR_ROUTE_TOKEN, "validate_icao must reject bogus token");

    /* Verify on_leg_found NEVER fires on inconsistent/rejected routes */
    {
        navdb_fpl_parse_opts bad_opts;
        leg_cb_state bad_st;
        memset(&bad_opts, 0, sizeof(bad_opts));
        memset(&bad_st, 0, sizeof(bad_st));
        bad_opts.on_leg_found = on_leg_found_cb;
        bad_opts.user_ctx     = &bad_st;
        rc = navdb_fpl_parse_icao(fpl, "VTBS X9Q8Z VTSP", &bad_opts, &diag);
        CHECK(rc == NAVDB_ERR_ROUTE_TOKEN && bad_st.count == 0,
              "on_leg_found must NOT fire on rejected ICAO routes");
    }

    printf("All strict AIRAC rejection cases verified cleanly (0 partial plans, 0 bogus callbacks).\n");
}

int main(void)
{
    int live_airac;
    int rc;
    navdb_fpl *fpl;
    navdb_fpl *rt_fpl;
    navdb_autoroute_opts aopts;
    navdb_fpl_parse_opts popts;
    navdb_fpl_diag diag;
    char icao_out[1024];
    size_t tok_cb_count;
    leg_cb_state auto_leg_st;
    leg_cb_state parse_leg_st;
    leg_cb_state global_leg_st;
    int dummy_gui_tag;
    double t0;
    double t1;
    sbuf *syn_apts_sb;

    dg_alloc_init();
    syn_apts_sb = NULL;

    live_airac = file_exists("../navdata/apts.txt") &&
                 file_exists("../navdata/navs.txt") &&
                 file_exists("../navdata/ints.txt") &&
                 file_exists("../navdata/awys.txt");

    t0 = dg_dt_tick_count64() / 1000.0;
    if (live_airac) {
        printf("Loading live AIRAC database from ../navdata/ ...\n");
        CHECK(navdb_nav_load_from_file("../navdata/navs.txt", NULL, NULL) == NAVDB_OK, "load navs");
        CHECK(navdb_int_load_from_file("../navdata/ints.txt", NULL, NULL) == NAVDB_OK, "load ints");
        CHECK(navdb_awy_load_from_file("../navdata/awys.txt", NULL, NULL, NULL) == NAVDB_OK, "load awys");
        CHECK(navdb_apt_load_from_file("../navdata/apts.txt", NULL, NULL) == NAVDB_OK, "load apts");
        if (file_exists("../navdata/sids.txt")) {
            CHECK(navdb_sid_load_from_file("../navdata/sids.txt") == NAVDB_OK, "load sids");
        }
        if (file_exists("../navdata/stars.txt")) {
            CHECK(navdb_star_load_from_file("../navdata/stars.txt") == NAVDB_OK, "load stars");
        }
        if (file_exists("../navdata/apps.txt")) {
            CHECK(navdb_app_load_from_file("../navdata/apps.txt") == NAVDB_OK, "load apps");
        }
        if (file_exists("../navdata/msa.txt")) {
            CHECK(navdb_msa_load_from_file("../navdata/msa.txt") == NAVDB_OK, "load msa");
        }
    } else {
        size_t ri;
        printf("Loading synthetic mini-AIRAC dataset (../navdata/ absent) ...\n");
        syn_apts_sb = sbuf_init(1024);
        for (ri = 0; g_syn_apts_rows[ri] != NULL; ri++) {
            (void)sbuf_append_cstr(syn_apts_sb, g_syn_apts_rows[ri]);
        }
        CHECK(navdb_nav_load_from_mem(g_syn_navs, strlen(g_syn_navs), NULL, NULL) == NAVDB_OK, "syn navs");
        CHECK(navdb_int_load_from_mem(g_syn_ints, strlen(g_syn_ints), NULL, NULL) == NAVDB_OK, "syn ints");
        CHECK(navdb_awy_load_from_mem(g_syn_awys, strlen(g_syn_awys), NULL, NULL, NULL) == NAVDB_OK, "syn awys");
        CHECK(navdb_apt_load_from_mem(sbuf_cstr(syn_apts_sb), sbuf_len(syn_apts_sb), NULL, NULL) == NAVDB_OK, "syn apts");
        CHECK(navdb_sid_load_from_mem(g_syn_sids, strlen(g_syn_sids)) == NAVDB_OK, "syn sids");
        CHECK(navdb_star_load_from_mem(g_syn_stars, strlen(g_syn_stars)) == NAVDB_OK, "syn stars");
        CHECK(navdb_app_load_from_mem(g_syn_apps, strlen(g_syn_apps)) == NAVDB_OK, "syn apps");
        CHECK(navdb_msa_load_from_mem(g_syn_msa, strlen(g_syn_msa)) == NAVDB_OK, "syn msa");
    }
    t1 = dg_dt_tick_count64() / 1000.0;
    printf("Database ready in %.3f s (vertices=%lu, edges=%lu)\n",
           t1 - t0,
           (unsigned long)dg_vertex_count(navdb_get_graph()),
           (unsigned long)dg_edge_count(navdb_get_graph()));

    fpl    = navdb_fpl_create();
    rt_fpl = navdb_fpl_create();
    CHECK(fpl != NULL && rt_fpl != NULL, "navdb_fpl_create failed");

    /* 1. IFR Auto-Router: VTBS -> VTSP (with SID, Airways via dg_tsp_solve, STAR, App, MSA, Altn) */
    memset(&aopts, 0, sizeof(aopts));
    memset(&auto_leg_st, 0, sizeof(auto_leg_st));
    dummy_gui_tag           = 42;
    auto_leg_st.tag_ptr     = &dummy_gui_tag;
    aopts.dep_icao          = "VTBS";
    aopts.dest_icao         = "VTSP";
    aopts.altn_icao         = "VTBD";
    aopts.cruise_alt_ft     = 34000;
    aopts.cruise_speed      = 450;
    aopts.cruise_speed_unit = 'N';
    aopts.flags             = NAVDB_AUTO_OPT_DEFAULT;
    aopts.on_progress       = on_auto_stage_cb;
    aopts.on_leg_found      = on_leg_found_cb;
    aopts.user_ctx          = &auto_leg_st;

    t0 = dg_dt_tick_count64() / 1000.0;
    rc = navdb_fpl_autoroute(fpl, &aopts, &diag);
    t1 = dg_dt_tick_count64() / 1000.0;
    CHECK(rc == NAVDB_OK, "VTBS -> VTSP autoroute failed");
    CHECK(auto_leg_st.count == navdb_fpl_leg_count(fpl),
          "autoroute on_leg_found must fire once per finalized leg");
    CHECK(fabs(auto_leg_st.last_cum_nm - fpl->total_dist_nm) < 1e-4,
          "on_leg_found must receive recalc'd cum_dist_nm");
    CHECK(navdb_fpl_leg_at(fpl, 0)->user_data == &dummy_gui_tag,
          "on_leg_found GUI user_data binding must stick on legs");
    CHECK(navdb_fpl_leg_count(fpl) >= 4, "VTBS -> VTSP expected >= 4 legs");
    CHECK(fpl->total_dist_nm > 300.0 && fpl->total_dist_nm < 700.0,
          "VTBS -> VTSP distance sanity check (expected 300..700 NM)");
    CHECK(fpl->dep_elev_m > 0.0 && fpl->dest_elev_m > 10.0,
          "Departure/destination elevation_m must be populated in metres");
    CHECK(navdb_fpl_alt_count(fpl) == 1 && strcmp(fpl->altn_icao, "VTBD") == 0,
          "Primary alternate VTBD must be attached");

    /* Verify region code populated on at least one navaid/fix leg */
    {
        size_t i;
        int has_region = 0;
        for (i = 0; i < navdb_fpl_leg_count(fpl); i++) {
            const navdb_fpl_leg *lg = navdb_fpl_leg_at(fpl, i);
            if (lg->region[0] != '\0') {
                has_region = 1;
                break;
            }
        }
        CHECK(has_region, "At least one enroute/terminal leg must have AIRAC region code");
    }

    printf("\nVTBS -> VTSP auto-routed in %.3f s", t1 - t0);
    print_flight_plan("Auto-Route VTBS -> VTSP (dg_tsp_solve)", fpl);

    /* Attach second alternate & test GUI user_data preservation across recalc */
    if (live_airac && navdb_apt_find_exact("VTSG") != NULL) {
        CHECK(navdb_fpl_add_alternate(fpl, "VTSG") == NAVDB_OK, "add 2nd alternate VTSG");
        CHECK(navdb_fpl_alt_count(fpl) == 2, "expected 2 alternates");
    }
    dummy_gui_tag = 42;
    navdb_fpl_leg_at(fpl, 0)->user_data = &dummy_gui_tag;
    CHECK(navdb_fpl_recalc(fpl) == NAVDB_OK, "recalc failed");
    CHECK(navdb_fpl_leg_at(fpl, 0)->user_data == &dummy_gui_tag,
          "recalc must preserve GUI user_data pointer");

    /* 2. Round-trip generated ICAO string back through strict AIRAC tokenizer (with on_leg_found) */
    (void)navdb_fpl_to_icao_string(fpl, icao_out, sizeof(icao_out));
    memset(&popts, 0, sizeof(popts));
    memset(&parse_leg_st, 0, sizeof(parse_leg_st));
    tok_cb_count       = 0;
    popts.on_token     = on_tok_count_cb;
    popts.user_ctx     = &tok_cb_count;
    if (fpl->app_type[0] != '\0') {
        popts.dest_app = fpl->app_type;
    }

    /* Also test global navdb_fpl_set_leg_cb() hook (with dry-run validate_icao isolation) */
    memset(&global_leg_st, 0, sizeof(global_leg_st));
    navdb_fpl_set_leg_cb(on_leg_found_cb, &global_leg_st);
    CHECK(navdb_fpl_get_leg_cb(NULL) == on_leg_found_cb, "get_leg_cb mismatch");
    CHECK(navdb_fpl_validate_icao(icao_out, &popts, &diag) == NAVDB_OK, "validate_icao round-trip");
    CHECK(global_leg_st.count == 0, "validate_icao dry-run must not fire global leg hook");

    tok_cb_count = 0;
    rc = navdb_fpl_parse_icao(rt_fpl, icao_out, &popts, &diag);
    if (rc != NAVDB_OK) {
        fprintf(stderr, "Round-trip ICAO failed (%d, tok='%s'): %s\n",
                rc, diag.bad_token, diag.message);
    }
    CHECK(rc == NAVDB_OK, "Round-trip parse of auto-routed ICAO string must succeed");
    CHECK(tok_cb_count > 0, "on_token callback must fire during ICAO parse");
    CHECK(global_leg_st.count == navdb_fpl_leg_count(rt_fpl),
          "global navdb_fpl_set_leg_cb must fire once per finalized leg");

    /* Per-call on_leg_found takes precedence over global hook */
    navdb_fpl_set_leg_cb(NULL, NULL);
    memset(&popts, 0, sizeof(popts));
    popts.on_leg_found = on_leg_found_cb;
    popts.user_ctx     = &parse_leg_st;
    if (fpl->app_type[0] != '\0') {
        popts.dest_app = fpl->app_type;
    }
    rc = navdb_fpl_parse_icao(rt_fpl, icao_out, &popts, &diag);
    CHECK(rc == NAVDB_OK && parse_leg_st.count == navdb_fpl_leg_count(rt_fpl),
          "per-call parse on_leg_found must fire once per finalized leg");

    CHECK(strcmp(rt_fpl->dep_icao, "VTBS") == 0 && strcmp(rt_fpl->dest_icao, "VTSP") == 0,
          "Round-trip dep/dest mismatch");
    CHECK(fabs(rt_fpl->total_dist_nm - fpl->total_dist_nm) < 5.0,
          "Round-trip total distance must match auto-routed distance");
    printf("\nRound-trip ICAO parse OK: %lu legs, %.1f NM (tokens=%lu, on_leg_found=%lu)\n",
           (unsigned long)navdb_fpl_leg_count(rt_fpl),
           rt_fpl->total_dist_nm, (unsigned long)tok_cb_count,
           (unsigned long)parse_leg_st.count);

    /* 3. Multi-stop TSP Auto-Route (visiting intermediate via_fixes in reverse order!) */
    {
        const char *vias[2];
        vias[0] = "RAN";
        vias[1] = "MENEX";
        memset(&aopts, 0, sizeof(aopts));
        aopts.dep_icao      = "VTBS";
        aopts.dest_icao     = "VTSP";
        aopts.via_fixes     = vias;
        aopts.via_count     = 2;
        aopts.cruise_alt_ft = 28000;
        aopts.cruise_speed  = 420;
        aopts.flags         = NAVDB_AUTO_OPT_DEFAULT;
        rc = navdb_fpl_autoroute(rt_fpl, &aopts, &diag);
        CHECK(rc == NAVDB_OK, "Multi-stop TSP autoroute VTBS -> {RAN, MENEX} -> VTSP failed");
        if (rc == NAVDB_OK) {
            (void)navdb_fpl_to_icao_string(rt_fpl, icao_out, sizeof(icao_out));
            printf("\nMulti-stop TSP ({RAN, MENEX} reordered optimally): %.1f NM | %s\n",
                   rt_fpl->total_dist_nm, icao_out);
        }
    }

    /* 4. MSA Clearance Enforcement test (request unsafe low cruise alt 1500 ft) */
    {
        memset(&aopts, 0, sizeof(aopts));
        aopts.dep_icao      = "VTBS";
        aopts.dest_icao     = "VTSP";
        aopts.cruise_alt_ft = 1500;
        aopts.flags         = NAVDB_AUTO_OPT_DEFAULT;
        rc = navdb_fpl_autoroute(rt_fpl, &aopts, &diag);
        CHECK(rc == NAVDB_OK, "MSA-enforced autoroute failed");
        CHECK(rt_fpl->max_msa_ft > 1500, "Route should have max_msa_ft > 1500");
        CHECK(rt_fpl->cruise_alt_ft >= rt_fpl->max_msa_ft,
              "RESPECT_MSA must raise cruise_alt_ft >= max_msa_ft");
        printf("MSA enforcement OK: requested 1500 ft -> raised to %d ft (max MSA %d ft)\n",
               rt_fpl->cruise_alt_ft, rt_fpl->max_msa_ft);
    }

    /* 5. Oceanic NAT & PACOT Parsing + Coordinate Formats */
    run_oceanic_track_tests(fpl);

    /* 6. Strict AIRAC Consistency Rejection Tests */
    run_strict_rejection_tests(fpl);

    navdb_fpl_destroy(fpl);
    navdb_fpl_destroy(rt_fpl);
    navdb_shutdown();
    if (syn_apts_sb != NULL) {
        sbuf_kill(syn_apts_sb);
    }
    parray_pool_shutdown();
    sbuf_pool_shutdown();

    if (g_failures != 0) {
        fprintf(stderr, "\nsample_fpl FAILED with %d failure(s).\n", g_failures);
        return 1;
    }
    printf("\nsample_fpl PASSED (0 failures).\n");
    return 0;
}
