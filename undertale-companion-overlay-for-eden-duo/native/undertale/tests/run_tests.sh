#!/bin/sh
# Optional local check on Linux (needs g++ and libpng-dev). Uses a STUB of the Eden SDK (tests/stub),
# so it checks the module's logic against YOUR game.win, not the real ABI.
#   ./run_tests.sh /path/to/romfs/game.win
set -e
cd "$(dirname "$0")"
g++ -std=c++20 -O2 -Wall -Wextra -Istub -I.. ut_test.cpp ../010080B00AD66000.cpp -o /tmp/ut_test -lpng
/tmp/ut_test "${1:?path to game.win}"
