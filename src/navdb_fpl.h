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
 * @file navdb_fpl.h
 * @brief Flight plan container, strict AIRAC-validated ICAO route tokenizer
 *        (@c dg_regexp), NAT/PACOT oceanic track scraper & parser (WinINet on
 *        Windows NT, libcurl on POSIX), and IFR TSP auto-router
 *        (@c dg_tsp_solve).
 *
 * ### Key Features
 * - **Flight Plan & Legs (::navdb_fpl, ::navdb_fpl_leg, ::navdb_fpl_alt)**:
 *   Stores ordered route legs with coordinates, elevation in **metres MSL**,
 *   AIRAC ICAO region code (e.g. `"PAC"`, `"EEU"`, `"MES"`, `"USA"`),
 *   great-circle distances, cumulative distance, true & magnetic tracks,
 *   WMM2025 magnetic variation, conservative per-leg MSA clearance, multiple
 *   alternate airports, direct ::navdb_node pointers, and opaque GUI
 *   @c user_data pointers.
 * - **Strict AIRAC-Validated ICAO Route Tokenizer**:
 *   Uses @c libdglib @c dg_reg* regular expressions to parse airports (with
 *   optional runway hints `ICAO/RWY`), speed/level groups (`N0450F350`,
 *   `M082F370`, `FIX/N0450F350`), `DCT`, `SID.TRANS` / `SID TRANS`,
 *   `TRANS.STAR` / `TRANS STAR`, optional approaches, published airways
 *   verified against @c awys.txt branches and direction restrictions, VOR /
 *   NDB / INT fixes, geographic coordinate tokens (`DDMMNDDDMMW`, `DDNDDDW`,
 *   `DD/DD`, `DDMM/DD`, ARINC 5-char), and active NAT / PACOT tracks.
 *   Any inconsistency with the loaded AIRAC database fails cleanly with a
 *   specific negative ::NAVDB_ERR_ROUTE_* error code and diagnostic details
 *   while leaving the flight plan empty.
 * - **NAT & PACOT Scraping & Parsing**:
 *   Retrieves live oceanic track bulletins via **WinINet** (`wininet.dll`) on
 *   Windows NT and **libcurl** (when compiled with `-DNAVDB_HAVE_CURL=1`) on
 *   POSIX. Parses FAA NMS NAT text/HTML, FlightPlanDatabase JSON, and FAA /
 *   KZAK / RJJJ PACOTS TDM `(TDM TRK ...)` messages.
 * - **IFR Auto-Router (::navdb_fpl_autoroute)**:
 *   Connects departure and destination airports (plus optional intermediate
 *   `via_fixes`) by selecting aligned SID/STAR airway gateways, solving the
 *   enroute path with @c dg_tsp_solve() on navdb_get_graph(), stitching
 *   `Dep -> SID/Trans -> Airways -> Trans/STAR/App -> Dest`, evaluating WMM2025
 *   magvar and MSA clearance, and optionally adjusting cruise altitude above
 *   the route's maximum MSA.
 */

#ifndef NAVDB_FPL_H
#define NAVDB_FPL_H

#include "libnavdb.h"

/**
 * @defgroup navdb_fpl_errors Flight Plan & Route Validation Error Codes
 * @{
 */
#define NAVDB_ERR_ROUTE_EMPTY   (-10) /**< Empty route string or fewer than 2 tokens. */
#define NAVDB_ERR_ROUTE_AIRPORT (-11) /**< Unknown departure/destination airport or invalid runway. */
#define NAVDB_ERR_ROUTE_TOKEN   (-12) /**< Unrecognized waypoint, coordinate, or syntax token. */
#define NAVDB_ERR_ROUTE_AIRWAY  (-13) /**< Airway disconnected, wrong direction, or missing entry/exit fix. */
#define NAVDB_ERR_ROUTE_PROC    (-14) /**< Invalid SID, STAR, transition, or approach for airport. */
#define NAVDB_ERR_ROUTE_TRACK   (-15) /**< Referenced NAT/PACOT track missing or incompatible. */
#define NAVDB_ERR_ROUTE_NO_PATH (-16) /**< Auto-router could not find a directed path between stops. */
#define NAVDB_ERR_ROUTE_NET     (-17) /**< Network HTTP fetch failed or HTTP client unavailable. */
/** @} */

/**
 * @defgroup navdb_fpl_limits Flight Plan Buffer Sizes & Default Track URLs
 * @{
 */
#define NAVDB_TRACK_ID_MAX      16  /**< Max oceanic track ID buffer (e.g. "NATA", "PACOT1"). */
#define NAVDB_TRACK_TMI_MAX     16  /**< Max Track Message Identifier buffer (e.g. "122"). */
#define NAVDB_TRACK_ROUTE_MAX   256 /**< Max space-separated waypoint string on an oceanic track. */
#define NAVDB_DIAG_TOKEN_MAX    32  /**< Max offending token buffer in ::navdb_fpl_diag. */
#define NAVDB_DIAG_MSG_MAX      128 /**< Max human-readable error message in ::navdb_fpl_diag. */

/** @brief Official unauthenticated FAA NOTAM Management Service (NMS) NAT JSON feed. */
#define NAVDB_NAT_DEFAULT_URL   "https://nms.aim.faa.gov/datanat/nat.json"

/** @brief Public unauthenticated JSON NAT tracks feed URL (FlightPlanDatabase). */
#define NAVDB_NAT_JSON_URL      "https://api.flightplandatabase.com/nav/NATS"
/** @} */

/**
 * @defgroup navdb_fpl_phases Flight Plan Leg Phase Constants
 * @{
 */
#define NAVDB_FPL_PHASE_DEP         1U  /**< Departure airport. */
#define NAVDB_FPL_PHASE_SID         2U  /**< Standard Instrument Departure (SID). */
#define NAVDB_FPL_PHASE_SID_TRANS   3U  /**< SID enroute transition. */
#define NAVDB_FPL_PHASE_ENROUTE     4U  /**< Enroute airway or direct fix. */
#define NAVDB_FPL_PHASE_OCEANIC     5U  /**< Oceanic NAT / PACOT / coordinate waypoint. */
#define NAVDB_FPL_PHASE_STAR_TRANS  6U  /**< STAR enroute transition. */
#define NAVDB_FPL_PHASE_STAR        7U  /**< Standard Terminal Arrival Route (STAR). */
#define NAVDB_FPL_PHASE_APP_TRANS   8U  /**< Approach transition / IAF via. */
#define NAVDB_FPL_PHASE_APP_FINAL   9U  /**< Final approach segment (up to MAP). */
#define NAVDB_FPL_PHASE_APP_MISSED  10U /**< Missed approach segment (after MAP). */
#define NAVDB_FPL_PHASE_DEST        11U /**< Destination airport. */
/** @} */

/**
 * @defgroup navdb_fpl_leg_flags Flight Plan Leg Bitmask Flags
 * Extends ::NAVDB_LEG_* (bits 0..9) from @c navdb_proc.h without overlap.
 * @{
 */
#define NAVDB_FPL_LEG_DIRECT        (1U << 10) /**< Reached via direct (DCT) routing. */
#define NAVDB_FPL_LEG_AIRWAY        (1U << 11) /**< Reached along a published ATS airway. */
#define NAVDB_FPL_LEG_OCEANIC       (1U << 12) /**< Part of a NAT or PACOT oceanic track. */
#define NAVDB_FPL_LEG_COORD         (1U << 13) /**< Explicit geographic coordinate fix. */
#define NAVDB_FPL_LEG_STEP_CHANGE   (1U << 14) /**< Speed or altitude step change at this leg. */
#define NAVDB_FPL_LEG_MSA_CONFLICT  (1U << 15) /**< Planned altitude is below leg @c msa_ft. */
#define NAVDB_FPL_LEG_SYNTHETIC     (1U << 16) /**< Leg has no backing ::navdb_node vertex. */
/** @} */

/**
 * @defgroup navdb_fpl_flags Flight Plan Level Metadata Flags
 * @{
 */
#define NAVDB_FPL_FLAG_IFR          (1U << 0) /**< IFR flight plan. */
#define NAVDB_FPL_FLAG_AUTOROUTED   (1U << 1) /**< Generated by navdb_fpl_autoroute(). */
#define NAVDB_FPL_FLAG_HAS_SID      (1U << 2) /**< Plan includes a SID. */
#define NAVDB_FPL_FLAG_HAS_STAR     (1U << 3) /**< Plan includes a STAR. */
#define NAVDB_FPL_FLAG_HAS_APP      (1U << 4) /**< Plan includes an instrument approach. */
#define NAVDB_FPL_FLAG_HAS_OCEANIC  (1U << 5) /**< Plan traverses a NAT/PACOT track or oceanic coords. */
#define NAVDB_FPL_FLAG_MSA_WARNING  (1U << 6) /**< One or more legs have planned_alt_ft < msa_ft. */
/** @} */

/**
 * @defgroup navdb_fpl_parse_flags ICAO Route Parser Option Flags
 * @{
 */
#define NAVDB_FPL_OPT_DEFAULT         0U        /**< Strict AIRAC validation with directed airway check. */
#define NAVDB_FPL_OPT_FETCH_NAT       (1U << 0) /**< Fetch live NAT tracks via WinINet/libcurl before parsing. */
#define NAVDB_FPL_OPT_FETCH_PACOT     (1U << 1) /**< Fetch live PACOT tracks via WinINet/libcurl before parsing. */
#define NAVDB_FPL_OPT_INCLUDE_MISSED  (1U << 2) /**< Include missed approach legs when an approach is attached. */
#define NAVDB_FPL_OPT_IGNORE_AWY_DIR  (1U << 3) /**< Allow traversing one-way F/B airway segments in reverse. */
/** @} */

/**
 * @defgroup navdb_auto_flags Auto-Router Option Flags
 * @{
 */
#define NAVDB_AUTO_OPT_USE_SID            (1U << 0) /**< Automatically select and attach departure SID/transition. */
#define NAVDB_AUTO_OPT_USE_STAR           (1U << 1) /**< Automatically select and attach arrival transition/STAR. */
#define NAVDB_AUTO_OPT_USE_APP            (1U << 2) /**< Automatically attach a matching runway approach (prefers ILS). */
#define NAVDB_AUTO_OPT_RESPECT_MSA        (1U << 3) /**< Raise cruise altitude above @c max_msa_ft if needed. */
#define NAVDB_AUTO_OPT_ALLOW_DCT_FALLBACK (1U << 4) /**< Fall back to direct (DCT) routing if airway graph is disconnected. */
#define NAVDB_AUTO_OPT_USE_OCEANIC_TRACKS (1U << 5) /**< Bridge disconnected oceanic legs via active NAT/PACOT tracks. */
#define NAVDB_AUTO_OPT_INCLUDE_MISSED     (1U << 6) /**< Include missed approach legs after MAP. */
/** @brief Default IFR auto-router flags (SID, STAR, approach, MSA clearance, and DCT fallback). */
#define NAVDB_AUTO_OPT_DEFAULT \
    (NAVDB_AUTO_OPT_USE_SID | NAVDB_AUTO_OPT_USE_STAR | NAVDB_AUTO_OPT_USE_APP | \
     NAVDB_AUTO_OPT_RESPECT_MSA | NAVDB_AUTO_OPT_ALLOW_DCT_FALLBACK)
/** @} */

/**
 * @struct navdb_fpl_leg
 * @brief Single waypoint / leg inside a ::navdb_fpl flight plan.
 *
 * Fields are ordered largest-alignment-first with zero internal padding across
 * 32-bit and 64-bit C, C++, and Delphi/FPC targets.
 */
typedef struct navdb_fpl_leg {
    double       lat;                          /**< Latitude in decimal degrees (-90..+90). */
    double       lon;                          /**< Longitude in decimal degrees (-180..+180). */
    double       elevation_m;                  /**< Station / airfield elevation in metres MSL. */
    double       dist_nm;                      /**< Great-circle distance from previous leg in NM. */
    double       cum_dist_nm;                  /**< Cumulative great-circle distance from departure in NM. */
    double       true_track;                   /**< Initial true track from previous leg in degrees [0..360). */
    double       mag_track;                    /**< Initial magnetic track from previous leg in degrees [0..360). */
    double       mag_var;                      /**< WMM2025 magnetic variation in degrees (West +, East -). */
    double       freq;                         /**< Station frequency (MHz for VOR/ILS, kHz for NDB, 0.0 if none). */
    navdb_node  *node;                         /**< Backing ::digraph vertex in navdb_get_graph(), or NULL. */
    void        *user_data;                    /**< Opaque GUI caller pointer (preserved across recalc). */
    int          planned_alt_ft;               /**< Planned altitude / flight level in feet MSL (0 if unset). */
    int          alt_constraint_ft;            /**< Procedure altitude restriction in feet MSL (0 if none). */
    int          msa_ft;                       /**< Conservative MSA along this leg in feet MSL (0 if none). */
    int          planned_speed;                /**< Planned speed (kts for 'N', km/h for 'K', Mach*100 for 'M'). */
    unsigned int kind;                         /**< ::navdb_kind category (APT/VOR/NDB/INT/FIX). */
    unsigned int phase;                        /**< ::NAVDB_FPL_PHASE_* phase identifier. */
    unsigned int flags;                        /**< Bitmask of ::NAVDB_LEG_* and ::NAVDB_FPL_LEG_* flags. */
    unsigned int seq;                          /**< Zero-based sequential leg index. */
    char         speed_unit;                   /**< Speed unit code: 'N', 'M', 'K', or '\0'. */
    char         reserved[3];                  /**< Explicit zeroed alignment padding. */
    char         id[NAVDB_ID_MAX];             /**< Uppercase waypoint / airport ICAO identifier. */
    char         region[NAVDB_REGION_MAX];     /**< AIRAC ICAO region code (e.g. "PAC", "EEU", "MES", "USA"). */
    char         via[NAVDB_PROC_ID_MAX];       /**< Segment label ("DCT", airway "A1", SID, STAR, "NATA", etc.). */
    char         trans_id[NAVDB_ID_MAX];       /**< Procedure transition ID, or "". */
    char         runway[NAVDB_RWY_ID_MAX];     /**< Associated runway designator, or "". */
    char         instr[NAVDB_PROC_INSTR_MAX];  /**< Procedure leg instruction (e.g. "/H071/UA"), or "". */
    char         name[NAVDB_NAME_MAX];         /**< Station or airport name. */
} navdb_fpl_leg;

/**
 * @struct navdb_fpl_alt
 * @brief Alternate airport entry owned by ::navdb_fpl::alternates.
 */
typedef struct navdb_fpl_alt {
    double      lat;                    /**< Alternate airport latitude in decimal degrees. */
    double      lon;                    /**< Alternate airport longitude in decimal degrees. */
    double      elevation_m;            /**< Alternate airfield elevation in metres MSL. */
    double      dist_from_dest_nm;      /**< Great-circle distance from destination airport in NM. */
    navdb_node *node;                   /**< Resolved ::NAVDB_KIND_APT vertex in navdb_get_graph(). */
    char        icao[NAVDB_ID_MAX];     /**< Uppercase alternate airport ICAO code. */
    char        name[NAVDB_NAME_MAX];   /**< Alternate airport name. */
} navdb_fpl_alt;

/**
 * @struct navdb_fpl
 * @brief Complete flight plan holding ordered legs, multiple alternate
 *        airports, procedure metadata, distance totals, and MSA summary.
 */
typedef struct navdb_fpl {
    double       total_dist_nm;                 /**< Total route distance in NM. */
    double       dep_elev_m;                    /**< Departure airfield elevation in metres MSL. */
    double       dest_elev_m;                   /**< Destination airfield elevation in metres MSL. */
    parray      *legs;                          /**< Owned ::parray of ::navdb_fpl_leg* items. */
    parray      *alternates;                    /**< Owned ::parray of ::navdb_fpl_alt* items. */
    int          cruise_alt_ft;                 /**< Planned cruise altitude in feet MSL (0 if unset). */
    int          cruise_speed;                  /**< Planned cruise speed (kts, km/h, or Mach*100). */
    int          max_msa_ft;                    /**< Maximum MSA encountered across all legs in feet MSL. */
    unsigned int flags;                         /**< Bitmask of ::NAVDB_FPL_FLAG_* flags. */
    char         cruise_speed_unit;             /**< Cruise speed unit: 'N', 'M', 'K', or '\0'. */
    char         reserved[3];                   /**< Explicit zeroed alignment padding. */
    char         dep_icao[NAVDB_ID_MAX];        /**< Departure airport ICAO code. */
    char         dep_rwy[NAVDB_RWY_ID_MAX];     /**< Departure runway designator, or "". */
    char         sid_id[NAVDB_PROC_ID_MAX];     /**< Selected SID identifier, or "". */
    char         sid_trans[NAVDB_ID_MAX];       /**< Selected SID enroute transition, or "". */
    char         dest_icao[NAVDB_ID_MAX];       /**< Destination airport ICAO code. */
    char         dest_rwy[NAVDB_RWY_ID_MAX];    /**< Destination runway designator, or "". */
    char         star_id[NAVDB_PROC_ID_MAX];    /**< Selected STAR identifier, or "". */
    char         star_trans[NAVDB_ID_MAX];      /**< Selected STAR enroute transition, or "". */
    char         app_type[NAVDB_PROC_TYPE_MAX]; /**< Selected approach type (e.g. "ILS"), or "". */
    char         app_trans[NAVDB_ID_MAX];       /**< Selected approach transition / IAF, or "". */
    char         altn_icao[NAVDB_ID_MAX];       /**< Primary alternate ICAO (mirrors alternates[0]), or "". */
    char         dep_name[NAVDB_NAME_MAX];      /**< Departure airport name. */
    char         dest_name[NAVDB_NAME_MAX];     /**< Destination airport name. */
} navdb_fpl;

/**
 * @struct navdb_fpl_diag
 * @brief Diagnostic details populated by navdb_fpl_parse_icao(),
 *        navdb_fpl_validate_icao(), and navdb_fpl_autoroute().
 */
typedef struct navdb_fpl_diag {
    size_t token_index;                    /**< Zero-based index of the offending route token. */
    int    error_code;                     /**< ::NAVDB_OK (0) or negative ::NAVDB_ERR_ROUTE_* code. */
    char   bad_token[NAVDB_DIAG_TOKEN_MAX]; /**< Copy of the offending token (or ""). */
    char   message[NAVDB_DIAG_MSG_MAX];     /**< Human-readable diagnostic explanation. */
} navdb_fpl_diag;

/**
 * @brief Optional progress callback invoked for each token parsed by
 *        navdb_fpl_parse_icao().
 *
 * @param token       Uppercase token currently being processed.
 * @param token_index Zero-based token index in the ICAO route string.
 * @param user_ctx    Opaque caller context pointer.
 */
typedef void (*navdb_fpl_token_cb)(const char *token,
                                   size_t token_index,
                                   void *user_ctx);

/**
 * @brief Optional status callback invoked during navdb_fpl_autoroute().
 *
 * @param stage    Human-readable stage label (e.g. "SID", "TSP", "STAR").
 * @param user_ctx Opaque caller context pointer.
 */
typedef void (*navdb_fpl_progress_cb)(const char *stage, void *user_ctx);

/**
 * @brief Optional callback invoked for each finalized ::navdb_fpl_leg after
 *        navdb_fpl_parse_icao() or navdb_fpl_autoroute() finishes strict AIRAC
 *        validation and navdb_fpl_recalc().
 *
 * Never invoked when route parsing or auto-routing fails. Every @p leg arrives
 * with final distance, track, WMM2025 magvar, MSA, elevation, region, and
 * @c node populated, and is mutable so GUI applications can bind
 * @c leg->user_data directly inside the callback.
 *
 * @param leg       Mutable pointer to the finalized ::navdb_fpl_leg.
 * @param leg_index Zero-based leg index in the flight plan.
 * @param user_ctx  Opaque caller context pointer.
 */
typedef void (*navdb_fpl_leg_cb)(navdb_fpl_leg *leg,
                                 size_t leg_index,
                                 void *user_ctx);

/**
 * @struct navdb_fpl_parse_opts
 * @brief Optional configuration passed to navdb_fpl_parse_icao() and
 *        navdb_fpl_validate_icao(). Zero-initialize for defaults.
 */
typedef struct navdb_fpl_parse_opts {
    const char        *dep_rwy;        /**< Optional departure runway override (e.g. "19L"), or NULL. */
    const char        *dest_rwy;       /**< Optional destination runway override (e.g. "27"), or NULL. */
    const char        *dest_app;       /**< Optional destination approach type (e.g. "ILS"), or NULL. */
    const char        *dest_app_trans; /**< Optional approach transition (NULL to auto-match STAR exit). */
    const char        *nat_url;        /**< Optional NAT URL (NULL uses ::NAVDB_NAT_DEFAULT_URL when fetching). */
    const char        *pacot_url;      /**< Optional PACOT URL when fetching live PACOT bulletins. */
    navdb_fpl_token_cb on_token;       /**< Optional per-token progress callback, or NULL. */
    navdb_fpl_leg_cb   on_leg_found;   /**< Optional per-leg callback invoked after validation & recalc, or NULL. */
    void              *user_ctx;       /**< Opaque caller context forwarded to @c on_token and @c on_leg_found. */
    unsigned int       flags;          /**< Bitmask of ::NAVDB_FPL_OPT_* flags. */
} navdb_fpl_parse_opts;

/**
 * @struct navdb_autoroute_opts
 * @brief Configuration passed to navdb_fpl_autoroute().
 */
typedef struct navdb_autoroute_opts {
    const char           *dep_icao;       /**< Required departure airport ICAO (e.g. "VTBS"). */
    const char           *dest_icao;      /**< Required destination airport ICAO (e.g. "VTSP"). */
    const char           *dep_rwy;        /**< Optional departure runway (e.g. "19L"), or NULL. */
    const char           *dest_rwy;       /**< Optional destination runway (e.g. "27"), or NULL. */
    const char           *dest_app;       /**< Optional approach type (e.g. "ILS"; NULL auto-selects when USE_APP set). */
    const char           *altn_icao;      /**< Optional primary alternate airport ICAO (e.g. "VTBD"), or NULL. */
    const char * const   *via_fixes;      /**< Optional array of intermediate waypoint IDs for TSP routing. */
    size_t                via_count;      /**< Number of entries in @c via_fixes (0 for direct dep->dest). */
    const char           *nat_url;        /**< Optional NAT URL if USE_OCEANIC_TRACKS needs fetching. */
    const char           *pacot_url;      /**< Optional PACOT URL if USE_OCEANIC_TRACKS needs fetching. */
    navdb_fpl_progress_cb on_progress;    /**< Optional stage callback, or NULL. */
    navdb_fpl_leg_cb      on_leg_found;   /**< Optional per-leg callback invoked after routing & recalc, or NULL. */
    void                 *user_ctx;       /**< Opaque caller context forwarded to @c on_progress and @c on_leg_found. */
    int                   cruise_alt_ft;  /**< Desired cruise altitude in feet MSL (e.g. 34000, or 0 for auto). */
    int                   cruise_speed;   /**< Desired cruise speed (kts or Mach*100, or 0). */
    unsigned int          flags;          /**< Bitmask of ::NAVDB_AUTO_OPT_* flags (0 uses ::NAVDB_AUTO_OPT_DEFAULT). */
    char                  cruise_speed_unit; /**< 'N', 'M', 'K', or '\0' (defaults to 'N' if cruise_speed > 0). */
    char                  reserved[3];    /**< Explicit zeroed alignment padding. */
} navdb_autoroute_opts;

/**
 * @struct navdb_oceanic_track
 * @brief Parsed North Atlantic Track (NAT) or Pacific Organized Track (PACOT).
 */
typedef struct navdb_oceanic_track {
    int  min_fl;                          /**< Lowest valid flight level (e.g. 310), or 0 if unspecified. */
    int  max_fl;                          /**< Highest valid flight level (e.g. 390), or 0 if unspecified. */
    char id[NAVDB_TRACK_ID_MAX];          /**< Normalized track ID (e.g. "NATA", "PACOTA", "PACOT1"). */
    char tmi[NAVDB_TRACK_TMI_MAX];        /**< Track Message Identifier / timestamp tag, or "". */
    char route_str[NAVDB_TRACK_ROUTE_MAX]; /**< Space-separated track waypoints / coordinates. */
    char kind;                            /**< 'N' for NAT, 'P' for PACOT. */
    char direction;                       /**< 'E' eastbound, 'W' westbound, or 'B' bidirectional/unknown. */
    char reserved[2];                     /**< Explicit zeroed alignment padding. */
} navdb_oceanic_track;

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Flight Plan Lifecycle, Legs, Alternates & Geometry/MSA Recalculation
 * ========================================================================= */

/**
 * @brief Allocate and initialize an empty ::navdb_fpl flight plan.
 *
 * Uses @c libdglib's active allocator (@c dg_alloc_get()). Release with
 * navdb_fpl_destroy().
 *
 * @return Newly allocated ::navdb_fpl pointer, or @c NULL on out-of-memory.
 */
navdb_fpl EXPORT *navdb_fpl_create(void);

/**
 * @brief Destroy a ::navdb_fpl and free all legs, alternates, and internal
 *        @c parray containers. Safe to call with @c NULL.
 *
 * @param fpl Flight plan handle to destroy.
 */
void EXPORT navdb_fpl_destroy(navdb_fpl *fpl);

/**
 * @brief Remove all legs and alternates from @p fpl and reset its metadata
 *        fields to zero, keeping the container ready for reuse.
 *
 * @param fpl Target flight plan handle.
 */
void EXPORT navdb_fpl_clear(navdb_fpl *fpl);

/**
 * @brief Return the number of legs currently in @p fpl.
 * @param fpl Target flight plan handle.
 * @return Leg count (0 if @p fpl is @c NULL).
 */
size_t EXPORT navdb_fpl_leg_count(const navdb_fpl *fpl);

/**
 * @brief Return the @p index-th ::navdb_fpl_leg pointer in @p fpl (O(1)).
 *
 * @param fpl   Target flight plan handle.
 * @param index Zero-based leg index in @c [0, navdb_fpl_leg_count(fpl)).
 * @return Pointer to ::navdb_fpl_leg, or @c NULL if out of bounds.
 */
navdb_fpl_leg EXPORT *navdb_fpl_leg_at(const navdb_fpl *fpl, size_t index);

/**
 * @brief Validate and append an alternate airport by ICAO code to @p fpl.
 *
 * Verifies @p altn_icao exists in @c apts.txt, computes its airfield elevation
 * in metres MSL and great-circle distance from @c fpl->dest_icao (when set),
 * and mirrors the first alternate into @c fpl->altn_icao.
 *
 * @param fpl       Target flight plan handle.
 * @param altn_icao Alternate airport ICAO code (case-insensitive).
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, ::NAVDB_ERR_ROUTE_AIRPORT
 *         if @p altn_icao is not in @c apts.txt, or ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_fpl_add_alternate(navdb_fpl *fpl, const char *altn_icao);

/**
 * @brief Return the number of alternate airports attached to @p fpl.
 * @param fpl Target flight plan handle.
 * @return Alternate airport count (0 if @p fpl is @c NULL).
 */
size_t EXPORT navdb_fpl_alt_count(const navdb_fpl *fpl);

/**
 * @brief Return the @p index-th ::navdb_fpl_alt pointer in @p fpl (O(1)).
 *
 * @param fpl   Target flight plan handle.
 * @param index Zero-based index in @c [0, navdb_fpl_alt_count(fpl)).
 * @return Pointer to ::navdb_fpl_alt, or @c NULL if out of bounds.
 */
navdb_fpl_alt EXPORT *navdb_fpl_alt_at(const navdb_fpl *fpl, size_t index);

/**
 * @brief Remove all alternate airports from @p fpl and clear @c fpl->altn_icao.
 * @param fpl Target flight plan handle.
 */
void EXPORT navdb_fpl_clear_alternates(navdb_fpl *fpl);

/**
 * @brief Recompute leg sequence numbers, great-circle leg & cumulative
 *        distances (NM), initial true & magnetic tracks, WMM2025 magnetic
 *        variation, per-leg conservative MSA (@c navdb_msa), alternate
 *        distances from destination, and plan totals.
 *
 * Preserves each leg's @c user_data pointer untouched.
 *
 * @param fpl Target flight plan handle.
 * @return ::NAVDB_OK (0) on success, or ::NAVDB_ERR_INVALID if @p fpl is @c NULL.
 */
int EXPORT navdb_fpl_recalc(navdb_fpl *fpl);

/**
 * @brief Serialize @p fpl into a clean, compact ICAO route string (collapsing
 *        consecutive legs on the same airway or oceanic track).
 *
 * @param fpl     Source flight plan handle.
 * @param out_buf Destination character buffer.
 * @param buf_cap Capacity of @p out_buf in bytes (including NUL terminator).
 * @return Length of the formatted string (excluding NUL) written to @p out_buf,
 *         or @c 0 on invalid arguments or empty flight plan.
 */
size_t EXPORT navdb_fpl_to_icao_string(const navdb_fpl *fpl,
                                       char *out_buf,
                                       size_t buf_cap);

/**
 * @brief Return a static human-readable description for any @c NAVDB_OK or
 *        negative @c NAVDB_ERR_* status code.
 *
 * @param err_code Status or error code.
 * @return Static NUL-terminated description string (never @c NULL).
 */
const char EXPORT *navdb_fpl_err_string(int err_code);

/* =========================================================================
 * Oceanic Tracks (NAT & PACOT) HTTP Scraper (WinINet / libcurl) & Parsers
 * ========================================================================= */

/**
 * @brief Download raw text/JSON from @p url into a caller-owned @c sbuf.
 *
 * Uses **WinINet** (`wininet.dll` loaded dynamically via `LoadLibraryA`) on
 * Windows NT and **libcurl** (`#ifdef NAVDB_HAVE_CURL`) on POSIX.
 *
 * @param url      HTTP/HTTPS URL to fetch.
 * @param out_sbuf Caller-owned @c sbuf (cleared and populated with response bytes).
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID on bad arguments,
 *         ::NAVDB_ERR_ROUTE_NET if the HTTP request fails or libcurl is not
 *         enabled in this POSIX build, or ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_track_fetch_url(const char *url, sbuf *out_sbuf);

/**
 * @brief Fetch and parse active North Atlantic Tracks (NAT) from @p url
 *        (defaults to ::NAVDB_NAT_DEFAULT_URL when @p url is @c NULL or empty).
 *
 * Replaces previously stored NAT tracks while preserving stored PACOT tracks.
 *
 * @param url Optional NAT bulletin URL (FAA NMS text/HTML or FlightPlanDatabase JSON).
 * @return Number of NAT tracks parsed (>= 0), or negative ::NAVDB_ERR_* on error.
 */
int EXPORT navdb_track_fetch_nat(const char *url);

/**
 * @brief Fetch and parse active Pacific Organized Tracks (PACOT) from @p url.
 *
 * Replaces previously stored PACOT tracks while preserving stored NAT tracks.
 *
 * @param url Required HTTP/HTTPS URL serving PACOTS TDM bulletins.
 * @return Number of PACOT tracks parsed (>= 0), or negative ::NAVDB_ERR_* on error.
 */
int EXPORT navdb_track_fetch_pacot(const char *url);

/**
 * @brief Parse NAT tracks from an in-memory text, HTML, or JSON buffer.
 *
 * Automatically detects FAA NMS NAT text (`A MALOT 52/20 ...`, `EAST LVLS ...`,
 * `WEST LVLS ...`, `TMI IS ...`) and JSON track feeds (FlightPlanDatabase /
 * FAA NMS JSON).
 *
 * @param text Pointer to raw bulletin bytes.
 * @param len  Byte length of @p text (pass @c 0 to use @c strlen(text)).
 * @return Number of NAT tracks parsed and registered (>= 0), or negative error code.
 */
int EXPORT navdb_track_parse_nat(const char *text, size_t len);

/**
 * @brief Parse PACOT tracks from an in-memory FAA/KZAK/RJJJ TDM text/HTML buffer.
 *
 * Recognizes `(TDM TRK <ID> <ISSUED> ...)` track definition messages.
 *
 * @param text Pointer to raw bulletin bytes.
 * @param len  Byte length of @p text (pass @c 0 to use @c strlen(text)).
 * @return Number of PACOT tracks parsed and registered (>= 0), or negative error code.
 */
int EXPORT navdb_track_parse_pacot(const char *text, size_t len);

/**
 * @brief Manually register or overwrite an oceanic track (NAT or PACOT).
 *
 * @param id        Track ID (e.g. `"NATA"`, `"A"`, `"PACOTA"`, `"PACOT1"`).
 * @param kind      `'N'` for NAT or `'P'` for PACOT.
 * @param direction `'E'` eastbound, `'W'` westbound, or `'B'` bidirectional.
 * @param min_fl    Lowest flight level (e.g. 310), or 0.
 * @param max_fl    Highest flight level (e.g. 390), or 0.
 * @param route_str Space-separated waypoints/coordinates along the track.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, or ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_track_add(const char *id,
                           char kind,
                           char direction,
                           int min_fl,
                           int max_fl,
                           const char *route_str);

/**
 * @brief Look up a loaded oceanic track by ID (case-insensitive; accepts
 *        `"NATA"`, `"TRACKA"`, `"PACOTA"`, `"PACOT1"`, `"TRK1"`, etc.).
 *
 * @param id Track identifier.
 * @return Read-only pointer to ::navdb_oceanic_track, or @c NULL if not loaded.
 */
const navdb_oceanic_track EXPORT *navdb_track_find(const char *id);

/**
 * @brief Return the total number of currently loaded oceanic tracks (NAT + PACOT).
 * @return Loaded oceanic track count.
 */
size_t EXPORT navdb_track_count(void);

/**
 * @brief Return the @p index-th loaded ::navdb_oceanic_track (O(1)).
 *
 * @param index Zero-based index in @c [0, navdb_track_count()).
 * @return Read-only pointer to ::navdb_oceanic_track, or @c NULL if out of bounds.
 */
const navdb_oceanic_track EXPORT *navdb_track_at(size_t index);

/**
 * @brief Clear all loaded NAT and PACOT oceanic tracks.
 */
void EXPORT navdb_track_clear(void);

/* =========================================================================
 * Strict AIRAC-Validated ICAO Route Tokenizer (dg_regexp)
 * ========================================================================= */

/**
 * @brief Parse and strictly validate an ICAO route string against the loaded
 *        AIRAC database, populating @p fpl on success.
 *
 * Validates every airport, runway hint, SID/STAR/transition, airway segment
 * connectivity & direction, database fix, coordinate range, and oceanic track
 * reference before accepting the plan. On ANY inconsistency, clears @p fpl,
 * fills @p out_diag (if non-@c NULL), and returns a negative
 * ::NAVDB_ERR_ROUTE_* error code.
 *
 * @param fpl       Target flight plan handle (cleared first).
 * @param route_str NUL-terminated ICAO route string (e.g. `"VTBS N0450F350 ... VTSP"`).
 * @param opts      Optional parser configuration (may be @c NULL for defaults).
 * @param out_diag  Optional diagnostic output structure (may be @c NULL).
 * @return ::NAVDB_OK (0) on success, or negative ::NAVDB_ERR_* on inconsistency/error.
 */
int EXPORT navdb_fpl_parse_icao(navdb_fpl *fpl,
                                const char *route_str,
                                const navdb_fpl_parse_opts *opts,
                                navdb_fpl_diag *out_diag);

/**
 * @brief Strictly validate an ICAO route string against the loaded AIRAC
 *        database without retaining a flight plan.
 *
 * @param route_str NUL-terminated ICAO route string.
 * @param opts      Optional parser configuration (may be @c NULL).
 * @param out_diag  Optional diagnostic output structure (may be @c NULL).
 * @return ::NAVDB_OK (0) if fully consistent with loaded AIRAC data, or
 *         negative ::NAVDB_ERR_ROUTE_* error code otherwise.
 */
int EXPORT navdb_fpl_validate_icao(const char *route_str,
                                   const navdb_fpl_parse_opts *opts,
                                   navdb_fpl_diag *out_diag);

/* =========================================================================
 * IFR TSP Auto-Router (dg_tsp_solve over navdb_get_graph())
 * ========================================================================= */

/**
 * @brief Automatically build a complete IFR flight plan from departure to
 *        destination (plus optional intermediate @c via_fixes) using
 *        @c libdglib's @c dg_tsp_solve() over the loaded AIRAC airway graph.
 *
 * Selects optimal airway-connected departure SID and arrival STAR gateways,
 * solves the shortest directed enroute path (and optimal multi-stop visit
 * order when @c via_count > 0) with @c dg_tsp_solve(..., DG_TSP_OPEN_FIXED_END),
 * stitches `Dep -> SID/Trans -> Airways -> Trans/STAR/App -> Dest`, attaches
 * any requested alternate airport, evaluates WMM2025 magvar and MSA clearance,
 * and enforces @c max_msa_ft when ::NAVDB_AUTO_OPT_RESPECT_MSA is set.
 *
 * @param fpl      Target flight plan handle (cleared first).
 * @param opts     Required auto-router configuration (must provide @c dep_icao & @c dest_icao).
 * @param out_diag Optional diagnostic output structure (may be @c NULL).
 * @return ::NAVDB_OK (0) on success, or negative ::NAVDB_ERR_* on error.
 */
int EXPORT navdb_fpl_autoroute(navdb_fpl *fpl,
                               const navdb_autoroute_opts *opts,
                               navdb_fpl_diag *out_diag);

/**
 * @brief Register an optional global callback invoked for each finalized leg
 *        at the end of navdb_fpl_parse_icao() and navdb_fpl_autoroute().
 *
 * When a call provides a non-@c NULL per-call @c on_leg_found callback in its
 * options struct, that per-call callback takes precedence over this global hook.
 * Pass @c NULL for @p cb to disable the global callback.
 *
 * @param cb       Callback function pointer, or @c NULL to clear.
 * @param user_ctx Opaque caller context pointer forwarded to @p cb.
 */
void EXPORT navdb_fpl_set_leg_cb(navdb_fpl_leg_cb cb, void *user_ctx);

/**
 * @brief Query the currently registered global flight-plan leg callback.
 *
 * @param out_user_ctx Optional output receiving the stored @c user_ctx (may be @c NULL).
 * @return Active ::navdb_fpl_leg_cb pointer, or @c NULL if none is registered.
 */
navdb_fpl_leg_cb EXPORT navdb_fpl_get_leg_cb(void **out_user_ctx);

/**
 * @brief Release compiled @c dg_regexp patterns, global leg callback, and
 *        oceanic track caches owned by the flight plan module.
 *
 * Idempotent. Called automatically by navdb_shutdown().
 */
void EXPORT navdb_fpl_shutdown(void);

#ifdef __cplusplus
}
#endif

/**
 * @example sample_fpl.c
 * Standalone flight plan, strict AIRAC-validated ICAO route tokenizer,
 * NAT/PACOT oceanic track parser, and IFR TSP auto-router (`VTBS -> VTSP`)
 * test suite (Valgrind-clean).
 */

#endif /* NAVDB_FPL_H */
