#!/usr/bin/env bash
# Static secret-leak / weak-RNG audit over the firmware sources (SECURITY_AUDIT.md §3).
# Fails if a forbidden pattern appears. Vendored third-party code is excluded.
set -uo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SRC=("$ROOT/firmware/main" "$ROOT/firmware/components/cryptpass_core" "$ROOT/rpi/src" "$ROOT/rpi/include")
fail=0
check() { # description, regex
  local hits
  hits=$(grep -rnE --include='*.c' --include='*.h' "$2" "${SRC[@]}" | grep -v "security_grep: allow" || true)
  if [[ -n $hits ]]; then echo "FAIL: $1"; echo "$hits"; fail=1; else echo "ok:   $1"; fi
}
check "no rand()/srand()/random()"             '\b(s?rand|random)\s*\('
check "no printf-family in the portable core"   '\b(printf|puts|fprintf)\s*\(' 
check "no logging of secret-named variables"    '(ESP_LOG[EWIDV]|rpi_log)\s*\(.*\b(pw|pass(word)?|pin|secret|key|T|comp(osite)?|clip)\b\s*[,)]'
check "no %s logging in firmware"               '(ESP_LOG[EWIDV]|rpi_log)\s*\([^;]*%s[^;]*\b(buf|pw|pass|pin|secret|key)'
check "no memset() used to wipe secrets"        'memset\s*\(\s*(pw|pass|key|secret|T|comp|pin)\b'
check "no hard-coded key/password literals"     '(password|passwd|secret|api_?key)\s*=\s*"[^"]+"'
check "no strcpy/strcat/sprintf/gets"           '\b(strcpy|strcat|sprintf|gets)\s*\('
check "no core dump / GDB stub enabled"         'CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y|CONFIG_ESP_SYSTEM_PANIC_GDBSTUB'
exit $fail
