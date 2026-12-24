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
 * @file navdb_core.h
 * @brief Shared directed graph (@c digraph), lightweight vertex payload
 *        (::navdb_node), and compact 1-/2-character prefix-anchor @c multimap
 *        indexer across all AIRAC navigation database categories.
 *
 * Every database entity loaded by @c libnavdb (VOR, NDB, and future
 * intersections, airports, etc.) is allocated as a lightweight @c libdglib
 * ::digraph vertex (::navdb_node) storing its kind, uppercase ICAO ID,
 * coordinates, and byte offset/length inside its memory-mapped ::dg_filemap.
 * Full textual record details remain on disk in virtual memory and are fetched
 * on demand via each module's @c *_read_record() routine.
 *
 * ### Compact 1-/2-Character Prefix Indexing
 * Both per-category and global @c multimap indexes store only 1-character
 * (@c "A".."Z", @c "0".."9") and 2-character (@c "AA".."ZZ", @c "00".."99")
 * uppercase prefix keys (at most ~1,332 keys regardless of database size —
 * even with 300,000+ intersections loaded). Each key maps to one
 * ::navdb_prefix_anchor per loaded category pointing directly to the contiguous
 * slice @c [start_index, start_index + count) in that category's sorted
 * ::parray (and its @c file_offset in ::dg_filemap):
 *  - Typing @c "A" or @c "AB" resolves the entire matching slice in O(log K)
 *    (~10 AVL comparisons) with zero wasted scanning.
 *  - Typing 3+ characters (e.g., @c "ABA" or @c "GOMES") resolves the 2-char
 *    bucket in ~10 AVL steps and binary-searches inside that slice in
 *    O(log bucket).
 */

#ifndef NAVDB_CORE_H
#define NAVDB_CORE_H

#include "libnavdb.h"

/**
 * @defgroup navdb_limits Fixed Buffer Sizes for Record Fields
 * @{
 */
#define NAVDB_ID_MAX     16 /**< Max ICAO / navaid ID buffer size (including NUL). */
#define NAVDB_NAME_MAX   64 /**< Max station / airport name buffer size (including NUL). */
#define NAVDB_REGION_MAX  8 /**< Max ICAO region / country code size (including NUL). */
/** @} */

/**
 * @enum navdb_kind
 * @brief Bitmask flags identifying the category of a ::navdb_node.
 *
 * Multiple flags may be bitwise-ORed when filtering searches (for example,
 * @c NAVDB_KIND_VOR | @c NAVDB_KIND_NDB, or @c NAVDB_KIND_ALL).
 */
typedef enum navdb_kind {
    NAVDB_KIND_NONE = 0,      /**< Uninitialized / unknown node kind. */
    NAVDB_KIND_VOR  = 1 << 0, /**< VOR / VORTAC / VOR-DME (@c navs.txt). */
    NAVDB_KIND_NDB  = 1 << 1, /**< Non-Directional Beacon (@c navs.txt). */
    NAVDB_KIND_INT  = 1 << 2, /**< Enroute intersection / fix (@c ints.txt). */
    NAVDB_KIND_APT  = 1 << 3, /**< Airport (@c apts.txt). */
    NAVDB_KIND_FIX  = 1 << 4, /**< Synthetic / track / procedure waypoint. */
    NAVDB_KIND_AWY  = 1 << 5, /**< Airway / ATS route header (@c awys.txt). */
    NAVDB_KIND_ALL  = 0xFF    /**< Match any navigation database kind. */
} navdb_kind;

/**
 * @struct navdb_node
 * @brief Lightweight unified graph vertex payload stored in navdb_get_graph().
 *
 * Allocated via @c dg_newvertex(sizeof(navdb_node)). Fields are ordered
 * largest-alignment-first so the ABI layout has zero internal padding across
 * 32-bit and 64-bit C, C++, and Delphi/FPC targets.
 */
typedef struct navdb_node {
    double       lat;                 /**< Latitude in decimal degrees (-90..+90). */
    double       lon;                 /**< Longitude in decimal degrees (-180..+180). */
    size_t       file_offset;         /**< Byte offset of the source record in its ::dg_filemap. */
    size_t       line_len;            /**< Byte length of the source record line (excl. CR/LF). */
    unsigned int kind;                /**< Single ::navdb_kind bit identifying this node's type. */
    char         id[NAVDB_ID_MAX];    /**< Uppercase NUL-terminated ICAO / navaid identifier. */
} navdb_node;

/**
 * @struct navdb_prefix_anchor
 * @brief Value payload stored under each 1- or 2-character prefix key in a
 *        @c libnavdb ::multimap index.
 *
 * Points directly to the contiguous range @c [start_index, start_index + count)
 * inside a category's sorted ::parray (and the byte offset of its first line
 * in the backing ::dg_filemap).
 */
typedef struct navdb_prefix_anchor {
    const parray *list;        /**< Sorted ::parray of ::navdb_node pointers for this category. */
    size_t        start_index; /**< First index in @c list starting with this 1- or 2-char prefix. */
    size_t        count;       /**< Number of contiguous entries in @c list matching this prefix. */
    size_t        file_offset; /**< Byte offset of the first matching record in its ::dg_filemap. */
    unsigned int  kind;        /**< Single ::navdb_kind flag identifying the category. */
} navdb_prefix_anchor;

/**
 * @brief Reentrant visitor callback invoked for each matching ::navdb_node.
 *
 * @param node     Pointer to the matched ::navdb_node (also a ::digraph vertex).
 * @param user_ctx Opaque caller context pointer forwarded from the search call.
 * @return Zero to continue visiting matches, or non-zero to stop early.
 */
typedef int (*navdb_visit_fn)(navdb_node *node, void *user_ctx);

/**
 * @brief Callback invoked immediately after a newly loaded node has been
 *        linked into navdb_get_graph() and indexed in both the global and
 *        per-category ::multimap prefix indexes.
 *
 * Allows a GUI flight planner to populate its renderer arrays (setting each
 * item's @c data field to @p node) in the same call as database loading.
 * Not invoked when @c NULL.
 *
 * @param node     Pointer to the newly added ::navdb_node (also a ::digraph vertex).
 * @param user_ctx Opaque caller context pointer forwarded from the loader or hook.
 */
typedef void (*navdb_node_added_cb)(void *node, void *user_ctx);

/**
 * @brief Callback invoked immediately after a newly loaded airway segment has
 *        been linked as a directed edge in navdb_get_graph().
 *
 * Allows a GUI flight planner to populate its airway/route line rendering
 * arrays directly from the two endpoint vertices and edge payload in the same
 * pass as loading @c awys.txt. Not invoked when @c NULL.
 *
 * @param edge      Pointer to the newly added edge payload (e.g. ::navdb_awy_edge*).
 * @param from_node Pointer to the origin ::navdb_node vertex.
 * @param to_node   Pointer to the destination ::navdb_node vertex.
 * @param user_ctx  Opaque caller context pointer forwarded from the loader or hook.
 */
typedef void (*navdb_edge_added_cb)(void *edge,
                                    void *from_node,
                                    void *to_node,
                                    void *user_ctx);

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Shared digraph & global prefix-anchor multimap accessors
 * ========================================================================= */

/**
 * @brief Return the shared @c libdglib ::digraph owning all loaded ::navdb_node vertices.
 *
 * Lazily initialized on first access. Released by navdb_core_shutdown() /
 * navdb_shutdown().
 *
 * @return Pointer to the global ::digraph, or @c NULL on out-of-memory.
 */
digraph EXPORT *navdb_get_graph(void);

/**
 * @brief Return the global @c libdglib ::multimap indexing 1- and 2-character
 *        uppercase ID prefixes across all loaded database categories.
 *
 * Keys are 1- or 2-character NUL-terminated uppercase strings (at most ~1,332
 * keys). Each key's child list holds at most one ::navdb_prefix_anchor per
 * loaded category (inspect via navdb_mm_val_anchor()).
 *
 * @return Pointer to the global ::multimap, or @c NULL on out-of-memory.
 */
multimap EXPORT *navdb_get_global_index(void);

/**
 * @brief Create a new @c libdglib ::multimap configured with the standard
 *        uppercase-prefix key comparator used by @c libnavdb category indexes.
 *
 * @return Newly allocated ::multimap, or @c NULL on out-of-memory.
 */
multimap EXPORT *navdb_index_create(void);

/**
 * @brief Cast a ::multimap value pointer to its ::navdb_prefix_anchor descriptor.
 *
 * @param mm_val Value pointer returned by @c mmap_getfirstchild() / @c mmap_getnextchild().
 * @return Read-only pointer to the ::navdb_prefix_anchor, or @c NULL if @p mm_val is @c NULL.
 */
const navdb_prefix_anchor EXPORT *navdb_mm_val_anchor(const void *mm_val);

/**
 * @brief Return the total number of ::navdb_node vertices across the entire database.
 *
 * @return Vertex count in navdb_get_graph().
 */
size_t EXPORT navdb_global_node_count(void);

/**
 * @brief Return the number of distinct 1- and 2-character prefix keys in the
 *        global ::multimap (at most ~1,332 keys across all loaded categories).
 *
 * @return Distinct prefix key count in navdb_get_global_index().
 */
size_t EXPORT navdb_global_key_count(void);

/**
 * @brief Return the total number of ::navdb_prefix_anchor entries across all
 *        keys in the global ::multimap.
 *
 * @return Total prefix anchor count in navdb_get_global_index().
 */
size_t EXPORT navdb_global_anchor_count(void);

/* =========================================================================
 * Graph vertex registration, prefix-index builder & O(V + E) removal
 * ========================================================================= */

/**
 * @brief Allocate a ::navdb_node vertex and link it into navdb_get_graph().
 *
 * Copies and uppercases @p id automatically. Module loaders call this for each
 * record, append the returned pointer to their category ::parray, and then
 * call navdb_index_build_prefixes() to populate both the category and global
 * 1-/2-char prefix ::multimap indexes.
 *
 * @param kind        Single ::navdb_kind flag (e.g., ::NAVDB_KIND_VOR).
 * @param id          NUL-terminated ICAO / navaid identifier.
 * @param lat         Latitude in decimal degrees.
 * @param lon         Longitude in decimal degrees.
 * @param file_offset Byte offset inside the backing ::dg_filemap (or @c 0).
 * @param line_len    Byte length of the backing record line (or @c 0).
 * @return Pointer to the newly allocated ::navdb_node vertex, or @c NULL on error/OOM.
 */
navdb_node EXPORT *navdb_graph_add_node(unsigned int kind,
                                        const char *id,
                                        double lat,
                                        double lon,
                                        size_t file_offset,
                                        size_t line_len);

/**
 * @brief Build 1- and 2-character prefix anchors from a sorted ::parray of
 *        ::navdb_node pointers into @p cat_idx and optionally into
 *        navdb_get_global_index().
 *
 * Performs a single O(N) linear scan over @p sorted_list and inserts at most
 * ~1,332 prefix anchors into @p cat_idx (if non-@c NULL) and into the global
 * ::multimap (if @p register_global is non-zero). Clears @p cat_idx first when
 * non-@c NULL.
 *
 * @param cat_idx         Optional category ::multimap to populate (may be @c NULL).
 * @param kind            Single ::navdb_kind flag for this category.
 * @param sorted_list     ID-sorted ::parray of ::navdb_node pointers.
 * @param register_global Non-zero to also register the anchors in navdb_get_global_index().
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID on bad arguments, or
 *         ::NAVDB_ERR_NOMEM on allocation failure.
 */
int EXPORT navdb_index_build_prefixes(multimap *cat_idx,
                                      unsigned int kind,
                                      const parray *sorted_list,
                                      int register_global);

/**
 * @brief Remove all ::navdb_prefix_anchor entries matching @p kind_mask from
 *        navdb_get_global_index() in O(K) time (K <= 1,332).
 *
 * @param kind_mask Bitmask of ::navdb_kind flags to unregister.
 * @return Number of prefix anchors removed.
 */
size_t EXPORT navdb_global_unregister_kind(unsigned int kind_mask);

/**
 * @brief Bulk-remove all nodes matching @p kind_mask from both
 *        navdb_get_global_index() and navdb_get_graph() in O(V + E) time.
 *
 * Detaches and frees all incident edges on removed vertices and keeps the
 * graph's dense vertex indices contiguous. Leaves nodes of all other kinds
 * intact (enabling independent reload of individual database files).
 *
 * @param kind_mask Bitmask of ::navdb_kind flags to remove.
 * @return Number of vertices removed.
 */
size_t EXPORT navdb_graph_remove_kind(unsigned int kind_mask);

/**
 * @brief Link a newly allocated @c dg_newedge() payload between two vertices
 *        already owned by navdb_get_graph() in O(1) time.
 *
 * Avoids the O(V) ownership scan in @c dg_add_edge() when bulk-linking
 * 100,000+ airway legs across a 300,000+ vertex graph, while maintaining
 * identical ::digraph invariants for @c dg_shortest_path() and @c dg_tsp_solve().
 *
 * @param from_node Origin ::navdb_node vertex belonging to navdb_get_graph().
 * @param to_node   Destination ::navdb_node vertex belonging to navdb_get_graph().
 * @param weight    Non-negative edge cost (e.g. leg distance in nautical miles).
 * @param edata     Unlinked edge payload allocated via @c dg_newedge().
 * @return @p edata on success, or @c NULL on invalid arguments.
 */
void EXPORT *navdb_graph_add_edge_fast(navdb_node *from_node,
                                       navdb_node *to_node,
                                       double weight,
                                       void *edata);

/**
 * @brief Unlink and free all directed edges in navdb_get_graph() in O(V + E)
 *        time while leaving all vertices intact.
 *
 * @return Number of directed edges removed.
 */
size_t EXPORT navdb_graph_clear_edges(void);

/* =========================================================================
 * Generic prefix-anchor multimap search engine (global & per-kind indexes)
 * ========================================================================= */

/**
 * @brief Search any @c libnavdb prefix-anchor ::multimap via a reentrant callback.
 *
 * Case-insensitive on ASCII:
 *  - Looks up the 1-char prefix (for 1-char @p id) or 2-char prefix (for 2+
 *    char @p id) in O(log K) where K <= 1,332.
 *  - For 1- or 2-char prefix searches (@p exact_match == 0), streams the entire
 *    contiguous anchor slice directly with zero wasted checks.
 *  - For exact matches or 3+ char prefixes, binary-searches inside each
 *    matching anchor's slice in O(log bucket).
 *
 * @param idx         Target ::multimap index.
 * @param id          Search ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param kind_mask   Bitmask of allowed ::navdb_kind flags (e.g. ::NAVDB_KIND_ALL).
 * @param visit       Optional visitor callback (if @c NULL, counts matches only).
 * @param user_ctx    Opaque context pointer forwarded to @p visit.
 * @return Number of matching nodes visited/counted.
 */
size_t EXPORT navdb_index_find(const multimap *idx,
                               const char *id,
                               int exact_match,
                               unsigned int kind_mask,
                               navdb_visit_fn visit,
                               void *user_ctx);

/**
 * @brief Search any @c libnavdb prefix-anchor ::multimap and collect matched
 *        ::navdb_node pointers into a caller-supplied ::parray.
 *
 * Clears @p out_nodes before appending matched pointers.
 *
 * @param idx         Target ::multimap index.
 * @param id          Search ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param kind_mask   Bitmask of allowed ::navdb_kind flags.
 * @param out_nodes   Caller-owned ::parray receiving matched @c navdb_node* pointers.
 * @return Number of matching nodes added to @p out_nodes.
 */
size_t EXPORT navdb_index_search(const multimap *idx,
                                 const char *id,
                                 int exact_match,
                                 unsigned int kind_mask,
                                 parray *out_nodes);

/**
 * @brief Locate the geographically nearest matching ::navdb_node in any
 *        @c libnavdb prefix-anchor ::multimap using @c e6b_gcdist().
 *
 * @param idx         Target ::multimap index.
 * @param id          Search ID or prefix (case-insensitive).
 * @param lat         Reference latitude in decimal degrees (-90..+90).
 * @param lon         Reference longitude in decimal degrees (-180..+180).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param kind_mask   Bitmask of allowed ::navdb_kind flags.
 * @param out_dist_m  Optional output receiving great-circle distance in metres (may be @c NULL).
 * @return Nearest matching ::navdb_node pointer, or @c NULL if none found.
 */
navdb_node EXPORT *navdb_index_find_nearest(const multimap *idx,
                                            const char *id,
                                            double lat,
                                            double lon,
                                            int exact_match,
                                            unsigned int kind_mask,
                                            double *out_dist_m);

/* =========================================================================
 * Global cross-database search routines (all navaid kinds)
 * ========================================================================= */

/**
 * @brief Search across the entire database via callback, optionally filtered by @p kind_mask.
 *
 * Pass ::NAVDB_KIND_ALL for @p kind_mask to search across all loaded database
 * categories regardless of kind.
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param kind_mask   Bitmask of allowed ::navdb_kind flags (::NAVDB_KIND_ALL for all).
 * @param visit       Optional visitor callback (if @c NULL, counts matches only).
 * @param user_ctx    Opaque context pointer forwarded to @p visit.
 * @return Number of matching nodes visited/counted.
 */
size_t EXPORT navdb_global_find(const char *id,
                                int exact_match,
                                unsigned int kind_mask,
                                navdb_visit_fn visit,
                                void *user_ctx);

/**
 * @brief Search across the entire database and collect matching ::navdb_node
 *        pointers into @p out_nodes.
 *
 * Pass ::NAVDB_KIND_ALL for @p kind_mask to search without regard to kind.
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param kind_mask   Bitmask of allowed ::navdb_kind flags (::NAVDB_KIND_ALL for all).
 * @param out_nodes   Caller-owned ::parray cleared and populated with matches.
 * @return Number of matching nodes collected.
 */
size_t EXPORT navdb_global_search(const char *id,
                                  int exact_match,
                                  unsigned int kind_mask,
                                  parray *out_nodes);

/**
 * @brief Find the nearest node across the entire database matching @p id.
 *
 * Direct C89 counterpart of @c TNavData.GetNearestWaypointId(), using compact
 * 1-/2-char prefix anchor indexing and @c e6b_gcdist() spherical geodesy.
 *
 * @param id          Search ID or prefix (case-insensitive).
 * @param lat         Reference latitude in decimal degrees (-90..+90).
 * @param lon         Reference longitude in decimal degrees (-180..+180).
 * @param exact_match Non-zero for exact ID match; zero for prefix match.
 * @param kind_mask   Bitmask of allowed ::navdb_kind flags (::NAVDB_KIND_ALL for all).
 * @param out_dist_m  Optional output receiving great-circle distance in metres (may be @c NULL).
 * @return Nearest matching ::navdb_node pointer, or @c NULL if none found.
 */
navdb_node EXPORT *navdb_global_find_nearest(const char *id,
                                             double lat,
                                             double lon,
                                             int exact_match,
                                             unsigned int kind_mask,
                                             double *out_dist_m);

/* =========================================================================
 * Node-added GUI hook & core shutdown
 * ========================================================================= */

/**
 * @brief Register an optional global callback invoked whenever a database
 *        loader finishes linking and indexing a new ::navdb_node.
 *
 * Pass @c NULL for @p cb to disable the global callback. When a loader call
 * supplies its own non-@c NULL per-call callback, that per-call callback is
 * invoked instead of the global hook.
 *
 * @param cb       Callback function pointer, or @c NULL to clear.
 * @param user_ctx Opaque caller context pointer forwarded to @p cb.
 */
void EXPORT navdb_set_node_added_cb(navdb_node_added_cb cb, void *user_ctx);

/**
 * @brief Query the currently registered global node-added callback.
 *
 * @param out_user_ctx Optional output receiving the stored @c user_ctx pointer (may be @c NULL).
 * @return Active ::navdb_node_added_cb pointer, or @c NULL if none is registered.
 */
navdb_node_added_cb EXPORT navdb_get_node_added_cb(void **out_user_ctx);

/**
 * @brief Dispatch the registered global node-added callback for @p node.
 *
 * Safe no-op if no global callback is registered or @p node is @c NULL.
 *
 * @param node Newly linked and indexed ::navdb_node pointer.
 */
void EXPORT navdb_notify_node_added(void *node);

/**
 * @brief Register an optional global callback invoked whenever an airway/route
 *        loader links a new edge into navdb_get_graph().
 *
 * Pass @c NULL for @p cb to disable the global edge callback.
 *
 * @param cb       Callback function pointer, or @c NULL to clear.
 * @param user_ctx Opaque caller context pointer forwarded to @p cb.
 */
void EXPORT navdb_set_edge_added_cb(navdb_edge_added_cb cb, void *user_ctx);

/**
 * @brief Query the currently registered global edge-added callback.
 *
 * @param out_user_ctx Optional output receiving the stored @c user_ctx pointer (may be @c NULL).
 * @return Active ::navdb_edge_added_cb pointer, or @c NULL if none is registered.
 */
navdb_edge_added_cb EXPORT navdb_get_edge_added_cb(void **out_user_ctx);

/**
 * @brief Dispatch the registered global edge-added callback.
 *
 * Safe no-op if no global edge callback is registered.
 *
 * @param edge      Newly linked edge payload pointer.
 * @param from_node Origin ::navdb_node vertex.
 * @param to_node   Destination ::navdb_node vertex.
 */
void EXPORT navdb_notify_edge_added(void *edge, void *from_node, void *to_node);

/**
 * @brief Parse an ASCII floating-point number strictly using @c '.' as the
 *        decimal separator (immune to host @c LC_NUMERIC locale settings).
 *
 * Accepts optional leading @c '+' / @c '-', decimal digits with optional
 * @c '.' fractional digits, and optional @c e / @c E exponent. Rejects
 * whitespace, trailing junk, NaN, and infinity.
 *
 * @param str     Pointer to non-NUL-terminated token bytes.
 * @param len     Length of @p str in bytes.
 * @param out_val Output pointer receiving the parsed @c double.
 * @return @c 0 on success, or @c -1 on syntax or range error.
 */
int EXPORT navdb_parse_double_c(const char *str, size_t len, double *out_val);

/**
 * @brief Destroy the global ::multimap and shared ::digraph.
 *
 * Idempotent. Called automatically at the end of navdb_shutdown() after
 * individual category modules have closed their file maps.
 */
void EXPORT navdb_core_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* NAVDB_CORE_H */
