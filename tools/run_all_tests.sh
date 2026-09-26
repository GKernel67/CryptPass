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
echo "ALL HOST TESTS PASSED"
