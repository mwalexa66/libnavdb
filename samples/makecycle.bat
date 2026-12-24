@echo off
gcc -ansi -pedantic -Wall -Wextra -Werror -DNAVDB_STATIC=1 -DEXPORT= -g3 -O0 ^
    -I../src -I../../cdata/src ^
    sample_cycle.c ../src/version.c ../src/navdb_cycle.c ^
    ../../cdata/src/dgalloc.c ../../cdata/src/sbuf.c ../../cdata/src/dgmapline.c ^
    -lm -o sample_cycle.exe
if errorlevel 1 exit /b 1
sample_cycle.exe %*
