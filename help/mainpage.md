# `libnavdb` — AIRAC Navigation Database & IFR Flight Planning Library {#mainpage}

## Overview

**`libnavdb`** (**v1.0.0.0**) is a strict **ANSI C89/C90** AIRAC navigation database, ICAO route validator, oceanic track parser, and IFR auto-routing library built on top of `libdglib`. It uses OS memory-mapped file I/O (`dg_filemap` / `dg_mapline`) to keep large navdata datasets out of RAM while providing fast indexed retrieval, runtime reloadability, direct linkage to `libdglib`'s weighted directed graph (`digraph`) and TSP solver (`dg_tsp_solve`), and pointer-backed records with reentrant GUI callbacks (`on_node_added`, `on_edge_added`, `on_leg_found`) for flight-planner renderer arrays.

### Design Principles

- **Strict ANSI C89/C90** (`-ansi -pedantic -Wall -Wextra -Werror`) and MIT licensed.
- **POSIX & Windows NT paths**: Narrow (`const char *`) and wide (`const wchar_t *`, `_w`) file APIs matching `libdglib`.
- **Reentrant GUI hooks**: Every loader, search, parser, and auto-router callback accepts an opaque `void *user_ctx` pointer.
- **Live Oceanic Track Integration**: Fetches active FAA NMS NAT tracks (`https://nms.aim.faa.gov/datanat/nat.json`) via dynamically loaded **WinINet** on Windows NT or **libcurl** (`-DNAVDB_HAVE_CURL=1`) on POSIX, plus FAA/KZAK/RJJJ PACOTS TDM parsing.
- **Clean shutdown symmetry**: Call navdb_shutdown() to release all `libnavdb`-owned buffers, compiled regexes, and file mappings before calling `dglib_shutdown()` (or `parray_pool_shutdown()` / `sbuf_pool_shutdown()` in standalone builds).
- **Multi-language ready**: Includes C++11–C++20 (`wrappers/libnavdbcpp.h`) and Delphi/Free Pascal (`wrappers/libnavdb.pas`) bindings (**215** exported DLL symbols).

---

## Modules

| Module | Header | Sample | Summary |
| :--- | :--- | :--- | :--- |
| **Library Metadata & Shutdown** | version.h | @ref sample_cycle.c | Version (`1.0.0.0`), name, description queries and idempotent navdb_shutdown() teardown |
| **Core Graph & Global Indexer** | navdb_core.h | @ref sample_navaid.c | Shared `digraph`, lightweight `navdb_node` vertices, single-pass GUI `navdb_node_added_cb` / `navdb_edge_added_cb` hooks, O(V + E) selective removal, and compact 1-/2-char prefix-anchor global `multimap` cross-database search |
| **AIRAC Cycle Info** | navdb_cycle.h | @ref sample_cycle.c | One-shot `cycle_info.txt` parser extracting AIRAC cycle, version, and validity period into pooled `sbuf` buffers with `"Unknown"` fallback |
| **VOR & NDB Navaids** | navdb_navaid.h | @ref sample_navaid.c | Memory-mapped (`dg_filemap`) `navs.txt` loader/reloader with O(1) on-demand record retrieval, VOR & NDB `multimap` indexes, GUI `parray` lists, and direct `digraph` linkage |
| **Intersections / Fixes** | navdb_int.h | @ref sample_int.c | Memory-mapped (`dg_filemap`) `ints.txt` loader/reloader (4- & 5-column fixes), compact 1-/2-char prefix `multimap` + global indexer, GUI callback, and O(1) on-demand decode |
| **Airways / ATS Routes** | navdb_awy.h | @ref sample_awy.c | Memory-mapped (`dg_filemap`) `awys.txt` loader/reloader resolving waypoints in ICAO order (`VOR -> NDB -> INT -> FIX`), linking ARINC 424 directed legs into `digraph`, local & global prefix `multimap` indexing, GUI edge/node callbacks, and on-demand waypoint/segment decoding |
| **Airports & Comms** | navdb_apt.h | @ref sample_apt.c | Memory-mapped (`dg_filemap`) `apts.txt` and `aptcomms.txt` loader/reloader: links airports into `digraph`, indexes airports in local & global 1-/2-char prefix `multimap`s, decodes airport headers & runways on demand, and indexes `aptcomms.txt` by airport ICAO in a `multimap` for O(log N) on-demand comm retrieval |
| **Terminal Procedures (SID / STAR / APP)** | navdb_proc.h | @ref sample_proc.c | On-demand memory-mapped (`dg_filemap`) `sids.txt`, `stars.txt`, and `apps.txt` `[ICAO]` `multimap` indexer with full `SID -> Transition` and `Transition -> STAR -> Approach` chain builders, dot-notation, auto-router fix matching, and optional `navdb_node` resolution |
| **Minimum Sector Altitudes (MSA)** | navdb_msa.h | @ref sample_msa.c | On-demand memory-mapped (`dg_filemap`) `msa.txt` `multimap` indexer decoding ARINC 424 1-3 sector MSAs (`P`/`D`/`E`) with clockwise bearing, point-in-radius, and route-leg clearance evaluators for auto-routing |
| **Flight Plan, ICAO Tokenizer, NAT/PACOT & Auto-Router** | navdb_fpl.h | @ref sample_fpl.c | Flight plan legs (`elevation_m`, AIRAC `region`, WMM2025 magvar, MSA clearance, multiple alternates, `on_leg_found` / navdb_fpl_set_leg_cb()), strict AIRAC-validated `dg_regexp` ICAO route tokenizer, WinINet/libcurl FAA NMS NAT & PACOT TDM track scraper/parsers, and `dg_tsp_solve` IFR auto-router |
