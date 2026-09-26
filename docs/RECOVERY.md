# CryptPass — Recovery Model

There is **no backdoor**, no manufacturer master key and no cloud escrow.
Recovery relies on **user-held backups** (standard KDBX 4 files protected by
the master password) plus the device's own redundancy (A/B vault slots, A/B
firmware). This is a deliberate trade-off: anything that lets the manufacturer
or a repair shop recover a vault would also let an attacker do it.

## 1. Scenarios

| Situation | What happens | How to recover |
|---|---|---|
| **Device lost or stolen** | Vault stays encrypted (KDBX + device-bound wrap). Online guessing is rate-limited; production flash is encrypted. | Restore your latest backup on a new device (first-run → `R` restore) or open it in KeePassXC. **Change the passwords** of your most important accounts if the master password might be weak or was observed. |
| **Master password forgotten** | The vault **cannot** be opened by anyone, including the manufacturer. | None for this vault. If you remember the password of an older backup, restore that backup. Otherwise: Database → Erase vault, start again. |
| **PIN forgotten** | Quick unlock is disabled after 5 wrong PINs (or at power loss). | Use the master password. |
| **Too many wrong passwords** | Escalating delay (up to 60 min per attempt). The vault is **never** erased automatically. | Wait; enter the correct password. |
| **Battery completely empty** | Device off; vault safe in flash; RTC time and quick-unlock PIN lost. | Charge (the charger works without firmware). Unlock with the master password; set the time via the next USB `hello` or Settings. |
| **Power lost during a save** | The previous vault slot is intact; the half-written slot has no valid header. | Nothing to do: next unlock opens the last committed version (tested with 200 random power cuts). |
| **Vault corrupted** (flash bit error, tampering) | Header CRC / payload SHA-256 / GCM tag / KDBX HMAC detect it; the device opens the previous version and warns. | Save once (repairs the damaged slot) and export a fresh backup. Database → Verify checks both slots. |
| **Both vault slots corrupted** | Unlock fails with "Data corrupted". | Restore from backup (first-run restore after Database → Erase, or restore over USB). |
| **Firmware update fails / new firmware crashes** | Bootloader rollback to the previous firmware (A/B OTA with rollback). Vault untouched. | Retry the update; if the new version is bad, the previous one keeps working. |
| **Firmware image corrupted in both slots** (very unlikely) | Device does not boot. | Service: re-flash **signed** firmware via ROM secure download mode (FLASHING.md §4). The vault partition is not erased by flashing. |
| **Migrating to another device** | Vault on the old device is bound to its chip (eFuse key). | Export a backup (KDBX 4) → first-run restore on the new device. |
| **Device replaced under warranty** | Old unit is destroyed (vault unrecoverable from it by design). | Restore your backup on the replacement. |
| **Want to use the vault on a PC** | — | Open the exported backup in KeePassXC/KeePass (KDBX 4). Entries edited there can be imported back (history/attachments are not kept on the device). |

## 2. Backup policy (user guidance, shown in the manual)

1. Export a backup after creating the vault and after important changes
   (Database screen shows the date of the last export; the UI reminds after 30 days).
2. Keep at least two backups in different places (e.g. encrypted USB stick at
   home, second copy with a trusted person). They are useless without the
   master password.
3. Write the master password down only if it is stored as securely as the
   backups (e.g. sealed envelope in a safe).

## 3. Why no "wipe after N failures"?

Auto-wipe turns a lost device into lost data and lets anyone with physical
access destroy a vault by typing garbage. With escalating delays (8,760
guesses/year at the 60-minute tier), online guessing is already infeasible
against the required master-password strength; offline attacks are what
matter, and auto-wipe does not affect them. A future opt-in "wipe after 50
failures" setting could be offered for users who keep verified backups.

## 4. Service procedures

| Procedure | Allowed | Notes |
|---|---|---|
| Battery replacement | yes | 4 screws; vault and eFuses unaffected; quick-unlock PIN lost |
| Display / keypad replacement | yes | as above |
| Main PCB replacement | yes, **vault is lost with the old PCB** | device key is in the chip; restore from backup |
| Reading a vault from a dead unit | **no** | by design |
