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
cxx -shared src/adjutant_test.cpp src/exports.def -o build/dist/adjutant.dll \
    -lkernel32 -luser32 -lgdi32
cxx -shared -DRA3_BUILD_RETAIL=1 src/adjutant_test.cpp src/exports.def -o build/dist/adjutant_retail.dll \
    -lkernel32 -luser32 -lgdi32
cxx -Wl,--subsystem,windows src/adjutant_launcher.cpp -o build/dist/adjutant_launcher.exe \
    -lkernel32 -luser32 -lgdi32 -lshell32 -ladvapi32
objdump -p build/dist/adjutant.dll > build/pe-info.txt
grep -E ' AdjHookProc$' build/pe-info.txt
objdump -p build/dist/adjutant_retail.dll > build/pe-info-retail.txt
grep -E ' AdjHookProc$' build/pe-info-retail.txt
file build/dist/adjutant.dll build/dist/adjutant_retail.dll build/dist/adjutant_launcher.exe
