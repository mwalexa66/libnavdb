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
 * @file navdb_msa.h
 * @brief Memory-mapped (@c dg_filemap) Minimum Safe / Sector Altitude
 *        (@c msa.txt) handler indexed by center ID in a ::multimap for fast
 *        on-demand auto-router terrain-clearance queries.
 *
 * ### ARINC 424 MSA Semantics
 * - Each record in @c msa.txt defines 1 to 3 circular sectors around an MSA
 *   center (Airport @c 'P', Navaid @c 'D', or Enroute Waypoint @c 'E') within
 *   @c radius_nm nautical miles (default 25 NM per ICAO PANS-OPS).
 * - Sector bearings are **inbound (to-station)** bearings in degrees ordered
 *   clockwise (`sectors[i].bearing_from` clockwise to `sectors[i].bearing_to`).
 * - Raw altitude values in @c msa.txt are stored in hundreds of feet and
 *   decoded directly to **feet MSL** (`alt_ft = raw * 100`).
 *
 * ### Auto-Router Integration
 * - navdb_msa_read() / navdb_msa_read_node(): O(log N) on-demand retrieval.
 * - navdb_msa_sector_altitude(): clockwise wrap-safe sector evaluation.
 * - navdb_msa_altitude_for_bearing(): direct conservative MSA lookup by ID & bearing.
 * - navdb_msa_altitude_at_point(): distance + bearing check around any ::navdb_node.
 * - navdb_msa_leg_min_altitude(): evaluates conservative MSA across both
 *   endpoints of a route leg (`from_node -> to_node`).
 */

#ifndef NAVDB_MSA_H
#define NAVDB_MSA_H

#include "libnavdb.h"

/**
 * @defgroup navdb_msa_consts Minimum Sector Altitude Constants & Section Codes
 * @{
 */
#define NAVDB_MSA_MAX_SECTORS    3U  /**< Maximum sectors per @c msa.txt record. */
#define NAVDB_MSA_DEFAULT_RAD   25   /**< Default ICAO PANS-OPS MSA radius in NM. */

#define NAVDB_MSA_SEC_ANY        0   /**< Match any ARINC 424 section code. */
#define NAVDB_MSA_SEC_AIRPORT   'P'  /**< Airport / terminal MSA center (@c 'P'). */
#define NAVDB_MSA_SEC_NAVAID    'D'  /**< VHF / NDB navaid MSA center (@c 'D'). */
#define NAVDB_MSA_SEC_ENROUTE   'E'  /**< Enroute waypoint MSA center (@c 'E'). */
/** @} */

/**
 * @struct navdb_msa_block
 * @brief Contiguous byte-range descriptor stored under each center ID key in
 *        navdb_msa_get_index().
 */
typedef struct navdb_msa_block {
    size_t file_offset; /**< Byte offset of the first MSA line in this block inside @c msa.txt. */
    size_t block_len;   /**< Contiguous byte span of this center ID's lines in @c msa.txt. */
    size_t count;       /**< Number of valid MSA rows contained in this block. */
} navdb_msa_block;

/**
 * @struct navdb_msa_sector
 * @brief Single clockwise inbound-bearing sector of an MSA record.
 */
typedef struct navdb_msa_sector {
    int bearing_from; /**< Sector start inbound bearing in degrees (0..360). */
    int bearing_to;   /**< Sector end inbound bearing in degrees (0..360). */
    int alt_ft;       /**< Minimum sector altitude in feet MSL (raw value * 100). */
} navdb_msa_sector;

/**
 * @struct navdb_msa
 * @brief Full Minimum Sector Altitude record decoded on demand from @c msa.txt.
 *
 * Fields are ordered largest-alignment-first with explicit tail padding
 * (88 bytes on 64-bit, 80 bytes on 32-bit, zero hidden gaps).
 */
typedef struct navdb_msa {
    size_t           file_offset;                       /**< Byte offset of this row in @c msa.txt. */
    size_t           line_len;                          /**< Byte length of this row (excl. CR/LF). */
    int              radius_nm;                         /**< Applicability radius in NM (default 25). */
    int              min_alt_ft;                        /**< Lowest sector MSA in feet MSL. */
    int              max_alt_ft;                        /**< Highest sector MSA in feet MSL. */
    unsigned int     sector_count;                      /**< Number of valid sectors (1..3). */
    navdb_msa_sector sectors[NAVDB_MSA_MAX_SECTORS];    /**< Decoded MSA sectors. */
    char             center_id[NAVDB_ID_MAX];           /**< Uppercase MSA center identifier. */
    char             section;                           /**< ARINC 424 section: @c 'P', @c 'D', or @c 'E'. */
    char             reserved[3];                       /**< Zero-initialized alignment padding. */
} navdb_msa;

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * File-map lifecycle & runtime reload (POSIX narrow & Windows NT wide)
 * ========================================================================= */

/**
 * @brief Open, memory-map, and index @c msa.txt by center ID into a ::multimap.
 *
 * Independent of all other modules; may be loaded, unloaded, or reloaded at
 * runtime without affecting other open file maps.
 *
 * @param filename NUL-terminated path to @c msa.txt.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, ::NAVDB_ERR_IO, or
 *         ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_msa_load_from_file(const char *filename);

/**
 * @brief Wide-path (@c wchar_t) counterpart of navdb_msa_load_from_file().
 * @param filename NUL-terminated wide path to @c msa.txt.
 * @return ::NAVDB_OK (0) on success, or @c NAVDB_ERR_* on failure.
 */
int EXPORT navdb_msa_load_from_file_w(const wchar_t *filename);

/**
 * @brief Load MSA data directly from a caller-owned memory buffer via
 *        @c dg_mopen_mem() (zero-copy).
 *
 * Caller must keep @p buf alive until navdb_msa_unload(), another load call,
 * or navdb_msa_shutdown().
 *
 * @param buf Pointer to raw @c msa.txt text bytes.
 * @param len Byte length of @p buf.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, or ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_msa_load_from_mem(const void *buf, size_t len);

/**
 * @brief Unmap @c msa.txt and clear the MSA ::multimap index.
 */
void EXPORT navdb_msa_unload(void);

/**
 * @brief Test whether an @c msa.txt file map is currently open and indexed.
 * @return @c 1 if loaded, @c 0 otherwise.
 */
int EXPORT navdb_msa_is_loaded(void);

/**
 * @brief Return a read-only pointer to the active @c msa.txt ::dg_filemap.
 * @return Active ::dg_filemap pointer, or @c NULL if not loaded.
 */
const dg_filemap EXPORT *navdb_msa_get_filemap(void);

/**
 * @brief Return the MSA ::multimap (uppercase center ID keys mapping to
 *        ::navdb_msa_block byte-offset spans).
 * @return Pointer to the MSA ::multimap, or @c NULL if never initialized.
 */
multimap EXPORT *navdb_msa_get_index(void);

/**
 * @brief Cast an MSA ::multimap value pointer to its ::navdb_msa_block descriptor.
 * @param mm_val Value pointer from @c mmap_getfirstchild() / @c mmap_getnextchild().
 * @return Read-only pointer to ::navdb_msa_block, or @c NULL if @p mm_val is @c NULL.
 */
const navdb_msa_block EXPORT *navdb_msa_val_block(const void *mm_val);

/**
 * @brief Return the total number of MSA rows indexed from @c msa.txt.
 * @return Total MSA row count.
 */
size_t EXPORT navdb_msa_count(void);

/**
 * @brief Return the number of unique MSA center IDs indexed from @c msa.txt.
 * @return Unique center ID key count in navdb_msa_get_index().
 */
size_t EXPORT navdb_msa_center_count(void);

/* =========================================================================
 * Fast on-demand retrieval & auto-router terrain-clearance queries
 * ========================================================================= */

/**
 * @brief Retrieve all MSA records for @p center_id on demand from @c msa.txt.
 *
 * Pass @p section_filter == ::NAVDB_MSA_SEC_ANY (0) for all sections, or one
 * of ::NAVDB_MSA_SEC_AIRPORT (@c 'P'), ::NAVDB_MSA_SEC_NAVAID (@c 'D'), or
 * ::NAVDB_MSA_SEC_ENROUTE (@c 'E'). Pass @p out_msas == @c NULL or
 * @p max_msas == @c 0 to query the matching count.
 *
 * @param center_id      MSA center identifier (case-insensitive, e.g. @c "VTBS", @c "ABQ").
 * @param section_filter Optional ARINC 424 section filter (0 for any).
 * @param out_msas       Optional caller array receiving decoded ::navdb_msa records.
 * @param max_msas       Capacity of @p out_msas in elements.
 * @return Total matching MSA records for @p center_id (may exceed @p max_msas).
 */
size_t EXPORT navdb_msa_read(const char *center_id,
                             char section_filter,
                             navdb_msa *out_msas,
                             size_t max_msas);

/**
 * @brief Convenience wrapper calling navdb_msa_read() for any loaded ::navdb_node,
 *        automatically mapping @c node->kind to the matching ARINC 424 section
 *        (@c 'P' for APT, @c 'D' for VOR/NDB, @c 'E' for INT/FIX).
 *
 * @param node     Pointer to a loaded ::navdb_node.
 * @param out_msas Optional caller array receiving decoded ::navdb_msa records.
 * @param max_msas Capacity of @p out_msas in elements.
 * @return Total matching MSA records for @p node.
 */
size_t EXPORT navdb_msa_read_node(const navdb_node *node,
                                  navdb_msa *out_msas,
                                  size_t max_msas);

/**
 * @brief Evaluate the applicable minimum sector altitude (feet MSL) inside
 *        @p msa for a given inbound (to-station) bearing in degrees.
 *
 * Handles single-sector 360-degree MSAs and multi-sector clockwise wrap-around
 * across 360/0 degrees seamlessly.
 *
 * @param msa                 Pointer to a decoded ::navdb_msa record.
 * @param inbound_bearing_deg Inbound bearing toward the MSA center in degrees.
 * @return Sector minimum altitude in feet MSL, or @c 0 on invalid arguments.
 */
int EXPORT navdb_msa_sector_altitude(const navdb_msa *msa,
                                     double inbound_bearing_deg);

/**
 * @brief Query the conservative (highest) MSA in feet MSL for @p center_id
 *        along @p inbound_bearing_deg directly from @c msa.txt with zero heap
 *        allocation.
 *
 * @param center_id           MSA center identifier (case-insensitive).
 * @param section_filter      Optional section filter (0 for any, or @c 'P'/@c 'D'/@c 'E').
 * @param inbound_bearing_deg Inbound bearing toward the MSA center in degrees.
 * @return Highest applicable MSA in feet MSL, or @c 0 if none found.
 */
int EXPORT navdb_msa_altitude_for_bearing(const char *center_id,
                                          char section_filter,
                                          double inbound_bearing_deg);

/**
 * @brief Evaluate the conservative MSA in feet MSL around @p center_node at
 *        geographic position (@p lat, @p lon) for auto-router clearance checks.
 *
 * Computes great-circle distance and inbound bearing from (@p lat, @p lon) to
 * @p center_node via @c e6b_gcdist(). Returns @c 0 if (@p lat, @p lon) lies
 * outside the MSA radius of every matching record for @p center_node (or if
 * no MSA is published for @p center_node). When overhead @p center_node
 * (distance < 1 m), returns the conservative @c max_alt_ft.
 *
 * @param center_node Loaded ::navdb_node serving as the MSA center.
 * @param lat         Aircraft / query latitude in decimal degrees.
 * @param lon         Aircraft / query longitude in decimal degrees.
 * @return Required minimum sector altitude in feet MSL, or @c 0 if outside radius / none.
 */
int EXPORT navdb_msa_altitude_at_point(const navdb_node *center_node,
                                       double lat,
                                       double lon);

/**
 * @brief Compute the conservative minimum safe altitude (feet MSL) required
 *        across a route leg from @p from_node to @p to_node by evaluating
 *        published MSAs on both endpoints along the leg's departure and arrival
 *        bearings.
 *
 * @param from_node Origin ::navdb_node vertex.
 * @param to_node   Destination ::navdb_node vertex.
 * @return Highest required endpoint MSA in feet MSL, or @c 0 if neither endpoint has an MSA.
 */
int EXPORT navdb_msa_leg_min_altitude(const navdb_node *from_node,
                                      const navdb_node *to_node);

/**
 * @brief Unmap @c msa.txt and destroy the MSA ::multimap index.
 *
 * Idempotent. Called automatically by navdb_shutdown().
 */
void EXPORT navdb_msa_shutdown(void);

#ifdef __cplusplus
}
#endif

/**
 * @example sample_msa.c
 * Standalone memory-mapped Minimum Sector Altitude (@c msa.txt) multimap
 * indexer, clockwise sector bearing evaluation, point & route-leg auto-router
 * clearance queries, and runtime reload test suite (Valgrind-clean).
 */

#endif /* NAVDB_MSA_H */
