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
 * @file libnavdbcpp.h
 * @brief Header-only C++11/14/17/20 inline wrapper for @c libnavdb.
 *
 * Usage:
 * @code
 *   #include "libdgcpp.h"
 *   #include "libnavdbcpp.h"
 *   int main() {
 *       dg::LibraryGuard dg_guard;      // calls dglib_shutdown() last
 *       navdb::LibraryGuard nav_guard;  // calls navdb_shutdown() first
 *       navdb::Cycle::load_from_file("navdata/cycle_info.txt");
 *       navdb::Navaid::load_from_file("navdata/navs.txt");
 *       navdb_node *n = navdb::Global::find_nearest("ABA", -35.0, 117.8);
 *       if (n != nullptr) {
 *           navdb_navaid rec;
 *           if (navdb::Navaid::read_record(n, &rec) == NAVDB_OK) {
 *               std::printf("%s %s %.2f\n", rec.id, rec.name, rec.freq);
 *           }
 *       }
 *       return 0;
 *   }
 * @endcode
 */

#ifndef LIBNAVDBCPP_H
#define LIBNAVDBCPP_H

#ifndef __cplusplus
#  error "libnavdbcpp.h requires a C++ compiler (C++11 or later)."
#endif

#include <cstddef>
#include <string>

#ifndef DG_STR_NO_COMPAT
#  define DG_STR_NO_COMPAT
#endif
#ifndef DG_GETLINE_NO_COMPAT
#  define DG_GETLINE_NO_COMPAT
#endif
#ifndef DG_GETOPT_NO_COMPAT
#  define DG_GETOPT_NO_COMPAT
#endif
#include "libnavdb.h"

namespace navdb {

/**
 * @brief RAII scope guard that invokes ::navdb_shutdown() on destruction.
 *
 * Declare @c navdb::LibraryGuard @b after @c dg::LibraryGuard so
 * @c navdb_shutdown() runs before @c dglib_shutdown() (reverse stack order).
 */
class LibraryGuard {
public:
    inline LibraryGuard() noexcept {}
    inline ~LibraryGuard() noexcept { ::navdb_shutdown(); }
    LibraryGuard(const LibraryGuard &) = delete;
    LibraryGuard &operator=(const LibraryGuard &) = delete;
};

/* =========================================================================
 * Library (version.h)
 * ========================================================================= */
class Library {
public:
    static inline const char *getversion(char *buff = nullptr) { return ::libnavdb_getversion(buff); }
    static inline const char *getname(char *buff = nullptr) { return ::libnavdb_getname(buff); }
    static inline const char *getdescription(char *buff = nullptr) { return ::libnavdb_getdescription(buff); }
    static inline void shutdown() { ::navdb_shutdown(); }
};

/* =========================================================================
 * Cycle (navdb_cycle.h)
 * ========================================================================= */
class Cycle {
public:
    static inline int load_from_file(const char *filename) {
        return ::navdb_cycle_load_from_file(filename);
    }
    static inline int load_from_file(const std::string &filename) {
        return ::navdb_cycle_load_from_file(filename.c_str());
    }
    static inline int load_from_file_w(const wchar_t *filename) {
        return ::navdb_cycle_load_from_file_w(filename);
    }
    static inline int load_from_file_w(const std::wstring &filename) {
        return ::navdb_cycle_load_from_file_w(filename.c_str());
    }
    static inline int load_from_mem(const void *buf, std::size_t len) {
        return ::navdb_cycle_load_from_mem(buf, len);
    }

    static inline sbuf *get_cycle() { return ::navdb_get_cycle(); }
    static inline sbuf *get_version() { return ::navdb_get_version(); }
    static inline sbuf *get_validity() { return ::navdb_get_validity(); }

    static inline const char *cycle_cstr() { return ::sbuf_cstr(::navdb_get_cycle()); }
    static inline const char *version_cstr() { return ::sbuf_cstr(::navdb_get_version()); }
    static inline const char *validity_cstr() { return ::sbuf_cstr(::navdb_get_validity()); }

    static inline void shutdown() { ::navdb_cycle_shutdown(); }
};

/* =========================================================================
 * Core & Global Indexer (navdb_core.h)
 * ========================================================================= */
class Global {
public:
    static inline digraph *graph() { return ::navdb_get_graph(); }
    static inline multimap *index() { return ::navdb_get_global_index(); }
    static inline multimap *create_index() { return ::navdb_index_create(); }
    static inline const navdb_prefix_anchor *mm_val_anchor(const void *mm_val) {
        return ::navdb_mm_val_anchor(mm_val);
    }

    static inline std::size_t node_count() { return ::navdb_global_node_count(); }
    static inline std::size_t key_count() { return ::navdb_global_key_count(); }
    static inline std::size_t anchor_count() { return ::navdb_global_anchor_count(); }

    static inline navdb_node *add_node(unsigned int kind, const char *id,
                                       double lat, double lon,
                                       std::size_t file_offset = 0,
                                       std::size_t line_len = 0) {
        return ::navdb_graph_add_node(kind, id, lat, lon, file_offset, line_len);
    }
    static inline int build_prefixes(multimap *cat_idx, unsigned int kind,
                                     const parray *sorted_list,
                                     int register_global = 1) {
        return ::navdb_index_build_prefixes(cat_idx, kind, sorted_list, register_global);
    }
    static inline std::size_t unregister_kind(unsigned int kind_mask) {
        return ::navdb_global_unregister_kind(kind_mask);
    }
    static inline std::size_t remove_kind(unsigned int kind_mask) {
        return ::navdb_graph_remove_kind(kind_mask);
    }
    static inline void *add_edge_fast(navdb_node *from_node, navdb_node *to_node,
                                      double weight, void *edata) {
        return ::navdb_graph_add_edge_fast(from_node, to_node, weight, edata);
    }
    static inline std::size_t clear_edges() {
        return ::navdb_graph_clear_edges();
    }

    static inline std::size_t find(const char *id, int exact_match = 1,
                                   unsigned int kind_mask = NAVDB_KIND_ALL,
                                   navdb_visit_fn visit = nullptr,
                                   void *user_ctx = nullptr) {
        return ::navdb_global_find(id, exact_match, kind_mask, visit, user_ctx);
    }
    static inline std::size_t search(const char *id, parray *out_nodes,
                                     int exact_match = 0,
                                     unsigned int kind_mask = NAVDB_KIND_ALL) {
        return ::navdb_global_search(id, exact_match, kind_mask, out_nodes);
    }
    static inline navdb_node *find_nearest(const char *id, double lat, double lon,
                                           int exact_match = 1,
                                           unsigned int kind_mask = NAVDB_KIND_ALL,
                                           double *out_dist_m = nullptr) {
        return ::navdb_global_find_nearest(id, lat, lon, exact_match, kind_mask, out_dist_m);
    }

    static inline void set_node_added_cb(navdb_node_added_cb cb, void *user_ctx = nullptr) {
        ::navdb_set_node_added_cb(cb, user_ctx);
    }
    static inline navdb_node_added_cb get_node_added_cb(void **out_user_ctx = nullptr) {
        return ::navdb_get_node_added_cb(out_user_ctx);
    }
    static inline void notify_node_added(void *node) {
        ::navdb_notify_node_added(node);
    }
    static inline void set_edge_added_cb(navdb_edge_added_cb cb, void *user_ctx = nullptr) {
        ::navdb_set_edge_added_cb(cb, user_ctx);
    }
    static inline navdb_edge_added_cb get_edge_added_cb(void **out_user_ctx = nullptr) {
        return ::navdb_get_edge_added_cb(out_user_ctx);
    }
    static inline void notify_edge_added(void *edge, void *from_node, void *to_node) {
        ::navdb_notify_edge_added(edge, from_node, to_node);
    }

    static inline int parse_double_c(const char *str, std::size_t len, double *out_val) {
        return ::navdb_parse_double_c(str, len, out_val);
    }

    static inline void shutdown() { ::navdb_core_shutdown(); }
};

/* =========================================================================
 * VOR & NDB Navaids (navdb_navaid.h)
 * ========================================================================= */
class Navaid {
public:
    static inline int load_from_file(const char *filename,
                                     navdb_node_added_cb on_node_added = nullptr,
                                     void *user_ctx = nullptr) {
        return ::navdb_nav_load_from_file(filename, on_node_added, user_ctx);
    }
    static inline int load_from_file(const std::string &filename,
                                     navdb_node_added_cb on_node_added = nullptr,
                                     void *user_ctx = nullptr) {
        return ::navdb_nav_load_from_file(filename.c_str(), on_node_added, user_ctx);
    }
    static inline int load_from_file_w(const wchar_t *filename,
                                       navdb_node_added_cb on_node_added = nullptr,
                                       void *user_ctx = nullptr) {
        return ::navdb_nav_load_from_file_w(filename, on_node_added, user_ctx);
    }
    static inline int load_from_file_w(const std::wstring &filename,
                                       navdb_node_added_cb on_node_added = nullptr,
                                       void *user_ctx = nullptr) {
        return ::navdb_nav_load_from_file_w(filename.c_str(), on_node_added, user_ctx);
    }
    static inline int load_from_mem(const void *buf, std::size_t len,
                                    navdb_node_added_cb on_node_added = nullptr,
                                    void *user_ctx = nullptr) {
        return ::navdb_nav_load_from_mem(buf, len, on_node_added, user_ctx);
    }
    static inline void unload() { ::navdb_nav_unload(); }
    static inline bool is_loaded() { return ::navdb_nav_is_loaded() != 0; }
    static inline const dg_filemap *filemap() { return ::navdb_nav_get_filemap(); }

    static inline int read_record(const navdb_node *node, navdb_navaid *out_rec) {
        return ::navdb_nav_read_record(node, out_rec);
    }

    static inline multimap *vor_index() { return ::navdb_vor_get_index(); }
    static inline multimap *ndb_index() { return ::navdb_ndb_get_index(); }

    static inline std::size_t vor_count() { return ::navdb_vor_count(); }
    static inline navdb_node *vor_at(std::size_t index) { return ::navdb_vor_at(index); }
    static inline const parray *vor_array() { return ::navdb_vor_array(); }

    static inline std::size_t ndb_count() { return ::navdb_ndb_count(); }
    static inline navdb_node *ndb_at(std::size_t index) { return ::navdb_ndb_at(index); }
    static inline const parray *ndb_array() { return ::navdb_ndb_array(); }

    static inline std::size_t count() { return ::navdb_nav_count(); }

    static inline std::size_t find_vor(const char *id, int exact_match = 1,
                                       navdb_visit_fn visit = nullptr,
                                       void *user_ctx = nullptr) {
        return ::navdb_vor_find(id, exact_match, visit, user_ctx);
    }
    static inline std::size_t search_vor(const char *id, parray *out_nodes,
                                         int exact_match = 0) {
        return ::navdb_vor_search(id, exact_match, out_nodes);
    }
    static inline navdb_node *find_nearest_vor(const char *id, double lat, double lon,
                                               int exact_match = 1,
                                               double *out_dist_m = nullptr) {
        return ::navdb_vor_find_nearest(id, lat, lon, exact_match, out_dist_m);
    }

    static inline std::size_t find_ndb(const char *id, int exact_match = 1,
                                       navdb_visit_fn visit = nullptr,
                                       void *user_ctx = nullptr) {
        return ::navdb_ndb_find(id, exact_match, visit, user_ctx);
    }
    static inline std::size_t search_ndb(const char *id, parray *out_nodes,
                                         int exact_match = 0) {
        return ::navdb_ndb_search(id, exact_match, out_nodes);
    }
    static inline navdb_node *find_nearest_ndb(const char *id, double lat, double lon,
                                               int exact_match = 1,
                                               double *out_dist_m = nullptr) {
        return ::navdb_ndb_find_nearest(id, lat, lon, exact_match, out_dist_m);
    }

    static inline std::size_t find(const char *id, int exact_match = 1,
                                   unsigned int wanted_flags = (NAVDB_KIND_VOR | NAVDB_KIND_NDB),
                                   navdb_visit_fn visit = nullptr,
                                   void *user_ctx = nullptr) {
        return ::navdb_nav_find(id, exact_match, wanted_flags, visit, user_ctx);
    }
    static inline std::size_t search(const char *id, parray *out_nodes,
                                     int exact_match = 0,
                                     unsigned int wanted_flags = (NAVDB_KIND_VOR | NAVDB_KIND_NDB)) {
        return ::navdb_nav_search(id, exact_match, wanted_flags, out_nodes);
    }
    static inline navdb_node *find_nearest(const char *id, double lat, double lon,
                                           int exact_match = 1,
                                           unsigned int wanted_flags = (NAVDB_KIND_VOR | NAVDB_KIND_NDB),
                                           double *out_dist_m = nullptr) {
        return ::navdb_nav_find_nearest(id, lat, lon, exact_match, wanted_flags, out_dist_m);
    }

    static inline void shutdown() { ::navdb_nav_shutdown(); }
};

/* =========================================================================
 * Intersections / Fixes (navdb_int.h)
 * ========================================================================= */
class Intersection {
public:
    static inline int load_from_file(const char *filename,
                                     navdb_node_added_cb on_node_added = nullptr,
                                     void *user_ctx = nullptr) {
        return ::navdb_int_load_from_file(filename, on_node_added, user_ctx);
    }
    static inline int load_from_file(const std::string &filename,
                                     navdb_node_added_cb on_node_added = nullptr,
                                     void *user_ctx = nullptr) {
        return ::navdb_int_load_from_file(filename.c_str(), on_node_added, user_ctx);
    }
    static inline int load_from_file_w(const wchar_t *filename,
                                       navdb_node_added_cb on_node_added = nullptr,
                                       void *user_ctx = nullptr) {
        return ::navdb_int_load_from_file_w(filename, on_node_added, user_ctx);
    }
    static inline int load_from_file_w(const std::wstring &filename,
                                       navdb_node_added_cb on_node_added = nullptr,
                                       void *user_ctx = nullptr) {
        return ::navdb_int_load_from_file_w(filename.c_str(), on_node_added, user_ctx);
    }
    static inline int load_from_mem(const void *buf, std::size_t len,
                                    navdb_node_added_cb on_node_added = nullptr,
                                    void *user_ctx = nullptr) {
        return ::navdb_int_load_from_mem(buf, len, on_node_added, user_ctx);
    }
    static inline void unload() { ::navdb_int_unload(); }
    static inline bool is_loaded() { return ::navdb_int_is_loaded() != 0; }
    static inline const dg_filemap *filemap() { return ::navdb_int_get_filemap(); }

    static inline int read_record(const navdb_node *node, navdb_intersection *out_rec) {
        return ::navdb_int_read_record(node, out_rec);
    }

    static inline multimap *index() { return ::navdb_int_get_index(); }
    static inline std::size_t count() { return ::navdb_int_count(); }
    static inline navdb_node *at(std::size_t idx) { return ::navdb_int_at(idx); }
    static inline const parray *array() { return ::navdb_int_array(); }

    static inline std::size_t find(const char *id, int exact_match = 1,
                                   navdb_visit_fn visit = nullptr,
                                   void *user_ctx = nullptr) {
        return ::navdb_int_find(id, exact_match, visit, user_ctx);
    }
    static inline std::size_t search(const char *id, parray *out_nodes,
                                     int exact_match = 0) {
        return ::navdb_int_search(id, exact_match, out_nodes);
    }
    static inline navdb_node *find_nearest(const char *id, double lat, double lon,
                                           int exact_match = 1,
                                           double *out_dist_m = nullptr) {
        return ::navdb_int_find_nearest(id, lat, lon, exact_match, out_dist_m);
    }

    static inline void shutdown() { ::navdb_int_shutdown(); }
};

/* =========================================================================
 * Airways / ATS Routes (navdb_awy.h)
 * ========================================================================= */
class Airway {
public:
    static inline navdb_node *resolve_waypoint(const char *id, double lat, double lon,
                                               double max_dist_m = NAVDB_AWY_MATCH_TOL_M,
                                               double *out_dist_m = nullptr) {
        return ::navdb_awy_resolve_waypoint(id, lat, lon, max_dist_m, out_dist_m);
    }
    static inline int load_from_file(const char *filename,
                                     navdb_edge_added_cb on_edge_added = nullptr,
                                     navdb_node_added_cb on_node_added = nullptr,
                                     void *user_ctx = nullptr) {
        return ::navdb_awy_load_from_file(filename, on_edge_added, on_node_added, user_ctx);
    }
    static inline int load_from_file(const std::string &filename,
                                     navdb_edge_added_cb on_edge_added = nullptr,
                                     navdb_node_added_cb on_node_added = nullptr,
                                     void *user_ctx = nullptr) {
        return ::navdb_awy_load_from_file(filename.c_str(), on_edge_added, on_node_added, user_ctx);
    }
    static inline int load_from_file_w(const wchar_t *filename,
                                       navdb_edge_added_cb on_edge_added = nullptr,
                                       navdb_node_added_cb on_node_added = nullptr,
                                       void *user_ctx = nullptr) {
        return ::navdb_awy_load_from_file_w(filename, on_edge_added, on_node_added, user_ctx);
    }
    static inline int load_from_file_w(const std::wstring &filename,
                                       navdb_edge_added_cb on_edge_added = nullptr,
                                       navdb_node_added_cb on_node_added = nullptr,
                                       void *user_ctx = nullptr) {
        return ::navdb_awy_load_from_file_w(filename.c_str(), on_edge_added, on_node_added, user_ctx);
    }
    static inline int load_from_mem(const void *buf, std::size_t len,
                                    navdb_edge_added_cb on_edge_added = nullptr,
                                    navdb_node_added_cb on_node_added = nullptr,
                                    void *user_ctx = nullptr) {
        return ::navdb_awy_load_from_mem(buf, len, on_edge_added, on_node_added, user_ctx);
    }
    static inline void unload() { ::navdb_awy_unload(); }
    static inline bool is_loaded() { return ::navdb_awy_is_loaded() != 0; }
    static inline const dg_filemap *filemap() { return ::navdb_awy_get_filemap(); }

    static inline multimap *index() { return ::navdb_awy_get_index(); }
    static inline std::size_t count() { return ::navdb_awy_count(); }
    static inline navdb_airway *at(std::size_t idx) { return ::navdb_awy_at(idx); }
    static inline const parray *array() { return ::navdb_awy_array(); }
    static inline std::size_t edge_count() { return ::navdb_awy_edge_count(); }
    static inline std::size_t fix_count() { return ::navdb_awy_fix_count(); }

    static inline std::size_t find(const char *id, int exact_match = 1,
                                   navdb_visit_fn visit = nullptr,
                                   void *user_ctx = nullptr) {
        return ::navdb_awy_find(id, exact_match, visit, user_ctx);
    }
    static inline std::size_t search(const char *id, parray *out_nodes,
                                     int exact_match = 0) {
        return ::navdb_awy_search(id, exact_match, out_nodes);
    }
    static inline std::size_t read_waypoints(const navdb_node *awy_node,
                                             navdb_awy_wpt *out_wpts,
                                             std::size_t max_wpts) {
        return ::navdb_awy_read_waypoints(awy_node, out_wpts, max_wpts);
    }
    static inline std::size_t get_segment(const char *awy_id,
                                          const char *from_id,
                                          const char *to_id,
                                          parray *out_nodes) {
        return ::navdb_awy_get_segment(awy_id, from_id, to_id, out_nodes);
    }

    static inline void shutdown() { ::navdb_awy_shutdown(); }
};

/* =========================================================================
 * Airports (apts.txt) & Airport Communications (aptcomms.txt) (navdb_apt.h)
 * ========================================================================= */
class Airport {
public:
    static inline int load_from_file(const char *filename,
                                     navdb_node_added_cb on_node_added = nullptr,
                                     void *user_ctx = nullptr) {
        return ::navdb_apt_load_from_file(filename, on_node_added, user_ctx);
    }
    static inline int load_from_file(const std::string &filename,
                                     navdb_node_added_cb on_node_added = nullptr,
                                     void *user_ctx = nullptr) {
        return ::navdb_apt_load_from_file(filename.c_str(), on_node_added, user_ctx);
    }
    static inline int load_from_file_w(const wchar_t *filename,
                                       navdb_node_added_cb on_node_added = nullptr,
                                       void *user_ctx = nullptr) {
        return ::navdb_apt_load_from_file_w(filename, on_node_added, user_ctx);
    }
    static inline int load_from_file_w(const std::wstring &filename,
                                       navdb_node_added_cb on_node_added = nullptr,
                                       void *user_ctx = nullptr) {
        return ::navdb_apt_load_from_file_w(filename.c_str(), on_node_added, user_ctx);
    }
    static inline int load_from_mem(const void *buf, std::size_t len,
                                    navdb_node_added_cb on_node_added = nullptr,
                                    void *user_ctx = nullptr) {
        return ::navdb_apt_load_from_mem(buf, len, on_node_added, user_ctx);
    }
    static inline void unload() { ::navdb_apt_unload(); }
    static inline bool is_loaded() { return ::navdb_apt_is_loaded() != 0; }
    static inline const dg_filemap *filemap() { return ::navdb_apt_get_filemap(); }

    static inline int read_record(const navdb_node *node, navdb_airport *out_rec) {
        return ::navdb_apt_read_record(node, out_rec);
    }
    static inline std::size_t read_runways(const navdb_node *node,
                                           navdb_runway *out_rwys,
                                           std::size_t max_rwys) {
        return ::navdb_apt_read_runways(node, out_rwys, max_rwys);
    }

    static inline multimap *index() { return ::navdb_apt_get_index(); }
    static inline std::size_t count() { return ::navdb_apt_count(); }
    static inline navdb_node *at(std::size_t idx) { return ::navdb_apt_at(idx); }
    static inline const parray *array() { return ::navdb_apt_array(); }

    static inline std::size_t find(const char *id, int exact_match = 1,
                                   navdb_visit_fn visit = nullptr,
                                   void *user_ctx = nullptr) {
        return ::navdb_apt_find(id, exact_match, visit, user_ctx);
    }
    static inline std::size_t search(const char *id, parray *out_nodes,
                                     int exact_match = 0) {
        return ::navdb_apt_search(id, exact_match, out_nodes);
    }
    static inline navdb_node *find_exact(const char *icao) {
        return ::navdb_apt_find_exact(icao);
    }
    static inline navdb_node *find_nearest(const char *id, double lat, double lon,
                                           int exact_match = 0,
                                           double *out_dist_m = nullptr) {
        return ::navdb_apt_find_nearest(id, lat, lon, exact_match, out_dist_m);
    }

    static inline void shutdown() { ::navdb_apt_shutdown(); }
};

class AirportComm {
public:
    static inline int load_from_file(const char *filename) {
        return ::navdb_apt_comms_load_from_file(filename);
    }
    static inline int load_from_file(const std::string &filename) {
        return ::navdb_apt_comms_load_from_file(filename.c_str());
    }
    static inline int load_from_file_w(const wchar_t *filename) {
        return ::navdb_apt_comms_load_from_file_w(filename);
    }
    static inline int load_from_file_w(const std::wstring &filename) {
        return ::navdb_apt_comms_load_from_file_w(filename.c_str());
    }
    static inline int load_from_mem(const void *buf, std::size_t len) {
        return ::navdb_apt_comms_load_from_mem(buf, len);
    }
    static inline void unload() { ::navdb_apt_comms_unload(); }
    static inline bool is_loaded() { return ::navdb_apt_comms_is_loaded() != 0; }
    static inline const dg_filemap *filemap() { return ::navdb_apt_comms_get_filemap(); }

    static inline multimap *index() { return ::navdb_apt_comms_get_index(); }
    static inline const navdb_comm_block *val_block(const void *mm_val) {
        return ::navdb_apt_comms_val_block(mm_val);
    }
    static inline std::size_t count() { return ::navdb_apt_comms_count(); }
    static inline std::size_t airport_count() { return ::navdb_apt_comms_airport_count(); }

    static inline std::size_t read(const char *icao,
                                   navdb_apt_comm *out_comms,
                                   std::size_t max_comms) {
        return ::navdb_apt_read_comms(icao, out_comms, max_comms);
    }
    static inline std::size_t read(const navdb_node *apt_node,
                                   navdb_apt_comm *out_comms,
                                   std::size_t max_comms) {
        return ::navdb_apt_read_comms_node(apt_node, out_comms, max_comms);
    }

    static inline void shutdown() { ::navdb_apt_comms_shutdown(); }
};

/* =========================================================================
 * Terminal Procedures: SIDs, STARs & Approaches (navdb_proc.h)
 * ========================================================================= */
class Sid {
public:
    static inline int load_from_file(const char *filename) { return ::navdb_sid_load_from_file(filename); }
    static inline int load_from_file(const std::string &filename) { return ::navdb_sid_load_from_file(filename.c_str()); }
    static inline int load_from_file_w(const wchar_t *filename) { return ::navdb_sid_load_from_file_w(filename); }
    static inline int load_from_file_w(const std::wstring &filename) { return ::navdb_sid_load_from_file_w(filename.c_str()); }
    static inline int load_from_mem(const void *buf, std::size_t len) { return ::navdb_sid_load_from_mem(buf, len); }
    static inline void unload() { ::navdb_sid_unload(); }
    static inline bool is_loaded() { return ::navdb_sid_is_loaded() != 0; }
    static inline const dg_filemap *filemap() { return ::navdb_sid_get_filemap(); }
    static inline multimap *index() { return ::navdb_sid_get_index(); }
    static inline std::size_t airport_count() { return ::navdb_sid_airport_count(); }

    static inline bool exists(const char *icao, const char *sid_id) {
        return ::navdb_sid_exists(icao, sid_id) != 0;
    }
    static inline std::size_t list(const char *icao, navdb_proc_info *out_infos, std::size_t max_infos) {
        return ::navdb_sid_list(icao, out_infos, max_infos);
    }
    static inline std::size_t list_transitions(const char *icao, const char *sid_id,
                                               navdb_proc_trans *out_trans, std::size_t max_trans) {
        return ::navdb_sid_list_transitions(icao, sid_id, out_trans, max_trans);
    }
    static inline bool find_for_fix(const char *icao, const char *fix_id, const char *runway,
                                    char *out_sid, std::size_t sid_cap,
                                    char *out_trans = nullptr, std::size_t trans_cap = 0) {
        return ::navdb_sid_find_for_fix(icao, fix_id, runway, out_sid, sid_cap, out_trans, trans_cap) != 0;
    }
    static inline std::size_t build_route(const char *icao, const char *sid_id,
                                          const char *runway, const char *trans_id,
                                          unsigned int options,
                                          navdb_proc_leg *out_legs, std::size_t max_legs) {
        return ::navdb_sid_build_route(icao, sid_id, runway, trans_id, options, out_legs, max_legs);
    }
    static inline void shutdown() { ::navdb_sid_shutdown(); }
};

class Star {
public:
    static inline int load_from_file(const char *filename) { return ::navdb_star_load_from_file(filename); }
    static inline int load_from_file(const std::string &filename) { return ::navdb_star_load_from_file(filename.c_str()); }
    static inline int load_from_file_w(const wchar_t *filename) { return ::navdb_star_load_from_file_w(filename); }
    static inline int load_from_file_w(const std::wstring &filename) { return ::navdb_star_load_from_file_w(filename.c_str()); }
    static inline int load_from_mem(const void *buf, std::size_t len) { return ::navdb_star_load_from_mem(buf, len); }
    static inline void unload() { ::navdb_star_unload(); }
    static inline bool is_loaded() { return ::navdb_star_is_loaded() != 0; }
    static inline const dg_filemap *filemap() { return ::navdb_star_get_filemap(); }
    static inline multimap *index() { return ::navdb_star_get_index(); }
    static inline std::size_t airport_count() { return ::navdb_star_airport_count(); }

    static inline bool exists(const char *icao, const char *star_id) {
        return ::navdb_star_exists(icao, star_id) != 0;
    }
    static inline std::size_t list(const char *icao, navdb_proc_info *out_infos, std::size_t max_infos) {
        return ::navdb_star_list(icao, out_infos, max_infos);
    }
    static inline std::size_t list_transitions(const char *icao, const char *star_id,
                                               navdb_proc_trans *out_trans, std::size_t max_trans) {
        return ::navdb_star_list_transitions(icao, star_id, out_trans, max_trans);
    }
    static inline bool find_for_fix(const char *icao, const char *fix_id, const char *runway,
                                    char *out_star, std::size_t star_cap,
                                    char *out_trans = nullptr, std::size_t trans_cap = 0) {
        return ::navdb_star_find_for_fix(icao, fix_id, runway, out_star, star_cap, out_trans, trans_cap) != 0;
    }
    static inline std::size_t build_route(const char *icao, const char *star_id,
                                          const char *trans_id, const char *runway,
                                          unsigned int options,
                                          navdb_proc_leg *out_legs, std::size_t max_legs) {
        return ::navdb_star_build_route(icao, star_id, trans_id, runway, options, out_legs, max_legs);
    }
    static inline void shutdown() { ::navdb_star_shutdown(); }
};

class Approach {
public:
    static inline int load_from_file(const char *filename) { return ::navdb_app_load_from_file(filename); }
    static inline int load_from_file(const std::string &filename) { return ::navdb_app_load_from_file(filename.c_str()); }
    static inline int load_from_file_w(const wchar_t *filename) { return ::navdb_app_load_from_file_w(filename); }
    static inline int load_from_file_w(const std::wstring &filename) { return ::navdb_app_load_from_file_w(filename.c_str()); }
    static inline int load_from_mem(const void *buf, std::size_t len) { return ::navdb_app_load_from_mem(buf, len); }
    static inline void unload() { ::navdb_app_unload(); }
    static inline bool is_loaded() { return ::navdb_app_is_loaded() != 0; }
    static inline const dg_filemap *filemap() { return ::navdb_app_get_filemap(); }
    static inline multimap *index() { return ::navdb_app_get_index(); }
    static inline std::size_t airport_count() { return ::navdb_app_airport_count(); }

    static inline std::size_t list(const char *icao, const char *runway_filter,
                                   navdb_app_info *out_infos, std::size_t max_infos) {
        return ::navdb_app_list(icao, runway_filter, out_infos, max_infos);
    }
    static inline std::size_t list_transitions(const char *icao, const char *runway,
                                               const char *app_type,
                                               navdb_proc_trans *out_trans, std::size_t max_trans) {
        return ::navdb_app_list_transitions(icao, runway, app_type, out_trans, max_trans);
    }
    static inline std::size_t build_route(const char *icao, const char *runway,
                                          const char *app_type, const char *app_trans,
                                          unsigned int options,
                                          navdb_proc_leg *out_legs, std::size_t max_legs) {
        return ::navdb_app_build_route(icao, runway, app_type, app_trans, options, out_legs, max_legs);
    }
    static inline void shutdown() { ::navdb_app_shutdown(); }
};

class Procedure {
public:
    static inline const navdb_proc_block *val_block(const void *mm_val) {
        return ::navdb_proc_val_block(mm_val);
    }
    static inline std::size_t build_arrival(const char *icao, const char *star_id,
                                            const char *star_trans, const char *runway,
                                            const char *app_type, const char *app_trans,
                                            unsigned int options,
                                            navdb_proc_leg *out_legs, std::size_t max_legs) {
        return ::navdb_arrival_build_route(icao, star_id, star_trans, runway,
                                           app_type, app_trans, options, out_legs, max_legs);
    }
    static inline void shutdown() { ::navdb_proc_shutdown(); }
};

/* =========================================================================
 * Minimum Sector Altitudes (msa.txt) (navdb_msa.h)
 * ========================================================================= */
class Msa {
public:
    static inline int load_from_file(const char *filename) {
        return ::navdb_msa_load_from_file(filename);
    }
    static inline int load_from_file(const std::string &filename) {
        return ::navdb_msa_load_from_file(filename.c_str());
    }
    static inline int load_from_file_w(const wchar_t *filename) {
        return ::navdb_msa_load_from_file_w(filename);
    }
    static inline int load_from_file_w(const std::wstring &filename) {
        return ::navdb_msa_load_from_file_w(filename.c_str());
    }
    static inline int load_from_mem(const void *buf, std::size_t len) {
        return ::navdb_msa_load_from_mem(buf, len);
    }
    static inline void unload() { ::navdb_msa_unload(); }
    static inline bool is_loaded() { return ::navdb_msa_is_loaded() != 0; }
    static inline const dg_filemap *filemap() { return ::navdb_msa_get_filemap(); }
    static inline multimap *index() { return ::navdb_msa_get_index(); }
    static inline const navdb_msa_block *val_block(const void *mm_val) {
        return ::navdb_msa_val_block(mm_val);
    }
    static inline std::size_t count() { return ::navdb_msa_count(); }
    static inline std::size_t center_count() { return ::navdb_msa_center_count(); }

    static inline std::size_t read(const char *center_id, char section_filter,
                                   navdb_msa *out_msas, std::size_t max_msas) {
        return ::navdb_msa_read(center_id, section_filter, out_msas, max_msas);
    }
    static inline std::size_t read(const navdb_node *node,
                                   navdb_msa *out_msas, std::size_t max_msas) {
        return ::navdb_msa_read_node(node, out_msas, max_msas);
    }
    static inline int sector_altitude(const navdb_msa *msa, double inbound_bearing_deg) {
        return ::navdb_msa_sector_altitude(msa, inbound_bearing_deg);
    }
    static inline int altitude_for_bearing(const char *center_id, char section_filter,
                                           double inbound_bearing_deg) {
        return ::navdb_msa_altitude_for_bearing(center_id, section_filter, inbound_bearing_deg);
    }
    static inline int altitude_at_point(const navdb_node *center_node, double lat, double lon) {
        return ::navdb_msa_altitude_at_point(center_node, lat, lon);
    }
    static inline int leg_min_altitude(const navdb_node *from_node, const navdb_node *to_node) {
        return ::navdb_msa_leg_min_altitude(from_node, to_node);
    }
    static inline void shutdown() { ::navdb_msa_shutdown(); }
};

/* =========================================================================
 * Oceanic Tracks (NAT & PACOT) Scraper & Registry (navdb_fpl.h)
 * ========================================================================= */
class Track {
public:
    static inline int fetch_url(const char *url, sbuf *out_sbuf) {
        return ::navdb_track_fetch_url(url, out_sbuf);
    }
    static inline int fetch_nat(const char *url = nullptr) {
        return ::navdb_track_fetch_nat(url);
    }
    static inline int fetch_pacot(const char *url) {
        return ::navdb_track_fetch_pacot(url);
    }
    static inline int parse_nat(const char *text, std::size_t len = 0) {
        return ::navdb_track_parse_nat(text, len);
    }
    static inline int parse_nat(const std::string &text) {
        return ::navdb_track_parse_nat(text.c_str(), text.size());
    }
    static inline int parse_pacot(const char *text, std::size_t len = 0) {
        return ::navdb_track_parse_pacot(text, len);
    }
    static inline int parse_pacot(const std::string &text) {
        return ::navdb_track_parse_pacot(text.c_str(), text.size());
    }
    static inline int add(const char *id, char kind, char direction,
                          int min_fl, int max_fl, const char *route_str) {
        return ::navdb_track_add(id, kind, direction, min_fl, max_fl, route_str);
    }
    static inline const navdb_oceanic_track *find(const char *id) {
        return ::navdb_track_find(id);
    }
    static inline std::size_t count() { return ::navdb_track_count(); }
    static inline const navdb_oceanic_track *at(std::size_t idx) {
        return ::navdb_track_at(idx);
    }
    static inline void clear() { ::navdb_track_clear(); }
};

/* =========================================================================
 * RAII Flight Plan, ICAO Route Tokenizer & IFR TSP Auto-Router (navdb_fpl.h)
 * ========================================================================= */
class FlightPlan {
public:
    FlightPlan() : fpl_(::navdb_fpl_create()) {}
    ~FlightPlan() {
        if (fpl_ != nullptr) {
            ::navdb_fpl_destroy(fpl_);
            fpl_ = nullptr;
        }
    }

    FlightPlan(const FlightPlan &) = delete;
    FlightPlan &operator=(const FlightPlan &) = delete;

    FlightPlan(FlightPlan &&other) noexcept : fpl_(other.fpl_) {
        other.fpl_ = nullptr;
    }
    FlightPlan &operator=(FlightPlan &&other) noexcept {
        if (this != &other) {
            if (fpl_ != nullptr) {
                ::navdb_fpl_destroy(fpl_);
            }
            fpl_ = other.fpl_;
            other.fpl_ = nullptr;
        }
        return *this;
    }

    inline navdb_fpl *raw() { return fpl_; }
    inline const navdb_fpl *raw() const { return fpl_; }
    inline bool valid() const { return fpl_ != nullptr; }

    inline void clear() { ::navdb_fpl_clear(fpl_); }
    inline std::size_t leg_count() const { return ::navdb_fpl_leg_count(fpl_); }
    inline navdb_fpl_leg *leg_at(std::size_t idx) const { return ::navdb_fpl_leg_at(fpl_, idx); }

    inline int add_alternate(const char *altn_icao) {
        return ::navdb_fpl_add_alternate(fpl_, altn_icao);
    }
    inline std::size_t alt_count() const { return ::navdb_fpl_alt_count(fpl_); }
    inline navdb_fpl_alt *alt_at(std::size_t idx) const { return ::navdb_fpl_alt_at(fpl_, idx); }
    inline void clear_alternates() { ::navdb_fpl_clear_alternates(fpl_); }

    inline int recalc() { return ::navdb_fpl_recalc(fpl_); }

    inline std::string to_icao_string() const {
        char buf[2048];
        std::size_t n = ::navdb_fpl_to_icao_string(fpl_, buf, sizeof(buf));
        return std::string(buf, n);
    }

    inline int parse_icao(const char *route_str,
                          const navdb_fpl_parse_opts *opts = nullptr,
                          navdb_fpl_diag *out_diag = nullptr) {
        return ::navdb_fpl_parse_icao(fpl_, route_str, opts, out_diag);
    }
    inline int parse_icao(const std::string &route_str,
                          const navdb_fpl_parse_opts *opts = nullptr,
                          navdb_fpl_diag *out_diag = nullptr) {
        return ::navdb_fpl_parse_icao(fpl_, route_str.c_str(), opts, out_diag);
    }

    inline int autoroute(const navdb_autoroute_opts &opts,
                         navdb_fpl_diag *out_diag = nullptr) {
        return ::navdb_fpl_autoroute(fpl_, &opts, out_diag);
    }

    static inline int validate_icao(const char *route_str,
                                    const navdb_fpl_parse_opts *opts = nullptr,
                                    navdb_fpl_diag *out_diag = nullptr) {
        return ::navdb_fpl_validate_icao(route_str, opts, out_diag);
    }
    static inline const char *err_string(int err_code) {
        return ::navdb_fpl_err_string(err_code);
    }
    static inline void set_leg_cb(navdb_fpl_leg_cb cb, void *user_ctx = nullptr) {
        ::navdb_fpl_set_leg_cb(cb, user_ctx);
    }
    static inline navdb_fpl_leg_cb get_leg_cb(void **out_user_ctx = nullptr) {
        return ::navdb_fpl_get_leg_cb(out_user_ctx);
    }
    static inline void shutdown() { ::navdb_fpl_shutdown(); }

private:
    navdb_fpl *fpl_;
};

} /* namespace navdb */

#endif /* LIBNAVDBCPP_H */
