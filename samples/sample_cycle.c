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
 * @file sample_cycle.c
 * @brief Standalone AIRAC @c cycle_info.txt parser sample and verification suite.
 *
 * Demonstrates:
 *  - Default @c "Unknown" fallback before any file is loaded.
 *  - One-shot load & immediate unmap/close via navdb_cycle_load_from_file()
 *    and navdb_cycle_load_from_file_w().
 *  - In-place reload from memory (with UTF-8 BOM and LF endings).
 *  - Partial/missing field fallback to @c "Unknown".
 *  - Error handling and stale-data reset on missing files.
 *  - Clean zero-leak teardown via navdb_shutdown() + sbuf_pool_shutdown().
 */

#include "libnavdb.h"
#include <stdio.h>
#include <string.h>

#define CHECK_STR(label, actual, expected)                                    \
    do {                                                                      \
        const char *act_s = (actual);                                         \
        if (act_s == NULL || strcmp(act_s, (expected)) != 0) {                \
            fprintf(stderr, "[FAIL] %s: got \"%s\", expected \"%s\"\n",       \
                    (label), act_s != NULL ? act_s : "(NULL)", (expected));   \
            return -1;                                                        \
        }                                                                     \
        printf("  [OK] %-24s = \"%s\"\n", (label), act_s);                    \
    } while (0)

static int file_exists(const char *path)
{
    FILE *fp;

    fp = fopen(path, "rb");
    if (fp == NULL) {
        return 0;
    }
    fclose(fp);
    return 1;
}

static int write_temp_cycle_file(const char *path)
{
    FILE *fp;

    fp = fopen(path, "wb");
    if (fp == NULL) {
        return -1;
    }
    fprintf(fp,
            "AIRAC cycle    : 2612\r\n"
            "Version        : 1\r\n"
            "Valid (from/to): 26/NOV/2026 - 23/DEC/2026\r\n"
            "\r\n"
            "Synthetic cycle_info fixture for standalone tests.\r\n");
    fclose(fp);
    return 0;
}

static int cycle_test(int argc, char *argv[])
{
    const char *default_path = "../navdata/cycle_info.txt";
    const char *temp_path    = "_sample_cycle_tmp.txt";
    const char *load_path;
    int using_temp;
    int using_custom;
    int rc;
    wchar_t wide_path[512];
    size_t i;
    size_t path_len;
    char ver_buf[64];
    char name_buf[64];
    char desc_buf[128];

    const char *mem_bom_reload =
        "\xEF\xBB\xBF"
        "AIRAC cycle    : 2701\n"
        "Version        : 2\n"
        "Valid (from/to): 21/JAN/2027 - 17/FEB/2027\n";

    const char *mem_partial =
        "AIRAC cycle    : 2702\n"
        "Version        :   \n"
        "Unrelated line without value\n";

    printf("=== %s v%s (%s) ===\n",
           libnavdb_getname(name_buf),
           libnavdb_getversion(ver_buf),
           libnavdb_getdescription(desc_buf));
    CHECK_STR("libnavdb_getname()",       name_buf, "Libnavdb");
    CHECK_STR("libnavdb_getversion()",    ver_buf,  "1.0.0.0");
    CHECK_STR("libnavdb_getdescription()", desc_buf, "AIRAC Navigation Database Library");

    /* 1. Fallback before any load */
    printf("\n[1] Pre-load fallback check:\n");
    CHECK_STR("navdb_get_cycle()",    sbuf_cstr(navdb_get_cycle()),    "Unknown");
    CHECK_STR("navdb_get_version()",  sbuf_cstr(navdb_get_version()),  "Unknown");
    CHECK_STR("navdb_get_validity()", sbuf_cstr(navdb_get_validity()), "Unknown");

    /* 2. Narrow path load (real navdata/cycle_info.txt, argv[1], or temp fixture) */
    using_temp   = 0;
    using_custom = 0;
    if (argc >= 2 && argv[1] != NULL && argv[1][0] != '\0') {
        load_path    = argv[1];
        using_custom = 1;
    } else if (file_exists(default_path)) {
        load_path = default_path;
    } else {
        if (write_temp_cycle_file(temp_path) != 0) {
            fprintf(stderr, "[FAIL] Could not create temporary cycle fixture\n");
            return -1;
        }
        load_path  = temp_path;
        using_temp = 1;
    }

    printf("\n[2] Narrow file load (%s):\n", load_path);
    rc = navdb_cycle_load_from_file(load_path);
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] navdb_cycle_load_from_file(\"%s\") returned %d\n",
                load_path, rc);
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    if (using_custom) {
        printf("  [OK] cycle    = \"%s\"\n", sbuf_cstr(navdb_get_cycle()));
        printf("  [OK] version  = \"%s\"\n", sbuf_cstr(navdb_get_version()));
        printf("  [OK] validity = \"%s\"\n", sbuf_cstr(navdb_get_validity()));
    } else {
        CHECK_STR("cycle (narrow)",    sbuf_cstr(navdb_get_cycle()),    "2612");
        CHECK_STR("version (narrow)",  sbuf_cstr(navdb_get_version()),  "1");
        CHECK_STR("validity (narrow)", sbuf_cstr(navdb_get_validity()), "26/NOV/2026 - 23/DEC/2026");
    }

    /* 3. Wide path load (NT/POSIX wchar_t) */
    printf("\n[3] Wide path reload (wchar_t):\n");
    path_len = strlen(load_path);
    if (path_len >= (sizeof(wide_path) / sizeof(wide_path[0]))) {
        fprintf(stderr, "[FAIL] Path too long for sample wide buffer\n");
        if (using_temp) {
            remove(temp_path);
        }
        return -1;
    }
    for (i = 0; i <= path_len; i++) {
        wide_path[i] = (wchar_t)(unsigned char)load_path[i];
    }

    rc = navdb_cycle_load_from_file_w(wide_path);
    if (using_temp) {
        remove(temp_path);
    }
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] navdb_cycle_load_from_file_w returned %d\n", rc);
        return -1;
    }
    if (!using_custom) {
        CHECK_STR("cycle (wide)",    sbuf_cstr(navdb_get_cycle()),    "2612");
        CHECK_STR("version (wide)",  sbuf_cstr(navdb_get_version()),  "1");
        CHECK_STR("validity (wide)", sbuf_cstr(navdb_get_validity()), "26/NOV/2026 - 23/DEC/2026");
    } else {
        printf("  [OK] wide reload succeeded: cycle=\"%s\"\n",
               sbuf_cstr(navdb_get_cycle()));
    }

    /* 4. Reload from memory buffer (UTF-8 BOM + LF endings) */
    printf("\n[4] Reload from memory (UTF-8 BOM + LF):\n");
    rc = navdb_cycle_load_from_mem(mem_bom_reload, strlen(mem_bom_reload));
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] navdb_cycle_load_from_mem returned %d\n", rc);
        return -1;
    }
    CHECK_STR("cycle (reload)",    sbuf_cstr(navdb_get_cycle()),    "2701");
    CHECK_STR("version (reload)",  sbuf_cstr(navdb_get_version()),  "2");
    CHECK_STR("validity (reload)", sbuf_cstr(navdb_get_validity()), "21/JAN/2027 - 17/FEB/2027");

    /* 5. Partial / blank fields fallback to "Unknown" */
    printf("\n[5] Partial & blank field fallback check:\n");
    rc = navdb_cycle_load_from_mem(mem_partial, strlen(mem_partial));
    if (rc != NAVDB_OK) {
        fprintf(stderr, "[FAIL] navdb_cycle_load_from_mem (partial) returned %d\n", rc);
        return -1;
    }
    CHECK_STR("cycle (partial)",    sbuf_cstr(navdb_get_cycle()),    "2702");
    CHECK_STR("version (blank)",    sbuf_cstr(navdb_get_version()),  "Unknown");
    CHECK_STR("validity (missing)", sbuf_cstr(navdb_get_validity()), "Unknown");

    /* 6. Missing file error resets stale data to "Unknown" */
    printf("\n[6] Missing file error & stale-data reset check:\n");
    rc = navdb_cycle_load_from_file("__does_not_exist_cycle_info__.txt");
    if (rc != NAVDB_ERR_IO) {
        fprintf(stderr, "[FAIL] Expected NAVDB_ERR_IO (%d), got %d\n",
                NAVDB_ERR_IO, rc);
        return -1;
    }
    CHECK_STR("cycle (error reset)",    sbuf_cstr(navdb_get_cycle()),    "Unknown");
    CHECK_STR("version (error reset)",  sbuf_cstr(navdb_get_version()),  "Unknown");
    CHECK_STR("validity (error reset)", sbuf_cstr(navdb_get_validity()), "Unknown");

    /* 7. Clean shutdown (idempotent) + sbuf slab pool teardown */
    navdb_shutdown();
    navdb_shutdown();
    sbuf_pool_shutdown();

    printf("\nAll AIRAC cycle tests passed!\n");
    return 0;
}

#ifndef MODULE
int main(int argc, char *argv[])
{
    dg_alloc_init();
    return cycle_test(argc, argv);
}
#endif
