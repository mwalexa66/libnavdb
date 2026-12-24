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
 * @file navdb_navaid.h
 * @brief Memory-mapped (@c dg_filemap) VOR and NDB database handler (@c navs.txt)
 *        linked directly into the shared ::digraph, per-category ::multimap
 *        indexes, global ::multimap indexer, and GUI renderer ::parray lists.
 *
 * Keeps @c navs.txt memory-mapped via ::dg_filemap without loading full station
 * descriptions, frequencies, or region codes into RAM. Each VOR and NDB record
 * is registered as a lightweight ::navdb_node vertex in navdb_get_graph(),
 * indexed in @c navdb_vor_get_index() / @c navdb_ndb_get_index() and in
 * navdb_get_global_index(), and appended to flat GUI-friendly ::parray lists
 * (navdb_vor_at() / navdb_ndb_at()).
 *
 * Full record details (station name, frequency, ICAO region code) are parsed
 * on demand in O(1) directly from the active ::dg_filemap via
 * navdb_nav_read_record(). Calling navdb_nav_load_from_file() or
 * navdb_nav_load_from_file_w() again at any time cleanly unloads and unmaps
 * the previous dataset before opening the new file.
 */

#ifndef NAVDB_NAVAID_H
#define NAVDB_NAVAID_H

#include "libnavdb.h"

/**
 * @struct navdb_navaid
 * @brief Full VOR or NDB record decoded on demand from the mapped @c navs.txt file.
 *
 * Fields are ordered largest-alignment-first (128 bytes total, zero internal
 * padding) for deterministic C / C++ / Delphi / FPC binary layout.
 */
typedef struct navdb_navaid {
    double       lat;                      /**< Latitude in decimal degrees (-90..+90). */
    double       lon;                      /**< Longitude in decimal degrees (-180..+180). */
    double       freq;                     /**< Frequency (MHz for VOR, kHz for NDB). */
    double       alt;                      /**< Station elevation in feet (0.0 in @c navs.txt). */
    unsigned int kind;                     /**< ::NAVDB_KIND_VOR or ::NAVDB_KIND_NDB. */
    char         id[NAVDB_ID_MAX];         /**< Uppercase ICAO / navaid identifier. */
    char         region[NAVDB_REGION_MAX]; /**< Uppercase 3-letter ICAO region/country code. */
    char         name[NAVDB_NAME_MAX];     /**< Station name/description from @c navs.txt. */
} navdb_navaid;

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * File-map lifecycle & runtime reload (POSIX narrow & Windows NT wide)
 * ========================================================================= */

/**
 * @brief Open and memory-map @c navs.txt using a narrow path, indexing all
 *        VOR and NDB records into the shared ::digraph and ::multimap indexes.
 *
 * Keeps the ::dg_filemap open for O(1) on-demand retrieval via
 * navdb_nav_read_record(). If a previous navaids file was already loaded, it
 * is cleanly unloaded and unmapped first (without disturbing other loaded
 * database categories such as airports or intersections).
 *
 * @param filename      NUL-terminated path to @c navs.txt.
 * @param on_node_added Optional callback invoked for each VOR/NDB right after
 *                      it is linked in ::digraph and indexed in the global and
 *                      category ::multimap indexes (pass @c NULL to skip, or to
 *                      use the hook registered via navdb_set_node_added_cb()).
 * @param user_ctx      Opaque caller context pointer forwarded to @p on_node_added.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID if @p filename is
 *         @c NULL or empty, ::NAVDB_ERR_IO if the file cannot be mapped, or
 *         ::NAVDB_ERR_NOMEM on allocation failure.
 */
int EXPORT navdb_nav_load_from_file(const char *filename,
                                    navdb_node_added_cb on_node_added,
                                    void *user_ctx);

/**
 * @brief Open and memory-map @c navs.txt using a wide (@c wchar_t) path.
 *
 * Windows NT native Unicode counterpart using @c dg_mopen_w() (with automatic
 * `\\?\` extended-length path promotion on Windows and UTF-8 transcoding on
 * POSIX). Reloads cleanly if a previous navaids file was already open.
 *
 * @param filename      NUL-terminated wide path to @c navs.txt.
 * @param on_node_added Optional callback invoked for each newly indexed node
 *                      (pass @c NULL to skip, or to use the global hook).
 * @param user_ctx      Opaque caller context pointer forwarded to @p on_node_added.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, ::NAVDB_ERR_IO, or
 *         ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_nav_load_from_file_w(const wchar_t *filename,
                                      navdb_node_added_cb on_node_added,
                                      void *user_ctx);

/**
 * @brief Index VOR and NDB records from a caller-owned memory buffer via
 *        @c dg_mopen_mem() (zero-copy).
 *
 * Caller must keep @p buf alive until navdb_nav_unload(), another load call,
 * or navdb_nav_shutdown().
 *
 * @param buf           Pointer to raw @c navs.txt text bytes.
 * @param len           Byte length of @p buf.
 * @param on_node_added Optional callback invoked for each newly indexed node
 *                      (pass @c NULL to skip, or to use the global hook).
 * @param user_ctx      Opaque caller context pointer forwarded to @p on_node_added.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, or ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_nav_load_from_mem(const void *buf,
                                   size_t len,
                                   navdb_node_added_cb on_node_added,
                                   void *user_ctx);

/**
 * @brief Unmap @c navs.txt and remove all VOR and NDB nodes from the shared
 *        ::digraph, global ::multimap, per-kind ::multimap indexes, and GUI
 *        ::parray lists.
 *
 * Leaves any other loaded database categories (e.g., airports, intersections)
 * intact. Safe to call when not loaded.
 */
void EXPORT navdb_nav_unload(void);

/**
 * @brief Test whether a @c navs.txt file map is currently open and indexed.
 *
 * @return @c 1 if loaded, @c 0 otherwise.
 */
int EXPORT navdb_nav_is_loaded(void);

/**
 * @brief Return a read-only pointer to the active @c navs.txt ::dg_filemap.
 *
 * @return Active ::dg_filemap pointer, or @c NULL if not currently loaded.
 */
const dg_filemap EXPORT *navdb_nav_get_filemap(void);

/* =========================================================================
 * On-demand O(1) record retrieval from the open dg_filemap
 * ========================================================================= */

/**
 * @brief Decode the full VOR or NDB record for @p node directly from the open
 *        ::dg_filemap in O(1) time (zero heap allocations, read-only).
 *
 * @param node    Pointer to a loaded ::navdb_node of kind ::NAVDB_KIND_VOR or
 *                ::NAVDB_KIND_NDB (e.g., from a GUI array @c .data field or search).
 * @param out_rec Caller-owned ::navdb_navaid structure receiving decoded fields.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID if arguments are invalid
 *         or @p node is not a VOR/NDB, ::NAVDB_ERR_IO if @c navs.txt is not loaded
 *         or offsets are out of bounds, or ::NAVDB_ERR_FORMAT on parse error.
 */
int EXPORT navdb_nav_read_record(const navdb_node *node, navdb_navaid *out_rec);

/* =========================================================================
 * GUI renderer arrays & per-category multimap index accessors
 * ========================================================================= */

/**
 * @brief Return the VOR-only @c libdglib ::multimap index (keyed by uppercase ID).
 *
 * @return Pointer to the VOR ::multimap, or @c NULL if never initialized/loaded.
 */
multimap EXPORT *navdb_vor_get_index(void);

/**
 * @brief Return the NDB-only @c libdglib ::multimap index (keyed by uppercase ID).
 *
 * @return Pointer to the NDB ::multimap, or @c NULL if never initialized/loaded.
 */
multimap EXPORT *navdb_ndb_get_index(void);

/**
 * @brief Return the number of loaded VOR stations.
 * @return Count of VOR nodes.
 */
size_t EXPORT navdb_vor_count(void);

/**
 * @brief Return the @p index-th VOR ::navdb_node pointer (O(1) for GUI array binding).
 *
 * @param index Zero-based index in @c [0, navdb_vor_count()).
 * @return Pointer to the ::navdb_node vertex, or @c NULL if out of bounds.
 */
navdb_node EXPORT *navdb_vor_at(size_t index);

/**
 * @brief Return read-only access to the internal VOR ::parray of ::navdb_node pointers.
 *
 * @return Pointer to the VOR ::parray, or @c NULL if not initialized.
 */
const parray EXPORT *navdb_vor_array(void);

/**
 * @brief Return the number of loaded NDB stations.
 * @return Count of NDB nodes.
 */
size_t EXPORT navdb_ndb_count(void);

/**
 * @brief Return the @p index-th NDB ::navdb_node pointer (O(1) for GUI array binding).
 *
 * @param index Zero-based index in @c [0, navdb_ndb_count()).
 * @return Pointer to the ::navdb_node vertex, or @c NULL if out of bounds.
 */
navdb_node EXPORT *navdb_ndb_at(size_t index);

/**
 * @brief Return read-only access to the internal NDB ::parray of ::navdb_node pointers.
 *
 * @return Pointer to the NDB ::parray, or @c NULL if not initialized.
 */
const parray EXPORT *navdb_ndb_array(void);

/**
 * @brief Return the combined count of loaded VOR and NDB stations.
 * @return @c navdb_vor_count() + @c navdb_ndb_count().
 */
size_t EXPORT navdb_nav_count(void);

/* =========================================================================
 * Fast O(log K) VOR, NDB, and combined navaid searches
 * ========================================================================= */

/**
 * @brief Search VOR stations via callback (exact or prefix match).
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param visit       Optional visitor callback (if @c NULL, counts matches only).
 * @param user_ctx    Opaque caller context pointer forwarded to @p visit.
 * @return Number of matching VOR nodes visited/counted.
 */
size_t EXPORT navdb_vor_find(const char *id,
                             int exact_match,
                             navdb_visit_fn visit,
                             void *user_ctx);

/**
 * @brief Search VOR stations and collect matched ::navdb_node pointers into @p out_nodes.
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param out_nodes   Caller-owned ::parray cleared and populated with matches.
 * @return Number of matching VOR nodes collected.
 */
size_t EXPORT navdb_vor_search(const char *id,
                               int exact_match,
                               parray *out_nodes);

/**
 * @brief Locate the nearest VOR station matching @p id to (@p lat, @p lon).
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param lat         Reference latitude in decimal degrees.
 * @param lon         Reference longitude in decimal degrees.
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param out_dist_m  Optional output receiving great-circle distance in metres (may be @c NULL).
 * @return Nearest matching VOR ::navdb_node pointer, or @c NULL if none found.
 */
navdb_node EXPORT *navdb_vor_find_nearest(const char *id,
                                          double lat,
                                          double lon,
                                          int exact_match,
                                          double *out_dist_m);

/**
 * @brief Search NDB stations via callback (exact or prefix match).
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param visit       Optional visitor callback (if @c NULL, counts matches only).
 * @param user_ctx    Opaque caller context pointer forwarded to @p visit.
 * @return Number of matching NDB nodes visited/counted.
 */
size_t EXPORT navdb_ndb_find(const char *id,
                             int exact_match,
                             navdb_visit_fn visit,
                             void *user_ctx);

/**
 * @brief Search NDB stations and collect matched ::navdb_node pointers into @p out_nodes.
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param out_nodes   Caller-owned ::parray cleared and populated with matches.
 * @return Number of matching NDB nodes collected.
 */
size_t EXPORT navdb_ndb_search(const char *id,
                               int exact_match,
                               parray *out_nodes);

/**
 * @brief Locate the nearest NDB station matching @p id to (@p lat, @p lon).
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param lat         Reference latitude in decimal degrees.
 * @param lon         Reference longitude in decimal degrees.
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param out_dist_m  Optional output receiving great-circle distance in metres (may be @c NULL).
 * @return Nearest matching NDB ::navdb_node pointer, or @c NULL if none found.
 */
navdb_node EXPORT *navdb_ndb_find_nearest(const char *id,
                                          double lat,
                                          double lon,
                                          int exact_match,
                                          double *out_dist_m);

/**
 * @brief Search VOR and/or NDB stations via callback filtered by @p wanted_flags.
 *
 * Pass ::NAVDB_KIND_VOR, ::NAVDB_KIND_NDB, or
 * @c (NAVDB_KIND_VOR | NAVDB_KIND_NDB) for @p wanted_flags.
 *
 * @param id           Search ID or prefix (case-insensitive).
 * @param exact_match  Non-zero for exact ID match; zero for prefix match.
 * @param wanted_flags Bitmask combining ::NAVDB_KIND_VOR and/or ::NAVDB_KIND_NDB.
 * @param visit        Optional visitor callback (if @c NULL, counts matches only).
 * @param user_ctx     Opaque caller context pointer forwarded to @p visit.
 * @return Number of matching navaid nodes visited/counted.
 */
size_t EXPORT navdb_nav_find(const char *id,
                             int exact_match,
                             unsigned int wanted_flags,
                             navdb_visit_fn visit,
                             void *user_ctx);

/**
 * @brief Search VOR and/or NDB stations into @p out_nodes (upgrade of
 *        @c TNavData.getNavaids()).
 *
 * @param id           Search ID or prefix (case-insensitive).
 * @param exact_match  Non-zero for exact ID match; zero for prefix match.
 * @param wanted_flags Bitmask combining ::NAVDB_KIND_VOR and/or ::NAVDB_KIND_NDB.
 * @param out_nodes    Caller-owned ::parray cleared and populated with matches.
 * @return Number of matching navaid nodes collected.
 */
size_t EXPORT navdb_nav_search(const char *id,
                               int exact_match,
                               unsigned int wanted_flags,
                               parray *out_nodes);

/**
 * @brief Locate the nearest VOR and/or NDB station matching @p id to (@p lat, @p lon)
 *        (upgrade of @c TNavData.LookupNearestNavaidId()).
 *
 * @param id           Search ID or prefix (case-insensitive).
 * @param lat          Reference latitude in decimal degrees.
 * @param lon          Reference longitude in decimal degrees.
 * @param exact_match  Non-zero for exact ID match; zero for prefix match.
 * @param wanted_flags Bitmask combining ::NAVDB_KIND_VOR and/or ::NAVDB_KIND_NDB.
 * @param out_dist_m   Optional output receiving great-circle distance in metres (may be @c NULL).
 * @return Nearest matching ::navdb_node pointer, or @c NULL if none found.
 */
navdb_node EXPORT *navdb_nav_find_nearest(const char *id,
                                          double lat,
                                          double lon,
                                          int exact_match,
                                          unsigned int wanted_flags,
                                          double *out_dist_m);

/**
 * @brief Unmap @c navs.txt and destroy all VOR/NDB indexes and GUI arrays.
 *
 * Idempotent. Called automatically by navdb_shutdown().
 */
void EXPORT navdb_nav_shutdown(void);

#ifdef __cplusplus
}
#endif

/**
 * @example sample_navaid.c
 * Standalone memory-mapped VOR/NDB database, global indexer, GUI array binding,
 * digraph/TSP routing, and runtime reload test suite (Valgrind-clean).
 */

#endif /* NAVDB_NAVAID_H */
