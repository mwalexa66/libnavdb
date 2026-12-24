# `libnavdb` — AIRAC Navigation Database Library {#mainpage}

## Overview

**`libnavdb`** is a strict **ANSI C89/C90** AIRAC navigation database library built on top of `libdglib`. It uses memory-mapped file I/O (`dgfilemap` / `dgmapline`) to keep large navdata datasets out of RAM while providing fast indexed retrieval, runtime reloadability, direct linkage to `libdglib`'s weighted directed graph (`digraph`) and TSP solver, and pointer-backed records for GUI flight-planner renderer arrays.

### Design Principles

- **Strict ANSI C89/C90** (`-ansi -pedantic -Wall -Wextra -Werror`) and MIT licensed.
- **POSIX & Windows NT paths**: Narrow (`const char *`) and wide (`const wchar_t *`, `_w`) file APIs matching `libdglib`.
- **Clean shutdown symmetry**: Call navdb_shutdown() to release all `libnavdb`-owned buffers and mappings before calling `dglib_shutdown()` (or `sbuf_pool_shutdown()` in minimal standalone builds).
- **Multi-language ready**: Includes C++11–C++20 (`wrappers/libnavdbcpp.h`) and Delphi/Free Pascal (`wrappers/libnavdb.pas`) bindings.

---

## Modules

| Module | Header | Sample | Summary |
| :--- | :--- | :--- | :--- |
| **Library Metadata & Shutdown** | version.h | — | Version/name/description queries and global navdb_shutdown() teardown |
| **AIRAC Cycle Info** | navdb_cycle.h | @ref sample_cycle.c | One-shot `cycle_info.txt` parser extracting AIRAC cycle, version, and validity period into pooled `sbuf` buffers with `"Unknown"` fallback |
