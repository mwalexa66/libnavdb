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
 * @file navdb_fpl.c
 * @brief Implementation of flight plan management, strict AIRAC-validated ICAO
 *        route tokenization (@c dg_regexp), WinINet/libcurl NAT & PACOT track
 *        scraping/parsing, and IFR TSP auto-routing (@c dg_tsp_solve).
 */

#include "libnavdb.h"
#include "navdb_fpl.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32) || defined(_WIN64)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#elif defined(NAVDB_HAVE_CURL)
#  include <curl/curl.h>
#endif

/* =========================================================================
 * Module-global regex cache & oceanic track registry
 * ========================================================================= */

static dg_pcre2_code *g_rx_wpt_fl   = NULL;
static dg_pcre2_code *g_rx_fl_only  = NULL;
static dg_pcre2_code *g_rx_apt_rwy  = NULL;
static dg_pcre2_code *g_rx_ddmm_ll  = NULL;
static dg_pcre2_code *g_rx_dd_ll    = NULL;
static dg_pcre2_code *g_rx_slash_ll = NULL;
static dg_pcre2_code *g_rx_arinc5   = NULL;
static dg_pcre2_code *g_rx_nat      = NULL;
static dg_pcre2_code *g_rx_pacot    = NULL;
static int            g_rx_ready    = 0;

static parray          *g_tracks     = NULL;
static navdb_fpl_leg_cb g_leg_cb     = NULL;
static void            *g_leg_cb_ctx = NULL;

#define FPL_MAX_HTTP_BYTES   (4UL * 1024UL * 1024UL)
#define FPL_MAX_GW_CANDS     6U
#define FPL_MAX_PROC_LEGS    256U
#define FPL_MAX_PROC_LIST    512U
#define FPL_MAX_TRANS_LIST   128U

/* =========================================================================
 * Portable C89 string, math & allocator helpers
 * ========================================================================= */

static void *fpl_calloc(size_t count, size_t elem_size)
{
    dg_allocator alloc;

    dg_alloc_get(&alloc);
    if (alloc.calloc_fn != NULL) {
        return alloc.calloc_fn(count, elem_size);
    }
    if (alloc.malloc_fn != NULL) {
        size_t total;
        void *p;
        total = count * elem_size;
        p = alloc.malloc_fn(total);
        if (p != NULL) {
            memset(p, 0, total);
        }
        return p;
    }
    return NULL;
}

static void *fpl_malloc(size_t size)
{
    dg_allocator alloc;

    dg_alloc_get(&alloc);
    if (alloc.malloc_fn == NULL) {
        return NULL;
    }
    return alloc.malloc_fn(size);
}

static void fpl_free(void *ptr)
{
    dg_allocator alloc;

    if (ptr == NULL) {
        return;
    }
    dg_alloc_get(&alloc);
    if (alloc.free_fn != NULL) {
        alloc.free_fn(ptr);
    }
}

static void fpl_copy_str(char *dst, size_t cap, const char *src)
{
    size_t n;

    if (dst == NULL || cap == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
    }
    if (n > 0) {
        memcpy(dst, src, n);
    }
    dst[n] = '\0';
}

static void fpl_copy_upper(char *dst, size_t cap, const char *src, size_t len)
{
    size_t i;
    size_t n;

    if (dst == NULL || cap == 0) {
        return;
    }
    if (src == NULL || len == 0) {
        dst[0] = '\0';
        return;
    }
    n = len;
    if (n >= cap) {
        n = cap - 1;
    }
    for (i = 0; i < n; i++) {
        dst[i] = (char)toupper((unsigned char)src[i]);
    }
    dst[n] = '\0';
}

static void fpl_copy_upper_cstr(char *dst, size_t cap, const char *src)
{
    if (src == NULL) {
        if (dst != NULL && cap > 0) {
            dst[0] = '\0';
        }
        return;
    }
    fpl_copy_upper(dst, cap, src, strlen(src));
}

static int fpl_strcasecmp(const char *a, const char *b)
{
    unsigned char ca;
    unsigned char cb;

    if (a == NULL && b == NULL) {
        return 0;
    }
    if (a == NULL) {
        return -1;
    }
    if (b == NULL) {
        return 1;
    }
    while (*a != '\0' && *b != '\0') {
        ca = (unsigned char)toupper((unsigned char)*a);
        cb = (unsigned char)toupper((unsigned char)*b);
        if (ca != cb) {
            return (int)ca - (int)cb;
        }
        a++;
        b++;
    }
    ca = (unsigned char)toupper((unsigned char)*a);
    cb = (unsigned char)toupper((unsigned char)*b);
    return (int)ca - (int)cb;
}

static int fpl_join_dot(char *dst, size_t cap, const char *a, const char *b)
{
    size_t la;
    size_t lb;

    if (dst == NULL || cap == 0 || a == NULL || b == NULL) {
        return -1;
    }
    la = strlen(a);
    lb = strlen(b);
    if (la + 1 + lb >= cap) {
        dst[0] = '\0';
        return -1;
    }
    memcpy(dst, a, la);
    dst[la] = '.';
    memcpy(dst + la + 1, b, lb);
    dst[la + 1 + lb] = '\0';
    return 0;
}

static int fpl_parse_uint_slice(const char *s, size_t len, int *out_val)
{
    size_t i;
    long v;

    if (s == NULL || len == 0 || out_val == NULL) {
        return -1;
    }
    v = 0;
    for (i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return -1;
        }
        v = v * 10L + (long)(s[i] - '0');
        if (v > 1000000L) {
            return -1;
        }
    }
    *out_val = (int)v;
    return 0;
}

static double fpl_norm360(double deg)
{
    double r;

    r = fmod(deg, 360.0);
    if (r < 0.0) {
        r += 360.0;
    }
    if (r >= 360.0) {
        r -= 360.0;
    }
    return r;
}

static void fpl_set_diag(navdb_fpl_diag *diag,
                         int code,
                         size_t tok_idx,
                         const char *bad_tok,
                         const char *msg)
{
    if (diag == NULL) {
        return;
    }
    diag->error_code  = code;
    diag->token_index = tok_idx;
    fpl_copy_str(diag->bad_token, sizeof(diag->bad_token),
                 bad_tok != NULL ? bad_tok : "");
    fpl_copy_str(diag->message, sizeof(diag->message),
                 msg != NULL ? msg : navdb_fpl_err_string(code));
}

/* =========================================================================
 * Lazy regex initialization
 * ========================================================================= */

static int fpl_ensure_regexes(void)
{
    if (g_rx_ready) {
        return NAVDB_OK;
    }

    g_rx_wpt_fl = dg_regcompile(
        "^([A-Z0-9\\.]+)/([NMK])([0-9]{1,4})(VFR|([FSAM])([0-9]{1,4}))$",
        0, NULL);
    g_rx_fl_only = dg_regcompile(
        "^([NMK])([0-9]{1,4})(VFR|([FSAM])([0-9]{1,4}))$",
        0, NULL);
    g_rx_apt_rwy = dg_regcompile(
        "^([A-Z0-9]{3,4})/([0-9]{2}[LRCW]?)$",
        0, NULL);
    g_rx_ddmm_ll = dg_regcompile(
        "^([0-9]{2})([0-9]{2})([NS])([0-9]{3})([0-9]{2})([EW])$",
        0, NULL);
    g_rx_dd_ll = dg_regcompile(
        "^([0-9]{2})([NS])([0-9]{3})([EW])$",
        0, NULL);
    g_rx_slash_ll = dg_regcompile(
        "^([0-9]{2})([0-9]{2})?/([0-9]{2,3})$",
        0, NULL);
    g_rx_arinc5 = dg_regcompile(
        "^([0-9]{2})([0-9]{2})([NSEW])$",
        0, NULL);
    g_rx_nat = dg_regcompile(
        "^(NAT|TRACK)([A-Z])$",
        0, NULL);
    g_rx_pacot = dg_regcompile(
        "^(PACOTS?|TRK)([A-Z0-9]{1,3})$",
        0, NULL);

    if (g_rx_wpt_fl == NULL || g_rx_fl_only == NULL || g_rx_apt_rwy == NULL ||
        g_rx_ddmm_ll == NULL || g_rx_dd_ll == NULL || g_rx_slash_ll == NULL ||
        g_rx_arinc5 == NULL || g_rx_nat == NULL || g_rx_pacot == NULL) {
        navdb_fpl_shutdown();
        return NAVDB_ERR_NOMEM;
    }

    g_rx_ready = 1;
    return NAVDB_OK;
}

/* =========================================================================
 * Flight Plan Lifecycle, Alternates & Geometry/MSA Recalculation
 * ========================================================================= */

static void fpl_free_item_cb(void *item, void *user_ctx)
{
    (void)user_ctx;
    fpl_free(item);
}

navdb_fpl EXPORT *navdb_fpl_create(void)
{
    navdb_fpl *fpl;

    fpl = (navdb_fpl *)fpl_calloc(1, sizeof(navdb_fpl));
    if (fpl == NULL) {
        return NULL;
    }
    fpl->legs = parray_init(NULL, PARRAY_DUP_ACCEPT);
    if (fpl->legs == NULL) {
        fpl_free(fpl);
        return NULL;
    }
    fpl->alternates = parray_init(NULL, PARRAY_DUP_ACCEPT);
    if (fpl->alternates == NULL) {
        parray_kill(fpl->legs, fpl_free_item_cb);
        fpl_free(fpl);
        return NULL;
    }
    return fpl;
}

void EXPORT navdb_fpl_destroy(navdb_fpl *fpl)
{
    if (fpl == NULL) {
        return;
    }
    if (fpl->legs != NULL) {
        parray_kill(fpl->legs, fpl_free_item_cb);
        fpl->legs = NULL;
    }
    if (fpl->alternates != NULL) {
        parray_kill(fpl->alternates, fpl_free_item_cb);
        fpl->alternates = NULL;
    }
    fpl_free(fpl);
}

void EXPORT navdb_fpl_clear(navdb_fpl *fpl)
{
    parray *saved_legs;
    parray *saved_alts;

    if (fpl == NULL) {
        return;
    }
    saved_legs = fpl->legs;
    saved_alts = fpl->alternates;

    if (saved_legs != NULL) {
        parray_clear(saved_legs, fpl_free_item_cb);
    }
    if (saved_alts != NULL) {
        parray_clear(saved_alts, fpl_free_item_cb);
    }

    memset(fpl, 0, sizeof(navdb_fpl));
    fpl->legs       = saved_legs;
    fpl->alternates = saved_alts;
}

size_t EXPORT navdb_fpl_leg_count(const navdb_fpl *fpl)
{
    if (fpl == NULL || fpl->legs == NULL) {
        return 0;
    }
    return parray_count(fpl->legs);
}

navdb_fpl_leg EXPORT *navdb_fpl_leg_at(const navdb_fpl *fpl, size_t index)
{
    if (fpl == NULL || fpl->legs == NULL) {
        return NULL;
    }
    if (index >= parray_count(fpl->legs)) {
        return NULL;
    }
    return (navdb_fpl_leg *)parray_get(fpl->legs, index);
}

int EXPORT navdb_fpl_add_alternate(navdb_fpl *fpl, const char *altn_icao)
{
    navdb_node *node;
    navdb_airport apt;
    navdb_fpl_alt *alt;
    const navdb_fpl_leg *last_leg;
    double dist_m;
    size_t i;
    size_t n;

    if (fpl == NULL || fpl->alternates == NULL ||
        altn_icao == NULL || altn_icao[0] == '\0') {
        return NAVDB_ERR_INVALID;
    }

    node = navdb_apt_find_exact(altn_icao);
    if (node == NULL) {
        return NAVDB_ERR_ROUTE_AIRPORT;
    }

    /* Avoid duplicate alternate entries */
    n = parray_count(fpl->alternates);
    for (i = 0; i < n; i++) {
        alt = (navdb_fpl_alt *)parray_get(fpl->alternates, i);
        if (alt != NULL && fpl_strcasecmp(alt->icao, node->id) == 0) {
            return NAVDB_OK;
        }
    }

    alt = (navdb_fpl_alt *)fpl_calloc(1, sizeof(navdb_fpl_alt));
    if (alt == NULL) {
        return NAVDB_ERR_NOMEM;
    }

    alt->lat  = node->lat;
    alt->lon  = node->lon;
    alt->node = node;
    fpl_copy_str(alt->icao, sizeof(alt->icao), node->id);

    memset(&apt, 0, sizeof(apt));
    if (navdb_apt_read_record(node, &apt) == NAVDB_OK) {
        alt->elevation_m = E6B_FT_TO_M((double)apt.elevation_ft);
        fpl_copy_str(alt->name, sizeof(alt->name), apt.name);
    }

    /* Compute great-circle distance from destination if available */
    alt->dist_from_dest_nm = 0.0;
    if (fpl->legs != NULL && parray_count(fpl->legs) > 0) {
        last_leg = (const navdb_fpl_leg *)parray_get(
            fpl->legs, parray_count(fpl->legs) - 1);
        if (last_leg != NULL && last_leg->phase == NAVDB_FPL_PHASE_DEST) {
            dist_m = e6b_gcdist(last_leg->lat, last_leg->lon,
                                alt->lat, alt->lon, NULL);
            if (dist_m >= 0.0) {
                alt->dist_from_dest_nm = E6B_M_TO_NM(dist_m);
            }
        }
    }

    if (parray_add(fpl->alternates, alt, NULL) != PARRAY_OK) {
        fpl_free(alt);
        return NAVDB_ERR_NOMEM;
    }

    if (fpl->altn_icao[0] == '\0') {
        fpl_copy_str(fpl->altn_icao, sizeof(fpl->altn_icao), alt->icao);
    }
    return NAVDB_OK;
}

size_t EXPORT navdb_fpl_alt_count(const navdb_fpl *fpl)
{
    if (fpl == NULL || fpl->alternates == NULL) {
        return 0;
    }
    return parray_count(fpl->alternates);
}

navdb_fpl_alt EXPORT *navdb_fpl_alt_at(const navdb_fpl *fpl, size_t index)
{
    if (fpl == NULL || fpl->alternates == NULL) {
        return NULL;
    }
    if (index >= parray_count(fpl->alternates)) {
        return NULL;
    }
    return (navdb_fpl_alt *)parray_get(fpl->alternates, index);
}

void EXPORT navdb_fpl_clear_alternates(navdb_fpl *fpl)
{
    if (fpl == NULL) {
        return;
    }
    if (fpl->alternates != NULL) {
        parray_clear(fpl->alternates, fpl_free_item_cb);
    }
    fpl->altn_icao[0] = '\0';
}

int EXPORT navdb_fpl_recalc(navdb_fpl *fpl)
{
    size_t i;
    size_t n;
    size_t alt_n;
    double cum_nm;
    double dist_m;
    double brg_deg;
    double mv_rad;
    double alt_m;
    int max_msa;
    int has_msa_warn;
    navdb_fpl_leg *prev;
    navdb_fpl_leg *cur;
    navdb_fpl_leg *last_coord;
    navdb_fpl_alt *alt;
    const navdb_fpl_leg *dest_leg;

    if (fpl == NULL || fpl->legs == NULL) {
        return NAVDB_ERR_INVALID;
    }

    n            = parray_count(fpl->legs);
    cum_nm       = 0.0;
    max_msa      = 0;
    has_msa_warn = 0;
    last_coord   = NULL;

    for (i = 0; i < n; i++) {
        cur = (navdb_fpl_leg *)parray_get(fpl->legs, i);
        if (cur == NULL) {
            continue;
        }
        cur->seq = (unsigned int)i;
        cur->flags &= ~NAVDB_FPL_LEG_MSA_CONFLICT;

        if ((cur->flags & NAVDB_LEG_HAS_COORDS) != 0U) {
            alt_m = (cur->planned_alt_ft > 0)
                        ? E6B_FT_TO_M((double)cur->planned_alt_ft)
                        : cur->elevation_m;
            if (alt_m < -500.0) {
                alt_m = 0.0;
            }
            mv_rad = e6b_get_magvar_now(cur->lat, cur->lon, alt_m, E6B_WMM_AUTO);
            if (mv_rad > E6B_INVALID_ANGLE * 0.5) {
                cur->mag_var = mv_rad * E6B_DEGREES;
            } else {
                cur->mag_var = 0.0;
            }

            if (last_coord != NULL) {
                prev = last_coord;
                brg_deg = 0.0;
                dist_m = e6b_gcdist(prev->lat, prev->lon,
                                    cur->lat, cur->lon, &brg_deg);
                if (dist_m >= 0.0) {
                    cur->dist_nm = E6B_M_TO_NM(dist_m);
                    cum_nm += cur->dist_nm;
                    cur->true_track = (dist_m > 1.0 && brg_deg >= 0.0)
                                          ? fpl_norm360(brg_deg)
                                          : 0.0;
                    cur->mag_track  = (dist_m > 1.0 && brg_deg >= 0.0)
                                          ? fpl_norm360(cur->true_track + cur->mag_var)
                                          : 0.0;
                } else {
                    cur->dist_nm    = 0.0;
                    cur->true_track = 0.0;
                    cur->mag_track  = 0.0;
                }

                /* Evaluate conservative MSA along leg when msa.txt is loaded */
                cur->msa_ft = 0;
                if (navdb_msa_is_loaded()) {
                    if (prev->node != NULL && cur->node != NULL) {
                        cur->msa_ft = navdb_msa_leg_min_altitude(prev->node, cur->node);
                    } else if (cur->node != NULL) {
                        cur->msa_ft = navdb_msa_altitude_at_point(
                            cur->node, prev->lat, prev->lon);
                    } else if (prev->node != NULL) {
                        cur->msa_ft = navdb_msa_altitude_at_point(
                            prev->node, cur->lat, cur->lon);
                    }
                }
            } else {
                cur->dist_nm    = 0.0;
                cur->true_track = 0.0;
                cur->mag_track  = 0.0;
                cur->msa_ft     = 0;
                if (navdb_msa_is_loaded() && cur->node != NULL) {
                    cur->msa_ft = navdb_msa_altitude_at_point(
                        cur->node, cur->lat, cur->lon);
                }
            }

            cur->cum_dist_nm = cum_nm;
            last_coord       = cur;
        } else {
            /* Vector / heading instruction leg without coordinates */
            cur->dist_nm     = 0.0;
            cur->cum_dist_nm = cum_nm;
            cur->true_track  = 0.0;
            cur->mag_track   = 0.0;
            cur->mag_var     = 0.0;
            cur->msa_ft      = 0;
        }

        if (cur->msa_ft > max_msa) {
            max_msa = cur->msa_ft;
        }
        if (cur->msa_ft > 0 && cur->planned_alt_ft > 0 &&
            cur->phase != NAVDB_FPL_PHASE_DEP &&
            cur->phase != NAVDB_FPL_PHASE_DEST &&
            cur->phase != NAVDB_FPL_PHASE_APP_FINAL &&
            cur->phase != NAVDB_FPL_PHASE_APP_MISSED &&
            cur->planned_alt_ft < cur->msa_ft) {
            cur->flags |= NAVDB_FPL_LEG_MSA_CONFLICT;
            has_msa_warn = 1;
        }
    }

    fpl->total_dist_nm = cum_nm;
    fpl->max_msa_ft    = max_msa;
    if (has_msa_warn) {
        fpl->flags |= NAVDB_FPL_FLAG_MSA_WARNING;
    } else {
        fpl->flags &= ~NAVDB_FPL_FLAG_MSA_WARNING;
    }

    /* Update alternate distances from destination leg */
    if (fpl->alternates != NULL && n > 0) {
        dest_leg = (const navdb_fpl_leg *)parray_get(fpl->legs, n - 1);
        alt_n    = parray_count(fpl->alternates);
        for (i = 0; i < alt_n; i++) {
            alt = (navdb_fpl_alt *)parray_get(fpl->alternates, i);
            if (alt != NULL && dest_leg != NULL &&
                (dest_leg->flags & NAVDB_LEG_HAS_COORDS) != 0U) {
                dist_m = e6b_gcdist(dest_leg->lat, dest_leg->lon,
                                    alt->lat, alt->lon, NULL);
                if (dist_m >= 0.0) {
                    alt->dist_from_dest_nm = E6B_M_TO_NM(dist_m);
                }
            }
        }
    }

    return NAVDB_OK;
}

static size_t fpl_buf_append(char *dst, size_t cap, size_t pos, const char *s)
{
    size_t slen;

    if (dst == NULL || cap == 0 || s == NULL || s[0] == '\0') {
        return pos;
    }
    slen = strlen(s);
    if (pos > 0 && pos + 1 < cap) {
        dst[pos++] = ' ';
    }
    if (pos + slen >= cap) {
        slen = (cap - 1 > pos) ? (cap - 1 - pos) : 0;
    }
    if (slen > 0) {
        memcpy(dst + pos, s, slen);
        pos += slen;
    }
    dst[pos] = '\0';
    return pos;
}

size_t EXPORT navdb_fpl_to_icao_string(const navdb_fpl *fpl,
                                       char *out_buf,
                                       size_t buf_cap)
{
    size_t pos;
    size_t i;
    size_t n;
    char tmp[64];
    char last_emitted[NAVDB_ID_MAX];
    const navdb_fpl_leg *leg;
    const navdb_fpl_leg *next_leg;
    int sid_emitted;
    int star_emitted;

    if (fpl == NULL || fpl->legs == NULL || out_buf == NULL || buf_cap == 0) {
        return 0;
    }
    out_buf[0] = '\0';
    n = parray_count(fpl->legs);
    if (n == 0) {
        return 0;
    }

    pos             = 0;
    sid_emitted     = 0;
    star_emitted    = 0;
    last_emitted[0] = '\0';

    /* 1. Departure airport (+ optional runway hint) */
    if (fpl->dep_icao[0] != '\0') {
        if (fpl->dep_rwy[0] != '\0') {
            sprintf(tmp, "%s/%s", fpl->dep_icao, fpl->dep_rwy);
            pos = fpl_buf_append(out_buf, buf_cap, pos, tmp);
        } else {
            pos = fpl_buf_append(out_buf, buf_cap, pos, fpl->dep_icao);
        }
        fpl_copy_str(last_emitted, sizeof(last_emitted), fpl->dep_icao);
    }

    /* 2. Cruise speed/level group if present */
    if (fpl->cruise_alt_ft > 0) {
        char su;
        int sp;
        int fl;

        su = (fpl->cruise_speed_unit == 'M' || fpl->cruise_speed_unit == 'K')
                 ? fpl->cruise_speed_unit
                 : 'N';
        sp = (fpl->cruise_speed > 0) ? fpl->cruise_speed : ((su == 'M') ? 80 : 450);
        fl = fpl->cruise_alt_ft / 100;
        if (su == 'M') {
            sprintf(tmp, "M%03dF%03d", sp, fl);
        } else {
            sprintf(tmp, "%c%04dF%03d", su, sp, fl);
        }
        pos = fpl_buf_append(out_buf, buf_cap, pos, tmp);
    }

    /* 3. SID (.TRANS) if recorded on plan */
    if (fpl->sid_id[0] != '\0') {
        if (fpl->sid_trans[0] != '\0') {
            if (fpl_join_dot(tmp, sizeof(tmp), fpl->sid_id, fpl->sid_trans) == 0) {
                pos = fpl_buf_append(out_buf, buf_cap, pos, tmp);
            }
        } else {
            pos = fpl_buf_append(out_buf, buf_cap, pos, fpl->sid_id);
        }
        sid_emitted = 1;
        /* Track last SID fix as last_emitted so airways anchor seamlessly */
        for (i = 0; i < n; i++) {
            leg = (const navdb_fpl_leg *)parray_get(fpl->legs, i);
            if (leg != NULL &&
                (leg->phase == NAVDB_FPL_PHASE_SID ||
                 leg->phase == NAVDB_FPL_PHASE_SID_TRANS) &&
                leg->id[0] != '\0') {
                fpl_copy_str(last_emitted, sizeof(last_emitted), leg->id);
            }
        }
    }

    /* 4. Enroute & oceanic legs (collapse consecutive identical airway/track runs) */
    i = 0;
    while (i < n) {
        leg = (const navdb_fpl_leg *)parray_get(fpl->legs, i);
        if (leg == NULL) {
            i++;
            continue;
        }
        if (leg->phase == NAVDB_FPL_PHASE_DEP ||
            leg->phase == NAVDB_FPL_PHASE_DEST ||
            leg->phase == NAVDB_FPL_PHASE_APP_TRANS ||
            leg->phase == NAVDB_FPL_PHASE_APP_FINAL ||
            leg->phase == NAVDB_FPL_PHASE_APP_MISSED) {
            i++;
            continue;
        }
        if ((leg->phase == NAVDB_FPL_PHASE_SID ||
             leg->phase == NAVDB_FPL_PHASE_SID_TRANS) && sid_emitted) {
            i++;
            continue;
        }
        if (leg->phase == NAVDB_FPL_PHASE_STAR_TRANS ||
            leg->phase == NAVDB_FPL_PHASE_STAR) {
            if (!star_emitted && fpl->star_id[0] != '\0') {
                if (fpl->star_trans[0] != '\0') {
                    if (fpl_join_dot(tmp, sizeof(tmp),
                                     fpl->star_trans, fpl->star_id) == 0) {
                        pos = fpl_buf_append(out_buf, buf_cap, pos, tmp);
                    }
                } else {
                    pos = fpl_buf_append(out_buf, buf_cap, pos, fpl->star_id);
                }
                star_emitted = 1;
            }
            i++;
            continue;
        }

        /* Published airway run */
        if ((leg->flags & NAVDB_FPL_LEG_AIRWAY) != 0U && leg->via[0] != '\0') {
            char cur_awy[NAVDB_PROC_ID_MAX];
            size_t end_i;
            const navdb_fpl_leg *exit_leg;

            fpl_copy_str(cur_awy, sizeof(cur_awy), leg->via);
            end_i = i;
            while (end_i + 1 < n) {
                next_leg = (const navdb_fpl_leg *)parray_get(fpl->legs, end_i + 1);
                if (next_leg != NULL &&
                    (next_leg->flags & NAVDB_FPL_LEG_AIRWAY) != 0U &&
                    fpl_strcasecmp(next_leg->via, cur_awy) == 0) {
                    end_i++;
                } else {
                    break;
                }
            }
            exit_leg = (const navdb_fpl_leg *)parray_get(fpl->legs, end_i);
            pos = fpl_buf_append(out_buf, buf_cap, pos, cur_awy);
            if (exit_leg != NULL && exit_leg->id[0] != '\0') {
                pos = fpl_buf_append(out_buf, buf_cap, pos, exit_leg->id);
                fpl_copy_str(last_emitted, sizeof(last_emitted), exit_leg->id);
            }
            i = end_i + 1;
            continue;
        }

        /* Oceanic track run (NAT / PACOT) */
        if ((leg->flags & NAVDB_FPL_LEG_OCEANIC) != 0U &&
            leg->via[0] != '\0' && fpl_strcasecmp(leg->via, "DCT") != 0) {
            char cur_trk[NAVDB_PROC_ID_MAX];
            size_t end_i;
            const navdb_fpl_leg *exit_leg;

            fpl_copy_str(cur_trk, sizeof(cur_trk), leg->via);
            end_i = i;
            while (end_i + 1 < n) {
                next_leg = (const navdb_fpl_leg *)parray_get(fpl->legs, end_i + 1);
                if (next_leg != NULL &&
                    (next_leg->flags & NAVDB_FPL_LEG_OCEANIC) != 0U &&
                    fpl_strcasecmp(next_leg->via, cur_trk) == 0) {
                    end_i++;
                } else {
                    break;
                }
            }
            exit_leg = (const navdb_fpl_leg *)parray_get(fpl->legs, end_i);
            pos = fpl_buf_append(out_buf, buf_cap, pos, cur_trk);
            if (exit_leg != NULL && exit_leg->id[0] != '\0') {
                pos = fpl_buf_append(out_buf, buf_cap, pos, exit_leg->id);
                fpl_copy_str(last_emitted, sizeof(last_emitted), exit_leg->id);
            }
            i = end_i + 1;
            continue;
        }

        /* Direct / standalone waypoint */
        if (leg->id[0] != '\0' && fpl_strcasecmp(leg->id, last_emitted) != 0) {
            if ((leg->flags & NAVDB_FPL_LEG_DIRECT) != 0U &&
                last_emitted[0] != '\0' &&
                fpl_strcasecmp(last_emitted, fpl->dep_icao) != 0) {
                pos = fpl_buf_append(out_buf, buf_cap, pos, "DCT");
            }
            pos = fpl_buf_append(out_buf, buf_cap, pos, leg->id);
            fpl_copy_str(last_emitted, sizeof(last_emitted), leg->id);
        }
        i++;
    }

    if (!star_emitted && fpl->star_id[0] != '\0') {
        if (fpl->star_trans[0] != '\0') {
            if (fpl_join_dot(tmp, sizeof(tmp),
                             fpl->star_trans, fpl->star_id) == 0) {
                pos = fpl_buf_append(out_buf, buf_cap, pos, tmp);
            }
        } else {
            pos = fpl_buf_append(out_buf, buf_cap, pos, fpl->star_id);
        }
    }

    /* 5. Destination airport (+ optional runway hint) */
    if (fpl->dest_icao[0] != '\0') {
        if (fpl->dest_rwy[0] != '\0') {
            sprintf(tmp, "%s/%s", fpl->dest_icao, fpl->dest_rwy);
            pos = fpl_buf_append(out_buf, buf_cap, pos, tmp);
        } else {
            pos = fpl_buf_append(out_buf, buf_cap, pos, fpl->dest_icao);
        }
    }

    return pos;
}

const char EXPORT *navdb_fpl_err_string(int err_code)
{
    switch (err_code) {
        case NAVDB_OK:                return "OK";
        case NAVDB_ERR_INVALID:       return "Invalid argument";
        case NAVDB_ERR_IO:            return "File I/O error";
        case NAVDB_ERR_NOMEM:         return "Out of memory";
        case NAVDB_ERR_FORMAT:        return "Malformed data format";
        case NAVDB_ERR_ROUTE_EMPTY:   return "ICAO route is empty or incomplete";
        case NAVDB_ERR_ROUTE_AIRPORT: return "Unknown airport ICAO or invalid runway";
        case NAVDB_ERR_ROUTE_TOKEN:   return "Unrecognized waypoint or route token";
        case NAVDB_ERR_ROUTE_AIRWAY:  return "Inconsistent or disconnected airway segment";
        case NAVDB_ERR_ROUTE_PROC:    return "Invalid SID, STAR, transition, or approach";
        case NAVDB_ERR_ROUTE_TRACK:   return "Oceanic NAT/PACOT track missing or invalid";
        case NAVDB_ERR_ROUTE_NO_PATH: return "No directed airway path found between stops";
        case NAVDB_ERR_ROUTE_NET:     return "HTTP track download failed or unavailable";
        default:                      return "Unknown navigation database error";
    }
}

/* =========================================================================
 * Oceanic Track Registry & HTTP Scraper (WinINet on NT / libcurl on POSIX)
 * ========================================================================= */

#if defined(_WIN32) || defined(_WIN64)

typedef void *navdb_hinternet;
typedef navdb_hinternet (WINAPI *pfn_InternetOpenA)(
    const char *, DWORD, const char *, const char *, DWORD);
typedef navdb_hinternet (WINAPI *pfn_InternetOpenUrlA)(
    navdb_hinternet, const char *, const char *, DWORD, DWORD, ULONG_PTR);
typedef BOOL (WINAPI *pfn_InternetReadFile)(
    navdb_hinternet, void *, DWORD, DWORD *);
typedef BOOL (WINAPI *pfn_InternetCloseHandle)(navdb_hinternet);
typedef BOOL (WINAPI *pfn_HttpQueryInfoA)(
    navdb_hinternet, DWORD, void *, DWORD *, DWORD *);

#define NAVDB_INET_PRECONFIG      0UL
#define NAVDB_INET_FLAG_RELOAD    0x80000000UL
#define NAVDB_INET_FLAG_NOCACHE   0x04000000UL
#define NAVDB_INET_FLAG_PRAGMA    0x00000100UL
#define NAVDB_HTTP_QUERY_STATUS   19UL
#define NAVDB_HTTP_QUERY_NUMBER   0x20000000UL

int EXPORT navdb_track_fetch_url(const char *url, sbuf *out_sbuf)
{
    HMODULE hmod;
    FARPROC fp;
    pfn_InternetOpenA       fn_open;
    pfn_InternetOpenUrlA    fn_open_url;
    pfn_InternetReadFile    fn_read;
    pfn_InternetCloseHandle fn_close;
    pfn_HttpQueryInfoA      fn_query;
    navdb_hinternet h_inet;
    navdb_hinternet h_url;
    char chunk[4096];
    DWORD bytes_read;
    DWORD status_code;
    DWORD status_len;
    DWORD flags;
    size_t total;

    if (url == NULL || url[0] == '\0' || out_sbuf == NULL) {
        return NAVDB_ERR_INVALID;
    }
    sbuf_clear(out_sbuf);

    hmod = LoadLibraryA("wininet.dll");
    if (hmod == NULL) {
        return NAVDB_ERR_ROUTE_NET;
    }

    fn_open     = NULL;
    fn_open_url = NULL;
    fn_read     = NULL;
    fn_close    = NULL;
    fn_query    = NULL;

    fp = GetProcAddress(hmod, "InternetOpenA");
    if (fp != NULL) { memcpy(&fn_open, &fp, sizeof(fn_open)); }
    fp = GetProcAddress(hmod, "InternetOpenUrlA");
    if (fp != NULL) { memcpy(&fn_open_url, &fp, sizeof(fn_open_url)); }
    fp = GetProcAddress(hmod, "InternetReadFile");
    if (fp != NULL) { memcpy(&fn_read, &fp, sizeof(fn_read)); }
    fp = GetProcAddress(hmod, "InternetCloseHandle");
    if (fp != NULL) { memcpy(&fn_close, &fp, sizeof(fn_close)); }
    fp = GetProcAddress(hmod, "HttpQueryInfoA");
    if (fp != NULL) { memcpy(&fn_query, &fp, sizeof(fn_query)); }

    if (fn_open == NULL || fn_open_url == NULL ||
        fn_read == NULL || fn_close == NULL) {
        FreeLibrary(hmod);
        return NAVDB_ERR_ROUTE_NET;
    }

    h_inet = fn_open("libnavdb/1.0.0.0", NAVDB_INET_PRECONFIG, NULL, NULL, 0);
    if (h_inet == NULL) {
        FreeLibrary(hmod);
        return NAVDB_ERR_ROUTE_NET;
    }

    flags = NAVDB_INET_FLAG_RELOAD | NAVDB_INET_FLAG_NOCACHE | NAVDB_INET_FLAG_PRAGMA;
    h_url = fn_open_url(h_inet, url, NULL, 0, flags, 0);
    if (h_url == NULL) {
        fn_close(h_inet);
        FreeLibrary(hmod);
        return NAVDB_ERR_ROUTE_NET;
    }

    if (fn_query != NULL) {
        status_code = 0;
        status_len  = (DWORD)sizeof(status_code);
        if (fn_query(h_url, NAVDB_HTTP_QUERY_STATUS | NAVDB_HTTP_QUERY_NUMBER,
                     &status_code, &status_len, NULL)) {
            if (status_code < 200UL || status_code >= 300UL) {
                fn_close(h_url);
                fn_close(h_inet);
                FreeLibrary(hmod);
                return NAVDB_ERR_ROUTE_NET;
            }
        }
    }

    total = 0;
    for (;;) {
        bytes_read = 0;
        if (!fn_read(h_url, chunk, (DWORD)sizeof(chunk), &bytes_read)) {
            fn_close(h_url);
            fn_close(h_inet);
            FreeLibrary(hmod);
            sbuf_clear(out_sbuf);
            return NAVDB_ERR_ROUTE_NET;
        }
        if (bytes_read == 0) {
            break;
        }
        if (total + (size_t)bytes_read > FPL_MAX_HTTP_BYTES) {
            fn_close(h_url);
            fn_close(h_inet);
            FreeLibrary(hmod);
            sbuf_clear(out_sbuf);
            return NAVDB_ERR_NOMEM;
        }
        if (sbuf_append_mem(out_sbuf, chunk, (size_t)bytes_read) != 0) {
            fn_close(h_url);
            fn_close(h_inet);
            FreeLibrary(hmod);
            sbuf_clear(out_sbuf);
            return NAVDB_ERR_NOMEM;
        }
        total += (size_t)bytes_read;
    }

    fn_close(h_url);
    fn_close(h_inet);
    FreeLibrary(hmod);
    return NAVDB_OK;
}

#elif defined(NAVDB_HAVE_CURL)

static size_t fpl_curl_write_cb(void *contents, size_t size,
                                size_t nmemb, void *userp)
{
    size_t total;
    sbuf *sb;

    total = size * nmemb;
    sb    = (sbuf *)userp;
    if (sb == NULL || total == 0) {
        return total;
    }
    if (sbuf_len(sb) + total > FPL_MAX_HTTP_BYTES) {
        return 0;
    }
    if (sbuf_append_mem(sb, contents, total) != 0) {
        return 0;
    }
    return total;
}

int EXPORT navdb_track_fetch_url(const char *url, sbuf *out_sbuf)
{
    CURL *curl;
    CURLcode res;
    long http_code;

    if (url == NULL || url[0] == '\0' || out_sbuf == NULL) {
        return NAVDB_ERR_INVALID;
    }
    sbuf_clear(out_sbuf);

    curl = curl_easy_init();
    if (curl == NULL) {
        return NAVDB_ERR_ROUTE_NET;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, fpl_curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)out_sbuf);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "libnavdb/1.0.0.0");

    res = curl_easy_perform(curl);
    http_code = 0;
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    }
    curl_easy_cleanup(curl);

    if (res != CURLE_OK || (http_code != 0 && (http_code < 200L || http_code >= 300L))) {
        sbuf_clear(out_sbuf);
        return NAVDB_ERR_ROUTE_NET;
    }
    return NAVDB_OK;
}

#else

int EXPORT navdb_track_fetch_url(const char *url, sbuf *out_sbuf)
{
    if (url == NULL || url[0] == '\0' || out_sbuf == NULL) {
        return NAVDB_ERR_INVALID;
    }
    sbuf_clear(out_sbuf);
    return NAVDB_ERR_ROUTE_NET;
}

#endif

/* =========================================================================
 * Oceanic Track Normalization, Storage & NAT/PACOT Parsers
 * ========================================================================= */

static void fpl_normalize_track_id(const char *raw_id, char kind,
                                   char *out_id, size_t cap)
{
    char up[NAVDB_TRACK_ID_MAX];
    size_t len;

    fpl_copy_upper_cstr(up, sizeof(up), raw_id);
    len = strlen(up);

    /* Strip internal whitespace */
    if (len > 0) {
        size_t r;
        size_t w;
        w = 0;
        for (r = 0; r < len; r++) {
            if (!isspace((unsigned char)up[r])) {
                up[w++] = up[r];
            }
        }
        up[w] = '\0';
        len   = w;
    }

    if (strncmp(up, "TRACK", 5) == 0 && len == 6) {
        fpl_copy_str(out_id, cap, "NAT");
        if (cap > 4) {
            out_id[3] = up[5];
            out_id[4] = '\0';
        }
        return;
    }
    if (strncmp(up, "NAT", 3) == 0 && len == 4) {
        fpl_copy_str(out_id, cap, up);
        return;
    }
    if (strncmp(up, "PACOTS", 6) == 0 && len > 6) {
        char suf[NAVDB_TRACK_ID_MAX];
        fpl_copy_str(suf, sizeof(suf), up + 6);
        fpl_copy_str(out_id, cap, "PACOT");
        if (strlen(out_id) + strlen(suf) < cap) {
            strcat(out_id, suf);
        }
        return;
    }
    if (strncmp(up, "PACOT", 5) == 0 && len > 5) {
        fpl_copy_str(out_id, cap, up);
        return;
    }
    if (strncmp(up, "TRK", 3) == 0 && len > 3) {
        char suf[NAVDB_TRACK_ID_MAX];
        fpl_copy_str(suf, sizeof(suf), up + 3);
        fpl_copy_str(out_id, cap, "PACOT");
        if (strlen(out_id) + strlen(suf) < cap) {
            strcat(out_id, suf);
        }
        return;
    }

    if (kind == 'N' && len == 1 && isalpha((unsigned char)up[0])) {
        fpl_copy_str(out_id, cap, "NAT");
        if (cap > 4) {
            out_id[3] = up[0];
            out_id[4] = '\0';
        }
        return;
    }
    if (kind == 'P' && len >= 1 && len <= 3) {
        fpl_copy_str(out_id, cap, "PACOT");
        if (strlen(out_id) + len < cap) {
            strcat(out_id, up);
        }
        return;
    }
    fpl_copy_str(out_id, cap, up);
}

static void fpl_remove_tracks_of_kind(char kind)
{
    size_t i;
    size_t n;
    navdb_oceanic_track *t;

    if (g_tracks == NULL) {
        return;
    }
    i = 0;
    while (i < parray_count(g_tracks)) {
        t = (navdb_oceanic_track *)parray_get(g_tracks, i);
        if (t != NULL && t->kind == kind) {
            fpl_free(parray_delete(g_tracks, i));
        } else {
            i++;
        }
    }
    n = parray_count(g_tracks);
    (void)n;
}

int EXPORT navdb_track_add(const char *id,
                           char kind,
                           char direction,
                           int min_fl,
                           int max_fl,
                           const char *route_str)
{
    char norm_id[NAVDB_TRACK_ID_MAX];
    char norm_kind;
    char norm_dir;
    size_t i;
    size_t n;
    navdb_oceanic_track *trk;

    if (id == NULL || id[0] == '\0' || route_str == NULL || route_str[0] == '\0') {
        return NAVDB_ERR_INVALID;
    }

    norm_kind = (char)toupper((unsigned char)kind);
    if (norm_kind != 'N' && norm_kind != 'P') {
        norm_kind = 'N';
    }
    norm_dir = (char)toupper((unsigned char)direction);
    if (norm_dir != 'E' && norm_dir != 'W' && norm_dir != 'B') {
        norm_dir = 'B';
    }

    fpl_normalize_track_id(id, norm_kind, norm_id, sizeof(norm_id));
    if (norm_id[0] == '\0') {
        return NAVDB_ERR_INVALID;
    }

    if (g_tracks == NULL) {
        g_tracks = parray_init(NULL, PARRAY_DUP_ACCEPT);
        if (g_tracks == NULL) {
            return NAVDB_ERR_NOMEM;
        }
    }

    /* Update existing track if ID matches */
    n = parray_count(g_tracks);
    for (i = 0; i < n; i++) {
        trk = (navdb_oceanic_track *)parray_get(g_tracks, i);
        if (trk != NULL && fpl_strcasecmp(trk->id, norm_id) == 0) {
            trk->kind      = norm_kind;
            trk->direction = norm_dir;
            trk->min_fl    = min_fl;
            trk->max_fl    = max_fl;
            fpl_copy_upper_cstr(trk->route_str, sizeof(trk->route_str), route_str);
            return NAVDB_OK;
        }
    }

    trk = (navdb_oceanic_track *)fpl_calloc(1, sizeof(navdb_oceanic_track));
    if (trk == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    fpl_copy_str(trk->id, sizeof(trk->id), norm_id);
    trk->kind      = norm_kind;
    trk->direction = norm_dir;
    trk->min_fl    = min_fl;
    trk->max_fl    = max_fl;
    fpl_copy_upper_cstr(trk->route_str, sizeof(trk->route_str), route_str);

    if (parray_add(g_tracks, trk, NULL) != PARRAY_OK) {
        fpl_free(trk);
        return NAVDB_ERR_NOMEM;
    }
    return NAVDB_OK;
}

const navdb_oceanic_track EXPORT *navdb_track_find(const char *id)
{
    char norm[NAVDB_TRACK_ID_MAX];
    size_t i;
    size_t n;
    const navdb_oceanic_track *t;

    if (id == NULL || id[0] == '\0' || g_tracks == NULL) {
        return NULL;
    }
    fpl_normalize_track_id(id, 'N', norm, sizeof(norm));
    n = parray_count(g_tracks);
    for (i = 0; i < n; i++) {
        t = (const navdb_oceanic_track *)parray_get(g_tracks, i);
        if (t != NULL && fpl_strcasecmp(t->id, norm) == 0) {
            return t;
        }
    }
    /* Also try PACOT normalization for short numeric/letter IDs */
    fpl_normalize_track_id(id, 'P', norm, sizeof(norm));
    for (i = 0; i < n; i++) {
        t = (const navdb_oceanic_track *)parray_get(g_tracks, i);
        if (t != NULL && fpl_strcasecmp(t->id, norm) == 0) {
            return t;
        }
    }
    return NULL;
}

size_t EXPORT navdb_track_count(void)
{
    if (g_tracks == NULL) {
        return 0;
    }
    return parray_count(g_tracks);
}

const navdb_oceanic_track EXPORT *navdb_track_at(size_t index)
{
    if (g_tracks == NULL || index >= parray_count(g_tracks)) {
        return NULL;
    }
    return (const navdb_oceanic_track *)parray_get(g_tracks, index);
}

void EXPORT navdb_track_clear(void)
{
    if (g_tracks != NULL) {
        parray_clear(g_tracks, fpl_free_item_cb);
    }
}

/* Light HTML tag stripper for scraped FAA/web pages */
static char *fpl_strip_html_alloc(const char *src, size_t len, size_t *out_len)
{
    char *buf;
    size_t i;
    size_t w;
    int in_tag;

    buf = (char *)fpl_malloc(len + 1);
    if (buf == NULL) {
        return NULL;
    }
    w      = 0;
    in_tag = 0;
    for (i = 0; i < len; i++) {
        char c;
        c = src[i];
        if (c == '<') {
            in_tag = 1;
            if (w > 0 && buf[w - 1] != '\n') {
                buf[w++] = '\n';
            }
        } else if (c == '>') {
            in_tag = 0;
        } else if (!in_tag) {
            buf[w++] = c;
        }
    }
    buf[w] = '\0';
    if (out_len != NULL) {
        *out_len = w;
    }
    return buf;
}

static int fpl_token_looks_like_coord(const char *tok)
{
    dg_regexp_match m;

    if (tok == NULL || tok[0] == '\0') {
        return 0;
    }
    if (fpl_ensure_regexes() != NAVDB_OK) {
        return 0;
    }
    if (dg_regsearch_cstr(g_rx_slash_ll, tok, &m) == 1) { return 1; }
    if (dg_regsearch_cstr(g_rx_dd_ll, tok, &m) == 1)    { return 1; }
    if (dg_regsearch_cstr(g_rx_ddmm_ll, tok, &m) == 1)  { return 1; }
    if (dg_regsearch_cstr(g_rx_arinc5, tok, &m) == 1)   { return 1; }
    return 0;
}

static int fpl_parse_fl_list(const char *line, int *min_fl, int *max_fl)
{
    const char *p;
    int found;

    found = 0;
    p     = line;
    while (*p != '\0') {
        if (*p >= '0' && *p <= '9') {
            int val;
            int digits;
            val    = 0;
            digits = 0;
            while (*p >= '0' && *p <= '9') {
                val = val * 10 + (*p - '0');
                digits++;
                p++;
            }
            if (digits == 3 && val >= 100 && val <= 600) {
                if (*min_fl == 0 || val < *min_fl) {
                    *min_fl = val;
                }
                if (val > *max_fl) {
                    *max_fl = val;
                }
                found = 1;
            }
        } else {
            p++;
        }
    }
    return found;
}

/* Extract and JSON-unescape all "condition_message":"..." payloads (FAA NMS JSON) */
static char *fpl_extract_nms_json_text(const char *text, size_t len, size_t *out_len)
{
    const char *p;
    const char *end;
    sbuf *sb;
    char *res;

    sb = sbuf_init(len > 1024 ? len : 1024);
    if (sb == NULL) {
        return NULL;
    }

    p   = text;
    end = text + len;
    while (p < end) {
        const char *cm;
        const char *q;

        cm = strstr(p, "\"condition_message\"");
        if (cm == NULL || cm >= end) {
            break;
        }
        q = strchr(cm + 19, ':');
        if (q == NULL || q >= end) {
            break;
        }
        q = strchr(q + 1, '"');
        if (q == NULL || q >= end) {
            break;
        }
        q++;
        while (q < end && *q != '"') {
            if (*q == '\\' && q + 1 < end) {
                char esc = q[1];
                q += 2;
                if (esc == 'n')      { (void)sbuf_append_char(sb, '\n'); }
                else if (esc == 'r') { /* skip CR */ }
                else if (esc == 't') { (void)sbuf_append_char(sb, '\t'); }
                else                 { (void)sbuf_append_char(sb, esc); }
            } else {
                (void)sbuf_append_char(sb, *q++);
            }
        }
        (void)sbuf_append_char(sb, '\n');
        p = (q < end) ? (q + 1) : end;
    }

    if (sbuf_len(sb) == 0) {
        sbuf_kill(sb);
        return NULL;
    }

    res = (char *)fpl_malloc(sbuf_len(sb) + 1);
    if (res != NULL) {
        memcpy(res, sbuf_cstr(sb), sbuf_len(sb) + 1);
        if (out_len != NULL) {
            *out_len = sbuf_len(sb);
        }
    }
    sbuf_kill(sb);
    return res;
}

/* Parse JSON NAT feed (FAA NMS nat.json or FlightPlanDatabase /nav/NATS) */
static int fpl_parse_nat_json(const char *text, size_t len)
{
    const char *p;
    const char *end;
    int count;

    p     = text;
    end   = text + len;
    count = 0;

    while (p < end) {
        const char *id_pos;
        const char *q1;
        const char *q2;
        const char *nodes_pos;
        const char *next_trk;
        char trk_letter;
        char trk_id[NAVDB_TRACK_ID_MAX];
        char route_buf[NAVDB_TRACK_ROUTE_MAX];
        size_t rpos;
        int min_fl;
        int max_fl;
        char dir;
        const char *scan;

        id_pos = strstr(p, "\"ident\"");
        if (id_pos == NULL || id_pos >= end) {
            break;
        }
        q1 = strchr(id_pos + 7, '"');
        if (q1 == NULL || q1 >= end) {
            break;
        }
        q1++;
        q2 = strchr(q1, '"');
        if (q2 == NULL || q2 >= end) {
            break;
        }

        if (q2 - q1 == 1 && isalpha((unsigned char)q1[0])) {
            trk_letter = (char)toupper((unsigned char)q1[0]);
            nodes_pos  = strstr(q2, "\"nodes\"");
            if (nodes_pos == NULL || nodes_pos >= end) {
                p = q2 + 1;
                continue;
            }
            /* Bound this track object to the closing ']' of nodes or next validFrom */
            next_trk = strchr(nodes_pos, ']');
            if (next_trk == NULL || next_trk >= end) {
                next_trk = end;
            }

            route_buf[0] = '\0';
            rpos         = 0;
            scan         = nodes_pos;
            while (scan < next_trk) {
                const char *ni;
                const char *nq1;
                const char *nq2;
                char wtok[32];
                size_t wlen;

                ni = strstr(scan, "\"ident\"");
                if (ni == NULL || ni >= next_trk) {
                    break;
                }
                nq1 = strchr(ni + 7, '"');
                if (nq1 == NULL || nq1 >= next_trk) {
                    break;
                }
                nq1++;
                nq2 = strchr(nq1, '"');
                if (nq2 == NULL || nq2 >= next_trk) {
                    break;
                }
                wlen = (size_t)(nq2 - nq1);
                if (wlen > 0 && wlen < sizeof(wtok)) {
                    fpl_copy_upper(wtok, sizeof(wtok), nq1, wlen);
                    rpos = fpl_buf_append(route_buf, sizeof(route_buf), rpos, wtok);
                }
                scan = nq2 + 1;
            }

            min_fl = 0;
            max_fl = 0;
            dir    = 'B';
            /* Inspect eastLevels / westLevels following nodes */
            {
                const char *el;
                const char *wl;
                const char *obj_end;
                int has_e;
                int has_w;

                obj_end = strstr(next_trk, "\"validFrom\"");
                if (obj_end == NULL || obj_end > end) {
                    obj_end = end;
                }
                has_e = 0;
                has_w = 0;
                el = strstr(next_trk, "\"eastLevels\"");
                if (el != NULL && el < obj_end) {
                    const char *eb = strchr(el, '[');
                    const char *ee = (eb != NULL) ? strchr(eb, ']') : NULL;
                    if (eb != NULL && ee != NULL && ee < obj_end && ee - eb > 1) {
                        char lbuf[128];
                        size_t ll = (size_t)(ee - eb);
                        if (ll >= sizeof(lbuf)) { ll = sizeof(lbuf) - 1; }
                        memcpy(lbuf, eb, ll);
                        lbuf[ll] = '\0';
                        has_e = fpl_parse_fl_list(lbuf, &min_fl, &max_fl);
                    }
                }
                wl = strstr(next_trk, "\"westLevels\"");
                if (wl != NULL && wl < obj_end) {
                    const char *wb = strchr(wl, '[');
                    const char *we = (wb != NULL) ? strchr(wb, ']') : NULL;
                    if (wb != NULL && we != NULL && we < obj_end && we - wb > 1) {
                        char lbuf[128];
                        size_t ll = (size_t)(we - wb);
                        if (ll >= sizeof(lbuf)) { ll = sizeof(lbuf) - 1; }
                        memcpy(lbuf, wb, ll);
                        lbuf[ll] = '\0';
                        has_w = fpl_parse_fl_list(lbuf, &min_fl, &max_fl);
                    }
                }
                if (has_e && !has_w) { dir = 'E'; }
                else if (has_w && !has_e) { dir = 'W'; }
            }

            if (route_buf[0] != '\0') {
                trk_id[0] = 'N';
                trk_id[1] = 'A';
                trk_id[2] = 'T';
                trk_id[3] = trk_letter;
                trk_id[4] = '\0';
                if (navdb_track_add(trk_id, 'N', dir, min_fl, max_fl, route_buf) == NAVDB_OK) {
                    count++;
                }
            }
            p = next_trk;
        } else {
            p = q2 + 1;
        }
    }

    return count;
}

int EXPORT navdb_track_parse_nat(const char *text, size_t len)
{
    char *clean;
    size_t clen;
    const char *p;
    const char *end;
    char tmi[NAVDB_TRACK_TMI_MAX];
    int count;
    navdb_oceanic_track *cur_trk;

    if (text == NULL) {
        return NAVDB_ERR_INVALID;
    }
    if (len == 0) {
        len = strlen(text);
    }
    if (len == 0) {
        return 0;
    }
    if (fpl_ensure_regexes() != NAVDB_OK) {
        return NAVDB_ERR_NOMEM;
    }

    /* Detect JSON feed (FAA NMS nat.json condition_message OR FlightPlanDatabase JSON) */
    p = text;
    while (p < text + len && isspace((unsigned char)*p)) {
        p++;
    }
    if (p < text + len && (*p == '[' || *p == '{')) {
        if (strstr(p, "\"condition_message\"") != NULL) {
            size_t nms_len = 0;
            char *nms_txt  = fpl_extract_nms_json_text(text, len, &nms_len);
            if (nms_txt != NULL) {
                int nms_cnt = navdb_track_parse_nat(nms_txt, nms_len);
                fpl_free(nms_txt);
                return nms_cnt;
            }
        }
        return fpl_parse_nat_json(text, len);
    }

    clean = fpl_strip_html_alloc(text, len, &clen);
    if (clean == NULL) {
        return NAVDB_ERR_NOMEM;
    }

    tmi[0]  = '\0';
    count   = 0;
    cur_trk = NULL;
    p       = clean;
    end     = clean + clen;

    while (p < end) {
        const char *nl;
        size_t llen;
        char line[512];
        char up[512];
        const char *lp;
        char *tmi_pos;

        nl = (const char *)memchr(p, '\n', (size_t)(end - p));
        if (nl == NULL) {
            nl = end;
        }
        llen = (size_t)(nl - p);
        while (llen > 0 && (p[llen - 1] == '\r' || p[llen - 1] == ' ' || p[llen - 1] == '\t')) {
            llen--;
        }
        if (llen >= sizeof(line)) {
            llen = sizeof(line) - 1;
        }
        memcpy(line, p, llen);
        line[llen] = '\0';
        p = (nl < end) ? (nl + 1) : end;

        lp = line;
        while (*lp == ' ' || *lp == '\t') {
            lp++;
        }
        if (*lp == '\0') {
            continue;
        }
        fpl_copy_upper_cstr(up, sizeof(up), lp);

        /* Check TMI IS NNN */
        tmi_pos = strstr(up, "TMI IS ");
        if (tmi_pos != NULL) {
            const char *tp = tmi_pos + 7;
            size_t ti = 0;
            while (*tp != '\0' && isalnum((unsigned char)*tp) && ti + 1 < sizeof(tmi)) {
                tmi[ti++] = *tp++;
            }
            tmi[ti] = '\0';
            continue;
        }

        /* Check EAST LVLS / WEST LVLS lines for current track */
        if (cur_trk != NULL && strncmp(up, "EAST LVLS", 9) == 0) {
            if (strstr(up + 9, "NIL") == NULL) {
                if (fpl_parse_fl_list(up + 9, &cur_trk->min_fl, &cur_trk->max_fl)) {
                    cur_trk->direction = (cur_trk->direction == 'W') ? 'B' : 'E';
                }
            }
            continue;
        }
        if (cur_trk != NULL && strncmp(up, "WEST LVLS", 9) == 0) {
            if (strstr(up + 9, "NIL") == NULL) {
                if (fpl_parse_fl_list(up + 9, &cur_trk->min_fl, &cur_trk->max_fl)) {
                    cur_trk->direction = (cur_trk->direction == 'E') ? 'B' : 'W';
                }
            }
            continue;
        }

        /* Detect NAT track line: "<LETTER> <WPT1> <WPT2> ..." containing >= 1 oceanic coord */
        if (isalpha((unsigned char)up[0]) && (up[1] == ' ' || up[1] == '\t')) {
            const char *s;
            char route_buf[NAVDB_TRACK_ROUTE_MAX];
            size_t rpos;
            int tok_cnt;
            int coord_cnt;

            s         = up + 2;
            rpos      = 0;
            tok_cnt   = 0;
            coord_cnt = 0;
            route_buf[0] = '\0';

            while (*s != '\0') {
                char tok[32];
                size_t tl;
                while (*s == ' ' || *s == '\t') {
                    s++;
                }
                if (*s == '\0') {
                    break;
                }
                tl = 0;
                while (*s != '\0' && *s != ' ' && *s != '\t' && tl + 1 < sizeof(tok)) {
                    tok[tl++] = *s++;
                }
                tok[tl] = '\0';
                while (*s != '\0' && *s != ' ' && *s != '\t') {
                    s++;
                }
                if (tl > 0) {
                    if (fpl_token_looks_like_coord(tok)) {
                        coord_cnt++;
                    }
                    rpos = fpl_buf_append(route_buf, sizeof(route_buf), rpos, tok);
                    tok_cnt++;
                }
            }

            if (tok_cnt >= 2 && coord_cnt >= 1) {
                char tid[NAVDB_TRACK_ID_MAX];
                tid[0] = 'N';
                tid[1] = 'A';
                tid[2] = 'T';
                tid[3] = up[0];
                tid[4] = '\0';
                if (navdb_track_add(tid, 'N', 'B', 0, 0, route_buf) == NAVDB_OK) {
                    size_t idx;
                    count++;
                    cur_trk = NULL;
                    for (idx = 0; idx < parray_count(g_tracks); idx++) {
                        navdb_oceanic_track *t =
                            (navdb_oceanic_track *)parray_get(g_tracks, idx);
                        if (t != NULL && fpl_strcasecmp(t->id, tid) == 0) {
                            cur_trk = t;
                            if (tmi[0] != '\0') {
                                fpl_copy_str(t->tmi, sizeof(t->tmi), tmi);
                            }
                            break;
                        }
                    }
                }
            }
        }
    }

    /* Back-fill TMI if TMI line appeared at the end of the NAT message */
    if (tmi[0] != '\0' && g_tracks != NULL) {
        size_t idx;
        for (idx = 0; idx < parray_count(g_tracks); idx++) {
            navdb_oceanic_track *t = (navdb_oceanic_track *)parray_get(g_tracks, idx);
            if (t != NULL && t->kind == 'N' && t->tmi[0] == '\0') {
                fpl_copy_str(t->tmi, sizeof(t->tmi), tmi);
            }
        }
    }

    fpl_free(clean);
    return count;
}

int EXPORT navdb_track_parse_pacot(const char *text, size_t len)
{
    char *clean;
    size_t clen;
    const char *p;
    const char *end;
    int count;

    if (text == NULL) {
        return NAVDB_ERR_INVALID;
    }
    if (len == 0) {
        len = strlen(text);
    }
    if (len == 0) {
        return 0;
    }
    if (fpl_ensure_regexes() != NAVDB_OK) {
        return NAVDB_ERR_NOMEM;
    }

    /* Unwrap FAA NMS JSON condition_message if caller passed JSON NOTAM response */
    if (strstr(text, "\"condition_message\"") != NULL) {
        size_t nms_len = 0;
        char *nms_txt  = fpl_extract_nms_json_text(text, len, &nms_len);
        if (nms_txt != NULL) {
            int nms_cnt = navdb_track_parse_pacot(nms_txt, nms_len);
            fpl_free(nms_txt);
            return nms_cnt;
        }
    }

    clean = fpl_strip_html_alloc(text, len, &clen);
    if (clean == NULL) {
        return NAVDB_ERR_NOMEM;
    }

    /* Uppercase clean buffer in place for simple TDM TRK scanning */
    {
        size_t i;
        for (i = 0; i < clen; i++) {
            clean[i] = (char)toupper((unsigned char)clean[i]);
        }
    }

    p     = clean;
    end   = clean + clen;
    count = 0;

    while (p < end) {
        const char *tdm;
        const char *s;
        const char *blk_end;
        char trk_code[8];
        char trk_id[NAVDB_TRACK_ID_MAX];
        char tmi[NAVDB_TRACK_TMI_MAX];
        char route_buf[NAVDB_TRACK_ROUTE_MAX];
        size_t rpos;
        size_t ci;
        int coord_cnt;

        tdm = strstr(p, "TDM TRK ");
        if (tdm == NULL || tdm >= end) {
            break;
        }
        s = tdm + 8;
        while (s < end && (*s == ' ' || *s == '\t')) {
            s++;
        }
        ci = 0;
        while (s < end && isalnum((unsigned char)*s) && ci + 1 < sizeof(trk_code)) {
            trk_code[ci++] = *s++;
        }
        trk_code[ci] = '\0';
        if (ci == 0) {
            p = tdm + 8;
            continue;
        }

        /* Optional issued timestamp token */
        while (s < end && (*s == ' ' || *s == '\t')) {
            s++;
        }
        ci = 0;
        while (s < end && isalnum((unsigned char)*s) && ci + 1 < sizeof(tmi)) {
            tmi[ci++] = *s++;
        }
        tmi[ci] = '\0';

        /* Advance to next line */
        while (s < end && *s != '\n') {
            s++;
        }
        if (s < end && *s == '\n') {
            s++;
        }

        /* Find end of TDM message */
        blk_end = strchr(s, ')');
        if (blk_end == NULL || blk_end > end) {
            blk_end = end;
        }

        route_buf[0] = '\0';
        rpos         = 0;
        coord_cnt    = 0;

        /* Walk lines until RTS/ or RMK/ or end of TDM */
        while (s < blk_end) {
            const char *nl;
            const char *ls;
            const char *le;
            int all_digits_or_ws;

            nl = (const char *)memchr(s, '\n', (size_t)(blk_end - s));
            if (nl == NULL) {
                nl = blk_end;
            }
            ls = s;
            le = nl;
            while (ls < le && (*ls == ' ' || *ls == '\t' || *ls == '\r')) {
                ls++;
            }
            while (le > ls && (le[-1] == ' ' || le[-1] == '\t' || le[-1] == '\r')) {
                le--;
            }
            s = (nl < blk_end) ? (nl + 1) : blk_end;

            if (ls >= le) {
                continue;
            }
            if ((size_t)(le - ls) >= 4 &&
                (strncmp(ls, "RTS/", 4) == 0 || strncmp(ls, "RMK/", 4) == 0)) {
                break;
            }

            /* Skip validity timestamp lines like "2606141900 2606150800" */
            all_digits_or_ws = 1;
            {
                const char *q;
                for (q = ls; q < le; q++) {
                    if (!isdigit((unsigned char)*q) && *q != ' ' && *q != '\t') {
                        all_digits_or_ws = 0;
                        break;
                    }
                }
            }
            if (all_digits_or_ws) {
                continue;
            }

            /* Extract track waypoint tokens */
            while (ls < le) {
                char tok[32];
                size_t tl;
                while (ls < le && (*ls == ' ' || *ls == '\t')) {
                    ls++;
                }
                tl = 0;
                while (ls < le && *ls != ' ' && *ls != '\t' && tl + 1 < sizeof(tok)) {
                    tok[tl++] = *ls++;
                }
                tok[tl] = '\0';
                while (ls < le && *ls != ' ' && *ls != '\t') {
                    ls++;
                }
                if (tl > 0) {
                    if (fpl_token_looks_like_coord(tok)) {
                        coord_cnt++;
                    }
                    rpos = fpl_buf_append(route_buf, sizeof(route_buf), rpos, tok);
                }
            }
        }

        if (route_buf[0] != '\0' && coord_cnt >= 1) {
            fpl_normalize_track_id(trk_code, 'P', trk_id, sizeof(trk_id));
            if (navdb_track_add(trk_id, 'P', 'B', 290, 410, route_buf) == NAVDB_OK) {
                size_t idx;
                count++;
                for (idx = 0; idx < parray_count(g_tracks); idx++) {
                    navdb_oceanic_track *t =
                        (navdb_oceanic_track *)parray_get(g_tracks, idx);
                    if (t != NULL && fpl_strcasecmp(t->id, trk_id) == 0) {
                        fpl_copy_str(t->tmi, sizeof(t->tmi), tmi);
                        break;
                    }
                }
            }
        }

        p = (blk_end < end) ? (blk_end + 1) : end;
    }

    fpl_free(clean);
    return count;
}

int EXPORT navdb_track_fetch_nat(const char *url)
{
    sbuf *sb;
    int rc;
    int cnt;
    const char *use_url;

    use_url = (url != NULL && url[0] != '\0') ? url : NAVDB_NAT_DEFAULT_URL;
    sb = sbuf_init(8192);
    if (sb == NULL) {
        return NAVDB_ERR_NOMEM;
    }

    rc = navdb_track_fetch_url(use_url, sb);
    if (rc != NAVDB_OK) {
        sbuf_kill(sb);
        return rc;
    }

    fpl_remove_tracks_of_kind('N');
    cnt = navdb_track_parse_nat(sbuf_cstr(sb), sbuf_len(sb));
    sbuf_kill(sb);
    return cnt;
}

int EXPORT navdb_track_fetch_pacot(const char *url)
{
    sbuf *sb;
    int rc;
    int cnt;

    if (url == NULL || url[0] == '\0') {
        return NAVDB_ERR_INVALID;
    }
    sb = sbuf_init(8192);
    if (sb == NULL) {
        return NAVDB_ERR_NOMEM;
    }

    rc = navdb_track_fetch_url(url, sb);
    if (rc != NAVDB_OK) {
        sbuf_kill(sb);
        return rc;
    }

    fpl_remove_tracks_of_kind('P');
    cnt = navdb_track_parse_pacot(sbuf_cstr(sb), sbuf_len(sb));
    sbuf_kill(sb);
    return cnt;
}

/* =========================================================================
 * Internal Leg Construction & Database Enrichment (region + elevation_m)
 * ========================================================================= */

static void fpl_enrich_leg_from_node(navdb_fpl_leg *leg, navdb_node *node)
{
    if (leg == NULL || node == NULL) {
        return;
    }

    leg->node   = node;
    leg->lat    = node->lat;
    leg->lon    = node->lon;
    leg->kind   = node->kind;
    leg->flags |= NAVDB_LEG_HAS_COORDS;
    fpl_copy_str(leg->id, sizeof(leg->id), node->id);

    if (node->kind == NAVDB_KIND_APT) {
        navdb_airport apt;
        memset(&apt, 0, sizeof(apt));
        if (navdb_apt_read_record(node, &apt) == NAVDB_OK) {
            leg->elevation_m = E6B_FT_TO_M((double)apt.elevation_ft);
            fpl_copy_str(leg->name, sizeof(leg->name), apt.name);
        }
    } else if (node->kind == NAVDB_KIND_VOR || node->kind == NAVDB_KIND_NDB) {
        navdb_navaid nav;
        memset(&nav, 0, sizeof(nav));
        if (navdb_nav_read_record(node, &nav) == NAVDB_OK) {
            leg->freq        = nav.freq;
            leg->elevation_m = E6B_FT_TO_M(nav.alt);
            fpl_copy_str(leg->region, sizeof(leg->region), nav.region);
            fpl_copy_str(leg->name, sizeof(leg->name), nav.name);
        }
    } else if (node->kind == NAVDB_KIND_INT) {
        navdb_intersection ix;
        memset(&ix, 0, sizeof(ix));
        if (navdb_int_read_record(node, &ix) == NAVDB_OK) {
            leg->elevation_m = 0.0;
            fpl_copy_str(leg->region, sizeof(leg->region), ix.region);
            fpl_copy_str(leg->name, sizeof(leg->name), ix.name);
        }
    }
}

static navdb_fpl_leg *fpl_append_leg(navdb_fpl *fpl,
                                     const navdb_fpl_leg *src,
                                     int dedup_same_id)
{
    navdb_fpl_leg *leg;
    navdb_fpl_leg *prev;
    size_t n;

    if (fpl == NULL || fpl->legs == NULL || src == NULL) {
        return NULL;
    }

    n = parray_count(fpl->legs);
    if (dedup_same_id && n > 0 && src->id[0] != '\0') {
        prev = (navdb_fpl_leg *)parray_get(fpl->legs, n - 1);
        if (prev != NULL && prev->id[0] != '\0' &&
            fpl_strcasecmp(prev->id, src->id) == 0 &&
            prev->phase != NAVDB_FPL_PHASE_DEP &&
            src->phase != NAVDB_FPL_PHASE_DEST) {
            /* Preserve procedure constraints/metadata if transitioning into STAR/APP */
            if (src->alt_constraint_ft > 0 && prev->alt_constraint_ft == 0) {
                prev->alt_constraint_ft = src->alt_constraint_ft;
                prev->flags |= (src->flags & (NAVDB_LEG_ALT_AT |
                                              NAVDB_LEG_ALT_ABOVE |
                                              NAVDB_LEG_ALT_BELOW |
                                              NAVDB_LEG_IAF |
                                              NAVDB_LEG_FAF |
                                              NAVDB_LEG_MAP));
            }
            if (src->planned_alt_ft > 0 && (src->flags & NAVDB_FPL_LEG_STEP_CHANGE) != 0U) {
                prev->planned_alt_ft = src->planned_alt_ft;
                prev->planned_speed  = src->planned_speed;
                prev->speed_unit     = src->speed_unit;
                prev->flags         |= NAVDB_FPL_LEG_STEP_CHANGE;
            }
            return prev;
        }
    }

    leg = (navdb_fpl_leg *)fpl_calloc(1, sizeof(navdb_fpl_leg));
    if (leg == NULL) {
        return NULL;
    }
    *leg = *src;
    if (parray_add(fpl->legs, leg, NULL) != PARRAY_OK) {
        fpl_free(leg);
        return NULL;
    }
    return leg;
}

static unsigned int fpl_phase_from_proc_seg(unsigned int seg)
{
    switch (seg) {
        case NAVDB_PROC_SEG_SID_RWY:
        case NAVDB_PROC_SEG_SID_COMMON:  return NAVDB_FPL_PHASE_SID;
        case NAVDB_PROC_SEG_SID_TRANS:   return NAVDB_FPL_PHASE_SID_TRANS;
        case NAVDB_PROC_SEG_STAR_TRANS:  return NAVDB_FPL_PHASE_STAR_TRANS;
        case NAVDB_PROC_SEG_STAR_COMMON:
        case NAVDB_PROC_SEG_STAR_RWY:    return NAVDB_FPL_PHASE_STAR;
        case NAVDB_PROC_SEG_APP_TRANS:   return NAVDB_FPL_PHASE_APP_TRANS;
        case NAVDB_PROC_SEG_APP_FINAL:   return NAVDB_FPL_PHASE_APP_FINAL;
        case NAVDB_PROC_SEG_APP_MISSED:  return NAVDB_FPL_PHASE_APP_MISSED;
        default:                         return NAVDB_FPL_PHASE_ENROUTE;
    }
}

static int fpl_append_proc_legs(navdb_fpl *fpl,
                                const navdb_proc_leg *plegs,
                                size_t count,
                                int cur_alt_ft,
                                int cur_speed,
                                char cur_speed_unit,
                                double *last_lat,
                                double *last_lon)
{
    size_t i;

    for (i = 0; i < count; i++) {
        navdb_fpl_leg item;
        memset(&item, 0, sizeof(item));

        item.phase             = fpl_phase_from_proc_seg(plegs[i].segment);
        item.flags             = plegs[i].flags;
        item.alt_constraint_ft = plegs[i].alt_ft;
        item.planned_alt_ft    = (plegs[i].alt_ft > 0) ? plegs[i].alt_ft : cur_alt_ft;
        item.planned_speed     = cur_speed;
        item.speed_unit        = cur_speed_unit;
        item.freq              = plegs[i].navaid_freq;
        fpl_copy_str(item.via, sizeof(item.via), plegs[i].proc_id);
        fpl_copy_str(item.trans_id, sizeof(item.trans_id), plegs[i].trans_id);
        fpl_copy_str(item.runway, sizeof(item.runway), plegs[i].runway);
        fpl_copy_str(item.instr, sizeof(item.instr), plegs[i].instr);

        if (plegs[i].node != NULL) {
            fpl_enrich_leg_from_node(&item, plegs[i].node);
            if (plegs[i].navaid_freq > 0.0 && item.freq == 0.0) {
                item.freq = plegs[i].navaid_freq;
            }
        } else {
            item.lat  = plegs[i].lat;
            item.lon  = plegs[i].lon;
            item.kind = NAVDB_KIND_FIX;
            item.flags |= NAVDB_FPL_LEG_SYNTHETIC;
            fpl_copy_str(item.id, sizeof(item.id), plegs[i].wpt_id);
        }

        if (fpl_append_leg(fpl, &item, 1) == NULL) {
            return NAVDB_ERR_NOMEM;
        }
        if ((item.flags & NAVDB_LEG_HAS_COORDS) != 0U) {
            *last_lat = item.lat;
            *last_lon = item.lon;
        }
    }
    return NAVDB_OK;
}

/* =========================================================================
 * Runway, Waypoint, Coordinate & Strict Airway Helpers
 * ========================================================================= */

static int fpl_rwy_matches_token(const char *rwy_a, const char *rwy_b)
{
    size_t la;
    size_t lb;

    if (rwy_a == NULL || rwy_b == NULL || rwy_a[0] == '\0' || rwy_b[0] == '\0') {
        return 0;
    }
    if (fpl_strcasecmp(rwy_a, rwy_b) == 0) {
        return 1;
    }
    la = strlen(rwy_a);
    lb = strlen(rwy_b);
    /* Allow "19" to match "19L"/"19R" and vice versa */
    if (la == 2 && lb >= 2 &&
        toupper((unsigned char)rwy_a[0]) == toupper((unsigned char)rwy_b[0]) &&
        toupper((unsigned char)rwy_a[1]) == toupper((unsigned char)rwy_b[1])) {
        return 1;
    }
    if (lb == 2 && la >= 2 &&
        toupper((unsigned char)rwy_a[0]) == toupper((unsigned char)rwy_b[0]) &&
        toupper((unsigned char)rwy_a[1]) == toupper((unsigned char)rwy_b[1])) {
        return 1;
    }
    return 0;
}

static int fpl_validate_airport_rwy(const navdb_node *apt_node, const char *rwy)
{
    navdb_runway rwys[32];
    size_t n;
    size_t i;

    if (apt_node == NULL || rwy == NULL || rwy[0] == '\0') {
        return 1;
    }
    n = navdb_apt_read_runways(apt_node, rwys, 32);
    if (n == 0) {
        return 1; /* Synthetic / minimal apts.txt entry without runway columns */
    }
    if (n > 32) {
        n = 32;
    }
    for (i = 0; i < n; i++) {
        if (fpl_rwy_matches_token(rwys[i].id, rwy)) {
            return 1;
        }
    }
    return 0;
}

static int fpl_rwy_in_csv_list(const char *csv, const char *rwy)
{
    const char *p;
    char tok[NAVDB_RWY_ID_MAX];
    size_t ti;

    if (rwy == NULL || rwy[0] == '\0' || csv == NULL || csv[0] == '\0') {
        return 1;
    }
    p = csv;
    while (*p != '\0') {
        ti = 0;
        while (*p != '\0' && *p != ',' && *p != ' ' && ti + 1 < sizeof(tok)) {
            tok[ti++] = *p++;
        }
        tok[ti] = '\0';
        if (ti > 0 && fpl_rwy_matches_token(tok, rwy)) {
            return 1;
        }
        while (*p != '\0' && (*p == ',' || *p == ' ')) {
            p++;
        }
    }
    return 0;
}

static void fpl_first_rwy_from_csv(const char *csv, char *out_rwy, size_t cap)
{
    size_t i;

    if (out_rwy == NULL || cap == 0) {
        return;
    }
    out_rwy[0] = '\0';
    if (csv == NULL || csv[0] == '\0') {
        return;
    }
    i = 0;
    while (csv[i] != '\0' && csv[i] != ',' && csv[i] != ' ' && i + 1 < cap) {
        out_rwy[i] = (char)toupper((unsigned char)csv[i]);
        i++;
    }
    out_rwy[i] = '\0';
}

/* Geographically nearest VOR/NDB/INT with ICAO co-located VOR > NDB > INT tiebreak */
static navdb_node *fpl_resolve_db_waypoint(const char *id, double ref_lat, double ref_lon)
{
    navdb_node *best_any;
    navdb_node *best_vor;
    navdb_node *best_ndb;
    double d_any;
    double d_vor;
    double d_ndb;

    if (id == NULL || id[0] == '\0') {
        return NULL;
    }
    d_any    = 0.0;
    best_any = navdb_global_find_nearest(
        id, ref_lat, ref_lon, 1,
        NAVDB_KIND_VOR | NAVDB_KIND_NDB | NAVDB_KIND_INT | NAVDB_KIND_FIX,
        &d_any);
    if (best_any == NULL) {
        return NULL;
    }
    if (best_any->kind == NAVDB_KIND_VOR) {
        return best_any;
    }

    /* Prefer co-located VOR or NDB within 10 km of closest match */
    d_vor = 0.0;
    best_vor = navdb_vor_find_nearest(id, ref_lat, ref_lon, 1, &d_vor);
    if (best_vor != NULL && d_vor <= d_any + 10000.0) {
        return best_vor;
    }
    if (best_any->kind == NAVDB_KIND_NDB) {
        return best_any;
    }
    d_ndb = 0.0;
    best_ndb = navdb_ndb_find_nearest(id, ref_lat, ref_lon, 1, &d_ndb);
    if (best_ndb != NULL && d_ndb <= d_any + 10000.0) {
        return best_ndb;
    }
    return best_any;
}

static int fpl_parse_speed_level_groups(const char *subject,
                                        const dg_regexp_match *m,
                                        int base_grp,
                                        int *out_speed,
                                        char *out_speed_unit,
                                        int *out_alt_ft)
{
    const char *p_su;
    const char *p_sv;
    const char *p_af;
    const char *p_au;
    const char *p_av;
    size_t l_su, l_sv, l_af, l_au, l_av;
    int spd;
    int alt_num;
    int alt_ft;

    if (dg_reggroup_slice(m, base_grp, subject, &p_su, &l_su) != 0 || l_su != 1) {
        return -1;
    }
    if (dg_reggroup_slice(m, base_grp + 1, subject, &p_sv, &l_sv) != 0) {
        return -1;
    }
    if (fpl_parse_uint_slice(p_sv, l_sv, &spd) != 0) {
        return -1;
    }
    if (dg_reggroup_slice(m, base_grp + 2, subject, &p_af, &l_af) != 0) {
        return -1;
    }

    alt_ft = 0;
    if (l_af == 3 && strncmp(p_af, "VFR", 3) == 0) {
        alt_ft = 0;
    } else {
        if (dg_reggroup_slice(m, base_grp + 3, subject, &p_au, &l_au) != 0 || l_au != 1) {
            return -1;
        }
        if (dg_reggroup_slice(m, base_grp + 4, subject, &p_av, &l_av) != 0) {
            return -1;
        }
        if (fpl_parse_uint_slice(p_av, l_av, &alt_num) != 0) {
            return -1;
        }
        if (*p_au == 'F' || *p_au == 'A') {
            alt_ft = alt_num * 100;
        } else if (*p_au == 'S' || *p_au == 'M') {
            alt_ft = (int)(E6B_M_TO_FT((double)(alt_num * 10)) + 0.5);
        } else {
            return -1;
        }
    }

    if (out_speed != NULL)      { *out_speed = spd; }
    if (out_speed_unit != NULL) { *out_speed_unit = *p_su; }
    if (out_alt_ft != NULL)     { *out_alt_ft = alt_ft; }
    return 0;
}

static int fpl_parse_coord_token(const char *tok,
                                 double *out_lat,
                                 double *out_lon,
                                 char *out_id,
                                 size_t id_cap)
{
    dg_regexp_match m;
    const char *p1, *p2, *p3, *p4, *p5, *p6;
    size_t l1, l2, l3, l4, l5, l6;
    int dlat, mlat, dlon, mlon;
    double lat, lon;

    if (fpl_ensure_regexes() != NAVDB_OK) {
        return 0;
    }

    /* 1. DDMM[N/S]DDDMM[E/W] (e.g. 5230N03015W) */
    if (dg_regsearch_cstr(g_rx_ddmm_ll, tok, &m) == 1) {
        if (dg_reggroup_slice(&m, 1, tok, &p1, &l1) == 0 &&
            dg_reggroup_slice(&m, 2, tok, &p2, &l2) == 0 &&
            dg_reggroup_slice(&m, 3, tok, &p3, &l3) == 0 &&
            dg_reggroup_slice(&m, 4, tok, &p4, &l4) == 0 &&
            dg_reggroup_slice(&m, 5, tok, &p5, &l5) == 0 &&
            dg_reggroup_slice(&m, 6, tok, &p6, &l6) == 0 &&
            fpl_parse_uint_slice(p1, l1, &dlat) == 0 &&
            fpl_parse_uint_slice(p2, l2, &mlat) == 0 &&
            fpl_parse_uint_slice(p4, l4, &dlon) == 0 &&
            fpl_parse_uint_slice(p5, l5, &mlon) == 0) {
            if (dlat > 90 || mlat >= 60 || dlon > 180 || mlon >= 60) {
                return 0;
            }
            lat = (double)dlat + ((double)mlat / 60.0);
            lon = (double)dlon + ((double)mlon / 60.0);
            if (lat > 90.0 || lon > 180.0) {
                return 0;
            }
            if (*p3 == 'S') { lat = -lat; }
            if (*p6 == 'W') { lon = -lon; }
            *out_lat = lat;
            *out_lon = lon;
            fpl_copy_str(out_id, id_cap, tok);
            return 1;
        }
    }

    /* 2. DD[N/S]DDD[E/W] (e.g. 52N030W, 27N170W) */
    if (dg_regsearch_cstr(g_rx_dd_ll, tok, &m) == 1) {
        if (dg_reggroup_slice(&m, 1, tok, &p1, &l1) == 0 &&
            dg_reggroup_slice(&m, 2, tok, &p2, &l2) == 0 &&
            dg_reggroup_slice(&m, 3, tok, &p3, &l3) == 0 &&
            dg_reggroup_slice(&m, 4, tok, &p4, &l4) == 0 &&
            fpl_parse_uint_slice(p1, l1, &dlat) == 0 &&
            fpl_parse_uint_slice(p3, l3, &dlon) == 0) {
            if (dlat > 90 || dlon > 180) {
                return 0;
            }
            lat = (double)dlat;
            lon = (double)dlon;
            if (*p2 == 'S') { lat = -lat; }
            if (*p4 == 'W') { lon = -lon; }
            *out_lat = lat;
            *out_lon = lon;
            fpl_copy_str(out_id, id_cap, tok);
            return 1;
        }
    }

    /* 3. NAT slash format DD/DD or DDMM/DD (North/West hemisphere) */
    if (dg_regsearch_cstr(g_rx_slash_ll, tok, &m) == 1) {
        if (dg_reggroup_slice(&m, 1, tok, &p1, &l1) == 0 &&
            dg_reggroup_slice(&m, 3, tok, &p3, &l3) == 0 &&
            fpl_parse_uint_slice(p1, l1, &dlat) == 0 &&
            fpl_parse_uint_slice(p3, l3, &dlon) == 0) {
            mlat = 0;
            if (dg_reggroup_slice(&m, 2, tok, &p2, &l2) == 0 && l2 > 0) {
                if (fpl_parse_uint_slice(p2, l2, &mlat) != 0) {
                    return 0;
                }
            }
            if (dlat > 90 || mlat >= 60 || dlon > 180) {
                return 0;
            }
            lat = (double)dlat + ((double)mlat / 60.0);
            lon = -(double)dlon;
            if (lat > 90.0) {
                return 0;
            }
            *out_lat = lat;
            *out_lon = lon;
            {
                char fmt_buf[48];
                if (mlat == 0 && dlon < 100) {
                    sprintf(fmt_buf, "%02d%02dN", dlat, dlon);
                } else {
                    sprintf(fmt_buf, "%02d%02dN%03dW", dlat, mlat, dlon);
                }
                fpl_copy_str(out_id, id_cap, fmt_buf);
            }
            return 1;
        }
    }

    /* 4. ARINC 5-char oceanic grid fallback (e.g. 5050N -> 50N 50W) */
    if (dg_regsearch_cstr(g_rx_arinc5, tok, &m) == 1) {
        if (dg_reggroup_slice(&m, 1, tok, &p1, &l1) == 0 &&
            dg_reggroup_slice(&m, 2, tok, &p2, &l2) == 0 &&
            dg_reggroup_slice(&m, 3, tok, &p3, &l3) == 0 &&
            fpl_parse_uint_slice(p1, l1, &dlat) == 0 &&
            fpl_parse_uint_slice(p2, l2, &dlon) == 0) {
            if (dlat > 90 || dlon > 99) {
                return 0;
            }
            lat = (double)dlat;
            lon = (double)dlon;
            if (*p3 == 'N')      { lon = -lon; }
            else if (*p3 == 'S') { lat = -lat; }
            else if (*p3 == 'W') { lat = -lat; lon = -lon; }
            *out_lat = lat;
            *out_lon = lon;
            fpl_copy_str(out_id, id_cap, tok);
            return 1;
        }
    }

    return 0;
}

/* Strict branch- and direction-aware airway segment extractor */
typedef struct fpl_awy_ctx {
    const char    *from_id;
    const char    *to_id;
    navdb_node    *from_node;
    double         ref_lat;
    double         ref_lon;
    int            ignore_dir;
    parray        *best_nodes;
    double         best_dist_m;
    int            found;
} fpl_awy_ctx;

static int fpl_awy_match_cb(navdb_node *awy_node, void *user_ctx)
{
    fpl_awy_ctx *ctx;
    navdb_airway *awy;
    navdb_awy_wpt *wpts;
    size_t total;
    size_t b_start;
    size_t b_end;
    size_t i;
    size_t j;
    size_t k;

    ctx = (fpl_awy_ctx *)user_ctx;
    awy = (navdb_airway *)awy_node;
    if (awy == NULL || awy->wpt_count < 2) {
        return 0;
    }

    wpts = (navdb_awy_wpt *)fpl_malloc(awy->wpt_count * sizeof(navdb_awy_wpt));
    if (wpts == NULL) {
        return 0;
    }
    total = navdb_awy_read_waypoints(awy_node, wpts, awy->wpt_count);
    if (total > awy->wpt_count) {
        total = awy->wpt_count;
    }

    b_start = 0;
    while (b_start < total) {
        b_end = b_start;
        while (b_end + 1 < total && wpts[b_end + 1].seq > wpts[b_end].seq) {
            b_end++;
        }

        /* Inspect all matching (from_idx, to_idx) pairs within this contiguous branch */
        for (i = b_start; i <= b_end; i++) {
            double d_from;
            if (fpl_strcasecmp(wpts[i].id, ctx->from_id) != 0) {
                continue;
            }
            if (ctx->from_node != NULL && wpts[i].node == ctx->from_node) {
                d_from = 0.0;
            } else {
                d_from = e6b_gcdist(ctx->ref_lat, ctx->ref_lon,
                                    wpts[i].lat, wpts[i].lon, NULL);
                if (d_from < 0.0 || d_from > 500000.0) {
                    continue;
                }
            }

            for (j = b_start; j <= b_end; j++) {
                int dir_ok;

                if (j == i || fpl_strcasecmp(wpts[j].id, ctx->to_id) != 0) {
                    continue;
                }

                dir_ok = 1;
                if (!ctx->ignore_dir) {
                    if (i < j) {
                        for (k = i; k < j; k++) {
                            if (wpts[k].dir == NAVDB_AWY_DIR_BWD) {
                                dir_ok = 0;
                                break;
                            }
                        }
                    } else {
                        for (k = j; k < i; k++) {
                            if (wpts[k].dir == NAVDB_AWY_DIR_FWD) {
                                dir_ok = 0;
                                break;
                            }
                        }
                    }
                }
                if (!dir_ok) {
                    continue;
                }

                if (!ctx->found || d_from < ctx->best_dist_m) {
                    parray_clear(ctx->best_nodes, NULL);
                    if (i < j) {
                        for (k = i; k <= j; k++) {
                            if (wpts[k].node != NULL) {
                                (void)parray_add(ctx->best_nodes, wpts[k].node, NULL);
                            }
                        }
                    } else {
                        k = i;
                        for (;;) {
                            if (wpts[k].node != NULL) {
                                (void)parray_add(ctx->best_nodes, wpts[k].node, NULL);
                            }
                            if (k == j) {
                                break;
                            }
                            k--;
                        }
                    }
                    if (parray_count(ctx->best_nodes) >= 2) {
                        ctx->best_dist_m = d_from;
                        ctx->found       = 1;
                    }
                }
            }
        }

        b_start = b_end + 1;
    }

    fpl_free(wpts);
    return 0;
}

static size_t fpl_resolve_airway_segment(const char *awy_id,
                                         const char *from_id,
                                         navdb_node *from_node,
                                         double ref_lat,
                                         double ref_lon,
                                         const char *to_id,
                                         int ignore_dir,
                                         parray *out_nodes)
{
    fpl_awy_ctx ctx;

    parray_clear(out_nodes, NULL);
    memset(&ctx, 0, sizeof(ctx));
    ctx.from_id     = from_id;
    ctx.to_id       = to_id;
    ctx.from_node   = from_node;
    ctx.ref_lat     = ref_lat;
    ctx.ref_lon     = ref_lon;
    ctx.ignore_dir  = ignore_dir;
    ctx.best_nodes  = out_nodes;
    ctx.best_dist_m = 1.0e30;
    ctx.found       = 0;

    (void)navdb_awy_find(awy_id, 1, fpl_awy_match_cb, &ctx);
    return ctx.found ? parray_count(out_nodes) : 0;
}

/* =========================================================================
 * Strict AIRAC-Validated ICAO Route Tokenizer
 * ========================================================================= */

typedef struct fpl_tok_slice {
    char text[64];
} fpl_tok_slice;

static int fpl_split_tokens(const char *route_str, parray *out_tokens)
{
    const char *p;

    p = route_str;
    while (*p != '\0') {
        const char *start;
        size_t len;
        fpl_tok_slice *ts;

        while (*p != '\0' && isspace((unsigned char)*p)) {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        start = p;
        while (*p != '\0' && !isspace((unsigned char)*p)) {
            p++;
        }
        len = (size_t)(p - start);
        ts  = (fpl_tok_slice *)fpl_calloc(1, sizeof(fpl_tok_slice));
        if (ts == NULL) {
            return NAVDB_ERR_NOMEM;
        }
        fpl_copy_upper(ts->text, sizeof(ts->text), start, len);
        if (parray_add(out_tokens, ts, NULL) != PARRAY_OK) {
            fpl_free(ts);
            return NAVDB_ERR_NOMEM;
        }
    }
    return NAVDB_OK;
}

static int fpl_expand_oceanic_track(navdb_fpl *fpl,
                                    const navdb_oceanic_track *trk,
                                    const char *prev_id,
                                    const char *next_tok,
                                    int *consumed_next,
                                    int cur_alt_ft,
                                    int cur_speed,
                                    char cur_speed_unit,
                                    double *last_lat,
                                    double *last_lon)
{
    parray *wtoks;
    size_t wn;
    size_t start_idx;
    size_t end_idx;
    size_t k;
    int rc;

    *consumed_next = 0;
    wtoks = parray_init(NULL, PARRAY_DUP_ACCEPT);
    if (wtoks == NULL) {
        return NAVDB_ERR_NOMEM;
    }

    rc = fpl_split_tokens(trk->route_str, wtoks);
    if (rc != NAVDB_OK) {
        parray_kill(wtoks, fpl_free_item_cb);
        return rc;
    }

    wn = parray_count(wtoks);
    if (wn == 0) {
        parray_kill(wtoks, fpl_free_item_cb);
        return NAVDB_ERR_ROUTE_TRACK;
    }

    start_idx = 0;
    end_idx   = wn - 1;

    /* Match entry fix inside track if previous leg is on the track */
    if (prev_id != NULL && prev_id[0] != '\0') {
        for (k = 0; k < wn; k++) {
            const fpl_tok_slice *ts = (const fpl_tok_slice *)parray_get(wtoks, k);
            if (ts != NULL && fpl_strcasecmp(ts->text, prev_id) == 0) {
                start_idx = k;
                break;
            }
        }
    }

    /* Match exit fix if next route token matches a waypoint on the track */
    if (next_tok != NULL && next_tok[0] != '\0') {
        for (k = start_idx; k < wn; k++) {
            const fpl_tok_slice *ts = (const fpl_tok_slice *)parray_get(wtoks, k);
            if (ts != NULL && fpl_strcasecmp(ts->text, next_tok) == 0) {
                end_idx        = k;
                *consumed_next = 1;
                break;
            }
        }
    }

    for (k = start_idx; k <= end_idx; k++) {
        const fpl_tok_slice *ts = (const fpl_tok_slice *)parray_get(wtoks, k);
        navdb_fpl_leg leg;
        navdb_node *n;
        double lat, lon;
        char cid[NAVDB_ID_MAX];

        if (ts == NULL) {
            continue;
        }
        memset(&leg, 0, sizeof(leg));
        leg.phase          = NAVDB_FPL_PHASE_OCEANIC;
        leg.flags          = NAVDB_FPL_LEG_OCEANIC | NAVDB_LEG_HAS_COORDS;
        leg.planned_alt_ft = cur_alt_ft;
        leg.planned_speed  = cur_speed;
        leg.speed_unit     = cur_speed_unit;
        fpl_copy_str(leg.via, sizeof(leg.via), trk->id);

        n = fpl_resolve_db_waypoint(ts->text, *last_lat, *last_lon);
        if (n != NULL) {
            fpl_enrich_leg_from_node(&leg, n);
        } else if (fpl_parse_coord_token(ts->text, &lat, &lon, cid, sizeof(cid))) {
            navdb_node *grid;
            grid = navdb_int_find_nearest(cid, lat, lon, 1, NULL);
            if (grid != NULL &&
                e6b_gcdist(lat, lon, grid->lat, grid->lon, NULL) < 10000.0) {
                fpl_enrich_leg_from_node(&leg, grid);
            } else {
                leg.lat   = lat;
                leg.lon   = lon;
                leg.kind  = NAVDB_KIND_FIX;
                leg.flags |= NAVDB_FPL_LEG_COORD | NAVDB_FPL_LEG_SYNTHETIC;
                fpl_copy_str(leg.id, sizeof(leg.id), cid);
                fpl_copy_str(leg.name, sizeof(leg.name), cid);
            }
        } else {
            parray_kill(wtoks, fpl_free_item_cb);
            return NAVDB_ERR_ROUTE_TRACK;
        }

        if (fpl_append_leg(fpl, &leg, 1) == NULL) {
            parray_kill(wtoks, fpl_free_item_cb);
            return NAVDB_ERR_NOMEM;
        }
        *last_lat = leg.lat;
        *last_lon = leg.lon;
    }

    fpl->flags |= NAVDB_FPL_FLAG_HAS_OCEANIC;
    parray_kill(wtoks, fpl_free_item_cb);
    return NAVDB_OK;
}

static void fpl_dispatch_legs(const navdb_fpl *fpl,
                              navdb_fpl_leg_cb per_call_cb,
                              void *per_call_ctx)
{
    navdb_fpl_leg_cb active_cb;
    void *active_ctx;
    size_t i;
    size_t n;

    if (fpl == NULL || fpl->legs == NULL) {
        return;
    }
    if (per_call_cb != NULL) {
        active_cb  = per_call_cb;
        active_ctx = per_call_ctx;
    } else if (g_leg_cb != NULL) {
        active_cb  = g_leg_cb;
        active_ctx = g_leg_cb_ctx;
    } else {
        return;
    }

    n = parray_count(fpl->legs);
    for (i = 0; i < n; i++) {
        navdb_fpl_leg *leg = (navdb_fpl_leg *)parray_get(fpl->legs, i);
        if (leg != NULL) {
            active_cb(leg, i, active_ctx);
        }
    }
}

void EXPORT navdb_fpl_set_leg_cb(navdb_fpl_leg_cb cb, void *user_ctx)
{
    g_leg_cb     = cb;
    g_leg_cb_ctx = (cb != NULL) ? user_ctx : NULL;
}

navdb_fpl_leg_cb EXPORT navdb_fpl_get_leg_cb(void **out_user_ctx)
{
    if (out_user_ctx != NULL) {
        *out_user_ctx = g_leg_cb_ctx;
    }
    return g_leg_cb;
}

int EXPORT navdb_fpl_parse_icao(navdb_fpl *fpl,
                                const char *route_str,
                                const navdb_fpl_parse_opts *opts,
                                navdb_fpl_diag *out_diag)
{
    parray *tokens;
    parray *seg_nodes;
    navdb_proc_leg *proc_buf;
    size_t tok_cnt;
    size_t i;
    int rc;
    int cur_alt_ft;
    int cur_speed;
    char cur_speed_unit;
    int sid_parsed;
    int star_parsed;
    int app_added;
    int pending_dct;
    int enroute_started;
    unsigned int opt_flags;
    unsigned int proc_opts;
    char dep_icao[NAVDB_ID_MAX];
    char dep_rwy[NAVDB_RWY_ID_MAX];
    char dest_icao[NAVDB_ID_MAX];
    char dest_rwy[NAVDB_RWY_ID_MAX];
    navdb_node *dep_node;
    navdb_node *dest_node;
    navdb_airport dep_apt;
    navdb_airport dest_apt;
    navdb_fpl_leg apt_leg;
    double last_lat;
    double last_lon;
    dg_regexp_match m;
    const fpl_tok_slice *first_ts;
    const fpl_tok_slice *last_ts;

    if (out_diag != NULL) {
        memset(out_diag, 0, sizeof(navdb_fpl_diag));
    }
    if (fpl == NULL) {
        fpl_set_diag(out_diag, NAVDB_ERR_INVALID, 0, "", "Flight plan handle is NULL");
        return NAVDB_ERR_INVALID;
    }
    navdb_fpl_clear(fpl);

    if (route_str == NULL || route_str[0] == '\0') {
        fpl_set_diag(out_diag, NAVDB_ERR_ROUTE_EMPTY, 0, "", "ICAO route string is empty");
        return NAVDB_ERR_ROUTE_EMPTY;
    }

    rc = fpl_ensure_regexes();
    if (rc != NAVDB_OK) {
        fpl_set_diag(out_diag, rc, 0, "", "Regex compilation failed");
        return rc;
    }

    opt_flags = (opts != NULL) ? opts->flags : NAVDB_FPL_OPT_DEFAULT;
    proc_opts = NAVDB_PROC_OPT_RESOLVE_NODES;
    if ((opt_flags & NAVDB_FPL_OPT_INCLUDE_MISSED) != 0U) {
        proc_opts |= NAVDB_PROC_OPT_INCLUDE_MISSED;
    }

    /* Optional upfront oceanic track download */
    if ((opt_flags & NAVDB_FPL_OPT_FETCH_NAT) != 0U) {
        rc = navdb_track_fetch_nat(opts != NULL ? opts->nat_url : NULL);
        if (rc < 0) {
            fpl_set_diag(out_diag, rc, 0, "NAT", "Failed to download NAT tracks");
            return rc;
        }
    }
    if ((opt_flags & NAVDB_FPL_OPT_FETCH_PACOT) != 0U) {
        rc = navdb_track_fetch_pacot(opts != NULL ? opts->pacot_url : NULL);
        if (rc < 0) {
            fpl_set_diag(out_diag, rc, 0, "PACOT", "Failed to download PACOT tracks");
            return rc;
        }
    }

    tokens    = parray_init(NULL, PARRAY_DUP_ACCEPT);
    seg_nodes = parray_init(NULL, PARRAY_DUP_ACCEPT);
    proc_buf  = (navdb_proc_leg *)fpl_malloc(FPL_MAX_PROC_LEGS * sizeof(navdb_proc_leg));
    if (tokens == NULL || seg_nodes == NULL || proc_buf == NULL) {
        if (tokens != NULL)    { parray_kill(tokens, fpl_free_item_cb); }
        if (seg_nodes != NULL) { parray_kill(seg_nodes, NULL); }
        fpl_free(proc_buf);
        fpl_set_diag(out_diag, NAVDB_ERR_NOMEM, 0, "", "Out of memory");
        return NAVDB_ERR_NOMEM;
    }

    rc = fpl_split_tokens(route_str, tokens);
    if (rc != NAVDB_OK) {
        goto fail_cleanup;
    }

    tok_cnt = parray_count(tokens);
    if (tok_cnt < 2) {
        rc = NAVDB_ERR_ROUTE_EMPTY;
        fpl_set_diag(out_diag, rc, 0,
                     tok_cnt == 1 ? ((const fpl_tok_slice *)parray_get(tokens, 0))->text : "",
                     "ICAO route requires departure and destination airports");
        goto fail_cleanup;
    }

    cur_alt_ft     = 0;
    cur_speed      = 0;
    cur_speed_unit = '\0';
    dep_rwy[0]     = '\0';
    dest_rwy[0]    = '\0';

    /* Parse departure airport token (supports VTBS, VTBS/19L, VTBS/N0450F350) */
    first_ts = (const fpl_tok_slice *)parray_get(tokens, 0);
    if (dg_regsearch_cstr(g_rx_apt_rwy, first_ts->text, &m) == 1) {
        const char *p1, *p2;
        size_t l1, l2;
        (void)dg_reggroup_slice(&m, 1, first_ts->text, &p1, &l1);
        (void)dg_reggroup_slice(&m, 2, first_ts->text, &p2, &l2);
        fpl_copy_upper(dep_icao, sizeof(dep_icao), p1, l1);
        fpl_copy_upper(dep_rwy, sizeof(dep_rwy), p2, l2);
    } else if (dg_regsearch_cstr(g_rx_wpt_fl, first_ts->text, &m) == 1) {
        const char *p1;
        size_t l1;
        (void)dg_reggroup_slice(&m, 1, first_ts->text, &p1, &l1);
        fpl_copy_upper(dep_icao, sizeof(dep_icao), p1, l1);
        (void)fpl_parse_speed_level_groups(first_ts->text, &m, 2,
                                           &cur_speed, &cur_speed_unit, &cur_alt_ft);
    } else {
        fpl_copy_str(dep_icao, sizeof(dep_icao), first_ts->text);
    }
    if (opts != NULL && opts->dep_rwy != NULL && opts->dep_rwy[0] != '\0') {
        fpl_copy_upper_cstr(dep_rwy, sizeof(dep_rwy), opts->dep_rwy);
    }

    dep_node = navdb_apt_find_exact(dep_icao);
    if (dep_node == NULL) {
        rc = NAVDB_ERR_ROUTE_AIRPORT;
        fpl_set_diag(out_diag, rc, 0, first_ts->text,
                     "Departure airport not found in loaded AIRAC database");
        goto fail_cleanup;
    }
    if (dep_rwy[0] != '\0' && !fpl_validate_airport_rwy(dep_node, dep_rwy)) {
        rc = NAVDB_ERR_ROUTE_AIRPORT;
        fpl_set_diag(out_diag, rc, 0, first_ts->text,
                     "Departure runway does not exist at departure airport");
        goto fail_cleanup;
    }

    /* Parse destination airport token (supports VTSP, VTSP/27, VTSP/N0450F350) */
    last_ts = (const fpl_tok_slice *)parray_get(tokens, tok_cnt - 1);
    if (dg_regsearch_cstr(g_rx_apt_rwy, last_ts->text, &m) == 1) {
        const char *p1, *p2;
        size_t l1, l2;
        (void)dg_reggroup_slice(&m, 1, last_ts->text, &p1, &l1);
        (void)dg_reggroup_slice(&m, 2, last_ts->text, &p2, &l2);
        fpl_copy_upper(dest_icao, sizeof(dest_icao), p1, l1);
        fpl_copy_upper(dest_rwy, sizeof(dest_rwy), p2, l2);
    } else if (dg_regsearch_cstr(g_rx_wpt_fl, last_ts->text, &m) == 1) {
        const char *p1;
        size_t l1;
        (void)dg_reggroup_slice(&m, 1, last_ts->text, &p1, &l1);
        fpl_copy_upper(dest_icao, sizeof(dest_icao), p1, l1);
    } else {
        fpl_copy_str(dest_icao, sizeof(dest_icao), last_ts->text);
    }
    if (opts != NULL && opts->dest_rwy != NULL && opts->dest_rwy[0] != '\0') {
        fpl_copy_upper_cstr(dest_rwy, sizeof(dest_rwy), opts->dest_rwy);
    }

    dest_node = navdb_apt_find_exact(dest_icao);
    if (dest_node == NULL) {
        rc = NAVDB_ERR_ROUTE_AIRPORT;
        fpl_set_diag(out_diag, rc, tok_cnt - 1, last_ts->text,
                     "Destination airport not found in loaded AIRAC database");
        goto fail_cleanup;
    }
    if (dest_rwy[0] != '\0' && !fpl_validate_airport_rwy(dest_node, dest_rwy)) {
        rc = NAVDB_ERR_ROUTE_AIRPORT;
        fpl_set_diag(out_diag, rc, tok_cnt - 1, last_ts->text,
                     "Destination runway does not exist at destination airport");
        goto fail_cleanup;
    }

    /* Populate flight plan header metadata */
    fpl->flags = NAVDB_FPL_FLAG_IFR;
    fpl_copy_str(fpl->dep_icao, sizeof(fpl->dep_icao), dep_node->id);
    fpl_copy_str(fpl->dep_rwy, sizeof(fpl->dep_rwy), dep_rwy);
    fpl_copy_str(fpl->dest_icao, sizeof(fpl->dest_icao), dest_node->id);
    fpl_copy_str(fpl->dest_rwy, sizeof(fpl->dest_rwy), dest_rwy);

    memset(&dep_apt, 0, sizeof(dep_apt));
    if (navdb_apt_read_record(dep_node, &dep_apt) == NAVDB_OK) {
        fpl->dep_elev_m = E6B_FT_TO_M((double)dep_apt.elevation_ft);
        fpl_copy_str(fpl->dep_name, sizeof(fpl->dep_name), dep_apt.name);
    }
    memset(&dest_apt, 0, sizeof(dest_apt));
    if (navdb_apt_read_record(dest_node, &dest_apt) == NAVDB_OK) {
        fpl->dest_elev_m = E6B_FT_TO_M((double)dest_apt.elevation_ft);
        fpl_copy_str(fpl->dest_name, sizeof(fpl->dest_name), dest_apt.name);
    }

    if (cur_alt_ft > 0) {
        fpl->cruise_alt_ft     = cur_alt_ft;
        fpl->cruise_speed      = cur_speed;
        fpl->cruise_speed_unit = cur_speed_unit;
    }

    /* Append departure airport leg */
    memset(&apt_leg, 0, sizeof(apt_leg));
    apt_leg.phase          = NAVDB_FPL_PHASE_DEP;
    apt_leg.planned_alt_ft = (int)(E6B_M_TO_FT(fpl->dep_elev_m) + 0.5);
    fpl_copy_str(apt_leg.runway, sizeof(apt_leg.runway), dep_rwy);
    fpl_enrich_leg_from_node(&apt_leg, dep_node);
    if (fpl_append_leg(fpl, &apt_leg, 0) == NULL) {
        rc = NAVDB_ERR_NOMEM;
        goto fail_cleanup;
    }

    last_lat        = dep_node->lat;
    last_lon        = dep_node->lon;
    sid_parsed      = 0;
    star_parsed     = 0;
    app_added       = 0;
    pending_dct     = 0;
    enroute_started = 0;

    /* Walk intermediate route tokens 1 .. tok_cnt - 2 */
    for (i = 1; i + 1 < tok_cnt; i++) {
        const fpl_tok_slice *ts = (const fpl_tok_slice *)parray_get(tokens, i);
        const char *tok;
        char base_tok[64];
        int step_changed;
        int parsed;
        const char *dot;

        tok = ts->text;
        if (opts != NULL && opts->on_token != NULL) {
            opts->on_token(tok, i, opts->user_ctx);
        }

        /* Case A: DCT / DIRECT */
        if (strcmp(tok, "DCT") == 0 || strcmp(tok, "DIRECT") == 0) {
            pending_dct = 1;
            continue;
        }

        /* Case B: Standalone speed/level group (e.g. N0450F350, M082F370) */
        if (strlen(tok) >= 6 && dg_regsearch_cstr(g_rx_fl_only, tok, &m) == 1) {
            if (fpl_parse_speed_level_groups(tok, &m, 1,
                                             &cur_speed, &cur_speed_unit,
                                             &cur_alt_ft) == 0) {
                if (fpl->cruise_alt_ft == 0 && cur_alt_ft > 0) {
                    fpl->cruise_alt_ft     = cur_alt_ft;
                    fpl->cruise_speed      = cur_speed;
                    fpl->cruise_speed_unit = cur_speed_unit;
                }
                continue;
            }
        }

        /* Case C: Inline WPT/speed-level (e.g. BKK/N0450F350) */
        step_changed = 0;
        if (dg_regsearch_cstr(g_rx_wpt_fl, tok, &m) == 1) {
            const char *p1;
            size_t l1;
            (void)dg_reggroup_slice(&m, 1, tok, &p1, &l1);
            fpl_copy_upper(base_tok, sizeof(base_tok), p1, l1);
            if (fpl_parse_speed_level_groups(tok, &m, 2,
                                             &cur_speed, &cur_speed_unit,
                                             &cur_alt_ft) != 0) {
                rc = NAVDB_ERR_ROUTE_TOKEN;
                fpl_set_diag(out_diag, rc, i, tok, "Malformed speed/level group");
                goto fail_cleanup;
            }
            if (fpl->cruise_alt_ft == 0 && cur_alt_ft > 0) {
                fpl->cruise_alt_ft     = cur_alt_ft;
                fpl->cruise_speed      = cur_speed;
                fpl->cruise_speed_unit = cur_speed_unit;
            }
            step_changed = 1;
        } else {
            fpl_copy_str(base_tok, sizeof(base_tok), tok);
        }

        parsed = 0;

        /* Case D: Dot-qualified procedure token (SID.TRANS or TRANS.STAR) */
        dot = strchr(base_tok, '.');
        if (dot != NULL) {
            char left[NAVDB_PROC_ID_MAX];
            char right[NAVDB_PROC_ID_MAX];
            size_t l_len;

            l_len = (size_t)(dot - base_tok);
            fpl_copy_upper(left, sizeof(left), base_tok, l_len);
            fpl_copy_upper_cstr(right, sizeof(right), dot + 1);

            if (left[0] == '\0' || right[0] == '\0') {
                rc = NAVDB_ERR_ROUTE_PROC;
                fpl_set_diag(out_diag, rc, i, tok, "Malformed dotted procedure token");
                goto fail_cleanup;
            }

            if (!sid_parsed && !enroute_started && navdb_sid_exists(dep_icao, left)) {
                size_t built;
                if (!navdb_sid_exists(dep_icao, base_tok)) {
                    rc = NAVDB_ERR_ROUTE_PROC;
                    fpl_set_diag(out_diag, rc, i, tok,
                                 "SID transition not found at departure airport");
                    goto fail_cleanup;
                }
                built = navdb_sid_build_route(dep_icao, left,
                                              dep_rwy[0] ? dep_rwy : NULL,
                                              right, proc_opts,
                                              proc_buf, FPL_MAX_PROC_LEGS);
                if (built == 0) {
                    rc = NAVDB_ERR_ROUTE_PROC;
                    fpl_set_diag(out_diag, rc, i, tok,
                                 "SID/transition produced zero legs");
                    goto fail_cleanup;
                }
                if (built > FPL_MAX_PROC_LEGS) { built = FPL_MAX_PROC_LEGS; }
                rc = fpl_append_proc_legs(fpl, proc_buf, built,
                                          cur_alt_ft, cur_speed, cur_speed_unit,
                                          &last_lat, &last_lon);
                if (rc != NAVDB_OK) { goto fail_cleanup; }
                fpl_copy_str(fpl->sid_id, sizeof(fpl->sid_id), left);
                fpl_copy_str(fpl->sid_trans, sizeof(fpl->sid_trans), right);
                fpl->flags |= NAVDB_FPL_FLAG_HAS_SID;
                sid_parsed  = 1;
                pending_dct = 0;
                parsed      = 1;
            } else if (!star_parsed && navdb_star_exists(dest_icao, right)) {
                size_t built;
                const char *app_t;
                const char *app_tr;

                if (!navdb_star_exists(dest_icao, base_tok)) {
                    rc = NAVDB_ERR_ROUTE_PROC;
                    fpl_set_diag(out_diag, rc, i, tok,
                                 "STAR transition not found at destination airport");
                    goto fail_cleanup;
                }
                app_t  = (opts != NULL && opts->dest_app != NULL && opts->dest_app[0] != '\0')
                             ? opts->dest_app : NULL;
                app_tr = (opts != NULL && opts->dest_app_trans != NULL &&
                          opts->dest_app_trans[0] != '\0')
                             ? opts->dest_app_trans : NULL;
                built = navdb_arrival_build_route(dest_icao, right, left,
                                                  dest_rwy[0] ? dest_rwy : NULL,
                                                  app_t, app_tr, proc_opts,
                                                  proc_buf, FPL_MAX_PROC_LEGS);
                if (built == 0) {
                    rc = NAVDB_ERR_ROUTE_PROC;
                    fpl_set_diag(out_diag, rc, i, tok,
                                 "STAR/transition produced zero legs");
                    goto fail_cleanup;
                }
                if (built > FPL_MAX_PROC_LEGS) { built = FPL_MAX_PROC_LEGS; }
                rc = fpl_append_proc_legs(fpl, proc_buf, built,
                                          cur_alt_ft, cur_speed, cur_speed_unit,
                                          &last_lat, &last_lon);
                if (rc != NAVDB_OK) { goto fail_cleanup; }
                fpl_copy_str(fpl->star_id, sizeof(fpl->star_id), right);
                fpl_copy_str(fpl->star_trans, sizeof(fpl->star_trans), left);
                fpl->flags |= NAVDB_FPL_FLAG_HAS_STAR;
                if (app_t != NULL) {
                    fpl_copy_upper_cstr(fpl->app_type, sizeof(fpl->app_type), app_t);
                    fpl->flags |= NAVDB_FPL_FLAG_HAS_APP;
                    app_added = 1;
                }
                star_parsed = 1;
                pending_dct = 0;
                parsed      = 1;
            } else {
                rc = NAVDB_ERR_ROUTE_PROC;
                fpl_set_diag(out_diag, rc, i, tok,
                             "Dotted SID.TRANS or TRANS.STAR not found in AIRAC");
                goto fail_cleanup;
            }
        }

        /* Case E: Space-separated SID at departure */
        if (!parsed && !sid_parsed && !enroute_started &&
            navdb_sid_exists(dep_icao, base_tok)) {
            char sid_trans[NAVDB_ID_MAX];
            size_t built;

            sid_trans[0] = '\0';
            if (i + 2 < tok_cnt) {
                const fpl_tok_slice *nts = (const fpl_tok_slice *)parray_get(tokens, i + 1);
                char pair[NAVDB_PROC_ID_MAX + NAVDB_ID_MAX];
                if (fpl_join_dot(pair, sizeof(pair), base_tok, nts->text) == 0 &&
                    navdb_sid_exists(dep_icao, pair)) {
                    fpl_copy_str(sid_trans, sizeof(sid_trans), nts->text);
                    i++;
                }
            }
            built = navdb_sid_build_route(dep_icao, base_tok,
                                          dep_rwy[0] ? dep_rwy : NULL,
                                          sid_trans[0] ? sid_trans : NULL,
                                          proc_opts, proc_buf, FPL_MAX_PROC_LEGS);
            if (built == 0) {
                rc = NAVDB_ERR_ROUTE_PROC;
                fpl_set_diag(out_diag, rc, i, tok, "SID produced zero legs");
                goto fail_cleanup;
            }
            if (built > FPL_MAX_PROC_LEGS) { built = FPL_MAX_PROC_LEGS; }
            rc = fpl_append_proc_legs(fpl, proc_buf, built,
                                      cur_alt_ft, cur_speed, cur_speed_unit,
                                      &last_lat, &last_lon);
            if (rc != NAVDB_OK) { goto fail_cleanup; }
            fpl_copy_str(fpl->sid_id, sizeof(fpl->sid_id), base_tok);
            fpl_copy_str(fpl->sid_trans, sizeof(fpl->sid_trans), sid_trans);
            fpl->flags |= NAVDB_FPL_FLAG_HAS_SID;
            sid_parsed  = 1;
            pending_dct = 0;
            parsed      = 1;
        }

        /* Case F: Space-separated STAR at arrival (last intermediate token) */
        if (!parsed && !star_parsed && i + 2 == tok_cnt &&
            navdb_star_exists(dest_icao, base_tok)) {
            char star_trans[NAVDB_ID_MAX];
            size_t built;
            const char *app_t;
            const char *app_tr;
            const navdb_fpl_leg *prev_leg;

            star_trans[0] = '\0';
            if (parray_count(fpl->legs) > 1) {
                prev_leg = (const navdb_fpl_leg *)parray_get(
                    fpl->legs, parray_count(fpl->legs) - 1);
                if (prev_leg != NULL && prev_leg->id[0] != '\0') {
                    char pair[NAVDB_PROC_ID_MAX + NAVDB_ID_MAX];
                    if (fpl_join_dot(pair, sizeof(pair), prev_leg->id, base_tok) == 0 &&
                        navdb_star_exists(dest_icao, pair)) {
                        fpl_copy_str(star_trans, sizeof(star_trans), prev_leg->id);
                    }
                }
            }

            app_t  = (opts != NULL && opts->dest_app != NULL && opts->dest_app[0] != '\0')
                         ? opts->dest_app : NULL;
            app_tr = (opts != NULL && opts->dest_app_trans != NULL &&
                      opts->dest_app_trans[0] != '\0')
                         ? opts->dest_app_trans : NULL;
            built = navdb_arrival_build_route(dest_icao, base_tok,
                                              star_trans[0] ? star_trans : NULL,
                                              dest_rwy[0] ? dest_rwy : NULL,
                                              app_t, app_tr, proc_opts,
                                              proc_buf, FPL_MAX_PROC_LEGS);
            if (built == 0) {
                rc = NAVDB_ERR_ROUTE_PROC;
                fpl_set_diag(out_diag, rc, i, tok, "STAR produced zero legs");
                goto fail_cleanup;
            }
            if (built > FPL_MAX_PROC_LEGS) { built = FPL_MAX_PROC_LEGS; }
            rc = fpl_append_proc_legs(fpl, proc_buf, built,
                                      cur_alt_ft, cur_speed, cur_speed_unit,
                                      &last_lat, &last_lon);
            if (rc != NAVDB_OK) { goto fail_cleanup; }
            fpl_copy_str(fpl->star_id, sizeof(fpl->star_id), base_tok);
            fpl_copy_str(fpl->star_trans, sizeof(fpl->star_trans), star_trans);
            fpl->flags |= NAVDB_FPL_FLAG_HAS_STAR;
            if (app_t != NULL) {
                fpl_copy_upper_cstr(fpl->app_type, sizeof(fpl->app_type), app_t);
                fpl->flags |= NAVDB_FPL_FLAG_HAS_APP;
                app_added = 1;
            }
            star_parsed = 1;
            pending_dct = 0;
            parsed      = 1;
        }

        /* Case G: Oceanic Track (NAT / TRACK / PACOT / TRK) */
        if (!parsed && (dg_regsearch_cstr(g_rx_nat, base_tok, &m) == 1 ||
                        dg_regsearch_cstr(g_rx_pacot, base_tok, &m) == 1)) {
            const navdb_oceanic_track *trk;
            const navdb_fpl_leg *prev_leg;
            const char *prev_id;
            const char *next_id;
            int consumed_next;

            trk = navdb_track_find(base_tok);
            if (trk == NULL && opts != NULL) {
                if (dg_regsearch_cstr(g_rx_nat, base_tok, &m) == 1 &&
                    opts->nat_url != NULL && opts->nat_url[0] != '\0') {
                    (void)navdb_track_fetch_nat(opts->nat_url);
                    trk = navdb_track_find(base_tok);
                } else if (opts->pacot_url != NULL && opts->pacot_url[0] != '\0') {
                    (void)navdb_track_fetch_pacot(opts->pacot_url);
                    trk = navdb_track_find(base_tok);
                }
            }
            if (trk == NULL) {
                rc = NAVDB_ERR_ROUTE_TRACK;
                fpl_set_diag(out_diag, rc, i, tok,
                             "Oceanic NAT/PACOT track is not loaded");
                goto fail_cleanup;
            }

            prev_id = NULL;
            if (parray_count(fpl->legs) > 1) {
                prev_leg = (const navdb_fpl_leg *)parray_get(
                    fpl->legs, parray_count(fpl->legs) - 1);
                if (prev_leg != NULL) {
                    prev_id = prev_leg->id;
                }
            }
            next_id = NULL;
            if (i + 2 < tok_cnt) {
                const fpl_tok_slice *nts = (const fpl_tok_slice *)parray_get(tokens, i + 1);
                next_id = nts->text;
            }

            consumed_next = 0;
            rc = fpl_expand_oceanic_track(fpl, trk, prev_id, next_id,
                                          &consumed_next, cur_alt_ft,
                                          cur_speed, cur_speed_unit,
                                          &last_lat, &last_lon);
            if (rc != NAVDB_OK) {
                fpl_set_diag(out_diag, rc, i, tok,
                             "Failed to expand oceanic track waypoints");
                goto fail_cleanup;
            }
            if (consumed_next) {
                i++;
            }
            enroute_started = 1;
            pending_dct     = 0;
            parsed          = 1;
        }

        /* Case H: Published ATS Airway (verified against awys.txt branches & dir) */
        if (!parsed && !pending_dct && navdb_awy_find(base_tok, 1, NULL, NULL) > 0) {
            int is_also_fix;
            int have_entry_exit;

            is_also_fix = (navdb_global_find(
                base_tok, 1,
                NAVDB_KIND_VOR | NAVDB_KIND_NDB | NAVDB_KIND_INT,
                NULL, NULL) > 0) ? 1 : 0;

            have_entry_exit = (parray_count(fpl->legs) > 1 && i + 2 < tok_cnt) ? 1 : 0;
            if (have_entry_exit) {
                const navdb_fpl_leg *entry_leg;
                const fpl_tok_slice *next_ts;
                char exit_id[NAVDB_ID_MAX];
                int next_has_fl;
                int next_is_dot_star;
                int next_spd;
                char next_su;
                int next_alt;
                const char *ndot;
                size_t seg_cnt;

                entry_leg = (const navdb_fpl_leg *)parray_get(
                    fpl->legs, parray_count(fpl->legs) - 1);
                next_ts = (const fpl_tok_slice *)parray_get(tokens, i + 1);

                exit_id[0]       = '\0';
                next_has_fl      = 0;
                next_is_dot_star = 0;
                next_spd         = cur_speed;
                next_su          = cur_speed_unit;
                next_alt         = cur_alt_ft;

                if (strcmp(next_ts->text, "DCT") == 0 ||
                    strcmp(next_ts->text, "DIRECT") == 0) {
                    /* Airway immediately followed by DCT is invalid */
                    have_entry_exit = 0;
                } else if (dg_regsearch_cstr(g_rx_wpt_fl, next_ts->text, &m) == 1) {
                    const char *p1;
                    size_t l1;
                    (void)dg_reggroup_slice(&m, 1, next_ts->text, &p1, &l1);
                    fpl_copy_upper(exit_id, sizeof(exit_id), p1, l1);
                    if (fpl_parse_speed_level_groups(next_ts->text, &m, 2,
                                                     &next_spd, &next_su, &next_alt) == 0) {
                        next_has_fl = 1;
                    }
                } else if ((ndot = strchr(next_ts->text, '.')) != NULL) {
                    fpl_copy_upper(exit_id, sizeof(exit_id),
                                   next_ts->text, (size_t)(ndot - next_ts->text));
                    next_is_dot_star = 1;
                } else {
                    fpl_copy_str(exit_id, sizeof(exit_id), next_ts->text);
                }

                if (have_entry_exit && exit_id[0] != '\0') {
                    seg_cnt = fpl_resolve_airway_segment(
                        base_tok, entry_leg->id, entry_leg->node,
                        entry_leg->lat, entry_leg->lon, exit_id,
                        (opt_flags & NAVDB_FPL_OPT_IGNORE_AWY_DIR) != 0U ? 1 : 0,
                        seg_nodes);
                    if (seg_cnt >= 2) {
                        size_t k;
                        for (k = 1; k < seg_cnt; k++) {
                            navdb_node *sn = (navdb_node *)parray_get(seg_nodes, k);
                            navdb_fpl_leg aleg;
                            memset(&aleg, 0, sizeof(aleg));
                            aleg.phase          = NAVDB_FPL_PHASE_ENROUTE;
                            aleg.flags          = NAVDB_FPL_LEG_AIRWAY;
                            aleg.planned_alt_ft = cur_alt_ft;
                            aleg.planned_speed  = cur_speed;
                            aleg.speed_unit     = cur_speed_unit;
                            if (k + 1 == seg_cnt && next_has_fl) {
                                cur_alt_ft          = next_alt;
                                cur_speed           = next_spd;
                                cur_speed_unit      = next_su;
                                aleg.planned_alt_ft = cur_alt_ft;
                                aleg.planned_speed  = cur_speed;
                                aleg.speed_unit     = cur_speed_unit;
                                aleg.flags         |= NAVDB_FPL_LEG_STEP_CHANGE;
                            }
                            fpl_copy_str(aleg.via, sizeof(aleg.via), base_tok);
                            fpl_enrich_leg_from_node(&aleg, sn);
                            if (fpl_append_leg(fpl, &aleg, 1) == NULL) {
                                rc = NAVDB_ERR_NOMEM;
                                goto fail_cleanup;
                            }
                            last_lat = aleg.lat;
                            last_lon = aleg.lon;
                        }
                        if (!next_is_dot_star) {
                            i++;
                        }
                        enroute_started = 1;
                        pending_dct     = 0;
                        parsed          = 1;
                    }
                }
            }

            /* Strict rejection if token is exclusively a known airway with invalid connectivity */
            if (!parsed && !is_also_fix) {
                rc = NAVDB_ERR_ROUTE_AIRWAY;
                fpl_set_diag(out_diag, rc, i, tok,
                             "Airway does not connect entry and exit fixes in AIRAC");
                goto fail_cleanup;
            }
        }

        /* Case I: Database Waypoint (nearest VOR / NDB / INT) */
        if (!parsed) {
            navdb_node *wpt = fpl_resolve_db_waypoint(base_tok, last_lat, last_lon);
            if (wpt != NULL) {
                navdb_fpl_leg wleg;
                memset(&wleg, 0, sizeof(wleg));
                wleg.phase          = NAVDB_FPL_PHASE_ENROUTE;
                wleg.flags          = NAVDB_FPL_LEG_DIRECT |
                                      (step_changed ? NAVDB_FPL_LEG_STEP_CHANGE : 0U);
                wleg.planned_alt_ft = cur_alt_ft;
                wleg.planned_speed  = cur_speed;
                wleg.speed_unit     = cur_speed_unit;
                fpl_copy_str(wleg.via, sizeof(wleg.via), "DCT");
                fpl_enrich_leg_from_node(&wleg, wpt);
                if (fpl_append_leg(fpl, &wleg, 1) == NULL) {
                    rc = NAVDB_ERR_NOMEM;
                    goto fail_cleanup;
                }
                last_lat        = wleg.lat;
                last_lon        = wleg.lon;
                enroute_started = 1;
                pending_dct     = 0;
                parsed          = 1;
            }
        }

        /* Case J: Geographic Coordinates (DDMMNDDDMMW, DDNDDDW, DD/DD, ARINC5) */
        if (!parsed) {
            double clat, clon;
            char cid[NAVDB_ID_MAX];
            if (fpl_parse_coord_token(base_tok, &clat, &clon, cid, sizeof(cid))) {
                navdb_fpl_leg cleg;
                navdb_node *grid;

                memset(&cleg, 0, sizeof(cleg));
                cleg.phase          = NAVDB_FPL_PHASE_OCEANIC;
                cleg.flags          = NAVDB_FPL_LEG_DIRECT | NAVDB_FPL_LEG_COORD |
                                      NAVDB_LEG_HAS_COORDS |
                                      (step_changed ? NAVDB_FPL_LEG_STEP_CHANGE : 0U);
                cleg.planned_alt_ft = cur_alt_ft;
                cleg.planned_speed  = cur_speed;
                cleg.speed_unit     = cur_speed_unit;
                fpl_copy_str(cleg.via, sizeof(cleg.via), "DCT");

                grid = navdb_int_find_nearest(cid, clat, clon, 1, NULL);
                if (grid != NULL &&
                    e6b_gcdist(clat, clon, grid->lat, grid->lon, NULL) < 10000.0) {
                    fpl_enrich_leg_from_node(&cleg, grid);
                } else {
                    cleg.lat   = clat;
                    cleg.lon   = clon;
                    cleg.kind  = NAVDB_KIND_FIX;
                    cleg.flags |= NAVDB_FPL_LEG_SYNTHETIC;
                    fpl_copy_str(cleg.id, sizeof(cleg.id), cid);
                    fpl_copy_str(cleg.name, sizeof(cleg.name), cid);
                }

                if (fpl_append_leg(fpl, &cleg, 1) == NULL) {
                    rc = NAVDB_ERR_NOMEM;
                    goto fail_cleanup;
                }
                fpl->flags     |= NAVDB_FPL_FLAG_HAS_OCEANIC;
                last_lat        = cleg.lat;
                last_lon        = cleg.lon;
                enroute_started = 1;
                pending_dct     = 0;
                parsed          = 1;
            }
        }

        /* Case K: Strict consistency rejection */
        if (!parsed) {
            rc = NAVDB_ERR_ROUTE_TOKEN;
            fpl_set_diag(out_diag, rc, i, tok,
                         "Token not found in loaded AIRAC database or invalid syntax");
            goto fail_cleanup;
        }
    }

    /* Optional approach when caller explicitly requested opts->dest_app without a STAR */
    if (!app_added && opts != NULL &&
        opts->dest_app != NULL && opts->dest_app[0] != '\0') {
        size_t built;
        if (dest_rwy[0] == '\0') {
            rc = NAVDB_ERR_ROUTE_PROC;
            fpl_set_diag(out_diag, rc, tok_cnt - 1, opts->dest_app,
                         "Destination runway required when specifying an approach");
            goto fail_cleanup;
        }
        built = navdb_app_build_route(
            dest_icao, dest_rwy, opts->dest_app,
            (opts->dest_app_trans != NULL && opts->dest_app_trans[0] != '\0')
                ? opts->dest_app_trans : NULL,
            proc_opts, proc_buf, FPL_MAX_PROC_LEGS);
        if (built == 0) {
            rc = NAVDB_ERR_ROUTE_PROC;
            fpl_set_diag(out_diag, rc, tok_cnt - 1, opts->dest_app,
                         "Requested destination approach not found in AIRAC");
            goto fail_cleanup;
        }
        if (built > FPL_MAX_PROC_LEGS) { built = FPL_MAX_PROC_LEGS; }
        rc = fpl_append_proc_legs(fpl, proc_buf, built,
                                  cur_alt_ft, cur_speed, cur_speed_unit,
                                  &last_lat, &last_lon);
        if (rc != NAVDB_OK) { goto fail_cleanup; }
        fpl_copy_upper_cstr(fpl->app_type, sizeof(fpl->app_type), opts->dest_app);
        if (opts->dest_app_trans != NULL) {
            fpl_copy_upper_cstr(fpl->app_trans, sizeof(fpl->app_trans),
                                opts->dest_app_trans);
        }
        fpl->flags |= NAVDB_FPL_FLAG_HAS_APP;
    }

    /* Append destination airport leg */
    memset(&apt_leg, 0, sizeof(apt_leg));
    apt_leg.phase          = NAVDB_FPL_PHASE_DEST;
    apt_leg.planned_alt_ft = (int)(E6B_M_TO_FT(fpl->dest_elev_m) + 0.5);
    fpl_copy_str(apt_leg.runway, sizeof(apt_leg.runway), dest_rwy);
    fpl_enrich_leg_from_node(&apt_leg, dest_node);
    if (fpl_append_leg(fpl, &apt_leg, 0) == NULL) {
        rc = NAVDB_ERR_NOMEM;
        goto fail_cleanup;
    }

    parray_kill(tokens, fpl_free_item_cb);
    parray_kill(seg_nodes, NULL);
    fpl_free(proc_buf);

    (void)navdb_fpl_recalc(fpl);
    fpl_dispatch_legs(fpl,
                      opts != NULL ? opts->on_leg_found : NULL,
                      opts != NULL ? opts->user_ctx : NULL);
    fpl_set_diag(out_diag, NAVDB_OK, 0, "", "Route validated against AIRAC");
    return NAVDB_OK;

fail_cleanup:
    parray_kill(tokens, fpl_free_item_cb);
    parray_kill(seg_nodes, NULL);
    fpl_free(proc_buf);
    navdb_fpl_clear(fpl);
    return rc;
}

int EXPORT navdb_fpl_validate_icao(const char *route_str,
                                   const navdb_fpl_parse_opts *opts,
                                   navdb_fpl_diag *out_diag)
{
    navdb_fpl *tmp;
    navdb_fpl_leg_cb saved_cb;
    void *saved_ctx;
    int rc;

    tmp = navdb_fpl_create();
    if (tmp == NULL) {
        fpl_set_diag(out_diag, NAVDB_ERR_NOMEM, 0, "", "Out of memory");
        return NAVDB_ERR_NOMEM;
    }
    /* Dry-run validation does not fire the global GUI leg hook unless caller passed opts->on_leg_found */
    saved_cb     = g_leg_cb;
    saved_ctx    = g_leg_cb_ctx;
    g_leg_cb     = NULL;
    g_leg_cb_ctx = NULL;
    rc = navdb_fpl_parse_icao(tmp, route_str, opts, out_diag);
    g_leg_cb     = saved_cb;
    g_leg_cb_ctx = saved_ctx;
    navdb_fpl_destroy(tmp);
    return rc;
}

/* =========================================================================
 * IFR TSP Auto-Router (dg_tsp_solve over navdb_get_graph())
 * ========================================================================= */

typedef struct fpl_gw_cand {
    navdb_node *node;
    double      score_nm;
    char        proc_id[NAVDB_PROC_ID_MAX];
    char        trans_id[NAVDB_ID_MAX];
    char        runway[NAVDB_RWY_ID_MAX];
} fpl_gw_cand;

static void fpl_gw_insert_sorted(fpl_gw_cand *cands,
                                 size_t *cand_cnt,
                                 size_t max_cands,
                                 const fpl_gw_cand *item)
{
    size_t i;
    size_t pos;

    if (item->node == NULL) {
        return;
    }
    /* Deduplicate by gateway node, keeping lower score */
    for (i = 0; i < *cand_cnt; i++) {
        if (cands[i].node == item->node) {
            if (item->score_nm < cands[i].score_nm) {
                /* Remove old entry and re-insert sorted */
                while (i + 1 < *cand_cnt) {
                    cands[i] = cands[i + 1];
                    i++;
                }
                (*cand_cnt)--;
                break;
            }
            return;
        }
    }

    pos = *cand_cnt;
    while (pos > 0 && item->score_nm < cands[pos - 1].score_nm) {
        pos--;
    }
    if (pos >= max_cands) {
        return;
    }
    if (*cand_cnt < max_cands) {
        (*cand_cnt)++;
    }
    for (i = *cand_cnt - 1; i > pos; i--) {
        cands[i] = cands[i - 1];
    }
    cands[pos] = *item;
}

static void fpl_find_nearest_graph_gateways(const navdb_node *apt,
                                            const navdb_node *target,
                                            int need_out_edges,
                                            fpl_gw_cand *cands,
                                            size_t *cand_cnt,
                                            size_t max_cands)
{
    digraph *g;
    void *v;
    double dlat_max;
    double dlon_max;
    double cos_lat;

    g = navdb_get_graph();
    if (g == NULL || apt == NULL || target == NULL) {
        return;
    }

    /* Fast 3-degree (~180 NM) bounding-box scan over airway-connected vertices */
    dlat_max = 3.5;
    cos_lat  = cos(apt->lat * E6B_RADIANS);
    if (cos_lat < 0.15) {
        cos_lat = 0.15;
    }
    dlon_max = dlat_max / cos_lat;

    for (v = dg_getfirst(g); v != NULL; v = dg_getnext(v)) {
        navdb_node *n = (navdb_node *)v;
        double d1, d2;
        fpl_gw_cand c;

        if (n->kind == NAVDB_KIND_APT || n->kind == NAVDB_KIND_AWY) {
            continue;
        }
        if (need_out_edges) {
            if (dg_out_degree(n) == 0) { continue; }
        } else {
            if (dg_in_degree(n) == 0) { continue; }
        }
        if (fabs(n->lat - apt->lat) > dlat_max) {
            continue;
        }
        if (fabs(n->lon - apt->lon) > dlon_max &&
            fabs(n->lon - apt->lon) < 360.0 - dlon_max) {
            continue;
        }

        d1 = e6b_gcdist(apt->lat, apt->lon, n->lat, n->lon, NULL);
        if (d1 < 0.0 || d1 > 350000.0) {
            continue;
        }
        d2 = e6b_gcdist(n->lat, n->lon, target->lat, target->lon, NULL);
        if (d2 < 0.0) {
            continue;
        }

        memset(&c, 0, sizeof(c));
        c.node     = n;
        c.score_nm = E6B_M_TO_NM(d1 + d2) + 5.0; /* Slight preference for published SID/STAR */
        fpl_gw_insert_sorted(cands, cand_cnt, max_cands, &c);
    }
}

static void fpl_collect_sid_gateways(const navdb_node *dep,
                                     const navdb_node *target,
                                     const char *dep_rwy,
                                     fpl_gw_cand *cands,
                                     size_t *cand_cnt,
                                     size_t max_cands)
{
    navdb_proc_info *sids;
    navdb_proc_trans *trans;
    navdb_proc_leg *legs;
    size_t sid_n;
    size_t i;
    size_t t;
    size_t tn;

    if (!navdb_sid_is_loaded()) {
        return;
    }
    sids  = (navdb_proc_info *)fpl_malloc(FPL_MAX_PROC_LIST * sizeof(navdb_proc_info));
    trans = (navdb_proc_trans *)fpl_malloc(FPL_MAX_TRANS_LIST * sizeof(navdb_proc_trans));
    legs  = (navdb_proc_leg *)fpl_malloc(FPL_MAX_PROC_LEGS * sizeof(navdb_proc_leg));
    if (sids == NULL || trans == NULL || legs == NULL) {
        fpl_free(sids);
        fpl_free(trans);
        fpl_free(legs);
        return;
    }

    sid_n = navdb_sid_list(dep->id, sids, FPL_MAX_PROC_LIST);
    if (sid_n > FPL_MAX_PROC_LIST) { sid_n = FPL_MAX_PROC_LIST; }

    for (i = 0; i < sid_n; i++) {
        char use_rwy[NAVDB_RWY_ID_MAX];

        if (dep_rwy != NULL && dep_rwy[0] != '\0') {
            if (!fpl_rwy_in_csv_list(sids[i].runways, dep_rwy)) {
                continue;
            }
            fpl_copy_str(use_rwy, sizeof(use_rwy), dep_rwy);
        } else {
            fpl_first_rwy_from_csv(sids[i].runways, use_rwy, sizeof(use_rwy));
        }

        tn = navdb_sid_list_transitions(dep->id, sids[i].name, trans, FPL_MAX_TRANS_LIST);
        if (tn > FPL_MAX_TRANS_LIST) { tn = FPL_MAX_TRANS_LIST; }

        /* Evaluate direct SID (t == tn) plus each enroute transition (0 .. tn - 1) */
        for (t = 0; t <= tn; t++) {
            const char *tr_id;
            size_t ln;
            size_t k;
            navdb_node *gw;

            tr_id = (t < tn) ? trans[t].id : NULL;
            ln = navdb_sid_build_route(
                dep->id, sids[i].name,
                use_rwy[0] ? use_rwy : NULL, tr_id,
                NAVDB_PROC_OPT_COORDS_ONLY | NAVDB_PROC_OPT_RESOLVE_NODES,
                legs, FPL_MAX_PROC_LEGS);
            if (ln == 0) { continue; }
            if (ln > FPL_MAX_PROC_LEGS) { ln = FPL_MAX_PROC_LEGS; }

            gw = NULL;
            if (legs[ln - 1].node != NULL && dg_out_degree(legs[ln - 1].node) > 0) {
                gw = legs[ln - 1].node;
            }
            (void)k;
            if (gw != NULL) {
                double d1 = e6b_gcdist(dep->lat, dep->lon, gw->lat, gw->lon, NULL);
                double d2 = e6b_gcdist(gw->lat, gw->lon, target->lat, target->lon, NULL);
                if (d1 >= 0.0 && d2 >= 0.0) {
                    fpl_gw_cand c;
                    memset(&c, 0, sizeof(c));
                    c.node     = gw;
                    c.score_nm = E6B_M_TO_NM(d1 + d2);
                    fpl_copy_str(c.proc_id, sizeof(c.proc_id), sids[i].name);
                    fpl_copy_str(c.trans_id, sizeof(c.trans_id), tr_id != NULL ? tr_id : "");
                    fpl_copy_str(c.runway, sizeof(c.runway), use_rwy);
                    fpl_gw_insert_sorted(cands, cand_cnt, max_cands, &c);
                }
            }
        }
    }

    fpl_free(sids);
    fpl_free(trans);
    fpl_free(legs);
}

static void fpl_collect_star_gateways(const navdb_node *src,
                                      const navdb_node *dest,
                                      const char *dest_rwy,
                                      fpl_gw_cand *cands,
                                      size_t *cand_cnt,
                                      size_t max_cands)
{
    navdb_proc_info *stars;
    navdb_proc_trans *trans;
    navdb_proc_leg *legs;
    size_t star_n;
    size_t i;
    size_t t;
    size_t tn;

    if (!navdb_star_is_loaded()) {
        return;
    }
    stars = (navdb_proc_info *)fpl_malloc(FPL_MAX_PROC_LIST * sizeof(navdb_proc_info));
    trans = (navdb_proc_trans *)fpl_malloc(FPL_MAX_TRANS_LIST * sizeof(navdb_proc_trans));
    legs  = (navdb_proc_leg *)fpl_malloc(FPL_MAX_PROC_LEGS * sizeof(navdb_proc_leg));
    if (stars == NULL || trans == NULL || legs == NULL) {
        fpl_free(stars);
        fpl_free(trans);
        fpl_free(legs);
        return;
    }

    star_n = navdb_star_list(dest->id, stars, FPL_MAX_PROC_LIST);
    if (star_n > FPL_MAX_PROC_LIST) { star_n = FPL_MAX_PROC_LIST; }

    for (i = 0; i < star_n; i++) {
        char use_rwy[NAVDB_RWY_ID_MAX];

        if (dest_rwy != NULL && dest_rwy[0] != '\0') {
            if (!fpl_rwy_in_csv_list(stars[i].runways, dest_rwy)) {
                continue;
            }
            fpl_copy_str(use_rwy, sizeof(use_rwy), dest_rwy);
        } else {
            fpl_first_rwy_from_csv(stars[i].runways, use_rwy, sizeof(use_rwy));
        }

        tn = navdb_star_list_transitions(dest->id, stars[i].name, trans, FPL_MAX_TRANS_LIST);
        if (tn > FPL_MAX_TRANS_LIST) { tn = FPL_MAX_TRANS_LIST; }

        for (t = 0; t <= tn; t++) {
            const char *tr_id;
            size_t ln;
            size_t k;
            navdb_node *gw;

            tr_id = (t < tn) ? trans[t].id : NULL;
            ln = navdb_star_build_route(
                dest->id, stars[i].name, tr_id,
                use_rwy[0] ? use_rwy : NULL,
                NAVDB_PROC_OPT_COORDS_ONLY | NAVDB_PROC_OPT_RESOLVE_NODES,
                legs, FPL_MAX_PROC_LEGS);
            if (ln == 0) { continue; }
            if (ln > FPL_MAX_PROC_LEGS) { ln = FPL_MAX_PROC_LEGS; }

            gw = NULL;
            if (legs[0].node != NULL && dg_in_degree(legs[0].node) > 0) {
                gw = legs[0].node;
            }
            (void)k;
            if (gw != NULL) {
                double d1 = e6b_gcdist(src->lat, src->lon, gw->lat, gw->lon, NULL);
                double d2 = e6b_gcdist(gw->lat, gw->lon, dest->lat, dest->lon, NULL);
                if (d1 >= 0.0 && d2 >= 0.0) {
                    fpl_gw_cand c;
                    memset(&c, 0, sizeof(c));
                    c.node     = gw;
                    c.score_nm = E6B_M_TO_NM(d1 + d2);
                    fpl_copy_str(c.proc_id, sizeof(c.proc_id), stars[i].name);
                    fpl_copy_str(c.trans_id, sizeof(c.trans_id), tr_id != NULL ? tr_id : "");
                    fpl_copy_str(c.runway, sizeof(c.runway), use_rwy);
                    fpl_gw_insert_sorted(cands, cand_cnt, max_cands, &c);
                }
            }
        }
    }

    fpl_free(stars);
    fpl_free(trans);
    fpl_free(legs);
}

static int fpl_app_priority(const char *type)
{
    if (fpl_strcasecmp(type, "ILS") == 0)  { return 100; }
    if (fpl_strcasecmp(type, "ILSZ") == 0) { return 95; }
    if (fpl_strcasecmp(type, "ILSY") == 0) { return 90; }
    if (fpl_strcasecmp(type, "ILSX") == 0) { return 85; }
    if (strncmp(type, "ILS", 3) == 0)      { return 80; }
    if (fpl_strcasecmp(type, "LOC") == 0)  { return 70; }
    if (fpl_strcasecmp(type, "RNVZ") == 0) { return 65; }
    if (fpl_strcasecmp(type, "RNV") == 0)  { return 60; }
    if (strncmp(type, "RNV", 3) == 0)      { return 55; }
    if (strncmp(type, "VOR", 3) == 0)      { return 40; }
    return 10;
}

static void fpl_pick_best_approach(const char *icao,
                                   char *io_rwy,
                                   size_t rwy_cap,
                                   const char *req_app,
                                   char *out_app,
                                   size_t app_cap)
{
    navdb_app_info apps[64];
    size_t n;
    size_t i;
    int best_score;
    size_t best_idx;

    out_app[0] = '\0';
    if (!navdb_app_is_loaded()) {
        return;
    }

    n = navdb_app_list(icao, io_rwy[0] ? io_rwy : NULL, apps, 64);
    if (n == 0 && io_rwy[0] != '\0') {
        /* Try matching runway prefix (e.g. "19" -> "19L"/"19R") */
        n = navdb_app_list(icao, NULL, apps, 64);
        if (n > 64) { n = 64; }
        best_score = -1;
        best_idx   = 0;
        for (i = 0; i < n; i++) {
            int sc;
            if (!fpl_rwy_matches_token(apps[i].runway, io_rwy)) {
                continue;
            }
            if (req_app != NULL && req_app[0] != '\0' &&
                fpl_strcasecmp(apps[i].type, req_app) != 0) {
                continue;
            }
            sc = fpl_app_priority(apps[i].type);
            if (sc > best_score) {
                best_score = sc;
                best_idx   = i;
            }
        }
        if (best_score >= 0) {
            fpl_copy_str(io_rwy, rwy_cap, apps[best_idx].runway);
            fpl_copy_str(out_app, app_cap, apps[best_idx].type);
        }
        return;
    }

    if (n > 64) { n = 64; }
    best_score = -1;
    best_idx   = 0;
    for (i = 0; i < n; i++) {
        int sc;
        if (req_app != NULL && req_app[0] != '\0' &&
            fpl_strcasecmp(apps[i].type, req_app) != 0) {
            continue;
        }
        sc = fpl_app_priority(apps[i].type);
        if (sc > best_score) {
            best_score = sc;
            best_idx   = i;
        }
    }
    if (best_score >= 0) {
        if (io_rwy[0] == '\0') {
            fpl_copy_str(io_rwy, rwy_cap, apps[best_idx].runway);
        }
        fpl_copy_str(out_app, app_cap, apps[best_idx].type);
    }
}

static int fpl_round_ifr_alt(int min_alt_ft, double mag_course_deg)
{
    int base;
    int eastbound;

    /* ICAO semicircular rule: East (000..179) odd thousands, West (180..359) even */
    base = ((min_alt_ft + 999) / 1000) * 1000;
    if (base < 3000) {
        base = 3000;
    }
    eastbound = (mag_course_deg >= 0.0 && mag_course_deg < 180.0) ? 1 : 0;
    if (eastbound && ((base / 1000) % 2 == 0)) {
        base += 1000;
    } else if (!eastbound && ((base / 1000) % 2 != 0)) {
        base += 1000;
    }
    return base;
}

int EXPORT navdb_fpl_autoroute(navdb_fpl *fpl,
                               const navdb_autoroute_opts *opts,
                               navdb_fpl_diag *out_diag)
{
    unsigned int flags;
    unsigned int proc_opts;
    navdb_node *dep_node;
    navdb_node *dest_node;
    navdb_airport dep_apt;
    navdb_airport dest_apt;
    navdb_node **via_nodes;
    void **stops;
    size_t stop_count;
    size_t i;
    fpl_gw_cand dep_cands[FPL_MAX_GW_CANDS];
    fpl_gw_cand arr_cands[FPL_MAX_GW_CANDS];
    size_t dep_cand_cnt;
    size_t arr_cand_cnt;
    size_t di, ai;
    int chosen_di;
    int chosen_ai;
    int solved_tsp;
    int used_dct_fallback;
    dg_tsp_result tsp;
    navdb_proc_leg *proc_buf;
    navdb_fpl_leg apt_leg;
    double last_lat;
    double last_lon;
    char chosen_dep_rwy[NAVDB_RWY_ID_MAX];
    char chosen_dest_rwy[NAVDB_RWY_ID_MAX];
    char chosen_app[NAVDB_PROC_TYPE_MAX];
    int cruise_alt_ft;
    int cruise_speed;
    char cruise_su;
    int rc;

    if (out_diag != NULL) {
        memset(out_diag, 0, sizeof(navdb_fpl_diag));
    }
    if (fpl == NULL || opts == NULL ||
        opts->dep_icao == NULL || opts->dep_icao[0] == '\0' ||
        opts->dest_icao == NULL || opts->dest_icao[0] == '\0') {
        fpl_set_diag(out_diag, NAVDB_ERR_INVALID, 0, "",
                     "Autoroute requires valid flight plan, dep_icao, and dest_icao");
        return NAVDB_ERR_INVALID;
    }

    navdb_fpl_clear(fpl);
    flags = (opts->flags != 0U) ? opts->flags : NAVDB_AUTO_OPT_DEFAULT;
    proc_opts = NAVDB_PROC_OPT_RESOLVE_NODES;
    if ((flags & NAVDB_AUTO_OPT_INCLUDE_MISSED) != 0U) {
        proc_opts |= NAVDB_PROC_OPT_INCLUDE_MISSED;
    }

    dep_node = navdb_apt_find_exact(opts->dep_icao);
    if (dep_node == NULL) {
        fpl_set_diag(out_diag, NAVDB_ERR_ROUTE_AIRPORT, 0, opts->dep_icao,
                     "Departure airport not found in loaded AIRAC database");
        return NAVDB_ERR_ROUTE_AIRPORT;
    }
    dest_node = navdb_apt_find_exact(opts->dest_icao);
    if (dest_node == NULL) {
        fpl_set_diag(out_diag, NAVDB_ERR_ROUTE_AIRPORT, 0, opts->dest_icao,
                     "Destination airport not found in loaded AIRAC database");
        return NAVDB_ERR_ROUTE_AIRPORT;
    }

    if (opts->dep_rwy != NULL && opts->dep_rwy[0] != '\0' &&
        !fpl_validate_airport_rwy(dep_node, opts->dep_rwy)) {
        fpl_set_diag(out_diag, NAVDB_ERR_ROUTE_AIRPORT, 0, opts->dep_rwy,
                     "Invalid departure runway");
        return NAVDB_ERR_ROUTE_AIRPORT;
    }
    if (opts->dest_rwy != NULL && opts->dest_rwy[0] != '\0' &&
        !fpl_validate_airport_rwy(dest_node, opts->dest_rwy)) {
        fpl_set_diag(out_diag, NAVDB_ERR_ROUTE_AIRPORT, 0, opts->dest_rwy,
                     "Invalid destination runway");
        return NAVDB_ERR_ROUTE_AIRPORT;
    }

    /* Resolve intermediate TSP via_fixes along the dep->dest corridor */
    via_nodes = NULL;
    if (opts->via_count > 0) {
        double mid_lat;
        double mid_lon;

        if (opts->via_fixes == NULL) {
            fpl_set_diag(out_diag, NAVDB_ERR_INVALID, 0, "", "via_fixes is NULL");
            return NAVDB_ERR_INVALID;
        }
        via_nodes = (navdb_node **)fpl_calloc(opts->via_count, sizeof(navdb_node *));
        if (via_nodes == NULL) {
            return NAVDB_ERR_NOMEM;
        }
        mid_lat = 0.5 * (dep_node->lat + dest_node->lat);
        mid_lon = 0.5 * (dep_node->lon + dest_node->lon);
        (void)e6b_midpoint(dep_node->lat, dep_node->lon,
                           dest_node->lat, dest_node->lon, &mid_lat, &mid_lon);

        for (i = 0; i < opts->via_count; i++) {
            via_nodes[i] = fpl_resolve_db_waypoint(opts->via_fixes[i], mid_lat, mid_lon);
            if (via_nodes[i] == NULL) {
                fpl_set_diag(out_diag, NAVDB_ERR_ROUTE_TOKEN, i, opts->via_fixes[i],
                             "Intermediate via fix not found in loaded AIRAC database");
                fpl_free(via_nodes);
                return NAVDB_ERR_ROUTE_TOKEN;
            }
        }
    }

    /* 1. Select departure SID / airway gateway candidates */
    if (opts->on_progress != NULL) {
        opts->on_progress("SID", opts->user_ctx);
    }
    dep_cand_cnt = 0;
    if ((flags & NAVDB_AUTO_OPT_USE_SID) != 0U) {
        fpl_collect_sid_gateways(
            dep_node,
            (opts->via_count > 0) ? via_nodes[0] : dest_node,
            opts->dep_rwy, dep_cands, &dep_cand_cnt, FPL_MAX_GW_CANDS);
    }
    fpl_find_nearest_graph_gateways(
        dep_node,
        (opts->via_count > 0) ? via_nodes[0] : dest_node,
        1, dep_cands, &dep_cand_cnt, FPL_MAX_GW_CANDS);

    /* 2. Select arrival STAR / airway gateway candidates */
    if (opts->on_progress != NULL) {
        opts->on_progress("STAR", opts->user_ctx);
    }
    arr_cand_cnt = 0;
    if ((flags & NAVDB_AUTO_OPT_USE_STAR) != 0U) {
        fpl_collect_star_gateways(
            (opts->via_count > 0) ? via_nodes[opts->via_count - 1] : dep_node,
            dest_node, opts->dest_rwy, arr_cands, &arr_cand_cnt, FPL_MAX_GW_CANDS);
    }
    fpl_find_nearest_graph_gateways(
        dest_node,
        (opts->via_count > 0) ? via_nodes[opts->via_count - 1] : dep_node,
        0, arr_cands, &arr_cand_cnt, FPL_MAX_GW_CANDS);

    /* 3. Solve enroute airway path via libdglib dg_tsp_solve() */
    if (opts->on_progress != NULL) {
        opts->on_progress("TSP", opts->user_ctx);
    }
    stop_count = opts->via_count + 2;
    stops      = (void **)fpl_calloc(stop_count, sizeof(void *));
    proc_buf   = (navdb_proc_leg *)fpl_malloc(FPL_MAX_PROC_LEGS * sizeof(navdb_proc_leg));
    if (stops == NULL || proc_buf == NULL) {
        fpl_free(via_nodes);
        fpl_free(stops);
        fpl_free(proc_buf);
        return NAVDB_ERR_NOMEM;
    }

    memset(&tsp, 0, sizeof(tsp));
    solved_tsp        = 0;
    used_dct_fallback = 0;
    chosen_di         = -1;
    chosen_ai         = -1;

    for (di = 0; di < dep_cand_cnt && !solved_tsp; di++) {
        for (ai = 0; ai < arr_cand_cnt && !solved_tsp; ai++) {
            int tsp_rc;

            if (dep_cands[di].node == arr_cands[ai].node && opts->via_count == 0) {
                chosen_di  = (int)di;
                chosen_ai  = (int)ai;
                solved_tsp = 1;
                break;
            }

            stops[0] = dep_cands[di].node;
            for (i = 0; i < opts->via_count; i++) {
                stops[i + 1] = via_nodes[i];
            }
            stops[stop_count - 1] = arr_cands[ai].node;

            dg_tsp_free(&tsp);
            tsp_rc = dg_tsp_solve(navdb_get_graph(), stops, stop_count,
                                  DG_TSP_OPEN_FIXED_END, &tsp);
            if (tsp_rc == DG_OK && tsp.route_vertex_count > 0) {
                chosen_di  = (int)di;
                chosen_ai  = (int)ai;
                solved_tsp = 1;
            }
        }
    }

    if (!solved_tsp) {
        if ((flags & NAVDB_AUTO_OPT_ALLOW_DCT_FALLBACK) != 0U) {
            used_dct_fallback = 1;
            if (dep_cand_cnt > 0) { chosen_di = 0; }
            if (arr_cand_cnt > 0) { chosen_ai = 0; }
        } else {
            dg_tsp_free(&tsp);
            fpl_free(via_nodes);
            fpl_free(stops);
            fpl_free(proc_buf);
            fpl_set_diag(out_diag, NAVDB_ERR_ROUTE_NO_PATH, 0, opts->dest_icao,
                         "No directed airway path connects departure and destination");
            return NAVDB_ERR_ROUTE_NO_PATH;
        }
    }

    /* 4. Assemble flight plan metadata & legs */
    if (opts->on_progress != NULL) {
        opts->on_progress("BUILD", opts->user_ctx);
    }

    chosen_dep_rwy[0]  = '\0';
    chosen_dest_rwy[0] = '\0';
    chosen_app[0]      = '\0';

    if (opts->dep_rwy != NULL && opts->dep_rwy[0] != '\0') {
        fpl_copy_upper_cstr(chosen_dep_rwy, sizeof(chosen_dep_rwy), opts->dep_rwy);
    } else if (chosen_di >= 0 && dep_cands[chosen_di].runway[0] != '\0') {
        fpl_copy_str(chosen_dep_rwy, sizeof(chosen_dep_rwy), dep_cands[chosen_di].runway);
    }

    if (opts->dest_rwy != NULL && opts->dest_rwy[0] != '\0') {
        fpl_copy_upper_cstr(chosen_dest_rwy, sizeof(chosen_dest_rwy), opts->dest_rwy);
    } else if (chosen_ai >= 0 && arr_cands[chosen_ai].runway[0] != '\0') {
        fpl_copy_str(chosen_dest_rwy, sizeof(chosen_dest_rwy), arr_cands[chosen_ai].runway);
    }

    if ((flags & NAVDB_AUTO_OPT_USE_APP) != 0U) {
        fpl_pick_best_approach(dest_node->id, chosen_dest_rwy,
                               sizeof(chosen_dest_rwy), opts->dest_app,
                               chosen_app, sizeof(chosen_app));
    }

    cruise_alt_ft = opts->cruise_alt_ft;
    cruise_speed  = opts->cruise_speed;
    cruise_su     = opts->cruise_speed_unit;
    if (cruise_speed > 0 && cruise_su == '\0') {
        cruise_su = 'N';
    }

    fpl->flags             = NAVDB_FPL_FLAG_IFR | NAVDB_FPL_FLAG_AUTOROUTED;
    fpl->cruise_alt_ft     = cruise_alt_ft;
    fpl->cruise_speed      = cruise_speed;
    fpl->cruise_speed_unit = cruise_su;
    fpl_copy_str(fpl->dep_icao, sizeof(fpl->dep_icao), dep_node->id);
    fpl_copy_str(fpl->dep_rwy, sizeof(fpl->dep_rwy), chosen_dep_rwy);
    fpl_copy_str(fpl->dest_icao, sizeof(fpl->dest_icao), dest_node->id);
    fpl_copy_str(fpl->dest_rwy, sizeof(fpl->dest_rwy), chosen_dest_rwy);

    memset(&dep_apt, 0, sizeof(dep_apt));
    if (navdb_apt_read_record(dep_node, &dep_apt) == NAVDB_OK) {
        fpl->dep_elev_m = E6B_FT_TO_M((double)dep_apt.elevation_ft);
        fpl_copy_str(fpl->dep_name, sizeof(fpl->dep_name), dep_apt.name);
    }
    memset(&dest_apt, 0, sizeof(dest_apt));
    if (navdb_apt_read_record(dest_node, &dest_apt) == NAVDB_OK) {
        fpl->dest_elev_m = E6B_FT_TO_M((double)dest_apt.elevation_ft);
        fpl_copy_str(fpl->dest_name, sizeof(fpl->dest_name), dest_apt.name);
    }

    /* 4a. Departure airport */
    memset(&apt_leg, 0, sizeof(apt_leg));
    apt_leg.phase          = NAVDB_FPL_PHASE_DEP;
    apt_leg.planned_alt_ft = (int)(E6B_M_TO_FT(fpl->dep_elev_m) + 0.5);
    fpl_copy_str(apt_leg.runway, sizeof(apt_leg.runway), chosen_dep_rwy);
    fpl_enrich_leg_from_node(&apt_leg, dep_node);
    if (fpl_append_leg(fpl, &apt_leg, 0) == NULL) {
        rc = NAVDB_ERR_NOMEM;
        goto auto_fail;
    }
    last_lat = dep_node->lat;
    last_lon = dep_node->lon;

    /* 4b. SID (+ Transition) */
    if (chosen_di >= 0 && dep_cands[chosen_di].proc_id[0] != '\0') {
        size_t built = navdb_sid_build_route(
            dep_node->id,
            dep_cands[chosen_di].proc_id,
            chosen_dep_rwy[0] ? chosen_dep_rwy : NULL,
            dep_cands[chosen_di].trans_id[0] ? dep_cands[chosen_di].trans_id : NULL,
            proc_opts, proc_buf, FPL_MAX_PROC_LEGS);
        if (built > 0) {
            if (built > FPL_MAX_PROC_LEGS) { built = FPL_MAX_PROC_LEGS; }
            rc = fpl_append_proc_legs(fpl, proc_buf, built,
                                      cruise_alt_ft, cruise_speed, cruise_su,
                                      &last_lat, &last_lon);
            if (rc != NAVDB_OK) { goto auto_fail; }
            fpl_copy_str(fpl->sid_id, sizeof(fpl->sid_id),
                         dep_cands[chosen_di].proc_id);
            fpl_copy_str(fpl->sid_trans, sizeof(fpl->sid_trans),
                         dep_cands[chosen_di].trans_id);
            fpl->flags |= NAVDB_FPL_FLAG_HAS_SID;
        }
    }

    /* 4c. Enroute legs (TSP expanded airway path, or DCT/oceanic fallback) */
    if (!used_dct_fallback && tsp.route_vertex_count > 0) {
        for (i = 0; i < tsp.route_vertex_count; i++) {
            navdb_node *vn = (navdb_node *)tsp.route_vertices[i];
            navdb_fpl_leg eleg;

            memset(&eleg, 0, sizeof(eleg));
            eleg.phase          = NAVDB_FPL_PHASE_ENROUTE;
            eleg.planned_alt_ft = cruise_alt_ft;
            eleg.planned_speed  = cruise_speed;
            eleg.speed_unit     = cruise_su;

            if (i > 0 && i - 1 < tsp.route_edge_count &&
                tsp.route_edges[i - 1] != NULL) {
                const navdb_awy_edge *ae =
                    (const navdb_awy_edge *)tsp.route_edges[i - 1];
                eleg.flags = NAVDB_FPL_LEG_AIRWAY;
                fpl_copy_str(eleg.via, sizeof(eleg.via), ae->awy_id);
            } else {
                eleg.flags = NAVDB_FPL_LEG_DIRECT;
                fpl_copy_str(eleg.via, sizeof(eleg.via), "DCT");
            }
            fpl_enrich_leg_from_node(&eleg, vn);
            if (fpl_append_leg(fpl, &eleg, 1) == NULL) {
                rc = NAVDB_ERR_NOMEM;
                goto auto_fail;
            }
            last_lat = eleg.lat;
            last_lon = eleg.lon;
        }
    } else if (!used_dct_fallback && chosen_di >= 0) {
        /* Single shared SID/STAR gateway vertex */
        navdb_fpl_leg eleg;
        memset(&eleg, 0, sizeof(eleg));
        eleg.phase          = NAVDB_FPL_PHASE_ENROUTE;
        eleg.flags          = NAVDB_FPL_LEG_DIRECT;
        eleg.planned_alt_ft = cruise_alt_ft;
        eleg.planned_speed  = cruise_speed;
        eleg.speed_unit     = cruise_su;
        fpl_copy_str(eleg.via, sizeof(eleg.via), "DCT");
        fpl_enrich_leg_from_node(&eleg, dep_cands[chosen_di].node);
        if (fpl_append_leg(fpl, &eleg, 1) == NULL) {
            rc = NAVDB_ERR_NOMEM;
            goto auto_fail;
        }
        last_lat = eleg.lat;
        last_lon = eleg.lon;
    } else {
        /* DCT fallback (with optional loaded oceanic track bridge if enabled) */
        int bridged_oceanic = 0;

        if ((flags & NAVDB_AUTO_OPT_USE_OCEANIC_TRACKS) != 0U &&
            navdb_track_count() > 0 && opts->via_count == 0) {
            const navdb_oceanic_track *best_trk = NULL;
            double best_score = 1.0e30;
            size_t ti;

            for (ti = 0; ti < navdb_track_count(); ti++) {
                const navdb_oceanic_track *t = navdb_track_at(ti);
                parray *wt = parray_init(NULL, PARRAY_DUP_ACCEPT);
                if (t != NULL && wt != NULL &&
                    fpl_split_tokens(t->route_str, wt) == NAVDB_OK &&
                    parray_count(wt) >= 2) {
                    const fpl_tok_slice *s0 = (const fpl_tok_slice *)parray_get(wt, 0);
                    const fpl_tok_slice *s1 = (const fpl_tok_slice *)parray_get(
                        wt, parray_count(wt) - 1);
                    navdb_node *n0 = fpl_resolve_db_waypoint(s0->text, dep_node->lat, dep_node->lon);
                    navdb_node *n1 = fpl_resolve_db_waypoint(s1->text, dest_node->lat, dest_node->lon);
                    if (n0 != NULL && n1 != NULL) {
                        double d_dep = e6b_gcdist(dep_node->lat, dep_node->lon, n0->lat, n0->lon, NULL);
                        double d_dst = e6b_gcdist(n1->lat, n1->lon, dest_node->lat, dest_node->lon, NULL);
                        double d_dir = e6b_gcdist(dep_node->lat, dep_node->lon, dest_node->lat, dest_node->lon, NULL);
                        if (d_dep >= 0.0 && d_dst >= 0.0 && d_dir > 0.0 &&
                            (d_dep + d_dst) < d_dir * 1.15 &&
                            (d_dep + d_dst) < best_score) {
                            best_score = d_dep + d_dst;
                            best_trk   = t;
                        }
                    }
                }
                if (wt != NULL) { parray_kill(wt, fpl_free_item_cb); }
            }

            if (best_trk != NULL) {
                int dummy_consumed = 0;
                if (fpl_expand_oceanic_track(fpl, best_trk, NULL, NULL,
                                             &dummy_consumed, cruise_alt_ft,
                                             cruise_speed, cruise_su,
                                             &last_lat, &last_lon) == NAVDB_OK) {
                    bridged_oceanic = 1;
                }
            }
        }

        if (!bridged_oceanic && via_nodes != NULL) {
            for (i = 0; i < opts->via_count; i++) {
                navdb_fpl_leg dleg;
                memset(&dleg, 0, sizeof(dleg));
                dleg.phase          = NAVDB_FPL_PHASE_ENROUTE;
                dleg.flags          = NAVDB_FPL_LEG_DIRECT;
                dleg.planned_alt_ft = cruise_alt_ft;
                dleg.planned_speed  = cruise_speed;
                dleg.speed_unit     = cruise_su;
                fpl_copy_str(dleg.via, sizeof(dleg.via), "DCT");
                fpl_enrich_leg_from_node(&dleg, via_nodes[i]);
                if (fpl_append_leg(fpl, &dleg, 1) == NULL) {
                    rc = NAVDB_ERR_NOMEM;
                    goto auto_fail;
                }
                last_lat = dleg.lat;
                last_lon = dleg.lon;
            }
        }
    }

    /* 4d. Arrival chain (Transition -> STAR -> Auto/Explicit Approach) */
    if ((chosen_ai >= 0 && arr_cands[chosen_ai].proc_id[0] != '\0') ||
        chosen_app[0] != '\0') {
        const char *st_id = (chosen_ai >= 0 && arr_cands[chosen_ai].proc_id[0] != '\0')
                                ? arr_cands[chosen_ai].proc_id : NULL;
        const char *st_tr = (chosen_ai >= 0 && arr_cands[chosen_ai].trans_id[0] != '\0')
                                ? arr_cands[chosen_ai].trans_id : NULL;
        size_t built = navdb_arrival_build_route(
            dest_node->id, st_id, st_tr,
            chosen_dest_rwy[0] ? chosen_dest_rwy : NULL,
            chosen_app[0] ? chosen_app : NULL,
            NULL, proc_opts, proc_buf, FPL_MAX_PROC_LEGS);
        if (built > 0) {
            size_t k;
            if (built > FPL_MAX_PROC_LEGS) { built = FPL_MAX_PROC_LEGS; }
            rc = fpl_append_proc_legs(fpl, proc_buf, built,
                                      cruise_alt_ft, cruise_speed, cruise_su,
                                      &last_lat, &last_lon);
            if (rc != NAVDB_OK) { goto auto_fail; }
            if (st_id != NULL) {
                fpl_copy_str(fpl->star_id, sizeof(fpl->star_id), st_id);
                fpl_copy_str(fpl->star_trans, sizeof(fpl->star_trans),
                             st_tr != NULL ? st_tr : "");
                fpl->flags |= NAVDB_FPL_FLAG_HAS_STAR;
            }
            if (chosen_app[0] != '\0') {
                fpl_copy_str(fpl->app_type, sizeof(fpl->app_type), chosen_app);
                fpl->flags |= NAVDB_FPL_FLAG_HAS_APP;
                for (k = 0; k < built; k++) {
                    if (proc_buf[k].segment == NAVDB_PROC_SEG_APP_TRANS &&
                        proc_buf[k].trans_id[0] != '\0') {
                        fpl_copy_str(fpl->app_trans, sizeof(fpl->app_trans),
                                     proc_buf[k].trans_id);
                        break;
                    }
                }
            }
        }
    }

    /* 4e. Destination airport */
    memset(&apt_leg, 0, sizeof(apt_leg));
    apt_leg.phase          = NAVDB_FPL_PHASE_DEST;
    apt_leg.planned_alt_ft = (int)(E6B_M_TO_FT(fpl->dest_elev_m) + 0.5);
    fpl_copy_str(apt_leg.runway, sizeof(apt_leg.runway), chosen_dest_rwy);
    fpl_enrich_leg_from_node(&apt_leg, dest_node);
    if (fpl_append_leg(fpl, &apt_leg, 0) == NULL) {
        rc = NAVDB_ERR_NOMEM;
        goto auto_fail;
    }

    /* 4f. Optional alternate airport */
    if (opts->altn_icao != NULL && opts->altn_icao[0] != '\0') {
        rc = navdb_fpl_add_alternate(fpl, opts->altn_icao);
        if (rc != NAVDB_OK) {
            fpl_set_diag(out_diag, rc, 0, opts->altn_icao,
                         "Alternate airport not found in loaded AIRAC database");
            goto auto_fail;
        }
    }

    /* 5. Geometry, WMM2025 magvar & MSA recalculation + MSA clearance enforcement */
    (void)navdb_fpl_recalc(fpl);

    if ((flags & NAVDB_AUTO_OPT_RESPECT_MSA) != 0U) {
        int needed = fpl->max_msa_ft;
        if (needed > 0 && (fpl->cruise_alt_ft == 0 || fpl->cruise_alt_ft < needed)) {
            double overall_brg = 0.0;
            double mv_rad;
            double mag_crs;
            int safe_alt;
            size_t ln;

            (void)e6b_gcdist(dep_node->lat, dep_node->lon,
                             dest_node->lat, dest_node->lon, &overall_brg);
            mv_rad  = e6b_get_magvar_now(dep_node->lat, dep_node->lon,
                                         E6B_FT_TO_M((double)needed), E6B_WMM_AUTO);
            mag_crs = fpl_norm360(overall_brg +
                                  ((mv_rad > E6B_INVALID_ANGLE * 0.5)
                                       ? (mv_rad * E6B_DEGREES) : 0.0));
            safe_alt = fpl_round_ifr_alt(needed, mag_crs);
            fpl->cruise_alt_ft = safe_alt;

            ln = parray_count(fpl->legs);
            for (i = 0; i < ln; i++) {
                navdb_fpl_leg *lg = (navdb_fpl_leg *)parray_get(fpl->legs, i);
                if (lg != NULL &&
                    (lg->phase == NAVDB_FPL_PHASE_ENROUTE ||
                     lg->phase == NAVDB_FPL_PHASE_OCEANIC ||
                     ((lg->phase == NAVDB_FPL_PHASE_SID ||
                       lg->phase == NAVDB_FPL_PHASE_SID_TRANS ||
                       lg->phase == NAVDB_FPL_PHASE_STAR ||
                       lg->phase == NAVDB_FPL_PHASE_STAR_TRANS) &&
                      lg->alt_constraint_ft == 0))) {
                    if (lg->planned_alt_ft < safe_alt) {
                        lg->planned_alt_ft = safe_alt;
                    }
                }
            }
            (void)navdb_fpl_recalc(fpl);
        }
    }

    dg_tsp_free(&tsp);
    fpl_free(via_nodes);
    fpl_free(stops);
    fpl_free(proc_buf);

    fpl_dispatch_legs(fpl, opts->on_leg_found, opts->user_ctx);
    fpl_set_diag(out_diag, NAVDB_OK, 0, "", "Auto-route completed");
    return NAVDB_OK;

auto_fail:
    dg_tsp_free(&tsp);
    fpl_free(via_nodes);
    fpl_free(stops);
    fpl_free(proc_buf);
    navdb_fpl_clear(fpl);
    return rc;
}

/* =========================================================================
 * Module Shutdown
 * ========================================================================= */

void EXPORT navdb_fpl_shutdown(void)
{
    if (g_rx_wpt_fl != NULL)   { dg_regfree(g_rx_wpt_fl);   g_rx_wpt_fl   = NULL; }
    if (g_rx_fl_only != NULL)  { dg_regfree(g_rx_fl_only);  g_rx_fl_only  = NULL; }
    if (g_rx_apt_rwy != NULL)  { dg_regfree(g_rx_apt_rwy);  g_rx_apt_rwy  = NULL; }
    if (g_rx_ddmm_ll != NULL)  { dg_regfree(g_rx_ddmm_ll);  g_rx_ddmm_ll  = NULL; }
    if (g_rx_dd_ll != NULL)    { dg_regfree(g_rx_dd_ll);    g_rx_dd_ll    = NULL; }
    if (g_rx_slash_ll != NULL) { dg_regfree(g_rx_slash_ll); g_rx_slash_ll = NULL; }
    if (g_rx_arinc5 != NULL)   { dg_regfree(g_rx_arinc5);   g_rx_arinc5   = NULL; }
    if (g_rx_nat != NULL)      { dg_regfree(g_rx_nat);      g_rx_nat      = NULL; }
    if (g_rx_pacot != NULL)    { dg_regfree(g_rx_pacot);    g_rx_pacot    = NULL; }
    g_rx_ready = 0;

    if (g_tracks != NULL) {
        parray_kill(g_tracks, fpl_free_item_cb);
        g_tracks = NULL;
    }
    g_leg_cb     = NULL;
    g_leg_cb_ctx = NULL;
}
