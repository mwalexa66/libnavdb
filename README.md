# `libnavdb` — AIRAC Navigation Database & IFR Flight Planning Library

**`libnavdb`** (**v1.0.0.0**) is a strict **ANSI C89/C90** AIRAC navigation database, ICAO route validator, oceanic track parser, and IFR auto-routing library built on top of [`libdglib`](../cdata) (**215** exported DLL symbols, **10** core modules, **8** standalone Valgrind-clean test suites).

## Architecture & Design Highlights

- **Memory-mapped, zero-RAM bloat**: Plain-text AIRAC navdata files (`navs.txt`, `ints.txt`, `awys.txt`, `apts.txt`, `aptcomms.txt`, `sids.txt`, `stars.txt`, `apps.txt`, `msa.txt`) stay memory-mapped via `libdglib`'s cross-platform `dg_filemap` / `dg_mapline` layer with O(1) or O(log N) on-demand decoding and independent runtime reload.
- **Direct `digraph`, `multimap` & GUI integration**: Links airports, VORs, NDBs, intersections, and ARINC 424 directed airway edges straight into `libdglib`'s weighted `digraph` (`dg_shortest_path` / `dg_tsp_solve`), indexes 330k+ vertices in a compact 1-/2-character prefix `multimap` (<= 1,332 keys), and provides single-pass reentrant GUI callbacks (`on_node_added`, `on_edge_added`, `on_leg_found`) with `void *user_ctx`.
- **Strict AIRAC-Validated ICAO Tokenizer & IFR TSP Auto-Router**: Validates and parses ICAO route strings with `dg_regexp` (rejecting inconsistent routes cleanly with `NAVDB_ERR_ROUTE_*` diagnostics), fetches live FAA NMS NAT tracks via WinINet (Windows NT) or `libcurl` (POSIX `USE_CURL=1`) plus PACOTS TDM bulletins, and auto-routes city pairs (`Dep -> SID/Trans -> Airways via dg_tsp_solve -> Trans/STAR/App -> Dest`) with WMM2025 magnetic variation and MSA clearance enforcement.
- **POSIX & Windows NT paths**: Every file-opening API provides narrow (`const char *`) and native Unicode wide (`const wchar_t *`, `_w`) counterparts.
- **Strict ANSI C89/C90 & MIT License**: Compiles cleanly under `-ansi -pedantic -Wall -Wextra -Werror` and passes Valgrind with 0 leaks.
- **Cross-platform builds & multi-language wrappers**:
  - MinGW / GCC Makefiles for Windows DLL (`lib/libnavdb.dll`), Linux/POSIX shared library (`lib/libnavdb.so.1.0.0.0`, optional `USE_CURL=1`), and static archive (`lib/libnavdb_static.a`).
  - Microsoft Visual Studio Community 2022 solution (`msvc/libnavdb.sln`) for `Win32` and `x64` (`Debug` and `Release`, DLL & static).
  - C++11–C++20 header-only wrapper ([`wrappers/libnavdbcpp.h`](wrappers/libnavdbcpp.h)) and Delphi / Free Pascal DLL wrapper ([`wrappers/libnavdb.pas`](wrappers/libnavdb.pas)).

---

## Modules

| Module | Header | Sample | Description |
| :--- | :--- | :--- | :--- |
| **Library Metadata & Shutdown** | [`src/version.h`](src/version.h) | [`samples/sample_cycle.c`](samples/sample_cycle.c) | Version (`1.0.0.0`), name, description queries (`libnavdb_getversion`, `libnavdb_getname`, `libnavdb_getdescription`) and idempotent global teardown (`navdb_shutdown`). |
| **Core Graph & Global Indexer** | [`src/navdb_core.h`](src/navdb_core.h) | [`samples/sample_navaid.c`](samples/sample_navaid.c) | Shared `digraph` (`navdb_get_graph`), lightweight `navdb_node` vertices, GUI `navdb_node_added_cb` / `navdb_edge_added_cb` hooks, O(V + E) selective kind removal, and compact 1-/2-char prefix-anchor global `multimap` indexer (`navdb_global_find`, `navdb_global_search`, `navdb_global_find_nearest`). |
| **AIRAC Cycle Info** | [`src/navdb_cycle.h`](src/navdb_cycle.h) | [`samples/sample_cycle.c`](samples/sample_cycle.c) | One-shot load, parse & immediate close of `cycle_info.txt` (`navdb_cycle_load_from_file`, `_w`, `_from_mem`) with pooled `sbuf *` getters (`navdb_get_cycle`, `navdb_get_version`, `navdb_get_validity`) falling back to `"Unknown"`. |
| **VOR & NDB Navaids** | [`src/navdb_navaid.h`](src/navdb_navaid.h) | [`samples/sample_navaid.c`](samples/sample_navaid.c) | Memory-mapped (`dg_filemap`) `navs.txt` handler with runtime reload, single-pass `on_node_added_cb`, O(1) on-demand decode (`navdb_nav_read_record`), per-category VOR/NDB `multimap` indexes, flat GUI `parray` arrays (`navdb_vor_at` / `navdb_ndb_at`), and direct `digraph` linkage. |
| **Intersections / Fixes** | [`src/navdb_int.h`](src/navdb_int.h) | [`samples/sample_int.c`](samples/sample_int.c) | Memory-mapped (`dg_filemap`) `ints.txt` handler supporting 4-column oceanic and 5-column regional fixes (311k+ records), compact 1-/2-char prefix `multimap` + global indexer, single-pass `on_node_added_cb`, O(1) on-demand decode (`navdb_int_read_record`), nearest-fix lookup, and independent reload. |
| **Airways / ATS Routes** | [`src/navdb_awy.h`](src/navdb_awy.h) | [`samples/sample_awy.c`](samples/sample_awy.c) | Memory-mapped (`dg_filemap`) `awys.txt` handler resolving waypoints in ICAO order (`VOR -> NDB -> INT -> FIX`) via `e6b_gcdist`, linking ARINC 424 `F`/`B`/bidirectional directed legs directly into `digraph`, local & global prefix `multimap` indexing, GUI edge/node callbacks, and on-demand waypoint/segment extraction (`navdb_awy_read_waypoints`, `navdb_awy_get_segment`). |
| **Airports & Comms** | [`src/navdb_apt.h`](src/navdb_apt.h) | [`samples/sample_apt.c`](samples/sample_apt.c) | Memory-mapped (`dg_filemap`) `apts.txt` + `aptcomms.txt` handler linking airports into `digraph`, prefix `multimap` indexing, GUI `on_node_added_cb`, on-demand airport & runway/ILS decoding, and independent ICAO-keyed `multimap` for O(log N) comm retrieval. |
| **Terminal Procedures (SID / STAR / APP)** | [`src/navdb_proc.h`](src/navdb_proc.h) | [`samples/sample_proc.c`](samples/sample_proc.c) | On-demand memory-mapped (`dg_filemap`) `sids.txt`, `stars.txt`, and `apps.txt` `[ICAO]` `multimap` indexer supporting full `SID -> Enroute Transition` and `Enroute Transition -> STAR -> Auto/Explicit Approach Transition -> Final Approach [+ Missed]` chain builders, dot-notation (`SID.TRANS` / `TRANS.STAR`), auto-router fix matching, and optional `navdb_node` resolution. |
| **Minimum Sector Altitudes (MSA)** | [`src/navdb_msa.h`](src/navdb_msa.h) | [`samples/sample_msa.c`](samples/sample_msa.c) | On-demand memory-mapped (`dg_filemap`) `msa.txt` `multimap` indexer (`P` airport, `D` navaid, `E` enroute) decoding 1–3 ARINC 424 clockwise inbound-bearing sectors (`x100 ft`) with wrap-safe bearing, point-in-radius, and route-leg clearance evaluators (`navdb_msa_sector_altitude`, `navdb_msa_altitude_at_point`, `navdb_msa_leg_min_altitude`). |
| **Flight Plan, ICAO Tokenizer, NAT/PACOT & Auto-Router** | [`src/navdb_fpl.h`](src/navdb_fpl.h) | [`samples/sample_fpl.c`](samples/sample_fpl.c) | Flight plan legs (`elevation_m`, AIRAC `region`, WMM2025 magvar, MSA clearance, multiple alternates, `on_leg_found` / `navdb_fpl_set_leg_cb`), strict AIRAC-validated `dg_regexp` ICAO route tokenizer (`navdb_fpl_parse_icao`, `navdb_fpl_validate_icao`), WinINet/libcurl live FAA NMS NAT (`https://nms.aim.faa.gov/datanat/nat.json`) & PACOT TDM scraper/parsers, and `dg_tsp_solve` IFR auto-router (`navdb_fpl_autoroute`). |

---

## Quick Example (Load AIRAC + IFR Auto-Route `VTBS -> VTSP`)

```c
#include "libnavdb.h"
#include <stdio.h>
#include <string.h>

static void on_leg(navdb_fpl_leg *leg, size_t idx, void *user_ctx)
{
    (void)user_ctx;
    printf("%2lu  %-6s  %-8s  reg=%-3s  elev=%5.1fm  %6.1f NM  MSA=%5d ft\n",
           (unsigned long)idx, leg->id, leg->via, leg->region,
           leg->elevation_m, leg->cum_dist_nm, leg->msa_ft);
}

int main(void)
{
    navdb_fpl *fpl;
    navdb_autoroute_opts opts;
    char icao[512];

    /* Required once at startup for static / standalone builds */
    dg_alloc_init();

    navdb_nav_load_from_file("navdata/navs.txt", NULL, NULL);
    navdb_int_load_from_file("navdata/ints.txt", NULL, NULL);
    navdb_awy_load_from_file("navdata/awys.txt", NULL, NULL, NULL);
    navdb_apt_load_from_file("navdata/apts.txt", NULL, NULL);
    navdb_sid_load_from_file("navdata/sids.txt");
    navdb_star_load_from_file("navdata/stars.txt");
    navdb_app_load_from_file("navdata/apps.txt");
    navdb_msa_load_from_file("navdata/msa.txt");

    fpl = navdb_fpl_create();
    memset(&opts, 0, sizeof(opts));
    opts.dep_icao      = "VTBS";
    opts.dest_icao     = "VTSP";
    opts.altn_icao     = "VTBD";
    opts.cruise_alt_ft = 34000;
    opts.cruise_speed  = 450;
    opts.flags         = NAVDB_AUTO_OPT_DEFAULT;
    opts.on_leg_found  = on_leg;

    if (navdb_fpl_autoroute(fpl, &opts, NULL) == NAVDB_OK) {
        navdb_fpl_to_icao_string(fpl, icao, sizeof(icao));
        printf("ICAO: %s (%.1f NM)\n", icao, fpl->total_dist_nm);
    }

    navdb_fpl_destroy(fpl);
    navdb_shutdown();
    dglib_shutdown();
    return 0;
}
```

---

## Building

By default, Makefiles expect the sibling `libdglib` checkout at `../cdata` (override with `DGLIB_DIR=/path/to/cdata`).

### Windows — MinGW / TDM-GCC
```bat
:: Build release DLL (lib/libnavdb.dll + lib/libnavdb_def.def + lib/libnavdb.dll.a)
:: and static archive (lib/libnavdb_static.a)
mingw32-make rebuild

:: Individual targets (BUILD=release or BUILD=debug)
mingw32-make -f Makefile.dll BUILD=release
mingw32-make -f Makefile.static BUILD=release
```

### Windows — Visual Studio 2022 (`msvc/libnavdb.sln`)
Build `libdglib` (`..\cdata\msvc\libdglib.sln`) first for the matching platform/configuration when building `libnavdb_dll`:
```bat
msbuild msvc\libnavdb.sln /t:Rebuild /p:Configuration=Release /p:Platform=x64 /m
msbuild msvc\libnavdb.sln /t:Rebuild /p:Configuration=Release /p:Platform=x86 /m
```

### Linux / POSIX
```sh
make -f Makefile.so BUILD=release            # lib/libnavdb.so.1.0.0.0
make -f Makefile.so BUILD=release USE_CURL=1 # enable libcurl NAT/PACOT HTTP fetch
make -f Makefile.static BUILD=release        # lib/libnavdb_static.a
```

### Standalone Samples & Valgrind
```bat
cd samples
makefpl.bat
```
```sh
cd samples
./makefpl.sh                # Valgrind 0-leak verification (add USE_CURL=1 for libcurl)
```

### Doxygen Documentation
```sh
cd help
doxygen Doxyfile
```

> **Navdata Licensing Note:** Proprietary AIRAC datasets (e.g. Navigraph / Jeppesen files placed under `navdata/`) are excluded via `.gitignore` and are never committed to GitHub.

---

## License

MIT License — Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand). See [`LICENSE`](LICENSE).
