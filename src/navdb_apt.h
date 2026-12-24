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
 * @file navdb_apt.h
 * @brief Memory-mapped (@c dg_filemap) Airports (@c apts.txt) and Airport
 *        Communications (@c aptcomms.txt) database handlers.
 *
 * ### Airports (@c apts.txt)
 * - Keeps @c apts.txt memory-mapped via @c dg_filemap without loading full
 *   airport names or runway lists into RAM.
 * - Links every airport as a ::NAVDB_KIND_APT vertex in navdb_get_graph() and
 *   indexes all airports in both a local 1-/2-char prefix ::multimap
 *   (navdb_apt_get_index()) and the global cross-category index
 *   (navdb_get_global_index()).
 * - Supports single-pass GUI array binding via @c on_node_added_cb and O(1)
 *   on-demand airport + runway decoding via navdb_apt_read_record() and
 *   navdb_apt_read_runways().
 *
 * ### Airport Communications (@c aptcomms.txt)
 * - Keeps @c aptcomms.txt memory-mapped independently via @c dg_filemap.
 * - Indexes each airport ICAO directly in a ::multimap (navdb_apt_comms_get_index())
 *   mapping each ICAO key to one or more ::navdb_comm_block byte-offset spans.
 * - Frequencies, service indicators, coordinates, magnetic variation, and
 *   optional sectorization bearings are decoded strictly on demand via
 *   navdb_apt_read_comms() or navdb_apt_read_comms_node().
 */

#ifndef NAVDB_APT_H
#define NAVDB_APT_H

#include "libnavdb.h"

/**
 * @defgroup navdb_apt_limits Airport & Communication Field Buffer Sizes
 * @{
 */
#define NAVDB_RWY_ID_MAX       12 /**< Max runway designator buffer size (e.g. "02L", "04W"). */
#define NAVDB_COMM_TYPE_MAX     8 /**< Max ARINC comm type buffer size (e.g. "TWR", "GND", "APP"). */
#define NAVDB_COMM_SVC_MAX      8 /**< Max ARINC 424 service indicator buffer size (e.g. "CP", "F R"). */
#define NAVDB_COMM_SECTOR_MAX   8 /**< Max sectorization bearings buffer size (e.g. "011109"). */
/** @} */

/**
 * @struct navdb_runway
 * @brief Single runway end decoded on demand from @c apts.txt via
 *        navdb_apt_read_runways().
 *
 * Fields are ordered largest-alignment-first (48 bytes exact on 32-bit and
 * 64-bit targets, zero internal padding).
 */
typedef struct navdb_runway {
    double lat;                      /**< Runway threshold latitude in decimal degrees. */
    double lon;                      /**< Runway threshold longitude in decimal degrees. */
    double ils_freq;                 /**< ILS/LOC frequency in MHz (0.0 when @c has_ils == 0). */
    int    length_ft;                /**< Runway length in feet. */
    int    heading;                  /**< Runway heading in degrees (1..360). */
    int    has_ils;                  /**< Non-zero if an ILS/LOC frequency is present, 0 otherwise. */
    char   id[NAVDB_RWY_ID_MAX];     /**< Uppercase runway designator (e.g. "01", "02L", "04W"). */
} navdb_runway;

/**
 * @struct navdb_airport
 * @brief Full airport header decoded on demand from the open @c apts.txt
 *        ::dg_filemap via navdb_apt_read_record().
 */
typedef struct navdb_airport {
    double lat;                      /**< Airport reference point latitude in decimal degrees. */
    double lon;                      /**< Airport reference point longitude in decimal degrees. */
    size_t file_offset;              /**< Byte offset of the record line in @c apts.txt. */
    size_t line_len;                 /**< Byte length of the record line (excl. CR/LF). */
    size_t runway_count;             /**< Number of runway ends listed on this airport line. */
    int    elevation_ft;             /**< Field elevation in feet MSL (may be negative). */
    char   id[NAVDB_ID_MAX];         /**< Uppercase ICAO airport identifier (e.g. "VTBS"). */
    char   name[NAVDB_NAME_MAX];     /**< Airport name from @c apts.txt (e.g. "SUVARNABHUMI_INTL"). */
} navdb_airport;

/**
 * @struct navdb_comm_block
 * @brief Contiguous byte-range value payload stored under each ICAO key in
 *        navdb_apt_comms_get_index().
 */
typedef struct navdb_comm_block {
    size_t file_offset; /**< Byte offset of the first comm line in this block inside @c aptcomms.txt. */
    size_t block_len;   /**< Contiguous byte span of this ICAO's comm lines in @c aptcomms.txt. */
    size_t count;       /**< Number of valid comm lines contained in this block. */
} navdb_comm_block;

/**
 * @struct navdb_apt_comm
 * @brief Single airport communication frequency record decoded on demand from
 *        the open @c aptcomms.txt ::dg_filemap via navdb_apt_read_comms().
 *
 * Fields are ordered largest-alignment-first with zero internal padding across
 * 32-bit and 64-bit C, C++, and Delphi/FPC targets.
 */
typedef struct navdb_apt_comm {
    double freq;                            /**< Frequency (VHF/UHF in MHz, HF in kHz, e.g. 121.71 or 11339.00). */
    double lat;                             /**< Transmitter/airport latitude in decimal degrees. */
    double lon;                             /**< Transmitter/airport longitude in decimal degrees. */
    double mag_var;                         /**< Magnetic variation in degrees from @c aptcomms.txt. */
    size_t file_offset;                     /**< Byte offset of this comm line in @c aptcomms.txt. */
    size_t line_len;                        /**< Byte length of this comm line (excl. CR/LF). */
    char   icao[NAVDB_ID_MAX];              /**< Uppercase airport ICAO identifier (e.g. "EGLL"). */
    char   type[NAVDB_COMM_TYPE_MAX];       /**< ARINC comm type code (e.g. "TWR", "GND", "APP", "ATI", "UNI"). */
    char   service[NAVDB_COMM_SVC_MAX];     /**< Optional ARINC 424 service indicator (e.g. "C", "CP", "F R", "I M"). */
    char   sector[NAVDB_COMM_SECTOR_MAX];   /**< Optional sectorization bearings (e.g. "011109"), or "". */
} navdb_apt_comm;

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Airports (apts.txt) lifecycle, indexing & on-demand record/runway decode
 * ========================================================================= */

/**
 * @brief Open and memory-map @c apts.txt using a narrow path, linking every
 *        airport into navdb_get_graph() and indexing all airports in local
 *        and global 1-/2-char prefix ::multimap indexes.
 *
 * If an airport file is already loaded, navdb_apt_unload() is called first
 * (preserving VOR, NDB, INT, FIX, AWY, and @c aptcomms.txt).
 *
 * @param filename      NUL-terminated path to @c apts.txt.
 * @param on_node_added Optional GUI callback invoked once per indexed airport
 *                      ::navdb_node (pass @c NULL to skip, or use global hook).
 * @param user_ctx      Opaque caller context pointer forwarded to @p on_node_added.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, ::NAVDB_ERR_IO, or
 *         ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_apt_load_from_file(const char *filename,
                                    navdb_node_added_cb on_node_added,
                                    void *user_ctx);

/**
 * @brief Open and memory-map @c apts.txt using a wide (@c wchar_t) path.
 *
 * Windows NT native Unicode counterpart using @c dg_mopen_w().
 *
 * @param filename      NUL-terminated wide path to @c apts.txt.
 * @param on_node_added Optional GUI callback (or @c NULL).
 * @param user_ctx      Opaque caller context pointer forwarded to @p on_node_added.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, ::NAVDB_ERR_IO, or
 *         ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_apt_load_from_file_w(const wchar_t *filename,
                                      navdb_node_added_cb on_node_added,
                                      void *user_ctx);

/**
 * @brief Load airports directly from a caller-owned memory buffer via
 *        @c dg_mopen_mem() (zero-copy).
 *
 * Caller must keep @p buf alive until navdb_apt_unload(), another load call,
 * or navdb_apt_shutdown().
 *
 * @param buf           Pointer to raw @c apts.txt text bytes.
 * @param len           Byte length of @p buf.
 * @param on_node_added Optional GUI callback (or @c NULL).
 * @param user_ctx      Opaque caller context pointer forwarded to @p on_node_added.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, or ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_apt_load_from_mem(const void *buf,
                                   size_t len,
                                   navdb_node_added_cb on_node_added,
                                   void *user_ctx);

/**
 * @brief Unmap @c apts.txt and selectively remove all ::NAVDB_KIND_APT
 *        vertices from navdb_get_graph() and both ::multimap indexes.
 *
 * Leaves all loaded VOR, NDB, INT, FIX, AWY, and @c aptcomms.txt data intact.
 */
void EXPORT navdb_apt_unload(void);

/**
 * @brief Test whether an @c apts.txt file map is currently open and indexed.
 * @return @c 1 if loaded, @c 0 otherwise.
 */
int EXPORT navdb_apt_is_loaded(void);

/**
 * @brief Return a read-only pointer to the active @c apts.txt ::dg_filemap.
 * @return Active ::dg_filemap pointer, or @c NULL if not loaded.
 */
const dg_filemap EXPORT *navdb_apt_get_filemap(void);

/**
 * @brief Decode full airport header fields on demand in O(1) from the open
 *        @c apts.txt ::dg_filemap using @p node->file_offset.
 *
 * @param node    Pointer to a ::navdb_node with @c kind == ::NAVDB_KIND_APT.
 * @param out_rec Output structure populated with decoded airport details.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, ::NAVDB_ERR_IO, or
 *         ::NAVDB_ERR_FORMAT.
 */
int EXPORT navdb_apt_read_record(const navdb_node *node, navdb_airport *out_rec);

/**
 * @brief Decode all runway ends of an airport directly from the open
 *        @c apts.txt ::dg_filemap in O(R) time with zero heap allocation.
 *
 * Pass @p out_rwys == @c NULL or @p max_rwys == @c 0 to query the runway count
 * without writing records.
 *
 * @param node     Pointer to a ::navdb_node with @c kind == ::NAVDB_KIND_APT.
 * @param out_rwys Optional caller buffer receiving decoded ::navdb_runway records.
 * @param max_rwys Capacity of @p out_rwys in elements.
 * @return Total number of runway ends on this airport (may exceed @p max_rwys),
 *         or @c 0 on invalid arguments or if @c apts.txt is not loaded.
 */
size_t EXPORT navdb_apt_read_runways(const navdb_node *node,
                                     navdb_runway *out_rwys,
                                     size_t max_rwys);

/**
 * @brief Return the airport-only 1-/2-char prefix ::multimap index.
 * @return Pointer to the airport ::multimap, or @c NULL if never initialized.
 */
multimap EXPORT *navdb_apt_get_index(void);

/**
 * @brief Return the total number of loaded airports.
 * @return Airport count.
 */
size_t EXPORT navdb_apt_count(void);

/**
 * @brief Return the @p index-th airport ::navdb_node pointer (O(1)).
 * @param index Zero-based index in @c [0, navdb_apt_count()).
 * @return Pointer to ::navdb_node, or @c NULL if out of bounds.
 */
navdb_node EXPORT *navdb_apt_at(size_t index);

/**
 * @brief Return read-only access to the sorted airport ::parray.
 * @return Pointer to the airport ::parray, or @c NULL if not initialized.
 */
const parray EXPORT *navdb_apt_array(void);

/**
 * @brief Search airports via callback (exact ICAO or prefix match, e.g. @c "VT").
 *
 * @param id          Airport ICAO code or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ICAO match; zero for prefix match.
 * @param visit       Optional visitor callback (if @c NULL, counts matches only).
 * @param user_ctx    Opaque context pointer forwarded to @p visit.
 * @return Number of matching airports visited/counted.
 */
size_t EXPORT navdb_apt_find(const char *id,
                             int exact_match,
                             navdb_visit_fn visit,
                             void *user_ctx);

/**
 * @brief Search airports and collect matched ::navdb_node pointers into @p out_nodes.
 *
 * @param id          Airport ICAO code or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ICAO match; zero for prefix match.
 * @param out_nodes   Caller-owned ::parray cleared and populated with matches.
 * @return Number of matching airports collected.
 */
size_t EXPORT navdb_apt_search(const char *id,
                               int exact_match,
                               parray *out_nodes);

/**
 * @brief Direct exact-ICAO airport lookup (case-insensitive, e.g. @c "VTBS").
 *
 * @param icao Exact airport ICAO code.
 * @return Matching ::navdb_node pointer, or @c NULL if not found.
 */
navdb_node EXPORT *navdb_apt_find_exact(const char *icao);

/**
 * @brief Locate the geographically nearest airport matching @p id via @c e6b_gcdist().
 *
 * @param id          Airport ICAO code or prefix (case-insensitive).
 * @param lat         Reference latitude in decimal degrees.
 * @param lon         Reference longitude in decimal degrees.
 * @param exact_match Non-zero for exact ICAO match; zero for prefix match.
 * @param out_dist_m  Optional output receiving great-circle distance in metres (may be @c NULL).
 * @return Nearest matching ::navdb_node pointer, or @c NULL if none found.
 */
navdb_node EXPORT *navdb_apt_find_nearest(const char *id,
                                          double lat,
                                          double lon,
                                          int exact_match,
                                          double *out_dist_m);

/* =========================================================================
 * Airport Communications (aptcomms.txt) multimap indexer & on-demand decode
 * ========================================================================= */

/**
 * @brief Open and memory-map @c aptcomms.txt using a narrow path, indexing
 *        every airport ICAO's byte block(s) in a ::multimap for O(log N)
 *        on-demand retrieval.
 *
 * Independent of @c apts.txt: may be loaded, unloaded, or reloaded in any order.
 *
 * @param filename NUL-terminated path to @c aptcomms.txt.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, ::NAVDB_ERR_IO, or
 *         ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_apt_comms_load_from_file(const char *filename);

/**
 * @brief Open and memory-map @c aptcomms.txt using a wide (@c wchar_t) path.
 *
 * Windows NT native Unicode counterpart using @c dg_mopen_w().
 *
 * @param filename NUL-terminated wide path to @c aptcomms.txt.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, ::NAVDB_ERR_IO, or
 *         ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_apt_comms_load_from_file_w(const wchar_t *filename);

/**
 * @brief Load airport communications directly from a caller-owned memory
 *        buffer via @c dg_mopen_mem() (zero-copy).
 *
 * Caller must keep @p buf alive until navdb_apt_comms_unload(), another load
 * call, or navdb_apt_comms_shutdown().
 *
 * @param buf Pointer to raw @c aptcomms.txt text bytes.
 * @param len Byte length of @p buf.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, or ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_apt_comms_load_from_mem(const void *buf, size_t len);

/**
 * @brief Unmap @c aptcomms.txt and clear the airport communications ::multimap.
 *
 * Leaves @c apts.txt and all other loaded modules untouched.
 */
void EXPORT navdb_apt_comms_unload(void);

/**
 * @brief Test whether an @c aptcomms.txt file map is currently open and indexed.
 * @return @c 1 if loaded, @c 0 otherwise.
 */
int EXPORT navdb_apt_comms_is_loaded(void);

/**
 * @brief Return a read-only pointer to the active @c aptcomms.txt ::dg_filemap.
 * @return Active ::dg_filemap pointer, or @c NULL if not loaded.
 */
const dg_filemap EXPORT *navdb_apt_comms_get_filemap(void);

/**
 * @brief Return the airport communications ::multimap (exact uppercase ICAO
 *        keys mapping to ::navdb_comm_block byte-offset spans).
 * @return Pointer to the comms ::multimap, or @c NULL if never initialized.
 */
multimap EXPORT *navdb_apt_comms_get_index(void);

/**
 * @brief Cast a comm ::multimap value pointer to its ::navdb_comm_block descriptor.
 *
 * @param mm_val Value pointer from @c mmap_getfirstchild() / @c mmap_getnextchild().
 * @return Read-only pointer to ::navdb_comm_block, or @c NULL if @p mm_val is @c NULL.
 */
const navdb_comm_block EXPORT *navdb_apt_comms_val_block(const void *mm_val);

/**
 * @brief Return the total number of communication lines indexed from @c aptcomms.txt.
 * @return Total comm record count.
 */
size_t EXPORT navdb_apt_comms_count(void);

/**
 * @brief Return the number of unique airports indexed in @c aptcomms.txt.
 * @return Unique airport ICAO key count in navdb_apt_comms_get_index().
 */
size_t EXPORT navdb_apt_comms_airport_count(void);

/**
 * @brief Retrieve all communication frequencies for airport @p icao on demand
 *        from the open @c aptcomms.txt ::dg_filemap via navdb_apt_comms_get_index().
 *
 * Pass @p out_comms == @c NULL or @p max_comms == @c 0 to query the exact comm
 * count in O(log N) without parsing any lines.
 *
 * @param icao      Airport ICAO identifier (case-insensitive, e.g. @c "VTBS", @c "EGLL").
 * @param out_comms Optional caller array receiving decoded ::navdb_apt_comm records.
 * @param max_comms Capacity of @p out_comms in elements.
 * @return Total number of comm entries for @p icao (may exceed @p max_comms),
 *         or @c 0 if @p icao has no entries or @c aptcomms.txt is not loaded.
 */
size_t EXPORT navdb_apt_read_comms(const char *icao,
                                   navdb_apt_comm *out_comms,
                                   size_t max_comms);

/**
 * @brief Convenience wrapper calling navdb_apt_read_comms() for an airport
 *        ::navdb_node (@c kind == ::NAVDB_KIND_APT).
 *
 * @param apt_node  Pointer to a ::navdb_node with @c kind == ::NAVDB_KIND_APT.
 * @param out_comms Optional caller array receiving decoded ::navdb_apt_comm records.
 * @param max_comms Capacity of @p out_comms in elements.
 * @return Total number of comm entries for @p apt_node, or @c 0 if invalid/none.
 */
size_t EXPORT navdb_apt_read_comms_node(const navdb_node *apt_node,
                                        navdb_apt_comm *out_comms,
                                        size_t max_comms);

/**
 * @brief Unmap @c aptcomms.txt and destroy the communications ::multimap.
 *
 * Idempotent. Called automatically by navdb_apt_shutdown().
 */
void EXPORT navdb_apt_comms_shutdown(void);

/**
 * @brief Unmap both @c apts.txt and @c aptcomms.txt and destroy all airport
 *        indexes and arrays.
 *
 * Idempotent. Called automatically by navdb_shutdown().
 */
void EXPORT navdb_apt_shutdown(void);

#ifdef __cplusplus
}
#endif

/**
 * @example sample_apt.c
 * Standalone memory-mapped Airports (@c apts.txt) + runways and Airport
 * Communications (@c aptcomms.txt) multimap on-demand retrieval, GUI callback,
 * global indexer, and selective reload test suite (Valgrind-clean).
 */

#endif /* NAVDB_APT_H */
