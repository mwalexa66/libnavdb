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
 * @file navdb_cycle.c
 * @brief Implementation of the one-shot AIRAC @c cycle_info.txt parser.
 */

#include "libnavdb.h"
#include "navdb_cycle.h"

static sbuf *g_navdb_cycle    = NULL;
static sbuf *g_navdb_version  = NULL;
static sbuf *g_navdb_validity = NULL;

/* Strict ANSI C89 case-insensitive ASCII string comparison */
static int navdb_cycle_strcasecmp(const char *a, const char *b)
{
    unsigned char ca;
    unsigned char cb;

    while (*a != '\0' && *b != '\0') {
        ca = (unsigned char)tolower((unsigned char)*a);
        cb = (unsigned char)tolower((unsigned char)*b);
        if (ca != cb) {
            return (int)ca - (int)cb;
        }
        a++;
        b++;
    }
    return (int)(unsigned char)tolower((unsigned char)*a) -
           (int)(unsigned char)tolower((unsigned char)*b);
}

/* Assign raw bytes into *dst, creating or reusing its pooled sbuf in place */
static int navdb_cycle_set_mem(sbuf **dst, const char *src, size_t len)
{
    if (*dst == NULL) {
        *dst = sbuf_from_mem(src, len);
        return (*dst != NULL) ? NAVDB_OK : NAVDB_ERR_NOMEM;
    }
    sbuf_clear(*dst);
    if (len > 0) {
        if (sbuf_append_mem(*dst, src, len) != 0) {
            return NAVDB_ERR_NOMEM;
        }
    }
    return NAVDB_OK;
}

/* Assign a NUL-terminated C string into *dst */
static int navdb_cycle_set_cstr(sbuf **dst, const char *src)
{
    size_t len;

    len = (src != NULL) ? strlen(src) : 0;
    return navdb_cycle_set_mem(dst, (src != NULL) ? src : "", len);
}

/* Reset all three cycle fields to the "Unknown" fallback */
static int navdb_cycle_reset_unknown(void)
{
    if (navdb_cycle_set_cstr(&g_navdb_cycle, NAVDB_CYCLE_UNKNOWN) != NAVDB_OK) {
        return NAVDB_ERR_NOMEM;
    }
    if (navdb_cycle_set_cstr(&g_navdb_version, NAVDB_CYCLE_UNKNOWN) != NAVDB_OK) {
        return NAVDB_ERR_NOMEM;
    }
    if (navdb_cycle_set_cstr(&g_navdb_validity, NAVDB_CYCLE_UNKNOWN) != NAVDB_OK) {
        return NAVDB_ERR_NOMEM;
    }
    return NAVDB_OK;
}

/* Ensure a single getter buffer exists, initializing to "Unknown" on first use */
static sbuf *navdb_cycle_ensure_field(sbuf **slot)
{
    if (*slot == NULL) {
        *slot = sbuf_from_cstr(NAVDB_CYCLE_UNKNOWN);
    }
    return *slot;
}

/* Parse AIRAC metadata lines from an already-mapped file handle */
static int navdb_cycle_parse_mapfile(dg_mapfile *mf)
{
    sbuf *line;
    sbuf *key;
    sbuf *val;
    int got_cycle;
    int got_version;
    int got_validity;
    int first_line;
    int rc;

    rc = navdb_cycle_reset_unknown();
    if (rc != NAVDB_OK) {
        return rc;
    }

    line = sbuf_init(128);
    key  = sbuf_init(64);
    val  = sbuf_init(128);
    if (line == NULL || key == NULL || val == NULL) {
        sbuf_kill(val);
        sbuf_kill(key);
        sbuf_kill(line);
        return NAVDB_ERR_NOMEM;
    }

    got_cycle    = 0;
    got_version  = 0;
    got_validity = 0;
    first_line   = 1;

    while (dg_mapline_to_sbuf(line, mf) >= 0) {
        const char *kstr;

        /* Strip optional UTF-8 BOM on the very first line */
        if (first_line) {
            first_line = 0;
            if (sbuf_len(line) >= 3 &&
                (unsigned char)line->data[0] == 0xEF &&
                (unsigned char)line->data[1] == 0xBB &&
                (unsigned char)line->data[2] == 0xBF) {
                (void)sbuf_erase(line, 0, 3);
            }
        }

        if (sbuf_split_kv(line, ':', key, val) != 0) {
            continue;
        }
        if (sbuf_is_empty(val)) {
            continue;
        }

        kstr = sbuf_cstr(key);
        if (!got_cycle && navdb_cycle_strcasecmp(kstr, "AIRAC cycle") == 0) {
            rc = navdb_cycle_set_mem(&g_navdb_cycle, sbuf_cstr(val), sbuf_len(val));
            if (rc != NAVDB_OK) {
                break;
            }
            got_cycle = 1;
        } else if (!got_version && navdb_cycle_strcasecmp(kstr, "Version") == 0) {
            rc = navdb_cycle_set_mem(&g_navdb_version, sbuf_cstr(val), sbuf_len(val));
            if (rc != NAVDB_OK) {
                break;
            }
            got_version = 1;
        } else if (!got_validity && navdb_cycle_strcasecmp(kstr, "Valid (from/to)") == 0) {
            rc = navdb_cycle_set_mem(&g_navdb_validity, sbuf_cstr(val), sbuf_len(val));
            if (rc != NAVDB_OK) {
                break;
            }
            got_validity = 1;
        }

        if (got_cycle && got_version && got_validity) {
            break;
        }
    }

    sbuf_kill(val);
    sbuf_kill(key);
    sbuf_kill(line);
    return rc;
}

int EXPORT navdb_cycle_load_from_file(const char *filename)
{
    dg_mapfile *mf;
    int rc;

    if (filename == NULL || filename[0] == '\0') {
        (void)navdb_cycle_reset_unknown();
        return NAVDB_ERR_INVALID;
    }

    mf = dg_mapfile_open(filename);
    if (mf == NULL) {
        (void)navdb_cycle_reset_unknown();
        return NAVDB_ERR_IO;
    }

    rc = navdb_cycle_parse_mapfile(mf);
    dg_mapfile_close(mf);
    return rc;
}

int EXPORT navdb_cycle_load_from_file_w(const wchar_t *filename)
{
    dg_mapfile *mf;
    int rc;

    if (filename == NULL || filename[0] == L'\0') {
        (void)navdb_cycle_reset_unknown();
        return NAVDB_ERR_INVALID;
    }

    mf = dg_mapfile_open_w(filename);
    if (mf == NULL) {
        (void)navdb_cycle_reset_unknown();
        return NAVDB_ERR_IO;
    }

    rc = navdb_cycle_parse_mapfile(mf);
    dg_mapfile_close(mf);
    return rc;
}

int EXPORT navdb_cycle_load_from_mem(const void *buf, size_t len)
{
    dg_mapfile *mf;
    int rc;

    if (buf == NULL && len > 0) {
        (void)navdb_cycle_reset_unknown();
        return NAVDB_ERR_INVALID;
    }

    mf = dg_mapfile_from_mem(buf, len);
    if (mf == NULL) {
        (void)navdb_cycle_reset_unknown();
        return NAVDB_ERR_NOMEM;
    }

    rc = navdb_cycle_parse_mapfile(mf);
    dg_mapfile_close(mf);
    return rc;
}

sbuf EXPORT *navdb_get_cycle(void)
{
    return navdb_cycle_ensure_field(&g_navdb_cycle);
}

sbuf EXPORT *navdb_get_version(void)
{
    return navdb_cycle_ensure_field(&g_navdb_version);
}

sbuf EXPORT *navdb_get_validity(void)
{
    return navdb_cycle_ensure_field(&g_navdb_validity);
}

void EXPORT navdb_cycle_shutdown(void)
{
    if (g_navdb_cycle != NULL) {
        sbuf_kill(g_navdb_cycle);
        g_navdb_cycle = NULL;
    }
    if (g_navdb_version != NULL) {
        sbuf_kill(g_navdb_version);
        g_navdb_version = NULL;
    }
    if (g_navdb_validity != NULL) {
        sbuf_kill(g_navdb_validity);
        g_navdb_validity = NULL;
    }
}
