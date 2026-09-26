# CryptPass — Database (KDBX 4 subset)

CryptPass stores the vault as a **KeePass KDBX 4** file. No new cryptography
was invented: the file format, key derivation and ciphers are the ones used by
KeePass 2.x and KeePassXC, implemented on top of mbedTLS 3.6 and the PHC
Argon2 reference code. On top of KDBX, the on-device copy is wrapped by a
device-bound AES-256-GCM layer (§6) that is removed on export.

Status: **IMPLEMENTED** — verified against two independent implementations:
`pykeepass` 4.x (`tests/interop/test_interop.py`) and **KeePassXC 2.7.6**
(`tests/interop/test_keepassxc.sh`), in both directions.

## 1. Feasibility of KDBX on the ESP32-S3

| Concern | Assessment |
|---|---|
| Argon2 memory | KDBX 4 default in KeePassXC is Argon2d **64 MiB**. The S3 has 8 MB PSRAM → the device supports up to **6 MiB** (`CP_MAX_KDF_MEMORY`). Files above that are refused with a clear message; re-save them in KeePassXC with ≤ 6 MiB (Database Settings → Encryption → Memory usage). |
| Argon2 speed | Iterations are calibrated on the device at vault creation to ≈ 1.5 s (`CONFIG_CP_KDF_TARGET_MS`). |
| Whole-file encryption | KDBX encrypts the entire payload as one CBC/ChaCha20 stream (and usually gzip-compresses it), so random page access is impossible. The reader **streams**: HMAC block → cipher → inflate → XML tokenizer → model, never holding the plaintext XML. |
| XML parsing | `yxml` (≈1 kLOC, MIT) streaming tokenizer; parsing happens only **after** the block HMAC was verified, so unauthenticated input never reaches the XML code. |
| Compression | ROM `miniz` (tinfl/tdefl) on the ESP32-S3 — zero flash cost. |
| RAM | Parsed model lives in a PSRAM arena (≈ 150–400 KB per 1,000 entries). |

**Conclusion:** full KDBX 4 compatibility for the credential data model is
practical; attachments, history and custom icons are deliberately out of scope
(§5).

## 2. Supported format features

| Feature | Read | Write | Notes |
|---|---|---|---|
| KDBX version | 4.0, 4.1 | 4.0 | 3.1 files are rejected with *"save as KDBX 4"* (e.g. `keepassxc-cli db-create` writes 3.1) |
| Outer cipher | AES-256-CBC, ChaCha20 | AES-256-CBC (default), ChaCha20 (setting) | Twofish (plugin) not supported |
| Compression | none, gzip | gzip | |
| KDF | Argon2d, Argon2id (v1.3/1.0), AES-KDF | same | Argon2 secret key / associated data (`K`, `A`) not supported |
| Argon2 parallelism | any (computed sequentially) | 1 | identical result, verified with P=2 files from pykeepass |
| Inner random stream | ChaCha20 | ChaCha20 | Salsa20 (KDBX 3 era) rejected |
| Composite key | password | password | key files and YubiKey challenge-response not supported |
| Header integrity | SHA-256 + HMAC-SHA-256 | ✔ | wrong password detected at the header HMAC |
| Payload integrity | HMAC-SHA-256 block stream (any block size ≤ 2 MiB) | 64 KiB blocks | |

## 3. Key schedule (KDBX 4, implemented in `src/kdbx/kdbx_common.c`)

```
composite   = SHA-256( SHA-256(password_utf8) )
T           = KDF(composite, KdfParameters)            (Argon2 → 32 B; AES-KDF → SHA-256 of result)
cipher_key  = SHA-256( master_seed ‖ T )
hmac_base   = SHA-512( master_seed ‖ T ‖ 0x01 )
block_key_i = SHA-512( LE64(i) ‖ hmac_base )           (header uses i = 2^64−1)
block_mac_i = HMAC-SHA-256( block_key_i, LE64(i) ‖ LE32(size) ‖ data )
inner_key   = SHA-512( InnerRandomStreamKey ) → ChaCha20 key[0:32], nonce[32:44]
```

A fresh master seed, encryption IV and inner-stream key are generated from the
CTR-DRBG on every save. KDF parameters (salt) change only when the master
password changes, so saving does not re-run the KDF.

## 4. Data model

```
KeePassFile
├─ Meta: DatabaseName, DatabaseDescription, DefaultUserName, *Changed times,
│        MasterKeyChanged, CustomData item "cryptpass.phrase" (anti-phishing phrase)
└─ Root
   ├─ Group (root) ─ Group … (depth ≤ 8)
   │   ├─ UUID, Name, Notes, IconID, Times, IsExpanded
   │   └─ Entry: UUID, IconID, Tags, Times,
   │            String{Title, UserName, Password*, URL, Notes*, custom (≤32)},
   │            (* = Protected="True")
   └─ DeletedObjects (UUID, DeletionTime) — written on delete for sync tools
```

| Concept | Representation | Interop |
|---|---|---|
| Groups | nested KDBX groups; defaults: Personal, Work, Banking, Email, Other under the root group | ✔ |
| Favorites | tag `Favorite` | KeePassXC shows it as a tag and can search `tag:Favorite` |
| Tags | `;`-separated (`,` also accepted on read) | ✔ |
| Custom fields | KDBX custom strings, protection flag preserved | ✔ (read-only in the device editor; preserved on save) |
| TOTP secrets | preserved as the custom field `otp` | KeePassXC TOTP works on the exported file; device does not compute codes (no trusted clock) |
| Times | base64 LE int64 seconds since 0001-01-01 (ISO accepted on read) | ✔ |

### 4.1 In-RAM representation (`include/cp/db.h`)

- Records (`cp_entry_t`, `cp_group_t`) in PSRAM arrays; strings in a PSRAM
  **arena**; the arena and arrays are wiped (zeroised) on lock.
- **Protected strings** (Password, Notes, protected custom fields) are stored
  encrypted with ChaCha20 under a random 256-bit **session key** (internal
  SRAM) with a unique nonce per value. They are decrypted only into short-lived
  secure buffers for display/copy/save and wiped immediately.
- Titles, usernames, URLs and tags are plaintext in PSRAM while unlocked
  (needed for listing and search; PSRAM is encrypted in production — see
  THREAT_MODEL §4.10).

### 4.2 Limits (enforced, reported, never silently truncated)

| Item | Limit |
|---|---|
| Entries | 4,000 |
| Groups | 500 (depth ≤ 8) |
| Field value | 64 KiB |
| Custom fields per entry | 32 |
| Arena | 1.5 MB |
| KDF memory | 6 MiB |
| KDBX block | 2 MiB |
| Vault file | 2 MB − 4 KB per slot (≈ 10,000+ typical entries compressed — the entry limit applies first) |

## 5. Not supported (dropped on import — the user is told how many)

| Feature | Behaviour | Why |
|---|---|---|
| Entry history | dropped, count shown on the import confirmation | RAM/flash budget; history of passwords is itself sensitive |
| Attachments (binaries) | dropped, counted | flash budget, no way to use a file on the device |
| Custom icons | dropped, counted | no colour icon rendering |
| Auto-Type associations | dropped, counted | no desktop integration |
| Group/entry CustomData | dropped, counted | plugin data |
| Recycle bin | not used (deletes are permanent + DeletedObjects) | simplicity |
| Key files / YubiKey | not supported | no file input on device |

The import summary screen shows these counts **before** the user confirms the
replacement, and the previous vault is kept as "previous version" (§6).

## 6. On-device storage: device-bound wrap + A/B slots

See ARCHITECTURE §6 for the slot layout and commit protocol. The KDBX file is
wrapped per save:

```
W   = HKDF-SHA256(salt = wrap_salt,
                  ikm  = HMAC_eFuse_KEY4("CPWRAP1" ‖ wrap_salt ‖ T),   // device-bound
                  info = "cryptpass-wrap-v1")
      (development units without a device key: ikm = T, info "…-unbound")
KCV = HMAC-SHA256(W, "CPWRAP-KCV")[0:16]            // fast wrong-password check
payload = AES-256-GCM(W, random IV, AAD = slot header w/o generation) ( KDBX file )
```

Properties:
1. T is only obtainable by running the KDF with the right password, so the
   wrap never offers a cheaper password oracle than KDBX itself.
2. A flash dump without the chip's eFuse HMAC key cannot be attacked offline at
   all (production).
3. **Export** removes only the wrap: the exported file is the plain KDBX,
   openable in KeePassXC with the master password.

## 7. Import / export / migration

| Operation | Flow |
|---|---|
| Export | USB mode → host requests → on-device confirmation → device verifies the slot (GCM tag + all KDBX MACs) → streams the KDBX file with a SHA-256 → host verifies |
| Import | host sends the file + SHA-256 → confirmation → staged in the `staging` partition → user enters **that file's** password → parsed into a second model → summary (entries, groups, dropped items) → confirmation → saved to the inactive slot → staging erased |
| First-run restore | same as import, allowed without an existing vault |
| Migration to a new device | export on the old device (or use any KDBX 4 backup) → first-run restore on the new device |

## 8. Recommended KeePassXC settings for files you want to import

- Database format: **KDBX 4**
- Encryption: AES-256 or ChaCha20
- KDF: Argon2d or Argon2id, **Memory ≤ 6 MiB** (e.g. 4 MiB), iterations to
  taste; parallelism any value
- No key file
