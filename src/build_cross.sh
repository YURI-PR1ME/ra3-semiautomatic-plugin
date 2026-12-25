#!/usr/bin/env bash
# Linux host, Zig 0.17.1 and a host C++17 compiler.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/dist
for test in selection_test handoff_test delegation_test orders_test tactics_test; do
    "${CXX:-g++}" -std=c++17 -Wall -Wextra -O1 "tests/$test.cpp" -o "build/$test"
    "build/$test"
done
cxx() {
    "${ZIG:-zig}" c++ -target x86-windows-gnu -std=c++17 -O1 -Wno-date-time \
        -fno-exceptions -fno-rtti -s -Wall -Wextra "$@"
}
payload="$(mktemp -d)"
trap 'rm -rf "$payload"' EXIT
cxx -shared src/adjutant_test.cpp src/exports.def -o "$payload/adjutant.dll" \
    -lkernel32 -luser32 -lgdi32
cxx -shared -DRA3_BUILD_RETAIL=1 src/adjutant_test.cpp src/exports.def -o "$payload/adjutant_retail.dll" \
    -lkernel32 -luser32 -lgdi32
cat > "$payload/embedded_payloads.rc" <<EOF
#include <windows.h>
#include "embedded_dlls.h"
IDR_ADJUTANT_STEAM RCDATA "$payload/adjutant.dll"
IDR_ADJUTANT_RETAIL RCDATA "$payload/adjutant_retail.dll"
EOF
"${ZIG:-zig}" rc /:output-format coff /:target x86 /i src \
    /fo "$payload/embedded_payloads.o" "$payload/embedded_payloads.rc"
cxx -Wl,--subsystem,windows src/adjutant_launcher.cpp "$payload/embedded_payloads.o" \
    -o build/dist/adjutant_launcher.exe \
    -lkernel32 -luser32 -lgdi32 -lshell32 -ladvapi32
rm -f build/dist/adjutant.dll build/dist/adjutant_retail.dll
objdump -h build/dist/adjutant_launcher.exe | grep -E '\.rsrc' >/dev/null
file build/dist/adjutant_launcher.exe
