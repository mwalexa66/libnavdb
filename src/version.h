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
 * @file version.h
 * @brief Library name, semantic version, description queries, and global
 *        shutdown routine for @c libnavdb.
 */

#ifndef NAVDB_VERSION_H
#define NAVDB_VERSION_H

#include "libnavdb.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Retrieve the library version string (e.g. @c "1.0.0.0").
 *
 * When @p buff is @c NULL, returns a pointer to internal static storage.
 * When @p buff is non-@c NULL, copies the NUL-terminated version string into
 * @p buff and returns @p buff.
 *
 * @param buff Optional caller-supplied destination buffer (must be large enough
 *             to hold the version string plus NUL terminator), or @c NULL.
 * @return Pointer to the version string (static storage or @p buff).
 */
const char EXPORT *libnavdb_getversion(char *buff);

/**
 * @brief Retrieve the library name string (e.g. @c "Libnavdb").
 *
 * When @p buff is @c NULL, returns a pointer to internal static storage.
 * When @p buff is non-@c NULL, copies the NUL-terminated name string into
 * @p buff and returns @p buff.
 *
 * @param buff Optional caller-supplied destination buffer (must be large enough
 *             to hold the library name plus NUL terminator), or @c NULL.
 * @return Pointer to the library name string (static storage or @p buff).
 */
const char EXPORT *libnavdb_getname(char *buff);

/**
 * @brief Retrieve the library description string.
 *
 * When @p buff is @c NULL, returns a pointer to internal static storage.
 * When @p buff is non-@c NULL, copies the NUL-terminated description string
 * into @p buff and returns @p buff.
 *
 * @param buff Optional caller-supplied destination buffer (must be large enough
 *             to hold the description string plus NUL terminator), or @c NULL.
 * @return Pointer to the library description string (static storage or @p buff).
 */
const char EXPORT *libnavdb_getdescription(char *buff);

/**
 * @brief Release all internal resources owned by @c libnavdb.
 *
 * Tears down all loaded @c libnavdb modules (flight plan / regex cache, MSA,
 * terminal procedures, airways, airports & comms, intersections, VOR/NDB
 * navaids, AIRAC cycle info, and the shared core graph / global index).
 *
 * Safe to invoke even if no database files were loaded, and safe to call
 * multiple times (idempotent). Call navdb_shutdown() @b before calling
 * @c dglib_shutdown() (or @c sbuf_pool_shutdown() in standalone builds) so
 * all @c sbuf instances and @c libdglib containers owned by @c libnavdb are
 * released before @c libdglib tears down its internal slab pools.
 */
void EXPORT navdb_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* NAVDB_VERSION_H */
