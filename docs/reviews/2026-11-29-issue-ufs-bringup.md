# Issue: DBY-W09 UniXNU port boots UEFI and enters XNU, but never reaches user space

Report date: 2026-11-29 (Asia/Shanghai). Author: main agent of the UniXNU-dby_w09 port.
Repository: `C:\Users\BangBang\Documents\CodexZone` (Gitee `uni-xnu-dby-w09/UniXNU-dby_w09`, GitHub mirror `bangbang0822/UniXNU-dby_w09`), branch `codex/rebuild-snapshot-r2-sync`.
This report is written for an outside reviewer. Every claim below is either a repository citation, an artifact hash, or a host-side measurement taken tonight.

---

## 1. Hardware and boot layout

| Item | Value | How it was read |
| --- | --- | --- |
| Device | Huawei MatePad 11, codename DBY-W09 | product string |
| SoC | Qualcomm SM8250 (kona) | `fastboot getvar product` → `kona` |
| Storage | UFS, 128 GiB unit, LUN 0, 4096-byte logical blocks | `porting.toml` storage inputs |
| Serial | `W3VBB22117206180` | `fastboot devices` |
| Bootloader | unlocked, critical unlocked | `fastboot oem device-info` |
| `boot` partition | 96 MiB (`0x6000000`) | `fastboot getvar partition-size:boot` |
| `preload` partition | 1.37 GiB (`0x57800000`) | `fastboot getvar partition-size:preload` |
| `userdata` partition size | `0x1AAA000000` | `fastboot getvar partition-size:userdata` |

Boot chain used by this port: `ABL → boot` (a self-built Android boot image carrying BootShim + a Mu/Silicium UEFI firmware volume) `→ preload` (a FAT32 volume, label `DBYW09ESP`, that UEFI's boot manager reads a `kernel.macho` from) `→ XNU`.

---

## 2. What was broken until tonight, and how it was fixed

For hours the tablet returned to fastboot on every attempt to boot a self-built firmware image. The cause was the **device tree carried in the boot image header**, not AVB and not the payload.

* The UEFI tree documents the requirement at `Resources/Configs/dby_w09.toml:41-45`: the header DTB must contain `rootparam` so that the `dtbo` partition's overlay `__fixups__` resolve; without it ABL reports `ApplyOverlay: ufdt apply overlay failed` and exits to fastboot.
* That note was written when the device carried a small custom overlay. Tonight the tablet had been returned to a full stock Huawei HarmonyOS 2.0 image, so `dtbo` is Huawei's: its image header reports `entries=9`, each overlay about 309 KB. A 359-byte base DTB that only defines `/rootparam` cannot satisfy those overlays.
* The stock boot image ships a real device tree: header `dtb_size = 1,620,082`, FDT `totalsize = 541,809`, `compatible = "qcom,kona"`, `qcom,msm-id = <0x164 0x20001>`.
* Rebuilding the same DEBUG firmware volume with that stock DTB in place of the stub produced `Mu-dby_w09-stockdtb-debug.img`: 8,945,664 bytes, SHA-256 `5655f75e7104a1579e729fe0a25bb2eb5b778e2bd79eba19742b4c45aa793047`, header v2, raw kernel 8,388,800 bytes, `dtb_size = 541809`, `dtb_addr = 0x1f00000`. `fastboot flash boot` → `OKAY`, reboot → **the device did not return to fastboot**; it reached the UEFI boot manager (owner confirmed the menu on screen).
* Flashing the package payload to `preload` (218,103,808 bytes, SHA-256 `6b0cc6ca17ffd19150c7a4999b0daad5fe42801f6d08a1068359e081a3a770ef`) then produced a new USB device, `VID_1209&PID_316D\QCOMXNUUSBDEBUG` (CDC-ACM, "COM3"), which is the XNU console gadget — i.e. **the kernel starts**. The owner independently reports that the kernel is entered.

So the pre-kernel chain is solved. The remaining failure is inside the kernel.

---

## 3. Current symptom

The kernel starts and publishes its USB console, but the system never reaches user space. The owner reports the storage never comes up ("UFS没挂上"). From the host we can see:

* `1209:316D` enumerates and stays enumerated for minutes (the kernel is alive, not resetting).
* `fastboot` and `adb` are both empty while the kernel runs.
* No console text can be read (see §4), so the exact stop point is unknown.

---

## 4. Why we have no kernel log (three channels, all blocked)

**(a) CDC-ACM console.** The gadget enumerates as `COM3` (`USBSER000`), and every documented configuration call is refused by this device/driver combination:

| call | result | error |
| --- | --- | --- |
| `GetCommState` | ok | reports `baud 115200`, `fDtrControl 0`, `fRtsControl 1` |
| `SetCommState` (any change) | fails | `31 ERROR_GEN_FAILURE` |
| `EscapeCommFunction(SETDTR)` | fails | `31 ERROR_GEN_FAILURE` |
| `DeviceIoControl(IOCTL_SERIAL_SET_BAUD_RATE, 3000000)` | fails | `121 ERROR_SEM_TIMEOUT` |
| `DeviceIoControl(IOCTL_SERIAL_SET_LINE_CONTROL, 8N1)` | fails | `121 ERROR_SEM_TIMEOUT` |
| `DeviceIoControl(IOCTL_SERIAL_SET_DTR)` | succeeds | `0` |

Reading after a successful alternate DTR raise returns **0 bytes** over a 160-second window that began 16 seconds after the reboot. Historically this board's captures used **COM20 at 3,000,000 8N1 with DTR raised at enumeration** (recorded at `porting.toml:326`, `:448`, `:454`, `:500`, `:531`), which cannot be reproduced because the line coding cannot be set.

**(b) Persistent boot log.** The writer exists in this tree: `drivers/ShengUfs/NativeUfs.cpp:1471` `native_ufs_log_open`, window = last 8192 4 KiB blocks of `userdata` (`kLogReserveBlocks` at `:1275`), with a 65536-block export region below it (`:1278`). Header layout is `struct boot_log_header` in `package/BootLog.c` (magic `SHLOG001`, `msg_first = 1`, `msg_blocks = 32`, `slot_first = 33`, `slot_blocks = 16`, plus `rounds`, `write_errors`, `state`, `gpt_open`, `gpt_last`). Logging was off in the shipped payload, so `dby-torch=1` was replaced in-place by `sheng-log=1` inside the payload's FAT file `/EFI/UniXUN/UNIXNU.TOM` (both tokens 11 characters, args 995 chars, under the 1000-byte gate). Patched image `payload-shenglog.img`, 218,103,808 bytes, SHA-256 `fb23d5cacd501aca6417c629b5f14e9c5e52b8bd315bb89dd183f98344571b3a`, flashed to `preload`. **But the window only opens if the storage driver opens it**, which is exactly the failure under investigation.

**(c) EDL.** `fastboot oem edl` works on this bootloader (it returns `OKAY`; `fastboot oem help` does not exist). With the vendor driver installed the device becomes `Qualcomm HS-USB QDLoader 9008 (COM5)`. `QSaharaServer -p \\.\COM5 -s 13:dby-w09-4.2.bin` transfers the loader and logs `Sahara protocol completed`, but with `is_ack_successful:1387 Invalid status field 40` followed by `SAHARA_RESET`. A hand-written firehose client then wrote a `<read>` request successfully (`wrote 53`) and received **0 bytes** in reply; afterwards the port could not be opened again. `fh_loader --getstorageinfo` aborts on its hard-coded rule `It took 10.00000000 seconds to open port. Which is longer than 3.000`. Note `fastboot boot <image>` is **not** an option on this ABL: it returns `Failed to load/authenticate boot image: Load Error` for both the 219 MB package image and an 8.4 MB image, so no reader image can be booted in memory either.

---

## 5. Facts established about the running image (from the payload binary itself)

The payload is also a FAT32 image (label `DBYW09ESP`), so its contents can be inspected offline. The shipped payload is 218,103,808 bytes (208 MiB).

| Question | Answer | Evidence |
| --- | --- | --- |
| Is the storage driver linked into the kernel? | **Yes** | `kernel.macho` (payload offsets 15690752..142638080) contains `native_ufs_probe` (92050800), `native_ufs_root` (92050901), `native_ufs_store` (92050967), `native_ufs_log_open` (92050632), `native_ufs_dpu_state` (92050443), `native_ram_block` (92049233), `NativeUfs` (1344835), `ShengUfs` (1435590), `DBRDISK1` (1402957) and the panic string `offline scratch Data mount failed` (918572) |
| Kernel arguments actually used | `-v serial=3 debug=0x14e -enable_kprintf_spam … native-ufs-stream=0xe0 native-ufs-stream2=0x4e0 native-ufs-root=1 pmgr=2 sheng-pmgr=2 panic_on_crash_disabled=1 … qcom-usb-debug=1 …` (56 arguments, 995 chars) | `/EFI/UniXUN/UNIXNU.TOM`, 1389 bytes |
| Which Data volume UUID does the kernel look for? | `65F91590-5125-4B45-A1A7-8EBC73BE7542` | ASCII string at payload offset 16612233, inside `kernel.macho` |
| What does the packed seed declare? | the same `65F91590-…` | `inputs.json` beside the seed artifact: `"data_volume_uuid": "65F91590-..."` |
| Are the packed seed and the build's seed identical? | **Yes, byte-identical** | `scratch-data.img` in the payload and the seed artifact `data.dbr` are both 1,073,280 bytes, SHA-256 `3071d9c3f411136ca7788ccb5562f0cb04054da88953d7e6f7732cf54e339317` |

### 5.1 A wrong hypothesis, since withdrawn

An earlier attempt tonight changed `CONFIG_XNU_OWNER_DATA_VOLUME_UUID` in `configs/dby_w09_defconfig:162` and `configs/dby_w09_bootstrap_defconfig:35` from `2138CDAC-F86A-4DED-9EF1-09F27363DB2A` to an ASCII UUID found inside the seed (`28344E62-DB20-4773-9A7C-FD300C7715AB`). That was wrong and has been reverted (commit `52e23e7` is superseded by `8a6573a`): the core rewrites the generated `.config` from the seed's own declared identity before building (`scripts/unixnu/runtime.py:111-118`), so the checked-in defconfig value never reaches the kernel. The kernel carries the seed's identity and the seed declares the same value, so **the Data seed UUID is not the failure and must not be cited as one**. The ASCII `28344E62-…` inside the packed seed sits in an otherwise zero-filled region and is not the identity the kernel compares; APFS stores UUIDs as binary fields.

---

## 6. What has been ruled out, and how

| Hypothesis | Verdict | Basis |
| --- | --- | --- |
| AVB / verity rejecting the unsigned boot image | not the discriminator | flashing with `--disable-verification --disable-verity` still returned to fastboot; after the DTB fix the same class of unsigned image boots with stock AVB restored |
| Boot image DTB / `dtbo` overlay | **was a real blocker, now fixed** | see §2 |
| UEFI has no payload to boot | fixed | UEFI showed only the boot manager until `preload` was flashed |
| Kernel compression (`gzip` vs raw) | not a blocker | the raw-BootShim image boots; a gzip candidate was built but never needed |
| Data seed UUID mismatch | **ruled out** | §5.1 |
| Storage driver missing from the kernel | **ruled out** | §5 symbol scan |
| Full stock firmware restore incomplete | ruled out | 43 stock images written, every write `OKAY`, then stock HarmonyOS booted; the owner also re-ran the official toolkit afterwards (43 partitions, 0 failures) |

---

## 7. Remaining hypotheses (ranked) with the check each one needs

**H1 — the UFS controller is not in a state the driver can adopt.** ShengUfs does not cold-initialise the controller; it adopts the firmware's link state (`docs/porting/ufs.md:72-78`), and the project's own controller code path is `NativeUfs.cpp`. Tonight's chain is unusual: the tablet was fully restored to Huawei firmware, then ABL was asked to boot a *UEFI* image instead of a Linux kernel, so whatever link/clock state ABL leaves behind may not match what the driver expects. Check: read HCS/HCE, then `DME_GET` for `PA_TxGear`, `PA_RxGear`, `PA_HSSeries`, `PA_PWRMode` (`ufs.md:106-108`), and the GCC branch gates (`GccUfs.h`, `ufs.md:82-83`).

**H2 — SMMU / stage-1 window.** The driver that takes over the apps SMMU owns any stage-1 window another device needs, and bypass is bounded by supported address widths (`ufs.md:84-85`, `:109-112`). This board passes `native-ufs-stream=0xe0` and `native-ufs-stream2=0x4e0`; a stream-id mismatch would fail before any command completes. Check: the two stream values against the board's device tree / vendor data, and whether the display or Wi-Fi window is being claimed at the same time.

**H3 — root window geometry after the stock restore.** The port reads two windows from the backup GPT: `[userdata] first_lba = 0x29B600`, `last_lba = 0x1D455FF`, `lba_bytes = 4096` (`board.toml`). The full stock restore rewrote the partition table (Huawei's `version.img` carries it), so the recorded LBA range may no longer bound the current `userdata`. Check: dump the live GPT and compare `first_lba`/`last_lba` with those recorded values; `ufs.md:86-89` treats capacity, GPT and root-window bounds as separate checks.

**H4 — a panic elsewhere in early kernel start.** `panic_screen = true` keeps a panic on the panel, and `panic_on_crash_disabled=1` is set. A panic in VerifiedRoot, AppleKeyStoreState (`sheng-aks=1`) or the key-store probe would stop the boot before storage and look exactly like "storage never came up". Check: the panel text.

**H5 — Data mount fails for a reason other than the volume UUID** (for example the packed-seed format or the `RamBlock` store contract). Check: the `[battery]`/mount rows in the boot log once the window can be read.

---

## 8. What the reviewer's help is wanted for

1. Given that ShengUfs **adopts** firmware state, is booting UEFI (rather than a Linux kernel) from ABL expected to leave the UFS link/clock state in a shape the driver cannot adopt, and what is the minimal way to detect it from a payload-only environment with no working console and no EDL dump?
2. Which single kernel argument or config toggle can be flipped to make the kernel print earlier / more, given that `serial=3`, `-v`, `debug=0x14e` and `-enable_kprintf_spam` are already set but the CDC console produces nothing from this host?
3. Is there a documented way on SM8250 to have ABL cold-initialise UFS so the driver's "adopt" path is valid, e.g. a boot-image property or an ABL fastboot command, without flashing a Linux kernel?
4. Is the `Invalid status field 40` + `SAHARA_RESET` pair from `QSaharaServer` a known symptom of a loader/firehose mismatch, and is there a preferred loader id or sequence for a Huawei SM8250 unit that would let us read a raw LBA range?
5. Any concrete reason to distrust the recorded `[userdata]` LBA window after a full vendor restore?

---

## 9. Where the artifacts are

| Artifact | Path | Size / hash |
| --- | --- | --- |
| Working UEFI boot image | desktop archive `UniXNU-dby_w09-build-handoff-46217000438\uefi\Mu-dby_w09-stockdtb-debug.img` | 8,945,664 B, SHA-256 `5655f75e…793047` |
| Original UEFI boot image (fails) | same directory, `Mu-dby_w09.img` | 8,404,992 B, SHA-256 `019f02d5…615586` |
| Shipped payload | `…\images\ipados-17.7.11-21H461\dby_w09\payload\payload.img` | 218,103,808 B, SHA-256 `6b0cc6ca…a3a770ef` |
| Payload with `sheng-log=1` | same directory, `payload-shenglog.img` | 218,103,808 B, SHA-256 `fb23d5ca…571b3a` |
| Stock boot / dtbo / vbmeta | `…\stock-boot\` | `boot.img` SHA-256 `82371265…92bfd` |
| Build record | `docs/reviews/cold-build-failure-log.md` | CI failures and fixes |
| Boot-chain log of this session | `docs/reviews/2026-11-29-upstream-boot-chain-review.md` | every device experiment with raw output |

Constraints that must hold for any suggested step: **never write `userdata`** (it is the owner's iPadOS root and the packed Data store lives at its tail), keep `stock-boot\boot.img`, `dtbo.img` and the eight `vbmeta*` images available as the restore path, and change one variable per flash.
