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
 * @file navdb_int.h
 * @brief Memory-mapped (@c dg_filemap) Intersection / Fix database handler
 *        (@c ints.txt) linked directly into the shared ::digraph, compact
 *        1-/2-char prefix ::multimap index, global ::multimap indexer, and GUI
 *        renderer ::parray list.
 *
 * Supports both 4-column oceanic/grid fixes (@c ID @c NAME @c LAT @c LON) and
 * 5-column regional fixes (@c ID @c NAME @c LAT @c LON @c REGION). Keeps
 * @c ints.txt memory-mapped via ::dg_filemap without storing full fix names
 * or region codes in RAM; full details are decoded on demand in O(1) via
 * navdb_int_read_record().
 *
 * Calling navdb_int_load_from_file() or navdb_int_load_from_file_w() again at
 * any time cleanly unloads and unmaps the previous intersections file before
 * opening the new one (leaving VOR/NDB and other loaded categories intact).
 */

#ifndef NAVDB_INT_H
#define NAVDB_INT_H

#include "libnavdb.h"

/**
 * @struct navdb_intersection
 * @brief Full intersection/fix record decoded on demand from the mapped
 *        @c ints.txt file.
 *
 * Fields are ordered largest-alignment-first (112 bytes total, zero internal
 * padding) for deterministic C / C++ / Delphi / FPC binary layout.
 */
typedef struct navdb_intersection {
    double       lat;                      /**< Latitude in decimal degrees (-90..+90). */
    double       lon;                      /**< Longitude in decimal degrees (-180..+180). */
    unsigned int kind;                     /**< Always ::NAVDB_KIND_INT. */
    char         id[NAVDB_ID_MAX];         /**< Uppercase ICAO / fix identifier (e.g. "GOMES", "5050N"). */
    char         region[NAVDB_REGION_MAX]; /**< Uppercase 3-letter ICAO region code, or "" for 4-col fixes. */
    char         name[NAVDB_NAME_MAX];     /**< Fix description / radial-DME name from @c ints.txt. */
} navdb_intersection;

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * File-map lifecycle & runtime reload (POSIX narrow & Windows NT wide)
 * ========================================================================= */

/**
 * @brief Open and memory-map @c ints.txt using a narrow path, indexing all
 *        intersections/fixes into the shared ::digraph and compact 1-/2-char
 *        prefix ::multimap indexes (both intersection-only and global).
 *
 * Keeps the ::dg_filemap open for O(1) on-demand retrieval via
 * navdb_int_read_record(). If a previous intersections file was already loaded,
 * it is cleanly unloaded and unmapped first without disturbing other loaded
 * database categories (such as VOR/NDB or airports).
 *
 * @param filename      NUL-terminated path to @c ints.txt.
 * @param on_node_added Optional callback invoked for each fix right after it is
 *                      linked in ::digraph and indexed in both ::multimap indexes
 *                      (pass @c NULL to skip, or to use the global hook registered
 *                      via navdb_set_node_added_cb()).
 * @param user_ctx      Opaque caller context pointer forwarded to @p on_node_added.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID if @p filename is
 *         @c NULL or empty, ::NAVDB_ERR_IO if the file cannot be mapped, or
 *         ::NAVDB_ERR_NOMEM on allocation failure.
 */
int EXPORT navdb_int_load_from_file(const char *filename,
                                    navdb_node_added_cb on_node_added,
                                    void *user_ctx);

/**
 * @brief Open and memory-map @c ints.txt using a wide (@c wchar_t) path.
 *
 * Windows NT native Unicode counterpart using @c dg_mopen_w() (with automatic
 * `\\?\` extended-length path promotion on Windows and UTF-8 transcoding on
 * POSIX). Reloads cleanly if a previous intersections file was already open.
 *
 * @param filename      NUL-terminated wide path to @c ints.txt.
 * @param on_node_added Optional callback invoked for each newly indexed node
 *                      (pass @c NULL to skip, or to use the global hook).
 * @param user_ctx      Opaque caller context pointer forwarded to @p on_node_added.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, ::NAVDB_ERR_IO, or
 *         ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_int_load_from_file_w(const wchar_t *filename,
                                      navdb_node_added_cb on_node_added,
                                      void *user_ctx);

/**
 * @brief Index intersections/fixes from a caller-owned memory buffer via
 *        @c dg_mopen_mem() (zero-copy).
 *
 * Caller must keep @p buf alive until navdb_int_unload(), another load call,
 * or navdb_int_shutdown().
 *
 * @param buf           Pointer to raw @c ints.txt text bytes.
 * @param len           Byte length of @p buf.
 * @param on_node_added Optional callback invoked for each newly indexed node
 *                      (pass @c NULL to skip, or to use the global hook).
 * @param user_ctx      Opaque caller context pointer forwarded to @p on_node_added.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, or ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_int_load_from_mem(const void *buf,
                                   size_t len,
                                   navdb_node_added_cb on_node_added,
                                   void *user_ctx);

/**
 * @brief Unmap @c ints.txt and remove all intersection nodes from the shared
 *        ::digraph, global ::multimap, intersection ::multimap, and GUI
 *        ::parray list.
 *
 * Leaves all other loaded database categories (e.g., VOR, NDB, airports)
 * intact. Safe to call when not loaded.
 */
void EXPORT navdb_int_unload(void);

/**
 * @brief Test whether an @c ints.txt file map is currently open and indexed.
 *
 * @return @c 1 if loaded, @c 0 otherwise.
 */
int EXPORT navdb_int_is_loaded(void);

/**
 * @brief Return a read-only pointer to the active @c ints.txt ::dg_filemap.
 *
 * @return Active ::dg_filemap pointer, or @c NULL if not currently loaded.
 */
const dg_filemap EXPORT *navdb_int_get_filemap(void);

/* =========================================================================
 * On-demand O(1) record retrieval from the open dg_filemap
 * ========================================================================= */

/**
 * @brief Decode the full intersection/fix record for @p node directly from the
 *        open ::dg_filemap in O(1) time (zero heap allocations, read-only).
 *
 * @param node    Pointer to a loaded ::navdb_node of kind ::NAVDB_KIND_INT
 *                (e.g., from a GUI array @c .data field or search result).
 * @param out_rec Caller-owned ::navdb_intersection structure receiving decoded fields.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID if arguments are invalid
 *         or @p node is not an intersection, ::NAVDB_ERR_IO if @c ints.txt is not
 *         loaded or offsets are out of bounds, or ::NAVDB_ERR_FORMAT on parse error.
 */
int EXPORT navdb_int_read_record(const navdb_node *node, navdb_intersection *out_rec);

/* =========================================================================
 * GUI renderer array & per-category prefix multimap accessors
 * ========================================================================= */

/**
 * @brief Return the intersection-only @c libdglib ::multimap prefix index.
 *
 * @return Pointer to the intersection ::multimap, or @c NULL if never initialized.
 */
multimap EXPORT *navdb_int_get_index(void);

/**
 * @brief Return the number of loaded intersection/fix nodes.
 * @return Count of intersection nodes.
 */
size_t EXPORT navdb_int_count(void);

/**
 * @brief Return the @p index-th intersection ::navdb_node pointer (O(1) for GUI arrays).
 *
 * @param index Zero-based index in @c [0, navdb_int_count()).
 * @return Pointer to the ::navdb_node vertex, or @c NULL if out of bounds.
 */
navdb_node EXPORT *navdb_int_at(size_t index);

/**
 * @brief Return read-only access to the internal intersection ::parray of ::navdb_node pointers.
 *
 * @return Pointer to the intersection ::parray, or @c NULL if not initialized.
 */
const parray EXPORT *navdb_int_array(void);

/* =========================================================================
 * Fast O(log K) intersection searches & nearest-fix lookup
 * ========================================================================= */

/**
 * @brief Search intersections/fixes via callback (exact or prefix match).
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param visit       Optional visitor callback (if @c NULL, counts matches only).
 * @param user_ctx    Opaque caller context pointer forwarded to @p visit.
 * @return Number of matching intersection nodes visited/counted.
 */
size_t EXPORT navdb_int_find(const char *id,
                             int exact_match,
                             navdb_visit_fn visit,
                             void *user_ctx);

/**
 * @brief Search intersections/fixes and collect matched ::navdb_node pointers
 *        into @p out_nodes (upgrade of @c TNavData.GetIntersections()).
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param out_nodes   Caller-owned ::parray cleared and populated with matches.
 * @return Number of matching intersection nodes collected.
 */
size_t EXPORT navdb_int_search(const char *id,
                               int exact_match,
                               parray *out_nodes);

/**
 * @brief Locate the geographically nearest intersection/fix matching @p id to
 *        (@p lat, @p lon) (upgrade of @c TNavData.LookupNearestIntersectionId()).
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param lat         Reference latitude in decimal degrees (-90..+90).
 * @param lon         Reference longitude in decimal degrees (-180..+180).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param out_dist_m  Optional output receiving great-circle distance in metres (may be @c NULL).
 * @return Nearest matching ::navdb_node pointer, or @c NULL if none found.
 */
navdb_node EXPORT *navdb_int_find_nearest(const char *id,
                                          double lat,
                                          double lon,
                                          int exact_match,
                                          double *out_dist_m);

/**
 * @brief Unmap @c ints.txt and destroy the intersection index and GUI array.
 *
 * Idempotent. Called automatically by navdb_shutdown().
 */
void EXPORT navdb_int_shutdown(void);

#ifdef __cplusplus
}
#endif

/**
 * @example sample_int.c
 * Standalone memory-mapped intersections/fixes (@c ints.txt), combined
 * VOR/NDB+INT global prefix indexer, GUI callback, and selective reload test
 * suite (Valgrind-clean).
 */

#endif /* NAVDB_INT_H */
