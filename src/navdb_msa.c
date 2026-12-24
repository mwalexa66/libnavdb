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
 * @file navdb_msa.c
 * @brief Implementation of the memory-mapped (@c dg_filemap) Minimum Sector
 *        Altitude (@c msa.txt) handler and auto-router clearance queries.
 */

#include "libnavdb.h"
#include "navdb_msa.h"
#include <math.h>

static dg_filemap *g_msa_fm    = NULL;
static multimap   *g_msa_index = NULL;
static size_t      g_msa_total = 0;

/* =========================================================================
 * Internal parsing & geometry helpers
 * ========================================================================= */

static void navdb_msa_trim_slice(const char *src, size_t len,
                                 const char **out_ptr, size_t *out_len)
{
    while (len > 0 && isspace((unsigned char)*src)) {
        src++;
        len--;
    }
    while (len > 0 && isspace((unsigned char)src[len - 1])) {
        len--;
    }
    *out_ptr = src;
    *out_len = len;
}

static void navdb_msa_copy_upper(char *dst, size_t dst_cap,
                                 const char *src, size_t src_len)
{
    size_t n;
    size_t i;

    if (dst == NULL || dst_cap == 0) {
        return;
    }
    if (src == NULL || src_len == 0) {
        dst[0] = '\0';
        return;
    }
    n = src_len;
    if (n >= dst_cap) {
        n = dst_cap - 1;
    }
    for (i = 0; i < n; i++) {
        dst[i] = (char)toupper((unsigned char)src[i]);
    }
    dst[n] = '\0';
}

static int navdb_msa_parse_uint(const char *s, size_t len, int *out_val)
{
    size_t i;
    long v;

    if (s == NULL || len == 0 || out_val == NULL) {
        return -1;
    }
    v = 0;
    for (i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return -1;
        }
        v = v * 10L + (long)(s[i] - '0');
        if (v > 100000L) {
            return -1;
        }
    }
    *out_val = (int)v;
    return 0;
}

static double navdb_msa_norm360(double deg)
{
    double r;

    r = fmod(deg, 360.0);
    if (r < 0.0) {
        r += 360.0;
    }
    if (r >= 360.0) {
        r -= 360.0;
    }
    return r;
}

static char navdb_msa_section_for_node(const navdb_node *node)
{
    if (node == NULL) {
        return NAVDB_MSA_SEC_ANY;
    }
    if (node->kind == NAVDB_KIND_APT) {
        return NAVDB_MSA_SEC_AIRPORT;
    }
    if (node->kind == NAVDB_KIND_VOR || node->kind == NAVDB_KIND_NDB) {
        return NAVDB_MSA_SEC_NAVAID;
    }
    if (node->kind == NAVDB_KIND_INT || node->kind == NAVDB_KIND_FIX) {
        return NAVDB_MSA_SEC_ENROUTE;
    }
    return NAVDB_MSA_SEC_ANY;
}

static void navdb_msa_finalize_sectors(navdb_msa *rec)
{
    unsigned int i;
    int min_a;
    int max_a;

    if (rec == NULL || rec->sector_count == 0) {
        return;
    }

    min_a = rec->sectors[0].alt_ft;
    max_a = rec->sectors[0].alt_ft;
    for (i = 0; i < rec->sector_count; i++) {
        if (rec->sector_count == 1) {
            rec->sectors[i].bearing_to = rec->sectors[i].bearing_from;
        } else {
            rec->sectors[i].bearing_to =
                rec->sectors[(i + 1) % rec->sector_count].bearing_from;
        }
        if (rec->sectors[i].alt_ft < min_a) {
            min_a = rec->sectors[i].alt_ft;
        }
        if (rec->sectors[i].alt_ft > max_a) {
            max_a = rec->sectors[i].alt_ft;
        }
    }
    rec->min_alt_ft = min_a;
    rec->max_alt_ft = max_a;
}

/*
 * Standard AIRAC msa.txt fixed-width layout (44 chars per line):
 *   cols  0..5  (6): Center ID
 *   col   6     (1): ARINC section code ('P', 'D', 'E')
 *   cols  8..10 (3): Sector 1 bearing (0..360)
 *   cols 15..17 (3): Sector 1 altitude (hundreds of feet)
 *   cols 19..21 (3): Radius in NM (blank defaults to 25 NM)
 *   cols 22..24 (3): Optional Sector 2 bearing
 *   cols 29..31 (3): Optional Sector 2 altitude (hundreds of feet)
 *   cols 33..35 (3): Optional Sector 3 bearing
 *   cols 40..42 (3): Optional Sector 3 altitude (hundreds of feet)
 */
static int navdb_msa_parse_fixed(const char *line, size_t line_len,
                                 size_t file_offset, navdb_msa *out_rec)
{
    const char *p;
    size_t n;
    const char *id_p;
    size_t id_n;
    char sec;
    int b1;
    int a1;
    int rad;
    int b2;
    int a2;
    int b3;
    int a3;
    size_t slice_end;
    navdb_msa tmp;

    if (line_len < 17) {
        return NAVDB_ERR_FORMAT;
    }
    sec = (char)toupper((unsigned char)line[6]);
    if (sec != 'P' && sec != 'D' && sec != 'E') {
        return NAVDB_ERR_FORMAT;
    }

    navdb_msa_trim_slice(line, 6, &id_p, &id_n);
    if (id_n == 0 || id_n >= NAVDB_ID_MAX) {
        return NAVDB_ERR_FORMAT;
    }

    navdb_msa_trim_slice(line + 8, 3, &p, &n);
    if (navdb_msa_parse_uint(p, n, &b1) != 0 || b1 > 360) {
        return NAVDB_ERR_FORMAT;
    }

    slice_end = (line_len < 18) ? line_len : 18;
    navdb_msa_trim_slice(line + 15, slice_end - 15, &p, &n);
    if (navdb_msa_parse_uint(p, n, &a1) != 0) {
        return NAVDB_ERR_FORMAT;
    }

    rad = NAVDB_MSA_DEFAULT_RAD;
    if (line_len > 19) {
        slice_end = (line_len < 22) ? line_len : 22;
        navdb_msa_trim_slice(line + 19, slice_end - 19, &p, &n);
        if (n > 0) {
            if (navdb_msa_parse_uint(p, n, &rad) != 0 || rad <= 0) {
                rad = NAVDB_MSA_DEFAULT_RAD;
            }
        }
    }

    memset(&tmp, 0, sizeof(tmp));
    tmp.file_offset             = file_offset;
    tmp.line_len                = line_len;
    tmp.radius_nm               = rad;
    tmp.section                 = sec;
    navdb_msa_copy_upper(tmp.center_id, sizeof(tmp.center_id), id_p, id_n);
    tmp.sectors[0].bearing_from = b1;
    tmp.sectors[0].alt_ft       = a1 * 100;
    tmp.sector_count            = 1;

    /* Optional Sector 2 */
    if (line_len >= 31) {
        navdb_msa_trim_slice(line + 22, 3, &p, &n);
        if (n > 0 && navdb_msa_parse_uint(p, n, &b2) == 0 && b2 <= 360) {
            slice_end = (line_len < 32) ? line_len : 32;
            navdb_msa_trim_slice(line + 29, slice_end - 29, &p, &n);
            if (n > 0 && navdb_msa_parse_uint(p, n, &a2) == 0) {
                tmp.sectors[1].bearing_from = b2;
                tmp.sectors[1].alt_ft       = a2 * 100;
                tmp.sector_count            = 2;
            }
        }
    }

    /* Optional Sector 3 (gracefully ignored if upstream bearing > 360) */
    if (tmp.sector_count == 2 && line_len >= 42) {
        navdb_msa_trim_slice(line + 33, 3, &p, &n);
        if (n > 0 && navdb_msa_parse_uint(p, n, &b3) == 0 && b3 <= 360) {
            slice_end = (line_len < 43) ? line_len : 43;
            navdb_msa_trim_slice(line + 40, slice_end - 40, &p, &n);
            if (n > 0 && navdb_msa_parse_uint(p, n, &a3) == 0) {
                tmp.sectors[2].bearing_from = b3;
                tmp.sectors[2].alt_ft       = a3 * 100;
                tmp.sector_count            = 3;
            }
        }
    }

    navdb_msa_finalize_sectors(&tmp);
    if (out_rec != NULL) {
        *out_rec = tmp;
    }
    return NAVDB_OK;
}

/* Fallback whitespace parser for compact hand-authored test fixtures */
static int navdb_msa_parse_ws(const char *line, size_t line_len,
                              size_t file_offset, navdb_msa *out_rec)
{
    const char *toks[10];
    size_t lens[10];
    size_t pos;
    size_t start;
    size_t ntok;
    char sec;
    int b;
    int a;
    int rad;
    navdb_msa tmp;

    pos  = 0;
    ntok = 0;
    while (pos < line_len) {
        while (pos < line_len && isspace((unsigned char)line[pos])) {
            pos++;
        }
        if (pos >= line_len) {
            break;
        }
        start = pos;
        while (pos < line_len && !isspace((unsigned char)line[pos])) {
            pos++;
        }
        if (ntok < 10) {
            toks[ntok] = line + start;
            lens[ntok] = pos - start;
        }
        ntok++;
    }

    /* Valid whitespace shapes: 4 (no rad), 5 (1 sec), 7 (2 sec), 9 (3 sec) */
    if (ntok != 4 && ntok != 5 && ntok != 7 && ntok != 9) {
        return NAVDB_ERR_FORMAT;
    }
    if (lens[0] == 0 || lens[0] >= NAVDB_ID_MAX || lens[1] != 1) {
        return NAVDB_ERR_FORMAT;
    }
    sec = (char)toupper((unsigned char)toks[1][0]);
    if (sec != 'P' && sec != 'D' && sec != 'E') {
        return NAVDB_ERR_FORMAT;
    }
    if (navdb_msa_parse_uint(toks[2], lens[2], &b) != 0 || b > 360 ||
        navdb_msa_parse_uint(toks[3], lens[3], &a) != 0) {
        return NAVDB_ERR_FORMAT;
    }

    rad = NAVDB_MSA_DEFAULT_RAD;
    if (ntok >= 5) {
        if (navdb_msa_parse_uint(toks[4], lens[4], &rad) != 0 || rad <= 0) {
            return NAVDB_ERR_FORMAT;
        }
    }

    memset(&tmp, 0, sizeof(tmp));
    tmp.file_offset             = file_offset;
    tmp.line_len                = line_len;
    tmp.radius_nm               = rad;
    tmp.section                 = sec;
    navdb_msa_copy_upper(tmp.center_id, sizeof(tmp.center_id), toks[0], lens[0]);
    tmp.sectors[0].bearing_from = b;
    tmp.sectors[0].alt_ft       = a * 100;
    tmp.sector_count            = 1;

    if (ntok >= 7) {
        if (navdb_msa_parse_uint(toks[5], lens[5], &b) == 0 && b <= 360 &&
            navdb_msa_parse_uint(toks[6], lens[6], &a) == 0) {
            tmp.sectors[1].bearing_from = b;
            tmp.sectors[1].alt_ft       = a * 100;
            tmp.sector_count            = 2;
        }
    }
    if (tmp.sector_count == 2 && ntok == 9) {
        if (navdb_msa_parse_uint(toks[7], lens[7], &b) == 0 && b <= 360 &&
            navdb_msa_parse_uint(toks[8], lens[8], &a) == 0) {
            tmp.sectors[2].bearing_from = b;
            tmp.sectors[2].alt_ft       = a * 100;
            tmp.sector_count            = 3;
        }
    }

    navdb_msa_finalize_sectors(&tmp);
    if (out_rec != NULL) {
        *out_rec = tmp;
    }
    return NAVDB_OK;
}

static int navdb_msa_parse_line(const char *line, size_t line_len,
                                size_t file_offset, navdb_msa *out_rec)
{
    if (line == NULL || line_len == 0) {
        return NAVDB_ERR_FORMAT;
    }
    if (navdb_msa_parse_fixed(line, line_len, file_offset, out_rec) == NAVDB_OK) {
        return NAVDB_OK;
    }
    return navdb_msa_parse_ws(line, line_len, file_offset, out_rec);
}

static int navdb_msa_flush_block(const char *cur_id, const navdb_msa_block *blk)
{
    size_t id_len;

    if (cur_id == NULL || cur_id[0] == '\0' || blk == NULL || blk->count == 0) {
        return NAVDB_OK;
    }
    id_len = strlen(cur_id);
    if (mmap_insert_copy(g_msa_index, cur_id, id_len + 1,
                         blk, sizeof(*blk)) == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    return NAVDB_OK;
}

static int navdb_msa_index_filemap(dg_filemap *fm)
{
    const unsigned char *base;
    size_t total_size;
    size_t pos;
    size_t line_off;
    size_t line_len;
    size_t line_end;
    const unsigned char *nl;
    const char *line_ptr;
    int first_line;
    navdb_msa rec;
    char cur_id[NAVDB_ID_MAX];
    navdb_msa_block cur_blk;

    if (g_msa_index == NULL) {
        g_msa_index = navdb_index_create();
        if (g_msa_index == NULL) {
            return NAVDB_ERR_NOMEM;
        }
    }

    base       = dg_mdata(fm);
    total_size = dg_msize(fm);
    pos        = 0;
    first_line = 1;
    cur_id[0]  = '\0';
    memset(&cur_blk, 0, sizeof(cur_blk));

    while (pos < total_size) {
        line_off = pos;
        nl = (const unsigned char *)memchr(base + pos, '\n', total_size - pos);
        if (nl != NULL) {
            line_len = (size_t)(nl - (base + pos));
            pos = (size_t)(nl - base) + 1;
        } else {
            line_len = total_size - pos;
            pos = total_size;
        }
        line_end = pos;

        if (first_line) {
            first_line = 0;
            if (line_len >= 3 &&
                base[line_off] == 0xEF &&
                base[line_off + 1] == 0xBB &&
                base[line_off + 2] == 0xBF) {
                line_off += 3;
                line_len -= 3;
            }
        }

        while (line_len > 0 && base[line_off + line_len - 1] == '\r') {
            line_len--;
        }

        line_ptr = (const char *)(base + line_off);
        if (line_len == 0 || *line_ptr == ';') {
            continue;
        }
        {
            size_t k;

            k = 0;
            while (k < line_len && isspace((unsigned char)line_ptr[k])) {
                k++;
            }
            if (k >= line_len || line_ptr[k] == ';') {
                continue;
            }
        }

        if (navdb_msa_parse_line(line_ptr, line_len, line_off, &rec) != NAVDB_OK) {
            continue;
        }

        if (cur_id[0] == '\0' || strcmp(cur_id, rec.center_id) != 0) {
            if (cur_id[0] != '\0') {
                if (navdb_msa_flush_block(cur_id, &cur_blk) != NAVDB_OK) {
                    return NAVDB_ERR_NOMEM;
                }
            }
            strcpy(cur_id, rec.center_id);
            cur_blk.file_offset = line_off;
            cur_blk.block_len   = line_end - line_off;
            cur_blk.count       = 1;
        } else {
            cur_blk.block_len = line_end - cur_blk.file_offset;
            cur_blk.count++;
        }
        g_msa_total++;
    }

    if (cur_id[0] != '\0') {
        if (navdb_msa_flush_block(cur_id, &cur_blk) != NAVDB_OK) {
            return NAVDB_ERR_NOMEM;
        }
    }

    return NAVDB_OK;
}

/* =========================================================================
 * Public lifecycle & accessors
 * ========================================================================= */

int EXPORT navdb_msa_load_from_file(const char *filename)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == '\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_msa_unload();

    fm = dg_mopen(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_msa_fm = fm;

    rc = navdb_msa_index_filemap(fm);
    if (rc != NAVDB_OK) {
        navdb_msa_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_msa_load_from_file_w(const wchar_t *filename)
{
    dg_filemap *fm;
    int rc;

    if (filename == NULL || filename[0] == L'\0') {
        return NAVDB_ERR_INVALID;
    }

    navdb_msa_unload();

    fm = dg_mopen_w(filename);
    if (fm == NULL) {
        return NAVDB_ERR_IO;
    }
    g_msa_fm = fm;

    rc = navdb_msa_index_filemap(fm);
    if (rc != NAVDB_OK) {
        navdb_msa_unload();
        return rc;
    }
    return NAVDB_OK;
}

int EXPORT navdb_msa_load_from_mem(const void *buf, size_t len)
{
    dg_filemap *fm;
    int rc;

    if (buf == NULL && len > 0) {
        return NAVDB_ERR_INVALID;
    }

    navdb_msa_unload();

    fm = dg_mopen_mem(buf, len);
    if (fm == NULL) {
        return NAVDB_ERR_NOMEM;
    }
    g_msa_fm = fm;

    rc = navdb_msa_index_filemap(fm);
    if (rc != NAVDB_OK) {
        navdb_msa_unload();
        return rc;
    }
    return NAVDB_OK;
}

void EXPORT navdb_msa_unload(void)
{
    if (g_msa_index != NULL) {
        mmap_clear(g_msa_index);
    }
    g_msa_total = 0;

    if (g_msa_fm != NULL) {
        dg_mclose(g_msa_fm);
        g_msa_fm = NULL;
    }
}

int EXPORT navdb_msa_is_loaded(void)
{
    return (g_msa_fm != NULL) ? 1 : 0;
}

const dg_filemap EXPORT *navdb_msa_get_filemap(void)
{
    return g_msa_fm;
}

multimap EXPORT *navdb_msa_get_index(void)
{
    return g_msa_index;
}

const navdb_msa_block EXPORT *navdb_msa_val_block(const void *mm_val)
{
    return (const navdb_msa_block *)mm_val;
}

size_t EXPORT navdb_msa_count(void)
{
    return g_msa_total;
}

size_t EXPORT navdb_msa_center_count(void)
{
    return (g_msa_index != NULL) ? mmap_key_count(g_msa_index) : 0;
}

/* =========================================================================
 * On-demand decoding & auto-router terrain-clearance queries
 * ========================================================================= */

size_t EXPORT navdb_msa_read(const char *center_id,
                             char section_filter,
                             navdb_msa *out_msas,
                             size_t max_msas)
{
    char key_up[NAVDB_ID_MAX];
    char sec_up;
    void *k;
    void *v;
    const navdb_msa_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    const char *line_ptr;
    navdb_msa rec;
    size_t total;

    if (center_id == NULL || center_id[0] == '\0' ||
        g_msa_fm == NULL || g_msa_index == NULL) {
        return 0;
    }

    navdb_msa_copy_upper(key_up, sizeof(key_up), center_id, strlen(center_id));
    sec_up = (section_filter != 0) ? (char)toupper((unsigned char)section_filter) : 0;

    k = mmap_find(g_msa_index, key_up);
    if (k == NULL) {
        return 0;
    }

    /* Fast O(1) count-only path when unfiltered */
    if ((out_msas == NULL || max_msas == 0) && sec_up == 0) {
        total = 0;
        for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
            blk = (const navdb_msa_block *)v;
            total += blk->count;
        }
        return total;
    }

    base  = dg_mdata(g_msa_fm);
    fsize = dg_msize(g_msa_fm);
    if (base == NULL) {
        return 0;
    }

    total = 0;
    for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
        blk = (const navdb_msa_block *)v;
        if (blk->file_offset > fsize || blk->block_len > fsize - blk->file_offset) {
            continue;
        }
        pos = blk->file_offset;
        end = blk->file_offset + blk->block_len;
        while (pos < end) {
            line_off = pos;
            nl = (const unsigned char *)memchr(base + pos, '\n', end - pos);
            if (nl != NULL) {
                line_len = (size_t)(nl - (base + pos));
                pos = (size_t)(nl - base) + 1;
            } else {
                line_len = end - pos;
                pos = end;
            }
            while (line_len > 0 && base[line_off + line_len - 1] == '\r') {
                line_len--;
            }
            line_ptr = (const char *)(base + line_off);
            if (line_len == 0 || *line_ptr == ';') {
                continue;
            }
            if (navdb_msa_parse_line(line_ptr, line_len, line_off, &rec) != NAVDB_OK) {
                continue;
            }
            if (strcmp(rec.center_id, key_up) != 0) {
                continue;
            }
            if (sec_up != 0 && rec.section != sec_up) {
                continue;
            }
            if (out_msas != NULL && total < max_msas) {
                out_msas[total] = rec;
            }
            total++;
        }
    }

    return total;
}

size_t EXPORT navdb_msa_read_node(const navdb_node *node,
                                  navdb_msa *out_msas,
                                  size_t max_msas)
{
    if (node == NULL || node->id[0] == '\0') {
        return 0;
    }
    return navdb_msa_read(node->id, navdb_msa_section_for_node(node),
                          out_msas, max_msas);
}

int EXPORT navdb_msa_sector_altitude(const navdb_msa *msa,
                                     double inbound_bearing_deg)
{
    double brg;
    double a;
    double b;
    double span;
    double delta;
    unsigned int i;

    if (msa == NULL || msa->sector_count == 0) {
        return 0;
    }
    if (msa->sector_count == 1) {
        return msa->sectors[0].alt_ft;
    }

    brg = navdb_msa_norm360(inbound_bearing_deg);
    for (i = 0; i < msa->sector_count; i++) {
        a    = navdb_msa_norm360((double)msa->sectors[i].bearing_from);
        b    = navdb_msa_norm360((double)msa->sectors[i].bearing_to);
        span = navdb_msa_norm360(b - a);
        if (span <= 0.0) {
            span = 360.0;
        }
        delta = navdb_msa_norm360(brg - a);
        if (delta < span) {
            return msa->sectors[i].alt_ft;
        }
    }

    return msa->sectors[msa->sector_count - 1].alt_ft;
}

static int navdb_msa_eval_center(const char *center_id,
                                 char section_filter,
                                 int check_radius,
                                 double dist_nm,
                                 int is_overhead,
                                 double inbound_bearing_deg)
{
    char key_up[NAVDB_ID_MAX];
    char sec_up;
    void *k;
    void *v;
    const navdb_msa_block *blk;
    const unsigned char *base;
    size_t fsize;
    size_t pos;
    size_t end;
    size_t line_off;
    size_t line_len;
    const unsigned char *nl;
    const char *line_ptr;
    navdb_msa rec;
    int best_alt;
    int alt;

    if (center_id == NULL || center_id[0] == '\0' ||
        g_msa_fm == NULL || g_msa_index == NULL) {
        return 0;
    }

    navdb_msa_copy_upper(key_up, sizeof(key_up), center_id, strlen(center_id));
    sec_up = (section_filter != 0) ? (char)toupper((unsigned char)section_filter) : 0;

    k = mmap_find(g_msa_index, key_up);
    if (k == NULL) {
        return 0;
    }

    base  = dg_mdata(g_msa_fm);
    fsize = dg_msize(g_msa_fm);
    if (base == NULL) {
        return 0;
    }

    best_alt = 0;
    for (v = mmap_getfirstchild(k); v != NULL; v = mmap_getnextchild(v)) {
        blk = (const navdb_msa_block *)v;
        if (blk->file_offset > fsize || blk->block_len > fsize - blk->file_offset) {
            continue;
        }
        pos = blk->file_offset;
        end = blk->file_offset + blk->block_len;
        while (pos < end) {
            line_off = pos;
            nl = (const unsigned char *)memchr(base + pos, '\n', end - pos);
            if (nl != NULL) {
                line_len = (size_t)(nl - (base + pos));
                pos = (size_t)(nl - base) + 1;
            } else {
                line_len = end - pos;
                pos = end;
            }
            while (line_len > 0 && base[line_off + line_len - 1] == '\r') {
                line_len--;
            }
            line_ptr = (const char *)(base + line_off);
            if (line_len == 0 || *line_ptr == ';') {
                continue;
            }
            if (navdb_msa_parse_line(line_ptr, line_len, line_off, &rec) != NAVDB_OK) {
                continue;
            }
            if (strcmp(rec.center_id, key_up) != 0) {
                continue;
            }
            if (sec_up != 0 && rec.section != sec_up) {
                continue;
            }
            if (check_radius && dist_nm > (double)rec.radius_nm) {
                continue;
            }
            alt = is_overhead ? rec.max_alt_ft
                              : navdb_msa_sector_altitude(&rec, inbound_bearing_deg);
            if (alt > best_alt) {
                best_alt = alt;
            }
        }
    }

    return best_alt;
}

int EXPORT navdb_msa_altitude_for_bearing(const char *center_id,
                                          char section_filter,
                                          double inbound_bearing_deg)
{
    return navdb_msa_eval_center(center_id, section_filter,
                                 0, 0.0, 0, inbound_bearing_deg);
}

int EXPORT navdb_msa_altitude_at_point(const navdb_node *center_node,
                                       double lat,
                                       double lon)
{
    double dist_m;
    double bearing_deg;
    double dist_nm;

    if (center_node == NULL || center_node->id[0] == '\0') {
        return 0;
    }

    bearing_deg = 0.0;
    dist_m = e6b_gcdist(lat, lon, center_node->lat, center_node->lon, &bearing_deg);
    if (dist_m < 0.0) {
        return 0;
    }
    dist_nm = E6B_M_TO_NM(dist_m);

    return navdb_msa_eval_center(center_node->id,
                                 navdb_msa_section_for_node(center_node),
                                 1, dist_nm,
                                 (dist_m < 1.0) ? 1 : 0,
                                 bearing_deg);
}

int EXPORT navdb_msa_leg_min_altitude(const navdb_node *from_node,
                                      const navdb_node *to_node)
{
    double dist_m;
    double brg_fwd;
    double brg_rev;
    int alt_from;
    int alt_to;

    if (from_node == NULL || to_node == NULL) {
        return 0;
    }

    brg_fwd = 0.0;
    brg_rev = 0.0;
    dist_m = e6b_gcdist(from_node->lat, from_node->lon,
                        to_node->lat, to_node->lon, &brg_fwd);
    if (dist_m < 0.0) {
        return 0;
    }
    if (dist_m < 1.0) {
        alt_from = navdb_msa_eval_center(from_node->id,
                                         navdb_msa_section_for_node(from_node),
                                         0, 0.0, 1, 0.0);
        alt_to   = navdb_msa_eval_center(to_node->id,
                                         navdb_msa_section_for_node(to_node),
                                         0, 0.0, 1, 0.0);
    } else {
        (void)e6b_gcdist(to_node->lat, to_node->lon,
                         from_node->lat, from_node->lon, &brg_rev);
        /* Outbound along brg_fwd from origin => inbound back to origin is brg_fwd + 180 */
        alt_from = navdb_msa_eval_center(from_node->id,
                                         navdb_msa_section_for_node(from_node),
                                         0, 0.0, 0,
                                         navdb_msa_norm360(brg_fwd + 180.0));
        /* Approaching to_node along reverse bearing brg_rev => inbound into to_node is brg_rev + 180 */
        alt_to   = navdb_msa_eval_center(to_node->id,
                                         navdb_msa_section_for_node(to_node),
                                         0, 0.0, 0,
                                         navdb_msa_norm360(brg_rev + 180.0));
    }

    return (alt_from >= alt_to) ? alt_from : alt_to;
}

void EXPORT navdb_msa_shutdown(void)
{
    navdb_msa_unload();

    if (g_msa_index != NULL) {
        mmap_kill(g_msa_index);
        g_msa_index = NULL;
    }
}
