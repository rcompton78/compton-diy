#!/usr/bin/env bash
# Builds and runs cyd-clock's host-side tests (the pure-logic files under src/ that need no
# Arduino) with the system C++ compiler. Run from anywhere; `pnpm nx run cyd-clock:test` wraps it.
set -euo pipefail
APP_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="$(mktemp -d)"
trap 'rm -rf "$OUT_DIR"' EXIT
CXX="${CXX:-g++}"
"$CXX" -std=gnu++17 -Wall -Wextra -Werror -I"$APP_DIR/src" \
    "$APP_DIR/src/AdventCalendar.cpp" \
    "$APP_DIR/src/AdventAdminPage.cpp" \
    "$APP_DIR/host-tests/test_advent_admin_page.cpp" \
    -o "$OUT_DIR/test_advent_admin_page"
"$OUT_DIR/test_advent_admin_page"

"$CXX" -std=gnu++17 -Wall -Wextra -Werror -I"$APP_DIR/src" \
    "$APP_DIR/host-tests/test_strip_colors.cpp" \
    -o "$OUT_DIR/test_strip_colors"
"$OUT_DIR/test_strip_colors"
