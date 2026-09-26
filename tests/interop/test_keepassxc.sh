#!/usr/bin/env bash
# Interoperability with the real KeePassXC (keepassxc-cli >= 2.7). Skips if not installed.
#   tests/interop/test_keepassxc.sh [build/host/kdbx_tool]
set -u
TOOL=${1:-$(dirname "$0")/../../build/host/kdbx_tool}
command -v keepassxc-cli >/dev/null || { echo "keepassxc-cli not installed: SKIP"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
PW="correct horse"; fail=0
ok() { if eval "$1"; then echo "  ok   $2"; else echo "  FAIL $2"; fail=1; fi; }
kx() { printf '%s\n' "$PW" | keepassxc-cli "$@" 2>/dev/null; }

echo "KeePassXC $(keepassxc-cli --version)"
for variant in "aes gzip argon2d" "chacha none argon2id" "aes gzip aeskdf"; do
  f="$T/cp_${variant// /_}.kdbx"
  "$TOOL" create "$f" "$PW" $variant
  ok '[ "$(kx show -s "$f" "Personal/Google" -a Password)" = "Xk7p-Q2#m!9zL" ]' "[$variant] KeePassXC reads protected password"
  ok '[ "$(kx show -s "$f" "Personal/Google" -a otp)" = "otpauth://totp/x?secret=JBSWY3DPEHPK3PXP" ]' "[$variant] protected custom field"
  ok '[ "$(kx show -s "$f" "Email/Mail – ünïcödé ✓" -a Password)" = "パスワード🔑" ]' "[$variant] unicode"
  ok 'kx ls -R -f "$f" | grep -q "Work/Servers/db01 root"' "[$variant] nested groups"
done
f="$T/cp_aes_gzip_argon2d.kdbx"
printf '%s\nnew-entry-pw\n' "$PW" | keepassxc-cli add -u bob --url https://x.test -p "$f" "Work/FromKeePassXC" >/dev/null 2>&1
kx mkdir "$f" "Other/Nested" >/dev/null
out=$("$TOOL" dump "$f" "$PW")
ok 'grep -q "password=new-entry-pw" <<<"$out"' "CryptPass reads entry written by KeePassXC"
ok 'grep -q "group=.*/Other/Nested" <<<"$out"' "CryptPass reads group written by KeePassXC"
ok 'grep -q "password=Xk7p-Q2#m!9zL" <<<"$out"' "original entries survive KeePassXC re-save"
# keepassxc-cli db-create writes KDBX 3.1 (AES-KDF): rejected with an actionable message
printf '%s\n%s\n' "$PW" "$PW" | keepassxc-cli db-create -p "$T/kx_cli.kdbx" >/dev/null 2>&1
err=$("$TOOL" dump "$T/kx_cli.kdbx" "$PW" 2>&1 >/dev/null)
ok 'grep -q "KDBX 3.x" <<<"$err"' "KDBX 3.1 file rejected with conversion hint"
[ $fail = 0 ] && echo "keepassxc interop: PASS" || echo "keepassxc interop: FAIL"
exit $fail
