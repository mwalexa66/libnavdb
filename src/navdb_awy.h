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
 * @file navdb_awy.h
 * @brief Memory-mapped (@c dg_filemap) Airways / ATS Routes database handler
 *        (@c awys.txt) linking consecutive route waypoints as directed
 *        @c digraph edges and indexing all airways in local and global
 *        1-/2-character prefix ::multimap indexes.
 *
 * ### Waypoint Resolution (ICAO Precedence)
 * For each airway waypoint row in @c awys.txt, navdb_awy_resolve_waypoint()
 * resolves the waypoint ID to its ::navdb_node vertex in strict ICAO order:
 *  1. Nearest matching **VOR** (::NAVDB_KIND_VOR) via @c e6b_gcdist()
 *  2. Nearest matching **NDB** (::NAVDB_KIND_NDB) via @c e6b_gcdist()
 *  3. Nearest matching **Intersection / Fix** (::NAVDB_KIND_INT) via @c e6b_gcdist()
 *  4. Synthetic fallback **Fix** vertex (::NAVDB_KIND_FIX) if absent from the
 *     loaded navaids/intersections tables (deduplicated across intersecting airways).
 *
 * ### Directed Graph Edges & Direction Restrictions
 * Consecutive airway waypoints are linked directly into navdb_get_graph() with
 * great-circle weights in **nautical miles (NM)** respecting the ARINC 424
 * direction flag in column 7 of @c awys.txt:
 *  - Blank (::NAVDB_AWY_DIR_BOTH): bidirectional (@c prev -> @c curr and @c curr -> @c prev)
 *  - @c 'F' (::NAVDB_AWY_DIR_FWD): forward one-way (@c prev -> @c curr)
 *  - @c 'B' (::NAVDB_AWY_DIR_BWD): backward one-way (@c curr -> @c prev)
 */

#ifndef NAVDB_AWY_H
#define NAVDB_AWY_H

#include "libnavdb.h"

/**
 * @defgroup navdb_awy_flags Airway Altitude Levels & Direction Restrictions
 * @{
 */
#define NAVDB_AWY_LEVEL_LOW   1U /**< Low-altitude airway (@c 'L'). */
#define NAVDB_AWY_LEVEL_HIGH  2U /**< High-altitude airway (@c 'H'). */
#define NAVDB_AWY_LEVEL_BOTH  3U /**< Both low and high altitude (@c 'B'). */

#define NAVDB_AWY_DIR_BOTH    0U /**< Bidirectional airway segment (no restriction). */
#define NAVDB_AWY_DIR_FWD     1U /**< Forward one-way segment (@c 'F': ascending seq). */
#define NAVDB_AWY_DIR_BWD     2U /**< Backward one-way segment (@c 'B': descending seq). */

/**
 * @brief Default coincidence tolerance (metres) when matching airway waypoint
 *        coordinates against VOR / NDB / INT vertices (~13.5 NM).
 */
#define NAVDB_AWY_MATCH_TOL_M 25000.0
/** @} */

/**
 * @struct navdb_airway
 * @brief Airway header indexed in both @c navdb_awy_get_index() and
 *        navdb_get_global_index().
 *
 * @c node MUST remain the first member so @c (navdb_node*) pointers returned
 * by global and local prefix searches cast cleanly to @c (navdb_airway*)
 * whenever @c node->kind == @c NAVDB_KIND_AWY.
 *
 * @c node.file_offset and @c node.line_len span the entire contiguous block of
 * lines belonging to this airway inside the open @c awys.txt ::dg_filemap.
 */
typedef struct navdb_airway {
    navdb_node    node;       /**< Base node (kind=NAVDB_KIND_AWY, id=airway name, block offset/len). */
    size_t        wpt_count;  /**< Total waypoint lines along this airway in @c awys.txt. */
    size_t        edge_count; /**< Directed ::digraph edges linked for this airway. */
    unsigned int  level_mask; /**< Bitmask of ::NAVDB_AWY_LEVEL_* flags seen on this airway. */
} navdb_airway;

/**
 * @struct navdb_awy_edge
 * @brief Directed ::digraph edge payload representing one airway leg.
 *
 * Allocated via @c dg_newedge(sizeof(navdb_awy_edge)). Inspect endpoints and
 * NM leg distance via @c dg_edge_from(), @c dg_edge_to(), and @c dg_edge_weight().
 */
typedef struct navdb_awy_edge {
    size_t         file_offset;           /**< Byte offset of source leg line in @c awys.txt. */
    size_t         line_len;              /**< Byte length of source leg line (excl. CR/LF). */
    unsigned int   awy_index;             /**< Zero-based index of owning airway in navdb_awy_array(). */
    unsigned short seq;                   /**< Sequence number of the origin waypoint on this airway. */
    unsigned char  level;                 /**< ::NAVDB_AWY_LEVEL_LOW / HIGH / BOTH. */
    unsigned char  dir;                   /**< ::NAVDB_AWY_DIR_BOTH / FWD / BWD. */
    char           awy_id[NAVDB_ID_MAX];  /**< Uppercase airway identifier (e.g. "A1", "UL9"). */
} navdb_awy_edge;

/**
 * @struct navdb_awy_wpt
 * @brief Single airway waypoint decoded on demand from the open @c awys.txt
 *        ::dg_filemap via navdb_awy_read_waypoints().
 */
typedef struct navdb_awy_wpt {
    double         lat;                /**< Waypoint latitude in decimal degrees. */
    double         lon;                /**< Waypoint longitude in decimal degrees. */
    navdb_node    *node;               /**< Resolved ::navdb_node vertex (VOR/NDB/INT/FIX), or NULL. */
    unsigned short seq;                /**< Waypoint sequence number along the airway (1..N). */
    unsigned char  level;              /**< ::NAVDB_AWY_LEVEL_LOW / HIGH / BOTH. */
    unsigned char  dir;                /**< ::NAVDB_AWY_DIR_BOTH / FWD / BWD. */
    char           id[NAVDB_ID_MAX];   /**< Uppercase waypoint ICAO identifier. */
} navdb_awy_wpt;

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * ICAO Waypoint Resolution (VOR -> NDB -> INT using e6b_gcdist)
 * ========================================================================= */

/**
 * @brief Resolve a waypoint identifier near (@p lat, @p lon) using strict ICAO
 *        precedence: VOR first, then NDB, then Intersection/Waypoint.
 *
 * When multiple stations share the same ID, selects the geographically closest
 * one via @c e6b_gcdist(). If @p max_dist_m > 0.0, rejects candidates farther
 * than @p max_dist_m metres before falling through to the next lower category.
 *
 * @param id         Uppercase/lowercase waypoint ICAO identifier.
 * @param lat        Reference latitude in decimal degrees.
 * @param lon        Reference longitude in decimal degrees.
 * @param max_dist_m Maximum acceptance distance in metres (pass <= 0.0 for unlimited).
 * @param out_dist_m Optional output receiving matched distance in metres (may be @c NULL).
 * @return Resolved ::navdb_node pointer, or @c NULL if no candidate matched.
 */
navdb_node EXPORT *navdb_awy_resolve_waypoint(const char *id,
                                              double lat,
                                              double lon,
                                              double max_dist_m,
                                              double *out_dist_m);

/* =========================================================================
 * File-map lifecycle & runtime reload (POSIX narrow & Windows NT wide)
 * ========================================================================= */

/**
 * @brief Open and memory-map @c awys.txt using a narrow path, linking airway
 *        legs into navdb_get_graph() and indexing all airways in both local
 *        and global 1-/2-char prefix ::multimap indexes.
 *
 * Load @c navs.txt and @c ints.txt beforehand so airway legs link directly
 * between existing VOR, NDB, and Intersection vertices (any unresolved waypoint
 * automatically creates a deduplicated ::NAVDB_KIND_FIX vertex).
 *
 * @param filename      NUL-terminated path to @c awys.txt.
 * @param on_edge_added Optional GUI callback invoked once per airway map segment
 *                      (pass @c NULL to skip, or use navdb_set_edge_added_cb()).
 * @param on_node_added Optional GUI callback invoked for each newly created
 *                      ::NAVDB_KIND_FIX vertex and ::NAVDB_KIND_AWY header
 *                      (pass @c NULL to skip, or use navdb_set_node_added_cb()).
 * @param user_ctx      Opaque caller context pointer forwarded to callbacks.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, ::NAVDB_ERR_IO, or
 *         ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_awy_load_from_file(const char *filename,
                                    navdb_edge_added_cb on_edge_added,
                                    navdb_node_added_cb on_node_added,
                                    void *user_ctx);

/**
 * @brief Open and memory-map @c awys.txt using a wide (@c wchar_t) path.
 *
 * Windows NT native Unicode counterpart using @c dg_mopen_w().
 *
 * @param filename      NUL-terminated wide path to @c awys.txt.
 * @param on_edge_added Optional GUI edge callback (or @c NULL).
 * @param on_node_added Optional GUI node callback (or @c NULL).
 * @param user_ctx      Opaque caller context pointer forwarded to callbacks.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, ::NAVDB_ERR_IO, or
 *         ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_awy_load_from_file_w(const wchar_t *filename,
                                      navdb_edge_added_cb on_edge_added,
                                      navdb_node_added_cb on_node_added,
                                      void *user_ctx);

/**
 * @brief Load airways directly from a caller-owned memory buffer via
 *        @c dg_mopen_mem() (zero-copy).
 *
 * Caller must keep @p buf alive until navdb_awy_unload(), another load call,
 * or navdb_awy_shutdown().
 *
 * @param buf           Pointer to raw @c awys.txt text bytes.
 * @param len           Byte length of @p buf.
 * @param on_edge_added Optional GUI edge callback (or @c NULL).
 * @param on_node_added Optional GUI node callback (or @c NULL).
 * @param user_ctx      Opaque caller context pointer forwarded to callbacks.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID, or ::NAVDB_ERR_NOMEM.
 */
int EXPORT navdb_awy_load_from_mem(const void *buf,
                                   size_t len,
                                   navdb_edge_added_cb on_edge_added,
                                   navdb_node_added_cb on_node_added,
                                   void *user_ctx);

/**
 * @brief Unmap @c awys.txt, clear airway graph edges and synthetic fixes,
 *        and remove all airway headers from local and global ::multimap indexes.
 *
 * Leaves all loaded VOR, NDB, Intersection, and Airport vertices intact.
 */
void EXPORT navdb_awy_unload(void);

/**
 * @brief Test whether an @c awys.txt file map is currently open and indexed.
 * @return @c 1 if loaded, @c 0 otherwise.
 */
int EXPORT navdb_awy_is_loaded(void);

/**
 * @brief Return a read-only pointer to the active @c awys.txt ::dg_filemap.
 * @return Active ::dg_filemap pointer, or @c NULL if not loaded.
 */
const dg_filemap EXPORT *navdb_awy_get_filemap(void);

/* =========================================================================
 * Index, count & GUI array accessors
 * ========================================================================= */

/**
 * @brief Return the airway-only 1-/2-char prefix ::multimap index.
 * @return Pointer to the airway ::multimap, or @c NULL if never initialized.
 */
multimap EXPORT *navdb_awy_get_index(void);

/**
 * @brief Return the number of unique airways loaded from @c awys.txt.
 * @return Unique airway count.
 */
size_t EXPORT navdb_awy_count(void);

/**
 * @brief Return the @p index-th ::navdb_airway pointer (O(1)).
 * @param index Zero-based index in @c [0, navdb_awy_count()).
 * @return Pointer to ::navdb_airway, or @c NULL if out of bounds.
 */
navdb_airway EXPORT *navdb_awy_at(size_t index);

/**
 * @brief Return read-only access to the internal airway ::parray.
 * @return Pointer to the airway ::parray, or @c NULL if not initialized.
 */
const parray EXPORT *navdb_awy_array(void);

/**
 * @brief Return the total number of directed ::digraph edges created by @c awys.txt.
 * @return Directed airway edge count.
 */
size_t EXPORT navdb_awy_edge_count(void);

/**
 * @brief Return the number of synthetic ::NAVDB_KIND_FIX fallback vertices
 *        created for airway waypoints not found in VOR/NDB/INT tables.
 * @return Synthetic fix count.
 */
size_t EXPORT navdb_awy_fix_count(void);

/* =========================================================================
 * Fast O(log K) airway searches & on-demand waypoint / segment decoding
 * ========================================================================= */

/**
 * @brief Search airways via callback (exact or prefix match, e.g. @c "A1", @c "UL").
 *
 * Each visited @p node has @c node->kind == ::NAVDB_KIND_AWY and may be cast
 * directly to @c (navdb_airway*).
 *
 * @param id          Airway ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact airway ID; zero for prefix match.
 * @param visit       Optional visitor callback (if @c NULL, counts matches only).
 * @param user_ctx    Opaque caller context pointer forwarded to @p visit.
 * @return Number of matching airways visited/counted.
 */
size_t EXPORT navdb_awy_find(const char *id,
                             int exact_match,
                             navdb_visit_fn visit,
                             void *user_ctx);

/**
 * @brief Search airways and collect matched @c navdb_node* (castable to
 *        @c navdb_airway*) pointers into @p out_nodes.
 *
 * @param id          Airway ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact airway ID; zero for prefix match.
 * @param out_nodes   Caller-owned ::parray cleared and populated with matches.
 * @return Number of matching airways collected.
 */
size_t EXPORT navdb_awy_search(const char *id,
                               int exact_match,
                               parray *out_nodes);

/**
 * @brief Decode all waypoints of an airway directly from the open @c awys.txt
 *        ::dg_filemap in O(W) time (zero scanning outside the airway's block).
 *
 * Pass @p out_wpts == @c NULL or @p max_wpts == @c 0 to query the total
 * waypoint count without copying.
 *
 * @param awy_node Pointer to a ::navdb_node with @c kind == ::NAVDB_KIND_AWY
 *                 (e.g. from navdb_awy_search() or navdb_global_search()).
 * @param out_wpts Optional caller array receiving decoded ::navdb_awy_wpt records.
 * @param max_wpts Capacity of @p out_wpts in elements.
 * @return Total number of waypoints decoded in this airway (may exceed @p max_wpts),
 *         or @c 0 on invalid arguments or if @c awys.txt is not loaded.
 */
size_t EXPORT navdb_awy_read_waypoints(const navdb_node *awy_node,
                                       navdb_awy_wpt *out_wpts,
                                       size_t max_wpts);

/**
 * @brief Extract the ordered sequence of ::navdb_node vertices along airway
 *        @p awy_id between @p from_id and @p to_id (forward or backward,
 *        upgrade of @c TNavData.getAirwayRouteSegment()).
 *
 * @param awy_id    Exact airway identifier (case-insensitive, e.g. @c "A1").
 * @param from_id   Entry waypoint identifier (case-insensitive, e.g. @c "BKK").
 * @param to_id     Exit waypoint identifier (case-insensitive, e.g. @c "UBL").
 * @param out_nodes Caller-owned ::parray cleared and populated with resolved
 *                  ::navdb_node pointers from @p from_id through @p to_id.
 * @return Number of waypoints in the extracted route segment, or @c 0 if not found.
 */
size_t EXPORT navdb_awy_get_segment(const char *awy_id,
                                    const char *from_id,
                                    const char *to_id,
                                    parray *out_nodes);

/**
 * @brief Unmap @c awys.txt and destroy all airway indexes, arrays, and edges.
 *
 * Idempotent. Called automatically at the start of navdb_shutdown().
 */
void EXPORT navdb_awy_shutdown(void);

#ifdef __cplusplus
}
#endif

/**
 * @example sample_awy.c
 * Standalone memory-mapped airways (@c awys.txt), ICAO VOR->NDB->INT vertex
 * resolution, ARINC 424 directed graph edges, global IFR Dijkstra & TSP
 * flight-plan routing, and GUI callbacks test suite (Valgrind-clean).
 */

#endif /* NAVDB_AWY_H */
