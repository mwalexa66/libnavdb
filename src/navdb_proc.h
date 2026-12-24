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
 * @file navdb_proc.h
 * @brief Memory-mapped (@c dg_filemap) on-demand Terminal Procedures handler
 *        for SIDs (@c sids.txt), STARs (@c stars.txt), and Approaches
 *        (@c apps.txt) indexed by airport ICAO in ::multimap containers.
 *
 * ### Zero-RAM On-Demand Indexing
 * Each procedure file is memory-mapped independently via @c dg_filemap and
 * indexed solely by its @c [ICAO] section headers in a ::multimap mapping each
 * uppercase airport ICAO to its ::navdb_proc_block byte span. No procedure
 * legs are parsed or stored in RAM until queried.
 *
 * ### Full Route Chain Construction (Auto-Router & ICAO Route Tokenizer)
 * - **Departure chain** (navdb_sid_build_route()):
 *   `SID (runway + common legs) -> Enroute Transition (SID.TRANS)`
 * - **STAR chain** (navdb_star_build_route()):
 *   `Enroute Transition (TRANS.STAR) -> STAR (common + runway legs)`
 * - **Approach chain** (navdb_app_build_route()):
 *   `Approach Transition (IAF via) -> Final Approach (to MAP) [+ Missed Approach]`
 * - **Full arrival chain** (navdb_arrival_build_route()):
 *   `Enroute Transition -> STAR -> Auto/Explicit Approach Transition -> Final Approach`
 *   with automatic junction-waypoint deduplication and optional ICAO
 *   `VOR -> NDB -> INT -> APT` ::navdb_node resolution.
 * - **Auto-route / tokenizer matching**:
 *   navdb_sid_exists(), navdb_star_exists(), navdb_sid_find_for_fix(), and
 *   navdb_star_find_for_fix() plus transparent dot-notation (`SID.TRANS` and
 *   `TRANS.STAR`).
 */

#ifndef NAVDB_PROC_H
#define NAVDB_PROC_H

#include "libnavdb.h"

/**
 * @defgroup navdb_proc_limits Terminal Procedure Field Buffer Sizes
 * @{
 */
#define NAVDB_PROC_ID_MAX       24 /**< Max procedure identifier buffer (e.g. "CHATY5", "09L/ILS"). */
#define NAVDB_PROC_RWY_LIST     96 /**< Max comma-separated runway list buffer from T headers. */
#define NAVDB_PROC_TYPE_MAX     12 /**< Max approach type buffer (e.g. "ILS", "ILSZ", "RNVM"). */
#define NAVDB_PROC_INSTR_MAX    24 /**< Max ARINC leg instruction buffer (e.g. "/T274/UD26.0"). */
/** @} */

/**
 * @defgroup navdb_leg_flags Procedure Leg Bitmask Flags
 * @{
 */
#define NAVDB_LEG_HAS_COORDS  (1U << 0) /**< Leg has valid @c lat/@c lon coordinates. */
#define NAVDB_LEG_FLYOVER     (1U << 1) /**< Fly-over waypoint (@c FO). */
#define NAVDB_LEG_ALT_AT      (1U << 2) /**< Exact altitude constraint (e.g. @c 9000). */
#define NAVDB_LEG_ALT_ABOVE   (1U << 3) /**< At-or-above altitude constraint (e.g. @c 6142+). */
#define NAVDB_LEG_ALT_BELOW   (1U << 4) /**< At-or-below altitude constraint (e.g. @c 18000-). */
#define NAVDB_LEG_IAF         (1U << 5) /**< Initial Approach Fix (@c IAF). */
#define NAVDB_LEG_FAF         (1U << 6) /**< Final Approach Fix (@c FAF). */
#define NAVDB_LEG_MAP         (1U << 7) /**< Missed Approach Point (@c MAP). */
#define NAVDB_LEG_MISSED      (1U << 8) /**< Leg belongs to the missed approach segment. */
#define NAVDB_LEG_VECTOR      (1U << 9) /**< Heading / vector / track instruction leg. */
/** @} */

/**
 * @defgroup navdb_proc_segments Procedure Route Segment Identifiers
 * @{
 */
#define NAVDB_PROC_SEG_SID_RWY      1U /**< Runway-specific SID departure leg. */
#define NAVDB_PROC_SEG_SID_COMMON   2U /**< Common SID trunk leg. */
#define NAVDB_PROC_SEG_SID_TRANS    3U /**< SID enroute transition leg (@c SID.TRANS). */
#define NAVDB_PROC_SEG_STAR_TRANS   4U /**< STAR enroute transition leg (@c TRANS.STAR). */
#define NAVDB_PROC_SEG_STAR_COMMON  5U /**< Common STAR trunk leg. */
#define NAVDB_PROC_SEG_STAR_RWY     6U /**< Runway-specific STAR exit leg. */
#define NAVDB_PROC_SEG_APP_TRANS    7U /**< Approach transition / IAF via leg. */
#define NAVDB_PROC_SEG_APP_FINAL    8U /**< Final approach leg (up to and including MAP). */
#define NAVDB_PROC_SEG_APP_MISSED   9U /**< Missed approach leg (following MAP). */
/** @} */

/**
 * @defgroup navdb_proc_opts Procedure Route Builder Option Flags
 * @{
 */
#define NAVDB_PROC_OPT_DEFAULT        0U        /**< All legs, deduplicated junctions, no missed approach. */
#define NAVDB_PROC_OPT_COORDS_ONLY    (1U << 0) /**< Skip legs without valid lat/lon coordinates. */
#define NAVDB_PROC_OPT_RESOLVE_NODES  (1U << 1) /**< Resolve each leg's @c node pointer (VOR->NDB->INT->APT). */
#define NAVDB_PROC_OPT_INCLUDE_MISSED (1U << 2) /**< Append missed approach legs after @c MAP. */
#define NAVDB_PROC_OPT_NO_DEDUP       (1U << 3) /**< Do not deduplicate boundary fixes between chained segments. */
/** @} */

/**
 * @struct navdb_proc_block
 * @brief Byte-span descriptor stored under each airport ICAO key in the SID,
 *        STAR, and Approach ::multimap indexes.
 */
typedef struct navdb_proc_block {
    size_t file_offset; /**< Byte offset of the first line after @c [ICAO] in the file map. */
    size_t block_len;   /**< Byte length of this airport's section up to the next @c [ICAO] or EOF. */
} navdb_proc_block;

/**
 * @struct navdb_proc_info
 * @brief Summary metadata for one SID or STAR listed at an airport.
 */
typedef struct navdb_proc_info {
    char name[NAVDB_PROC_ID_MAX];      /**< Procedure identifier (e.g. "CHATY5", "EAST2C"). */
    char runways[NAVDB_PROC_RWY_LIST]; /**< Comma-separated runway list (e.g. "19,20L,20R"). */
} navdb_proc_info;

/**
 * @struct navdb_app_info
 * @brief Summary metadata for one runway approach listed at an airport.
 */
typedef struct navdb_app_info {
    size_t trans_count;                /**< Number of distinct approach transitions (IAF vias). */
    char   runway[NAVDB_RWY_ID_MAX];   /**< Runway designator (e.g. "09L", "01", "25R"). */
    char   type[NAVDB_PROC_TYPE_MAX];  /**< Approach type code (e.g. "ILS", "ILSZ", "RNVM"). */
} navdb_app_info;

/**
 * @struct navdb_proc_trans
 * @brief Transition identifier returned by procedure transition listing APIs.
 */
typedef struct navdb_proc_trans {
    char id[NAVDB_ID_MAX]; /**< Uppercase transition ID (e.g. "GMN", "HAKMN", "OCK"). */
} navdb_proc_trans;

/**
 * @struct navdb_proc_leg
 * @brief Single decoded procedure leg returned by SID, STAR, Approach, and
 *        full Arrival route builders.
 *
 * Fields are ordered largest-alignment-first with clean C ABI layout across
 * 32-bit and 64-bit C, C++, and Delphi/FPC targets.
 */
typedef struct navdb_proc_leg {
    double       lat;                         /**< Fix latitude in decimal degrees (0.0 if !HAS_COORDS). */
    double       lon;                         /**< Fix longitude in decimal degrees (0.0 if !HAS_COORDS). */
    double       navaid_freq;                 /**< Optional approach navaid frequency (0.0 if none). */
    navdb_node  *node;                        /**< Resolved DB node (when RESOLVE_NODES set), or NULL. */
    int          alt_ft;                      /**< Altitude restriction in feet (0 if none). */
    unsigned int flags;                       /**< Bitmask of ::NAVDB_LEG_* flags. */
    unsigned int segment;                     /**< ::NAVDB_PROC_SEG_* segment identifier. */
    char         wpt_id[NAVDB_ID_MAX];        /**< Uppercase waypoint ICAO ID, or "" on vector legs. */
    char         proc_id[NAVDB_PROC_ID_MAX];  /**< Owning procedure ID (e.g. "CHATY5", "09L/ILS"). */
    char         trans_id[NAVDB_ID_MAX];      /**< Transition ID (e.g. "GMN", "OCK"), or "". */
    char         runway[NAVDB_RWY_ID_MAX];    /**< Associated runway (e.g. "06L", "09L"), or "". */
    char         instr[NAVDB_PROC_INSTR_MAX]; /**< Leg instruction (e.g. "/H071/UA", "/T274/UD26.0"). */
} navdb_proc_leg;

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Shared multimap block accessor
 * ========================================================================= */

/**
 * @brief Cast a SID/STAR/Approach ::multimap value pointer to its ::navdb_proc_block.
 * @param mm_val Value pointer from @c mmap_getfirstchild() / @c mmap_getnextchild().
 * @return Read-only pointer to ::navdb_proc_block, or @c NULL if @p mm_val is @c NULL.
 */
const navdb_proc_block EXPORT *navdb_proc_val_block(const void *mm_val);

/* =========================================================================
 * SIDs (sids.txt) lifecycle, enumeration, matching & route builder
 * ========================================================================= */

/** @brief Open, memory-map, and index @c sids.txt by @c [ICAO] section headers. */
int EXPORT navdb_sid_load_from_file(const char *filename);

/** @brief Wide-path (@c wchar_t) counterpart of navdb_sid_load_from_file(). */
int EXPORT navdb_sid_load_from_file_w(const wchar_t *filename);

/** @brief Zero-copy in-memory counterpart of navdb_sid_load_from_file(). */
int EXPORT navdb_sid_load_from_mem(const void *buf, size_t len);

/** @brief Unmap @c sids.txt and clear the SID ::multimap index. */
void EXPORT navdb_sid_unload(void);

/** @brief Return @c 1 if @c sids.txt is currently loaded, @c 0 otherwise. */
int EXPORT navdb_sid_is_loaded(void);

/** @brief Return read-only pointer to the active @c sids.txt ::dg_filemap. */
const dg_filemap EXPORT *navdb_sid_get_filemap(void);

/** @brief Return the SID airport ::multimap index. */
multimap EXPORT *navdb_sid_get_index(void);

/** @brief Return the number of airports indexed in @c sids.txt. */
size_t EXPORT navdb_sid_airport_count(void);

/**
 * @brief Check whether SID @p sid_id (optionally dot-qualified @c "SID.TRANS")
 *        exists at airport @p icao.
 * @return @c 1 if found, @c 0 otherwise.
 */
int EXPORT navdb_sid_exists(const char *icao, const char *sid_id);

/**
 * @brief Enumerate all SIDs published for airport @p icao.
 *
 * Pass @p out_infos == @c NULL or @p max_infos == @c 0 to query the total count.
 *
 * @param icao      Airport ICAO code (case-insensitive).
 * @param out_infos Optional caller array receiving ::navdb_proc_info records.
 * @param max_infos Capacity of @p out_infos in elements.
 * @return Total number of SIDs listed at @p icao.
 */
size_t EXPORT navdb_sid_list(const char *icao,
                             navdb_proc_info *out_infos,
                             size_t max_infos);

/**
 * @brief Enumerate all enroute transitions for SID @p sid_id at airport @p icao.
 *
 * @param icao      Airport ICAO code (case-insensitive).
 * @param sid_id    SID base name (e.g. @c "CHATY5").
 * @param out_trans Optional caller array receiving ::navdb_proc_trans records.
 * @param max_trans Capacity of @p out_trans in elements.
 * @return Total number of enroute transitions for @p sid_id.
 */
size_t EXPORT navdb_sid_list_transitions(const char *icao,
                                         const char *sid_id,
                                         navdb_proc_trans *out_trans,
                                         size_t max_trans);

/**
 * @brief Find a SID (and optional enroute transition) at @p icao that terminates
 *        at waypoint @p fix_id (for auto-routing and ICAO route tokenization).
 *
 * @param icao      Departure airport ICAO code.
 * @param fix_id    Target enroute exit waypoint ID (e.g. @c "GMN", @c "DINTY").
 * @param runway    Optional runway filter (e.g. @c "06L"), or @c NULL for any runway.
 * @param out_sid   Output buffer receiving matched SID name.
 * @param sid_cap   Capacity of @p out_sid in bytes.
 * @param out_trans Optional output buffer receiving matched transition name (empty if direct).
 * @param trans_cap Capacity of @p out_trans in bytes.
 * @return @c 1 if a matching SID (or SID+transition) was found, @c 0 otherwise.
 */
int EXPORT navdb_sid_find_for_fix(const char *icao,
                                  const char *fix_id,
                                  const char *runway,
                                  char *out_sid,
                                  size_t sid_cap,
                                  char *out_trans,
                                  size_t trans_cap);

/**
 * @brief Build the full departure leg sequence `SID (runway + common) -> Enroute Transition`.
 *
 * Accepts either separate @p sid_id + @p trans_id or dot-notation in @p sid_id
 * (e.g. @c "CHATY5.GMN" with @p trans_id == @c NULL). When @p runway is @c NULL
 * or empty and the SID has runway-specific legs, selects the first runway group
 * cleanly so unrelated runway tracks are never concatenated together.
 *
 * @param icao     Departure airport ICAO code.
 * @param sid_id   SID identifier (e.g. @c "CHATY5" or @c "CHATY5.GMN").
 * @param runway   Optional departure runway (e.g. @c "06L"), or @c NULL.
 * @param trans_id Optional enroute transition ID (e.g. @c "GMN"), or @c NULL.
 * @param options  Bitmask of ::NAVDB_PROC_OPT_* flags.
 * @param out_legs Optional caller buffer receiving ordered ::navdb_proc_leg items.
 * @param max_legs Capacity of @p out_legs in elements.
 * @return Total number of legs in the built departure route (may exceed @p max_legs).
 */
size_t EXPORT navdb_sid_build_route(const char *icao,
                                    const char *sid_id,
                                    const char *runway,
                                    const char *trans_id,
                                    unsigned int options,
                                    navdb_proc_leg *out_legs,
                                    size_t max_legs);

/** @brief Unmap @c sids.txt and destroy the SID ::multimap. */
void EXPORT navdb_sid_shutdown(void);

/* =========================================================================
 * STARs (stars.txt) lifecycle, enumeration, matching & route builder
 * ========================================================================= */

/** @brief Open, memory-map, and index @c stars.txt by @c [ICAO] section headers. */
int EXPORT navdb_star_load_from_file(const char *filename);

/** @brief Wide-path (@c wchar_t) counterpart of navdb_star_load_from_file(). */
int EXPORT navdb_star_load_from_file_w(const wchar_t *filename);

/** @brief Zero-copy in-memory counterpart of navdb_star_load_from_file(). */
int EXPORT navdb_star_load_from_mem(const void *buf, size_t len);

/** @brief Unmap @c stars.txt and clear the STAR ::multimap index. */
void EXPORT navdb_star_unload(void);

/** @brief Return @c 1 if @c stars.txt is currently loaded, @c 0 otherwise. */
int EXPORT navdb_star_is_loaded(void);

/** @brief Return read-only pointer to the active @c stars.txt ::dg_filemap. */
const dg_filemap EXPORT *navdb_star_get_filemap(void);

/** @brief Return the STAR airport ::multimap index. */
multimap EXPORT *navdb_star_get_index(void);

/** @brief Return the number of airports indexed in @c stars.txt. */
size_t EXPORT navdb_star_airport_count(void);

/**
 * @brief Check whether STAR @p star_id (optionally dot-qualified @c "TRANS.STAR")
 *        exists at airport @p icao.
 * @return @c 1 if found, @c 0 otherwise.
 */
int EXPORT navdb_star_exists(const char *icao, const char *star_id);

/**
 * @brief Enumerate all STARs published for airport @p icao.
 *
 * @param icao      Airport ICAO code (case-insensitive).
 * @param out_infos Optional caller array receiving ::navdb_proc_info records.
 * @param max_infos Capacity of @p out_infos in elements.
 * @return Total number of STARs listed at @p icao.
 */
size_t EXPORT navdb_star_list(const char *icao,
                              navdb_proc_info *out_infos,
                              size_t max_infos);

/**
 * @brief Enumerate all enroute transitions feeding STAR @p star_id at @p icao.
 *
 * @param icao      Airport ICAO code (case-insensitive).
 * @param star_id   STAR base name (e.g. @c "ANJLL4", @c "EAST2C").
 * @param out_trans Optional caller array receiving ::navdb_proc_trans records.
 * @param max_trans Capacity of @p out_trans in elements.
 * @return Total number of enroute transitions for @p star_id.
 */
size_t EXPORT navdb_star_list_transitions(const char *icao,
                                          const char *star_id,
                                          navdb_proc_trans *out_trans,
                                          size_t max_trans);

/**
 * @brief Find a STAR (and optional enroute transition) at @p icao that begins
 *        at waypoint @p fix_id (for auto-routing and ICAO route tokenization).
 *
 * @param icao      Arrival airport ICAO code.
 * @param fix_id    Enroute entry waypoint ID (e.g. @c "HAKMN", @c "LOGAN", @c "RUKSA").
 * @param runway    Optional landing runway filter (e.g. @c "09L", @c "25C"), or @c NULL.
 * @param out_star  Output buffer receiving matched STAR name.
 * @param star_cap  Capacity of @p out_star in bytes.
 * @param out_trans Optional output buffer receiving matched transition name (empty if direct).
 * @param trans_cap Capacity of @p out_trans in bytes.
 * @return @c 1 if a matching STAR (or transition+STAR) was found, @c 0 otherwise.
 */
int EXPORT navdb_star_find_for_fix(const char *icao,
                                   const char *fix_id,
                                   const char *runway,
                                   char *out_star,
                                   size_t star_cap,
                                   char *out_trans,
                                   size_t trans_cap);

/**
 * @brief Build the full STAR leg sequence `Enroute Transition -> STAR (common + runway)`.
 *
 * Accepts either separate @p star_id + @p trans_id or dot-notation in @p star_id
 * (e.g. @c "HAKMN.ANJLL4" with @p trans_id == @c NULL).
 *
 * @param icao     Arrival airport ICAO code.
 * @param star_id  STAR identifier (e.g. @c "ANJLL4" or @c "HAKMN.ANJLL4").
 * @param trans_id Optional enroute transition ID (e.g. @c "HAKMN"), or @c NULL.
 * @param runway   Optional landing runway (e.g. @c "25C"), or @c NULL.
 * @param options  Bitmask of ::NAVDB_PROC_OPT_* flags.
 * @param out_legs Optional caller buffer receiving ordered ::navdb_proc_leg items.
 * @param max_legs Capacity of @p out_legs in elements.
 * @return Total number of legs in the built STAR route (may exceed @p max_legs).
 */
size_t EXPORT navdb_star_build_route(const char *icao,
                                     const char *star_id,
                                     const char *trans_id,
                                     const char *runway,
                                     unsigned int options,
                                     navdb_proc_leg *out_legs,
                                     size_t max_legs);

/** @brief Unmap @c stars.txt and destroy the STAR ::multimap. */
void EXPORT navdb_star_shutdown(void);

/* =========================================================================
 * Approaches (apps.txt) lifecycle, enumeration & route builder
 * ========================================================================= */

/** @brief Open, memory-map, and index @c apps.txt by @c [ICAO] section headers. */
int EXPORT navdb_app_load_from_file(const char *filename);

/** @brief Wide-path (@c wchar_t) counterpart of navdb_app_load_from_file(). */
int EXPORT navdb_app_load_from_file_w(const wchar_t *filename);

/** @brief Zero-copy in-memory counterpart of navdb_app_load_from_file(). */
int EXPORT navdb_app_load_from_mem(const void *buf, size_t len);

/** @brief Unmap @c apps.txt and clear the Approach ::multimap index. */
void EXPORT navdb_app_unload(void);

/** @brief Return @c 1 if @c apps.txt is currently loaded, @c 0 otherwise. */
int EXPORT navdb_app_is_loaded(void);

/** @brief Return read-only pointer to the active @c apps.txt ::dg_filemap. */
const dg_filemap EXPORT *navdb_app_get_filemap(void);

/** @brief Return the Approach airport ::multimap index. */
multimap EXPORT *navdb_app_get_index(void);

/** @brief Return the number of airports indexed in @c apps.txt. */
size_t EXPORT navdb_app_airport_count(void);

/**
 * @brief Enumerate all approaches published for airport @p icao, optionally
 *        filtered to a specific @p runway_filter.
 *
 * @param icao          Airport ICAO code (case-insensitive).
 * @param runway_filter Optional runway filter (e.g. @c "09L"), or @c NULL for all runways.
 * @param out_infos     Optional caller array receiving ::navdb_app_info records.
 * @param max_infos     Capacity of @p out_infos in elements.
 * @return Total number of matching approaches at @p icao.
 */
size_t EXPORT navdb_app_list(const char *icao,
                             const char *runway_filter,
                             navdb_app_info *out_infos,
                             size_t max_infos);

/**
 * @brief Enumerate all approach transitions (IAF vias) for a specific runway
 *        approach (@p runway + @p app_type) at @p icao.
 *
 * @param icao      Airport ICAO code (case-insensitive).
 * @param runway    Runway designator (e.g. @c "09L", @c "01").
 * @param app_type  Approach type code (e.g. @c "ILS", @c "ILSZ", @c "RNV").
 * @param out_trans Optional caller array receiving ::navdb_proc_trans records.
 * @param max_trans Capacity of @p out_trans in elements.
 * @return Total number of distinct approach transitions.
 */
size_t EXPORT navdb_app_list_transitions(const char *icao,
                                         const char *runway,
                                         const char *app_type,
                                         navdb_proc_trans *out_trans,
                                         size_t max_trans);

/**
 * @brief Build the approach leg sequence `Approach Transition -> Final Approach [+ Missed]`.
 *
 * Stops at @c MAP unless ::NAVDB_PROC_OPT_INCLUDE_MISSED is set in @p options.
 *
 * @param icao      Airport ICAO code.
 * @param runway    Landing runway designator (e.g. @c "09L", @c "01").
 * @param app_type  Approach type code (e.g. @c "ILS", @c "ILSZ", @c "RNV").
 * @param app_trans Optional approach transition / IAF via (e.g. @c "LAM", @c "OCK"), or @c NULL.
 * @param options   Bitmask of ::NAVDB_PROC_OPT_* flags.
 * @param out_legs  Optional caller buffer receiving ordered ::navdb_proc_leg items.
 * @param max_legs  Capacity of @p out_legs in elements.
 * @return Total number of legs in the built approach route (may exceed @p max_legs).
 */
size_t EXPORT navdb_app_build_route(const char *icao,
                                    const char *runway,
                                    const char *app_type,
                                    const char *app_trans,
                                    unsigned int options,
                                    navdb_proc_leg *out_legs,
                                    size_t max_legs);

/** @brief Unmap @c apps.txt and destroy the Approach ::multimap. */
void EXPORT navdb_app_shutdown(void);

/* =========================================================================
 * Complete Arrival Chain & Unified Procedure Shutdown
 * ========================================================================= */

/**
 * @brief Build the complete arrival chain:
 *        `Enroute Transition -> STAR (runway) -> Approach Transition -> Final Approach [+ Missed]`.
 *
 * When @p app_type is provided and @p app_trans is @c NULL or empty, automatically
 * matches the last named waypoint of the STAR against the approach's published
 * transitions (e.g. @c EGLL @c LOGA2H ending at @c LAM automatically stitches
 * @c 09L @c ILS transition @c LAM into final @c CF09L -> @c FF09L -> @c RW09L),
 * deduplicating shared junction fixes across every segment boundary.
 *
 * Either @p star_id or @p app_type may be @c NULL to build only the other half.
 *
 * @param icao       Arrival airport ICAO code.
 * @param star_id    Optional STAR name (or @c "TRANS.STAR"), or @c NULL.
 * @param star_trans Optional STAR enroute transition (e.g. @c "RUKSA"), or @c NULL.
 * @param runway     Landing runway designator (e.g. @c "09L", @c "25C").
 * @param app_type   Optional approach type code (e.g. @c "ILS", @c "ILSZ"), or @c NULL.
 * @param app_trans  Optional explicit approach transition (pass @c NULL to auto-match from STAR exit).
 * @param options    Bitmask of ::NAVDB_PROC_OPT_* flags.
 * @param out_legs   Optional caller buffer receiving ordered ::navdb_proc_leg items.
 * @param max_legs   Capacity of @p out_legs in elements.
 * @return Total number of legs in the complete arrival chain (may exceed @p max_legs).
 */
size_t EXPORT navdb_arrival_build_route(const char *icao,
                                        const char *star_id,
                                        const char *star_trans,
                                        const char *runway,
                                        const char *app_type,
                                        const char *app_trans,
                                        unsigned int options,
                                        navdb_proc_leg *out_legs,
                                        size_t max_legs);

/**
 * @brief Unmap @c sids.txt, @c stars.txt, and @c apps.txt and destroy all three
 *        procedure ::multimap indexes.
 *
 * Idempotent. Called automatically by navdb_shutdown().
 */
void EXPORT navdb_proc_shutdown(void);

#ifdef __cplusplus
}
#endif

/**
 * @example sample_proc.c
 * Standalone memory-mapped SIDs (@c sids.txt), STARs (@c stars.txt), and
 * Approaches (@c apps.txt) multimap indexer, auto-router fix matching,
 * `SID -> Transition` and `Transition -> STAR -> Approach` chain builder, and
 * independent reload test suite (Valgrind-clean).
 */

#endif /* NAVDB_PROC_H */
