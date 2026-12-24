@echo off
gcc -ansi -pedantic -Wall -Wextra -Werror -DNAVDB_STATIC=1 -DEXPORT= -O2 ^
    -I../src -I../../cdata/src ^
    sample_fpl.c ../src/version.c ../src/navdb_core.c ../src/navdb_cycle.c ^
    ../src/navdb_navaid.c ../src/navdb_int.c ../src/navdb_awy.c ^
    ../src/navdb_apt.c ../src/navdb_proc.c ../src/navdb_msa.c ../src/navdb_fpl.c ^
    ../../cdata/src/dgalloc.c ../../cdata/src/dgfilemap.c ../../cdata/src/dgmapline.c ^
    ../../cdata/src/digraph.c ../../cdata/src/mmap.c ../../cdata/src/parray.c ^
    ../../cdata/src/sbuf.c ../../cdata/src/e6b.c ../../cdata/src/dgdatetime.c ^
    ../../cdata/src/regexp.c ^
    -lm -o sample_fpl.exe
if errorlevel 1 exit /b 1
sample_fpl.exe %*
