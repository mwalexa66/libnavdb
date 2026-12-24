#!/bin/sh
set -e
gcc -ansi -pedantic -Wall -Wextra -Werror -DNAVDB_STATIC=1 -DEXPORT= -g3 -O0 \
    -I../src -I../../cdata/src \
    sample_cycle.c ../src/version.c ../src/navdb_cycle.c \
    ../../cdata/src/dgalloc.c ../../cdata/src/sbuf.c ../../cdata/src/dgmapline.c \
    -lm -o ./sample_cycle

valgrind --leak-check=full --show-leak-kinds=all \
         --track-origins=yes --error-exitcode=1 \
         ./sample_cycle "$@"
