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
 * @file libnavdb.h
 * @brief Master umbrella header for the @c libnavdb AIRAC navigation database
 *        library (strict ANSI C89/C90, built on @c libdglib).
 *
 * Handles cross-platform @c EXPORT symbol visibility cleanly across Windows
 * DLLs (importing @c libdglib while exporting @c libnavdb), POSIX shared
 * objects (@c .so), static archives, and standalone source compilation, then
 * includes @c libdglib.h and all @c libnavdb module headers.
 */

#ifndef LIBNAVDB_H
#define LIBNAVDB_H

/*
 * Configure EXPORT before including libdglib.h:
 * - Building libnavdb.dll on Windows: libdglib symbols are imported from
 *   libdglib.dll while libnavdb symbols are exported below.
 * - Building or consuming statically (NAVDB_STATIC): EXPORT is empty.
 * - Importing libnavdb.dll on Windows (NAVDB_IMPORT_DLL): both libdglib and
 *   libnavdb symbols use dllimport.
 * - Standalone direct-source compilation without build macros: default EXPORT
 *   to empty so libdglib.h does not emit unwanted dllexport directives.
 */
#if defined(BUILDING_NAVDB_DLL) && (defined(_WIN32) || defined(__CYGWIN__))
#  ifdef EXPORT
#    undef EXPORT
#  endif
#  define EXPORT __declspec(dllimport)
#elif defined(NAVDB_IMPORT_DLL) && (defined(_WIN32) || defined(__CYGWIN__))
#  ifdef EXPORT
#    undef EXPORT
#  endif
#  define EXPORT __declspec(dllimport)
#elif defined(NAVDB_STATIC)
#  ifdef EXPORT
#    undef EXPORT
#  endif
#  define EXPORT
#elif !defined(EXPORT) && !defined(BUILDING_NAVDB_SO)
#  define EXPORT
#endif

#include "libdglib.h"

/*
 * Reconfigure EXPORT for libnavdb's own public symbols.
 */
#if defined(BUILDING_NAVDB_DLL)
#  ifdef EXPORT
#    undef EXPORT
#  endif
#  if defined(_WIN32) || defined(__CYGWIN__)
#    define EXPORT __declspec(dllexport)
#  elif defined(__GNUC__) && __GNUC__ >= 4
#    define EXPORT __attribute__((visibility("default")))
#  else
#    define EXPORT
#  endif
#elif defined(BUILDING_NAVDB_SO)
#  ifdef EXPORT
#    undef EXPORT
#  endif
#  if defined(__GNUC__) && __GNUC__ >= 4
#    define EXPORT __attribute__((visibility("default")))
#  else
#    define EXPORT
#  endif
#elif defined(NAVDB_IMPORT_DLL)
#  ifdef EXPORT
#    undef EXPORT
#  endif
#  if defined(_WIN32) || defined(__CYGWIN__)
#    define EXPORT __declspec(dllimport)
#  else
#    define EXPORT
#  endif
#elif defined(NAVDB_STATIC)
#  ifdef EXPORT
#    undef EXPORT
#  endif
#  define EXPORT
#endif

/**
 * @defgroup navdb_status Status and Error Codes
 * @{
 */
#define NAVDB_OK           0   /**< Operation completed successfully. */
#define NAVDB_ERR_INVALID -1   /**< Invalid argument (e.g., NULL or empty path). */
#define NAVDB_ERR_IO      -2   /**< File could not be opened or memory-mapped. */
#define NAVDB_ERR_NOMEM   -3   /**< Memory allocation failure. */
#define NAVDB_ERR_FORMAT  -4   /**< Malformed file content or invalid record format. */
/** @} */

/* Public libnavdb module headers */
#include "version.h"
#include "navdb_core.h"
#include "navdb_cycle.h"
#include "navdb_navaid.h"
#include "navdb_int.h"
#include "navdb_awy.h"
#include "navdb_apt.h"
#include "navdb_proc.h"
#include "navdb_msa.h"
#include "navdb_fpl.h"

#endif /* LIBNAVDB_H */
