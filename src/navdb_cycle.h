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
 * @file navdb_cycle.h
 * @brief One-shot AIRAC cycle metadata parser (@c cycle_info.txt) backed by
 *        @c libdglib @c sbuf string buffers.
 *
 * Parses the @c AIRAC cycle, @c Version, and @c Valid (from/to) header fields
 * from an AIRAC @c cycle_info.txt file via @c dgmapline, immediately unmaps
 * and closes the file, and stores the extracted strings in internal pooled
 * ::sbuf buffers.
 *
 * Any field not yet loaded or absent/empty in the file automatically falls
 * back to @c "Unknown". Call navdb_cycle_shutdown() (or navdb_shutdown())
 * before @c dglib_shutdown() to release all buffers cleanly.
 */

#ifndef NAVDB_CYCLE_H
#define NAVDB_CYCLE_H

#include "libnavdb.h"

/**
 * @brief Fallback string returned for any AIRAC cycle field that was not extracted.
 */
#define NAVDB_CYCLE_UNKNOWN "Unknown"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Load and parse an AIRAC @c cycle_info.txt file using a narrow path.
 *
 * Opens the file via @c dg_mapfile_open(), extracts the @c AIRAC cycle,
 * @c Version, and @c Valid (from/to) fields into internal ::sbuf buffers, and
 * closes the mapping immediately before returning.
 *
 * Safe to call repeatedly to reload from a new file. On open/argument error,
 * all three stored fields are reset to @c "Unknown".
 *
 * @param filename NUL-terminated path to @c cycle_info.txt.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID if @p filename is
 *         @c NULL or empty, ::NAVDB_ERR_IO if the file cannot be opened, or
 *         ::NAVDB_ERR_NOMEM on allocation failure.
 */
int EXPORT navdb_cycle_load_from_file(const char *filename);

/**
 * @brief Load and parse an AIRAC @c cycle_info.txt file using a wide (@c wchar_t) path.
 *
 * Windows NT native Unicode counterpart using @c dg_mapfile_open_w() (with
 * automatic `\\?\` extended-length path promotion on Windows and UTF-8
 * transcoding on POSIX). Closes the mapping immediately after parsing.
 *
 * Safe to call repeatedly to reload from a new file. On open/argument error,
 * all three stored fields are reset to @c "Unknown".
 *
 * @param filename NUL-terminated wide path to @c cycle_info.txt.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID if @p filename is
 *         @c NULL or empty, ::NAVDB_ERR_IO if the file cannot be opened, or
 *         ::NAVDB_ERR_NOMEM on allocation failure.
 */
int EXPORT navdb_cycle_load_from_file_w(const wchar_t *filename);

/**
 * @brief Parse AIRAC cycle metadata directly from a caller-owned memory buffer.
 *
 * Zero-copy wrapper over @c dg_mapfile_from_mem(). Useful for embedded
 * resources, unit testing, or pre-loaded buffers.
 *
 * @param buf Pointer to raw text bytes (may be @c NULL only if @p len == 0).
 * @param len Length of @p buf in bytes.
 * @return ::NAVDB_OK (0) on success, ::NAVDB_ERR_INVALID on invalid buffer,
 *         or ::NAVDB_ERR_NOMEM on allocation failure.
 */
int EXPORT navdb_cycle_load_from_mem(const void *buf, size_t len);

/**
 * @brief Retrieve the extracted AIRAC cycle identifier buffer (e.g. @c "2612").
 *
 * If no file has been loaded or the @c AIRAC cycle field could not be
 * extracted, the returned ::sbuf contains @c "Unknown".
 *
 * @return Owned pointer to the internal ::sbuf (do @b not call @c sbuf_kill()
 *         on it; released by navdb_cycle_shutdown() / navdb_shutdown()), or
 *         @c NULL only on out-of-memory.
 */
sbuf EXPORT *navdb_get_cycle(void);

/**
 * @brief Retrieve the extracted AIRAC revision/version buffer (e.g. @c "1").
 *
 * If no file has been loaded or the @c Version field could not be extracted,
 * the returned ::sbuf contains @c "Unknown".
 *
 * @return Owned pointer to the internal ::sbuf (do @b not call @c sbuf_kill()
 *         on it; released by navdb_cycle_shutdown() / navdb_shutdown()), or
 *         @c NULL only on out-of-memory.
 */
sbuf EXPORT *navdb_get_version(void);

/**
 * @brief Retrieve the extracted AIRAC validity period buffer
 *        (e.g. @c "26/NOV/2026 - 23/DEC/2026").
 *
 * If no file has been loaded or the @c Valid (from/to) field could not be
 * extracted, the returned ::sbuf contains @c "Unknown".
 *
 * @return Owned pointer to the internal ::sbuf (do @b not call @c sbuf_kill()
 *         on it; released by navdb_cycle_shutdown() / navdb_shutdown()), or
 *         @c NULL only on out-of-memory.
 */
sbuf EXPORT *navdb_get_validity(void);

/**
 * @brief Release all internal ::sbuf buffers held by the AIRAC cycle module.
 *
 * Idempotent and safe to call even if no cycle file was loaded. Invoked
 * automatically by navdb_shutdown(). Call before @c dglib_shutdown().
 */
void EXPORT navdb_cycle_shutdown(void);

#ifdef __cplusplus
}
#endif

/**
 * @example sample_cycle.c
 * Standalone AIRAC @c cycle_info.txt parser, wide-path loader, reload, and
 * @c "Unknown" fallback test suite (Valgrind-clean).
 */

#endif /* NAVDB_CYCLE_H */
