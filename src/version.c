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
 * @file version.c
 * @brief Implementation of @c libnavdb name, version, description queries,
 *        and global shutdown.
 */

#include "libnavdb.h"
#include "version.h"

static const char *libnavdb_name_str    = "Libnavdb";
static const char *libnavdb_desc_str    = "AIRAC Navigation Database Library";
static const char *libnavdb_version_str = "1.0.0.0";

const char EXPORT *libnavdb_getversion(char *buff)
{
    if (NULL == buff) {
        return libnavdb_version_str;
    }
    strcpy(buff, libnavdb_version_str);
    return buff;
}

const char EXPORT *libnavdb_getdescription(char *buff)
{
    if (NULL == buff) {
        return libnavdb_desc_str;
    }
    strcpy(buff, libnavdb_desc_str);
    return buff;
}

const char EXPORT *libnavdb_getname(char *buff)
{
    if (NULL == buff) {
        return libnavdb_name_str;
    }
    strcpy(buff, libnavdb_name_str);
    return buff;
}

void EXPORT navdb_shutdown(void)
{
    navdb_fpl_shutdown();
    navdb_msa_shutdown();
    navdb_proc_shutdown();
    navdb_awy_shutdown();
    navdb_apt_shutdown();
    navdb_int_shutdown();
    navdb_nav_shutdown();
    navdb_cycle_shutdown();
    navdb_core_shutdown();
}
