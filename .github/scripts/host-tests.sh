#!/usr/bin/env bash
# Tests of the code that needs no phone. Needs Qt 5 (qtbase5-dev); the app itself uses Qt 4.8.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags="-std=c++11 -Wall -Wextra -Werror -Wno-deprecated-declarations -fPIC -Iapp/src -Itests"
src=app/src
# shellcheck disable=SC2086
g++ $flags tests/test_http.cpp $src/HttpParse.cpp $src/SyncLock.cpp -o "$out/http"
"$out/http"
qt=$(pkg-config --cflags --libs Qt5Core)
# shellcheck disable=SC2086
g++ $flags -Itests/mock tests/test_ticktick.cpp $src/TickTickParse.cpp $src/TickTickWrite.cpp $qt -o "$out/ticktick"
"$out/ticktick"
# shellcheck disable=SC2086
g++ $flags tests/test_notion.cpp $src/NotionParse.cpp $src/NotionEdit.cpp $qt -o "$out/notion"
"$out/notion"
