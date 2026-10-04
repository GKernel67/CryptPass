#!/usr/bin/env bash
# Build and run every host-side test (C unit/integration tests under ASan/UBSan,
# KDBX interop with pykeepass and KeePassXC, USB CLI self-test).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cmake -S "$ROOT/tests" -B "$ROOT/build/host" -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$ROOT/build/host" -j"$(nproc 2>/dev/null || echo 4)"
(cd "$ROOT/build/host" && ctest --output-on-failure)
python3 "$ROOT/tests/interop/test_interop.py" "$ROOT/build/host/kdbx_tool"
"$ROOT/tests/interop/test_keepassxc.sh" "$ROOT/build/host/kdbx_tool"
python3 "$ROOT/tools/cryptpass_cli.py" --selftest
"$ROOT/tools/security_grep.sh"
# Raspberry Pi bare-metal edition (only when the cross toolchain and QEMU are installed)
if command -v arm-none-eabi-gcc >/dev/null && command -v qemu-system-arm >/dev/null; then
    cmake -S "$ROOT/rpi" -B "$ROOT/build/rpi" >/dev/null
    cmake --build "$ROOT/build/rpi" -j"$(nproc 2>/dev/null || echo 4)"
    python3 "$ROOT/tools/rpi_sdcard.py" --selftest
    python3 "$ROOT/tools/rpi_e2e.py"
else
    echo "skipping Raspberry Pi build/QEMU test (arm-none-eabi-gcc or qemu-system-arm missing)"
fi
echo "ALL HOST TESTS PASSED"
