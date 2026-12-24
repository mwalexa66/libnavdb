# `libnavdb` — AIRAC Navigation Database Library

**`libnavdb`** (**v0.0.0.1**) is a strict **ANSI C89/C90** AIRAC navigation database handler built on top of [`libdglib`](../cdata) (`d:\Dropbox\prog\cfiles\cdata`).

## Architecture & Design Guidelines

- **Memory-mapped, low-RAM design**: Plain-text AIRAC navdata files are accessed via `libdglib`'s cross-platform OS memory-mapping layer (`dgfilemap` / `dgmapline`) rather than copying entire datasets into RAM, with support for closing and reloading new navdata files at runtime.
- **Direct graph & GUI integration**: Designed to link straight into `libdglib`'s weighted directed graph (`digraph`) and flight-plan TSP solver, while exposing stable record pointers suitable for GUI flight-planner renderer arrays (VOR, NDB, airports, intersections, airways, etc.).
- **POSIX & Windows NT paths**: Every file-opening API provides both a narrow (`const char *`) and a wide Unicode (`const wchar_t *`, `_w`) variant matching `libdglib`.
- **Strict ANSI C89/C90 & MIT License**: Compiles cleanly under `-ansi -pedantic -Wall -Wextra -Werror` and runs Valgrind-clean (0 leaks).
- **Cross-platform builds & multi-language wrappers**:
  - MinGW / GCC Makefiles for Windows DLL (`lib/libnavdb.dll`), Linux/POSIX shared library (`lib/libnavdb.so`), and static archive (`lib/libnavdb_static.a`).
  - Microsoft Visual Studio Community 2022 solution (`msvc/libnavdb.sln`) for `Win32` and `x64` (`Debug` and `Release`, DLL & static).
  - C++11–C++20 header-only wrapper ([`wrappers/libnavdbcpp.h`](wrappers/libnavdbcpp.h)) and Delphi / Free Pascal DLL wrapper ([`wrappers/libnavdb.pas`](wrappers/libnavdb.pas)).

---

## Implemented Modules

| Module | Header | Sample | Description |
| :--- | :--- | :--- | :--- |
| **Library Metadata & Shutdown** | [`src/version.h`](src/version.h) | — | Version/name/description queries (`libnavdb_getversion`, `libnavdb_getname`, `libnavdb_getdescription`) and global teardown (`navdb_shutdown`). |
| **AIRAC Cycle Info** | [`src/navdb_cycle.h`](src/navdb_cycle.h) | [`samples/sample_cycle.c`](samples/sample_cycle.c) | One-shot load, parse & immediate close of `cycle_info.txt` (`navdb_cycle_load_from_file`, `navdb_cycle_load_from_file_w`, `navdb_cycle_load_from_mem`) with pooled `sbuf *` getters (`navdb_get_cycle`, `navdb_get_version`, `navdb_get_validity`) falling back to `"Unknown"`. |

---

## Quick Example (AIRAC Cycle Info)

```c
#include "libnavdb.h"
#include <stdio.h>

int main(void)
{
    /* Required once at startup for static / standalone builds */
    dg_alloc_init();

    if (navdb_cycle_load_from_file("navdata/cycle_info.txt") == NAVDB_OK) {
        printf("AIRAC Cycle : %s\n", sbuf_cstr(navdb_get_cycle()));
        printf("Version     : %s\n", sbuf_cstr(navdb_get_version()));
        printf("Validity    : %s\n", sbuf_cstr(navdb_get_validity()));
    }

    /* Release libnavdb buffers before tearing down libdglib slab pools */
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
msbuild msvc\libnavdb.sln /t:Rebuild /p:Configuration=Release /p:Platform=Win32 /m
```

### Linux / POSIX
```sh
make -f Makefile.so BUILD=release
make -f Makefile.static BUILD=release
```

### Standalone Samples & Valgrind
```bat
cd samples
makecycle.bat
```
```sh
cd samples
./makecycle.sh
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
