# 2026-11-29 Upstream Boot-Chain Review and Stock Restore

## Scope

This note records the upstream review and the controlled recovery performed while the DBY-W09 tablet was stuck in fastboot. It does not claim that the custom UniXNU UEFI image boots.

## Repository and device evidence

- Repository: `C:\Users\BangBang\Documents\CodexZone`.
- Branch before this note: `codex/rebuild-snapshot-r2-sync`; `git status --short --branch` was clean.
- Existing handoff records the unresolved ABL blocker at `docs/reviews/2026-11-29-dsh-session-handoff.md:136-152`.
- Device serial: `W3VBB22117206180`.
- Before recovery, `fastboot oem device-info` reported `Verity mode: false`, `Device unlocked: true`, and `Device critical unlocked: true`.
- The stock files used for recovery were read from the existing desktop archive and the official HarmonyOS package. No credential or Data seed was used.

## Upstream findings

1. UniXNU's [official build guide](https://github.com/UniXNU/UniXNU/blob/main/docs/building.md) requires the intended firmware/DTB to be integrated before boot-image construction and recommends inspecting the generated boot metadata (`boot.json`) and unpacking the image to verify the header, firmware volume, DTB, and payload.
2. [UniXNU issue #55](https://github.com/UniXNU/UniXNU/issues/55) documents a device where the owner reflashed `vbmeta` with verification flags `0x3`; the reported successful chain was `ABL -> BootShim -> UEFI -> boot manager -> XNU`. This makes AVB state a valid prerequisite, not proof that the DBY-W09 image is accepted.
3. The [UniXNU haydn4 notes](https://github.com/UniXNU/UniXNU-haydn4/blob/main/NOTES.md) document ABL failures caused by RAM base and ramdisk placement/overlap. This is relevant to the DBY-W09 `Load Error` pattern and means image size, offsets, and reserved memory must be compared with the stock image.
4. The [AOSP Verified Boot documentation](https://source.android.com/docs/security/features/verifiedboot/verified-boot?hl=en) confirms that boot-chain verification can stop boot before the operating system is reached. The DBY-W09 test therefore keeps AVB state and image layout as separate variables.

## Controlled stock recovery

The following files were written, in this order, with unmodified stock files:

```powershell
fastboot flash vbmeta C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438\stock-boot\vbmeta.img
fastboot flash dtbo C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438\stock-boot\dtbo.img
fastboot flash boot C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438\stock-boot\boot.img
fastboot flash preload C:\Users\BangBang\Desktop\UniXNU-dby_w09-stock-restore\preload.img
fastboot reboot
```

Every transfer and write returned `OKAY`. The stock file hashes used were:

| File | Size | SHA-256 |
| --- | ---: | --- |
| `stock-boot/vbmeta.img` | 1,048,576 B | `c797232b437c483ad2332e8754d880ce61f0d211676dfc6397d98160230bbce7` |
| `stock-boot/dtbo.img` | 25,165,824 B | `ca515681ea8ecfc1d3ea48dfad8980b21afa351b7c9ec8e2939b28b363a185f0` |
| `stock-boot/boot.img` | 100,663,296 B | `8237126501863914ee394b8cd8d59cdced189fe914f426f1ceb3e53037092bfd` |
| `stock-restore/preload.img` | 1,468,006,400 B | `6c8302837a428aaef5960dd708d84708d6565f9fc6fce3866f4122564e65d5bb` |

The `preload.img` entry was `dbyw09_harmonyos2/images/preload.img` in `C:\Users\BangBang\Downloads\DBY_W09_HarmonyOS_2.0_By_MuxMu(1).zip`.

## Post-reboot observation

After two 30-second checks:

- `fastboot devices`: no device.
- `adb devices -l`: no device.
- Windows PnP reported present, OK Huawei USB devices including `USB\VID_12D1&PID_10DB`.

This proves the tablet left the fastboot USB mode. It does not prove adb authorization or a successful UniXNU boot, and the screen was not used as evidence.

## Next controlled step

Before flashing the custom image again, produce a read-only comparison of the stock boot header and the self-built `Mu-dby_w09.img`, including header version, page size, kernel/ramdisk/DTB sizes and offsets, DTB `rootparam`/overlay compatibility, and the generated UniXNU `boot.json`. Do not touch `userdata`, do not use the 219 MB package `boot.img` for `fastboot flash boot`, and change only one image variable in the next experiment.
