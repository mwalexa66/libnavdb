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
 *   #include "libnavdbcpp.h"
 *   int main() {
 *       dg::LibraryGuard dg_guard;      // calls dglib_shutdown() last
 *       navdb::LibraryGuard nav_guard;  // calls navdb_shutdown() first
 *       if (navdb::Cycle::load_from_file("navdata/cycle_info.txt") == NAVDB_OK) {
 *           std::printf("AIRAC %s (rev %s) [%s]\n",
 *                       navdb::Cycle::cycle_cstr(),
 *                       navdb::Cycle::version_cstr(),
 *                       navdb::Cycle::validity_cstr());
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

} /* namespace navdb */

#endif /* LIBNAVDBCPP_H */
