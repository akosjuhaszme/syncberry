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
# shellcheck disable=SC2086
g++ $flags -Itests/mock tests/test_icloudstore.cpp $src/IcloudStore.cpp $src/NoteInbox.cpp $src/SyncChoice.cpp $src/TickTickParse.cpp $qt -o "$out/icloudstore"
"$out/icloudstore"
# shellcheck disable=SC2086
g++ $flags -Itests/mock tests/test_newnotes.cpp $src/NoteInbox.cpp $src/SyncChoice.cpp $src/NotionStore.cpp $src/NotionFetch.cpp $src/NotionParse.cpp \
    $src/NotionEdit.cpp $src/TickTickParse.cpp $qt -o "$out/newnotes"
"$out/newnotes"
# shellcheck disable=SC2086
g++ $flags -Itests/mock tests/test_rememberexport.cpp $src/RememberExport.cpp $qt -o "$out/rememberexport"
"$out/rememberexport"
# Needs zlib (zlib1g-dev) and the Mbed TLS sources the app is built with.
tls=${MBEDTLS_DIR:-app/3rdparty/mbedtls}
if [ ! -e "$tls/library/bignum.c" ]; then
    tls="$out/mbedtls"
    git clone -q --depth 1 -b v3.6.8 https://github.com/Mbed-TLS/mbedtls "$tls"
fi
make -s -j"$(nproc)" -C "$tls/library" CC=gcc CFLAGS="-O2 -fPIC" libmbedcrypto.a >/dev/null
# shellcheck disable=SC2086
g++ $flags -Itests/mock -I"$tls/include" tests/test_icloud.cpp $src/IcloudClient.cpp $src/SyncChoice.cpp $src/IcloudParse.cpp $src/IcloudCrypto.cpp \
    $src/TickTickParse.cpp $qt "$tls/library/libmbedcrypto.a" -lz -o "$out/icloud"
"$out/icloud"

# What a feedback e-mail hides from the log
g++ -std=c++11 -Wall -Wextra -Werror -Wno-format-extra-args tests/test_logscrub.cpp app/src/LogScrub.cpp -o "$out/logscrub"
"$out/logscrub"
