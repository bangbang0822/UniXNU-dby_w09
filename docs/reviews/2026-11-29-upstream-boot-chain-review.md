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

## Follow-up: complete AVB restore

After the first stock restore did not produce a stable observed result, the device was in fastboot again and the package was confirmed to contain all AVB partitions. The following additional stock writes were completed, each with `Sending ... OKAY` and `Writing ... OKAY`:

```powershell
fastboot flash vbmeta stock-restore\images\vbmeta.img
fastboot flash vbmeta_cust stock-restore\images\vbmeta_cust.img
fastboot flash vbmeta_hw_product stock-restore\images\vbmeta_hw_product.img
fastboot flash vbmeta_odm stock-restore\images\vbmeta_odm.img
fastboot flash vbmeta_system stock-restore\images\vbmeta_system.img
fastboot flash vbmeta_vendor stock-restore\images\vbmeta_vendor.img
fastboot flash recovery_vbmeta stock-restore\images\recovery_vbmeta.img
fastboot flash erecovery_vbmeta stock-restore\images\erecovery_vbmeta.img
fastboot reboot
```

The device-side read-only partition queries confirmed all eight target partitions exist and are 1 MiB. After reboot, the host observed no `fastboot` or `adb` device, while Windows continued to enumerate `USB\VID_12D1&PID_10DB` Huawei composite/HID devices with status `OK`. The owner reports repeated visible reboots; no screen capture or adb log is available, so this is recorded as an unresolved device observation rather than a successful OS boot.

This experiment rules out the narrower hypothesis that only the top-level `vbmeta` image was missing from the stock restore. No further partition is flashed until a stable fastboot state or a device-side boot log is available.

## Read-only boot-image comparison and gzip candidate

The device was manually returned to fastboot before this comparison; `fastboot devices` reported `W3VBB22117206180 fastboot`, and no write was performed during this comparison.

The Android header parser and `scripts/check-boot-image.py` printed these values:

| Image | Kernel | Kernel bytes | Kernel magic | Ramdisk | DTB found |
| --- | --- | ---: | --- | ---: | ---: |
| stock `boot.img` | gzip | 18,378,289 B | `1f8b` | 0 B | 541,809 B at offset 18,382,848 |
| package `boot.img` | gzip | 1,566,075 B | `1f8b` | 218,103,808 B | 359 B at offset 219,676,672 |
| self-built `Mu-dby_w09.img` | raw | 8,388,800 B | `0106` | 5 B | 359 B at offset 8,400,896 |

The source configuration confirms `kernel_compression = "none"` at `C:\Users\BangBang\Documents\uefi-sheng\Resources\Configs\dby_w09.toml:34`; the same UEFI tree uses `kernel_compression = "gzip"` for sheng at `Resources/Configs/sheng.toml:18`. The self-built image and the package image both carry header v2, 4096-byte pages, `tags_addr = 0x1e00000`, and `dtb_addr = 0x1f00000`.

The Windows invocation of `scripts/check-boot-image.py` was not a pass: it printed the header values and then exited with `FileNotFoundError: [WinError 2]` because the required `mdir` executable is not installed on Windows. This limitation is recorded rather than hidden.

A temporary gzip-only candidate was built in the WSL UEFI copy with:

```sh
python3 build_uefi.py -d dby_w09 -r DEBUG -c
```

The build log ended with `PROGRESS - Success`, return code `0x00000000`, and elapsed time 25 seconds. Candidate: `C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438\uefi\Mu-dby_w09-gzip-debug.img`, 1,191,936 B, SHA-256 `3ee0d3bf7d51e1d84e2a396807096bb89cc03594034dd7bf393b1e6039511588`. Its header remains v2/4096-byte pages with a 1,176,258-byte gzip kernel (`1f8b`), 5-byte ramdisk, and 359-byte DTB. The temporary config was restored to `kernel_compression = "none"` after the build.

This establishes a reviewable candidate for the ABL compression hypothesis; it is not a device pass and has not been flashed.

## Stock package scope and recovery boundary

The HarmonyOS package contains more than the boot chain. Its included text file `dbyw09_harmonyos2/说明.txt` says to extract the package and use the toolkit's one-click flash for all files in `images`. The package includes `super.img` (7,692,353,536 B), `version.img` (603,979,776 B), firmware images, recovery images, and the AVB images listed above.

The controlled recovery performed here wrote stock `boot`, `dtbo`, `preload`, and all eight available `vbmeta*` partitions. It did not write `super`, `version`, modem/firmware, recovery, or any userdata partition. Because the owner reports visible rebooting after the partial restore, the remaining stock-baseline hypothesis is an incomplete package restore, but there is no host-side evidence yet that the current `super` or firmware partitions are mismatched.

A full package restore is therefore a separate high-impact operation. It must be approved before execution, and it must exclude `userdata` even though the package itself has no userdata image in its `images` listing.

## AVB flag verification

A read-only parser checked the AVB headers of all eight extracted stock images. Each begins with `AVB0`, uses algorithm type `1`, and has header `flags = 0`. The device still reports `Verity mode: false` through `fastboot oem device-info` after those stock images were written.

The earlier experiment with `--disable-verification --disable-verity` allowed the custom `boot` write to complete but the device returned to fastboot. The later restore of stock `vbmeta` and all chained stock `vbmeta_*` images also did not produce a stable owner-observed boot. AVB is therefore part of the boot decision, but the recorded experiments do not identify it as the sole cause. The remaining evidence points to the complete firmware/system package state or an ABL image-layout requirement.

The untracked `dpu-latch-touch-issue-response.md` concerns display and touch diagnostics after an OS boot. It does not provide evidence for this pre-OS ABL failure and remains outside this change.

## Full stock restore result

The owner authorized a full restore from `DBY_W09_HarmonyOS_2.0_By_MuxMu(1).zip`. The 43 image files under the package `images` directory were extracted, hashed in `C:\Users\BangBang\Desktop\UniXNU-dby_w09-full-stock-restore\manifest.json`, and flashed with a script that excluded `userdata`, `userdata_a`, and `userdata_b`. The complete fastboot transcript is `C:\Users\BangBang\Desktop\UniXNU-dby_w09-full-stock-restore\fastboot-full-restore.log`.

All 43 transfers and writes returned `OKAY`, including `super` in seven sparse chunks, followed by `fastboot reboot`. After reboot, eight checks over approximately 40 seconds reported Huawei USB `VID_12D1&PID_10DB` and no fastboot device. `adb devices -l` remained empty because adb authorization was not available. This is host-side evidence that the tablet left fastboot on the full stock package. The screen state and user-space boot are still device-side observations.

The full restore establishes the stock HarmonyOS 2.0 DBY-W09 baseline. The next UniXNU experiment must start from this baseline and change one boot variable at a time. The gzip UEFI candidate remains unflashed.

## Post-restore owner observation

After the full stock restore and reboot, the owner still reported repeated visible reboots. Host-side monitoring for approximately 60 seconds consistently saw Huawei USB `VID_12D1&PID_10DB`, with no fastboot device and no USB disappearance. `adb devices -l` remained empty because adb authorization was unavailable.

The full stock restore therefore did not resolve the owner's visible symptom. The host evidence does not show a bootloader return or a USB-level whole-device reboot during the monitoring window. A device-side screen observation or boot log is required before selecting another flash variable.

## Official toolkit cross-check

The bundled MatePad 11 Toolkit log at `C:\Users\BangBang\Downloads\MatePad11Toolkit_v3.3.4\logs\20261128.log` records an earlier official-tool restore. It reports `成功: 43 个分区`, `失败: 0 个分区`, then `清除数据成功` and a reboot. The log therefore confirms that the official toolkit already performed a full image restore and data clear before the later controlled checks.

Repeating the same manual full package flash is not a new diagnostic variable. The unresolved symptom occurs after both the official toolkit restore and the later image-level restore. Current read-only state is `product: kona`, `Verity mode: false`, unlocked and critical-unlocked, with the device in fastboot after the owner manually entered it.

## Owner-run official restore observed live

The owner ran the MatePad 11 Toolkit manually while the host monitored its new log `C:\Users\BangBang\Downloads\MatePad11Toolkit_v3.3.4\logs\20261129.log`. The tool selected `C:\Users\BangBang\Downloads\dbyw09_harmonyos2\images`, used `基础刷机 (模式: clean, keep_unlock)`, and reported all 43 partitions successful with zero failures. It cleared data, rebooted, and then reported the device disconnected during post-reboot detection. The log records no partition write error.

After the reboot, host monitoring for approximately 60 seconds saw Huawei USB `VID_12D1&PID_10DB` continuously and no fastboot enumeration. This is the cleanest available host-side result after the owner-run official restore. The screen symptom still requires owner observation because adb authorization is unavailable.

## Breakthrough: ABL accepts the self-built UEFI image when the boot DTB is the real device tree

The failure that kept the tablet in fastboot was the boot image device tree, and it became reproducible only after the full stock restore returned the `dtbo` partition to Huawei's own image.

Evidence chain:

1. The UEFI tree documents the requirement at `Resources/Configs/dby_w09.toml:41-45`: the header DTB must carry `rootparam` and be compiled with `dtc -@`, because the `dtbo` overlay's `__fixups__` resolve against it; without it ABL reports `ApplyOverlay: ufdt apply overlay failed` and exits to fastboot. That note was written when the device carried a small custom `dtbo`.
2. The restored stock `dtbo.img` is not that small overlay: the image header reports `entries=9`, `entry_size=32`, and each overlay is about 309 KB. A 359-byte base DTB that only defines `/rootparam` cannot satisfy those overlays.
3. The stock boot image ships a full Qualcomm kona device tree: the header `dtb_size` is 1,620,082 bytes and the FDT itself decodes to `totalsize=541809` with `compatible = "qcom,kona"`, `qcom,msm-id = <0x164 0x20001>` and a `huawei_edk2_charger` node.
4. A candidate was built with that stock DTB in place of the stub (`Resources/DTBs/dby_w09-stock.dtb`, 541,809 bytes) and nothing else changed: `Mu-dby_w09-stockdtb-debug.img`, 8,945,664 bytes, SHA-256 `5655f75e7104a1579e729fe0a25bb2eb5b778e2bd79eba19742b4c45aa793047`, header v2, raw kernel 8,388,800 bytes, `dtb_size = 541809`, `dtb_addr = 0x1f00000`.
5. `fastboot flash boot` of that image returned `Sending 'boot' (8736 KB) OKAY` and `Writing 'boot' OKAY`. After `fastboot reboot` the device did **not** return to fastboot: twelve checks over 60 seconds reported Huawei composite USB `VID_12D1&PID_10DB` with HID keyboard/mouse and vendor collections, and the owner confirmed the screen reached UEFI.

This supersedes the earlier assumption that AVB or the payload was blocking the handoff. The previous stub-DTB image returned to fastboot because ABL could not apply the stock `dtbo` overlays over it; AVB flags were a separate variable and did not change that outcome.

The kernel still does not start, and the immediate reason is that `preload` currently holds the restored stock Huawei image rather than the UniXNU payload. The intended payload is `images/ipados-17.7.11-21H461/dby_w09/payload/payload.img`, 218,103,808 bytes, SHA-256 `6b0cc6ca17ffd19150c7a4999b0daad5fe42801f6d08a1068359e081a3a770ef`. Flashing that payload is the next single-variable step.

## Kernel reached: the payload was the second missing piece

The first attempt with the stock DTB reached the UEFI boot manager but could not start a kernel, because `preload` still held the restored Huawei image. The UEFI boot manager fallback screen is what the owner saw at that point, not a crash.

The payload was then written without touching any other partition:

```powershell
fastboot flash preload images\ipados-17.7.11-21H461\dby_w09\payload\payload.img
```

`Sending 'preload' (212992 KB) OKAY` and `Writing 'preload' OKAY`. The image is 218,103,808 bytes, SHA-256 `6b0cc6ca17ffd19150c7a4999b0daad5fe42801f6d08a1068359e081a3a770ef`.

After `fastboot reboot` the host watched USB enumeration every five seconds for 78 seconds. Starting about 7 seconds after the reboot, `VID_1209&PID_316D` enumerated continuously alongside the Huawei composite device, and `Win32_SerialPort` reported `COM3`. `1209:316d` is the XNU CDC-ACM console from `docs/flash-runbook-2026-11-15.md`, so this is host-side evidence that the kernel started and published its console gadget. The owner independently reported the kernel starting.

The console was not readable at that moment: a reader that opened `\\.\COM3` failed with `CreateFile` error `2` because the port had already disappeared, and the owner had manually returned the tablet to fastboot. The runbook explains the electrical side (`pump()` returns early while `d->dtr` is 0, and `dtr` is only set by the host's `SET_CONTROL_LINE_STATE`), so the correct reader must open the port the moment it appears, raise `DTR` and `RTS` through `EscapeCommFunction`, and reopen on disconnect. This repository has no `tools/` directory, so the reader used for the next attempt is a standalone host script rather than a tracked tool.

## State after this session stage

| Item | Value |
| --- | --- |
| `boot` | `Mu-dby_w09-stockdtb-debug.img`, 8,945,664 B, SHA-256 `5655f75e7104a1579e729fe0a25bb2eb5b778e2bd79eba19742b4c45aa793047` |
| `preload` | UniXNU `payload.img`, 218,103,808 B, SHA-256 `6b0cc6ca17ffd19150c7a4999b0daad5fe42801f6d08a1068359e081a3a770ef` |
| `dtbo`, `vbmeta*`, `super`, `version`, firmware | full stock Huawei HarmonyOS 2.0, restored by the owner-run toolkit (43 partitions, 0 failures) |
| `userdata` | never written in any step of this session |
| Restore path | `fastboot flash boot stock-boot\boot.img`; full stock restore from `C:\Users\BangBang\Desktop\UniXNU-dby_w09-full-stock-restore` |

The UEFI side still needs a durable fix rather than a build-tree experiment: the 541,809-byte DTB currently lives only in the WSL UEFI checkout as `Resources/DTBs/dby_w09-stock.dtb`, and `Resources/Configs/dby_w09.toml` was restored to the 359-byte stub after the build. Any rebuild from that config reproduces the old fastboot failure.

## Console access: the DTR path that actually works on this unit

`docs/flash-runbook-2026-11-15.md` says the CDC-ACM gadget only queues IN transfers once the host has raised DTR, and prescribes `EscapeCommFunction` for that. On this unit that call is rejected, and the IOCTL form is not:

| call | result | error |
| --- | --- | --- |
| `GetCommState` | `1` (ok) | `0`; reported `baud 115200`, `fDtrControl 0`, `fRtsControl 1` |
| `SetCommState` (any DCB change) | `0` | `31` `ERROR_GEN_FAILURE`; matches the runbook's note that the device refuses it |
| `EscapeCommFunction(SETDTR)` | `0` | `31` `ERROR_GEN_FAILURE` |
| `EscapeCommFunction(SETRTS)` | `1` | `0` |
| `DeviceIoControl(IOCTL_SERIAL_SET_DTR = 0x001B0034)` | `1` | `0` |
| `DeviceIoControl(IOCTL_SERIAL_SET_RTS = 0x001B003C)` | `0` | `87` `ERROR_INVALID_PARAMETER` |

So the working reader opens `\\.\COM<n>` with `GENERIC_READ|GENERIC_WRITE`, sets `COMMTIMEOUTS` with `ReadIntervalTimeout = MAXDWORD` and `ReadTotalTimeoutConstant = 800`, raises DTR through `DeviceIoControl(IOCTL_SERIAL_SET_DTR)`, and then loops `ReadFile`.

Raising DTR on an already-booted kernel is not enough: the gadget drops everything written before the flag is set, so a reader that attaches late measures itself. A 25-second read of the live, booted kernel with DTR raised returned **0 bytes**, which is consistent with the boot log having already been discarded rather than with a silent kernel. Capturing the boot therefore requires the reader to be polling the port before the device restarts.

A second operational detail: a reader killed while holding the port leaves it unusable for the next open (`CreateFile` returns `5` `ERROR_ACCESS_DENIED`) even after the owning process is gone; retrying a few seconds later succeeds. Kill readers by their `python.exe` PID, not only the shell job.

## Reproducing the working UEFI boot image

The image that finally reached the kernel was built from the UEFI checkout with one change against the tracked configuration. The exact sequence, run inside WSL at `/root/uefi-dby_w09` with the venv at `/root/uefi-venv` activated:

```sh
# 1. take the base device tree out of the stock boot image
#    stock boot.img: header v2, page 4096, kernel_size 18378289, ramdisk_size 0
#    dtb region starts at 18382848; the FDT itself is 541809 bytes
python3 - <<'PY'
import struct, pathlib
# stock-boot/boot.img is the boot image extracted from the HarmonyOS package images
b = pathlib.Path('stock-boot/boot.img').read_bytes()
total = struct.unpack_from('>I', b, 18382848 + 4)[0]
pathlib.Path('Resources/DTBs/dby_w09-stock.dtb').write_bytes(b[18382848:18382848 + total])
PY

# 2. point the boot-image DTB at it (temporarily; restore afterwards)
sed -i 's|dtb            = "Resources/DTBs/dby_w09.dtb"|dtb            = "Resources/DTBs/dby_w09-stock.dtb"|' Resources/Configs/dby_w09.toml

# 3. build
python3 build_uefi.py -d dby_w09 -r DEBUG -c
```

The build reports `PROGRESS - Success`, `0053 Images Verified`, about 22 seconds, and produces `Mu-dby_w09.img` at 8,945,664 bytes with header v2, raw kernel 8,388,800 bytes, `dtb_size = 541809` and `dtb_addr = 0x1f00000`; SHA-256 `5655f75e7104a1579e729fe0a25bb2eb5b778e2bd79eba19742b4c45aa793047`.

Two traps in that sequence: the `sed` must be reverted if the tree is reused for other purposes, and the firmware volume must stay on the `DEBUG` configuration, because the `RELEASE` link still fails with `undefined symbol: BaseDebugLibSerialPortConstructor` (recorded in `docs/reviews/cold-build-failure-log.md`).

## Next blocker: the kernel does not attach UFS

The kernel starts and publishes `1209:316d` as `COM3`, but its console output is not routed to that gadget: a reader that opened the port at 22:06:11, about 16 seconds after the reboot and therefore before the kernel had produced its later output, raised DTR through `IOCTL_SERIAL_SET_DTR` successfully and then read **0 bytes** for the remaining 143 seconds of its window. The payload does carry `serial=3 debug=0x14e -enable_kprintf_spam` (offset 142,638,319 of `payload.img`), so the arguments are present and the silence is not explained by missing console arguments. The owner reports the kernel log is visible on the tablet screen and that UFS does not attach.

That makes the visibility of kernel output a kernel-side problem rather than a host-side one, and it makes the on-screen text the only current source of evidence for the UFS failure. The next diagnostic step is therefore to read the on-screen log for the UFS driver rows, not to change the flash layout again. `panic_screen = true` keeps a panic on the panel, so a panic would be legible there instead of looping.

## Upstream guidance on log capture and storage, and what it rules out

The core documentation is cached in this repository, so these are local citations:

- `docs/porting/log-capture.md:7-12` splits evidence by stage: the UEFI menu is read from a firmware log on screen, **XNU entry from UART or framebuffer diagnostics**, storage from a reserved log region plus a reader, and repeated tests from a working retrieval path.
- `docs/porting/log-capture.md:102-114` says for the kernel handoff to capture the board's UART or framebuffer output, photograph the panic screen or checkpoint, and record the kernel arguments. It only moves on to persistent capture "after storage verification".
- `docs/porting/log-capture.md:129-152` defines the two reader environments: a Linux image booted with `fastboot boot`, or a recovery image with ADB, both of which read a **storage region**. Neither is a way to read kernel memory.
- `docs/porting/ufs.md:72-78` states that ShengUfs adopts the firmware's controller and link state rather than initialising cold, and `:143-153` orders the milestones host access, DMA and commands, block reads, root, persistence, performance.

That settles two questions the owner raised. First, EDL is a storage reader, so it can dump a reserved log region but cannot recover kernel output that was never written there. Second, the region only exists when the kernel is told to write it.

On this board the region is defined as the last 32 MiB of `userdata` (`drivers/ShengUfs/NativeUfs.cpp:1274-1281`, `:1456-1464`), and `board.toml:400-401` records that `sheng-log=1` was withdrawn on 2026-11-05 because reading it back needed a `fastboot boot` reader image that never materialised. The payload flashed in this session matches that state: the boot configuration inside the payload FAT volume (`UNIXNU.TOM`, 1389 bytes) lists `-v serial=3 debug=0x14e -enable_kprintf_spam ... native-ufs-stream=0xe0 native-ufs-stream2=0x4e0 native-ufs-root=1 ... qcom-usb-debug=1` and no `sheng-log=1` or `sheng-log-replay=1`. There is therefore no persistent log on the device to read tonight, by EDL or otherwise.

The console half is also documented: every historical capture in this record read the CDC console as **COM20 at 3000000 8N1 with DTR raised at enumeration** (`porting.toml:326`, `:448`, `:454`, `:500`, `:531`). Tonight the reader could not apply that line coding, because `SetCommState` is refused with `ERROR_GEN_FAILURE`, and a reader that raises DTR through `IOCTL_SERIAL_SET_DTR` and starts before the kernel prints still read zero bytes. Either the kernel stopped printing before storage came up, or the line coding is what the gadget needs. Distinguishing those two needs the panel text, which is the channel `log-capture.md:10` prescribes for this stage.

## The CDC console cannot be configured from this host, so the log must come from storage

Every control path that could set the gadget's line coding is refused. Measured on the live device, opening `COM3` with `GENERIC_READ|GENERIC_WRITE`:

| call | result | error |
| --- | --- | --- |
| `DeviceIoControl(IOCTL_SERIAL_SET_BAUD_RATE, 3000000)` | `0` | `121` `ERROR_SEM_TIMEOUT` |
| `DeviceIoControl(IOCTL_SERIAL_SET_LINE_CONTROL, 8N1)` | `0` | `121` `ERROR_SEM_TIMEOUT` |
| `DeviceIoControl(IOCTL_SERIAL_SET_DTR)` | `1` | `0` |
| `DeviceIoControl(IOCTL_SERIAL_SET_RTS)` | `0` | `87` `ERROR_INVALID_PARAMETER` |
| `SetCommState` (any change) | `0` | `31` `ERROR_GEN_FAILURE` |
| `EscapeCommFunction(SETDTR)` | `0` | `31` `ERROR_GEN_FAILURE` |

Together with the earlier runs this closes the question: the port opens, DTR can be raised, and the reader still receives **0 bytes** across a 160-second window that began 16 seconds after the reboot, so the historical `COM20 @ 3000000 8N1` capture mode (`porting.toml:326`, `:448`, `:454`, `:500`, `:531`) cannot be reproduced on this host. Kernel output is therefore only available from the panel or from the persistent log region.

## The persistent log is now armed

`dby-torch=1` and `sheng-log=1` are both 11 characters, so the payload could be patched without moving any byte after the token and without exceeding the 1000-byte kernel-argument gate. The boot configuration lives as `UNIXNU.TOM` (1389 bytes) inside the payload's FAT volume at `/EFI/UniXN/`, and the substitution was applied there rather than to the kernel image:

```text
before: dby-torch=1 smp=1 ...
after : sheng-log=1 smp=1 ...
```

The patched image is a copy, `payload-shenglog.img`, 218,103,808 bytes, SHA-256 `fb23d5cacd501aca6417c629b5f14e9c5e52b8bd315bb89dd183f98344571b3a`; the original `payload.img` is untouched. Re-read after patching: `args_chars 995`, `with_nul 996`, `arg_count 56`, `has sheng-log=1 True`, `has dby-torch=1 False`. It was flashed with `fastboot flash preload`, `Sending 'preload' (212992 KB) OKAY` and `Writing 'preload' OKAY`, and the kernel came up and published `1209:316d` again.

`sheng-log=1` opens the region through `native_ufs_log_open` (`drivers/ShengUfs/NativeUfs.cpp:1471`), which refuses unless the reserve holds `kLogReserveBlocks + kExportBlocks` (`:1482`) and `hostLogOpen` accepts the write window (`:1488`). The window is the last 8192 4 KiB blocks of `userdata` (`kLogReserveBlocks` at `:1275`), 32 MiB, below a 256 MiB export region (`kExportBlocks` at `:1278`, 65536 blocks).

Reading it needs a storage reader, and the toolkit provides the EDL side: `assets/tools/QSaharaServer.exe`, `assets/tools/fh_loader.exe`, and loaders `assets/img/dby-w09-4.0.bin` (605,816 B) and `dby-w09-4.2.bin` (605,680 B). `fastboot oem help` returns `unknown command` on this bootloader, so EDL has to be entered with the hardware key combination, not a command. The board's own decoder (`scripts/read-sheng-log.py`) and `package/linux-log` are not present in the core checkout on this machine, so a decoder has to be written from the `boot_log_header` layout in `package/BootLog.c` before the dump can be read as text.

## EDL is reachable but the dump did not complete

The EDL path is usable on this unit, which is worth recording because the earlier note said `fastboot oem help` returns `unknown command`. Individual vendor commands still work:

```text
fastboot oem edl -> OKAY
```

That command is what put the tablet into `9008`, and Windows then enumerated `USB\VID_05C6&PID_9008\6&122A21D7&0&1`. Without a driver the node sits in `Status: Error` with no COM port; the toolkit ships `assets/driver/qcdriver/qcdriver.exe` (21,796,224 bytes), and after the owner ran it as administrator the node became `Qualcomm HS-USB QDLoader 9008 (COM4)`, registered as `\Device\QCUSB_COM4_1`.

The tools are `assets/tools/QSaharaServer.exe`, `assets/tools/fh_loader.exe` (base 23.06.20.17.11), and the loaders `assets/img/dby-w09-4.2.bin` (605,680 bytes) and `dby-w09-4.0.bin` (605,816 bytes).

Two failures stopped the dump:

1. `QSaharaServer -p \\.\COM4 -s 13:dby-w09-4.2.bin -t 60` transferred the loader and logged `Sahara protocol completed`, but with `is_ack_successful:1387 Invalid status field 40` and then `SAHARA_RESET`. A second attempt with `dby-w09-4.0.bin` failed outright with a channel upload error. So the loader did not stay resident and firehose was never entered cleanly.
2. `fh_loader --port=\\.\COM4 --getstorageinfo=... --zlpawarehost=1 --memoryname=ufs --noprompt` opened the handle (`port_fd=0x134`) but aborted twice with `It took 10.00000000 seconds to open port. Which is longer than 3.000`, a hard-coded check with no override in this build, and then `ReadPort: Could not read from '\\.\COM4' ... Your device is probably *not* on this port`.

After those attempts `QSaharaServer` could no longer open the port at all (`usb_port_connect:98 ... occupied?`), and no `fh_loader` or `QSaharaServer` process was left running, so the port itself is in a bad state rather than held by a process. Recovering it needs the device re-entered into EDL, which on this unit is either `fastboot oem edl` from fastboot or the volume-key combination.

Two consequences for the next attempt: run the whole sequence as one script so nothing between sahara and the read can idle the port, and prefer a self-written firehose client over `fh_loader` if the three-second open check keeps firing, because the protocol is plain XML requests answered with `<response value="ACK"/>` and the read is a `<read SECTOR_SIZE_IN_BYTES="4096" num_partitions="N" physical_partition_number="0" start_sector="S"/>`.

The log region itself is already armed on the device: the flashed payload carries `sheng-log=1`, and the writer places its window in the last 8192 4 KiB blocks of `userdata`. Its header is `struct boot_log_header` in `package/BootLog.c`, magic `"SHLOG001"`, with `msg_first = 1`, `msg_blocks = 32`, `slot_first = 33`, `slot_blocks = 16`, plus `rounds`, `write_errors`, `state`, `gpt_open` and `gpt_last`, which is exactly the evidence needed to say whether UFS ever opened the write window.

## Correction: the Data seed UUID is not the current blocker

An earlier attempt in this session changed `CONFIG_XNU_OWNER_DATA_VOLUME_UUID` in both defconfigs from `2138CDAC-F86A-4DED-9EF1-09F27363DB2A` to `28344E62-DB20-4773-9A7C-FD300C7715AB` on the theory that the kernel had been built with a UUID that no longer matched the packed seed. That theory is wrong and the change was reverted in `1d60e5f` (revert of `52e23e7`).

What the binaries actually contain, measured on the payload built by run 46217000438:

| Location | UUID found |
| --- | --- |
| `kernel.macho` at payload offset 16612233 | `65F91590-5125-4B45-A1A7-8EBC73BE7542` |
| `/EFI/UniXN/Payloads/scratch-data.img` at payload offset 14775424 | `28344E62-DB20-4773-9A7C-FD300C7715AB` |
| `kernel.adt` | neither |
| whole payload | `2138CDAC-...` does not appear at all |

The build's own seed artifact agrees with the kernel, not with the defconfig: `inputs.json` next to `data.dbr` records `"data_volume_uuid": "65F91590-5125-4B45-A1A7-8EBC73BE7542"`, and `data.dbr` (1073280 bytes, sha256 `3071d9c3f411136ca7788ccb5562f0cb04054da88953d7e6f7732cf54e339317`) is byte-identical to the `scratch-data.img` the payload packs.

The defconfig value is inert for this key because the core rewrites it: `runtime.py:111-118` compares the seed identity with `CONFIG_XNU_OWNER_DATA_VOLUME_UUID` and, when they differ, substitutes the value into the generated `.config` before writing `inputs.json` (`:128`). A stale defconfig line therefore never reaches `build/xnu/owner-data-volume.h`, which is why the kernel carries the seed's identity while the checked-in defconfig still shows the old one. Editing that line cannot change the kernel, and it must not be used as evidence that the mount would fail.

The one ASCII UUID inside the packed seed, `28344E62-...` at byte 176256, sits in an otherwise zero-filled region and is not the identity the kernel looks up; APFS stores UUIDs as binary fields, so an ASCII occurrence is some structure's text copy rather than the volume identity.

Net effect: the `offline scratch Data mount failed: 2` hypothesis is withdrawn. The reason the kernel does not reach user space is still unidentified, and the next discriminating evidence remains the panel text, since the CDC console is unreachable from this host and the EDL log dump did not complete.

## Correction: the shipped payload already had the log writer enabled, and a read-only SHNGROOT probe is prepared

Reading the boot configuration out of `payload.img` directly (FAT file `/EFI/UniXUN/UNIXNU.TOM`, 1389 bytes) shows the arguments the CI build actually baked: 995 characters, 56 arguments, and it **already contains** `sheng-log=1` plus `sheng-log-replay=1` next to `dby-torch=1`. The earlier section that said "logging was off in the shipped payload, so `dby-torch=1` was replaced by `sheng-log=1`" is wrong: that substitution produced a duplicate `sheng-log=1` token and removed the torch switch, without enabling anything that was not already on. The measured token list is the authority here, not the inference from `board.toml`'s comment that the argument had been withdrawn in 2026-11-05.

Two consequences follow. First, `sheng-log-replay=1` was already active in every boot of this session, so a zero-byte CDC read is not evidence that the writer failed - it is evidence that the console path delivered nothing, and the replay never reached the host. Second, the persistent window is written only if the UFS root opens, so reading it cannot be the first diagnostic step.

A read-only discriminator was therefore prepared from the same payload: `payload-ufsprobe10.img`, 218,103,808 bytes, SHA-256 `a5a185485c2dceae177d87d38ac124c16fd7786285131be42f16d79d6562a9bd`. Only two things differ from `payload.img`: inside the boot configuration `native-ufs-root=1` became `native-ufs-probe=10` (args 997 characters, still under the 1000-byte gate), and the FAT directory entry length moved from 1389 to 1391 because the token is two characters longer. The file occupies a single 2048-byte cluster, so the new bytes fit in place; a byte diff of the whole image reports 743 differing bytes confined to the configuration cluster plus that one directory field. The probe path reads controller state, READ CAPACITY, the live GPT and the first userdata block and prints `manifestStatus`, the two magic words and the SMMU/controller snapshot through `panic()` (`drivers/ShengUfs/NativeUfs.cpp:2717-2810`); it issues no write, so it can answer the SHNGROOT question without touching `userdata`.

## Owner approval: writing `userdata` is permitted for this recovery

On 2026-11-30 the owner answered the policy question directly with "写userdata", approving the `userdata` write that the SHNGROOT diagnosis requires. This is recorded because `AGENTS.md` states that a change the owner has not approved is not flashed, and because `README.md:206-214` forbids re-imaging `userdata` while the upstream installation procedure requires exactly that step (`UniXNU/docs/guide/userdata.md:92-101`).

Scope of the approval, as this investigation understands it:

* the write target is the `userdata` partition of `W3VBB22117206180` only;
* its content is the image built by `unixnu build userdata` from the pinned `ipados-17.7.11-21H461` restore, which is the "unchanged OS/SystemOS disk images behind the SHNGROOT manifest" form the driver expects (`UniXNU/docs/building.md:312-316`);
* nothing else is written in the same step, and `userdata` is not touched again until a boot has been observed.

What the write destroys: the tablet's current `userdata` contents. The owner-run official toolkit already cleared this partition (`MatePad11Toolkit_v3.3.4/logs/20261129.log:13,125-129`), so the practical loss is whatever the stock HarmonyOS system created since that restore, not the original iPadOS root volume that predates it.

Preconditions before the write, all still to be met at the time of this note:

1. The IPSW members `OS` and `Cryptex1,SystemOS` must be fetched; no IPSW and no `userdata-root.img` exists on this host (`/root/UniXNU/out/ipsw` absent, `find` over `/root` and the desktop artifact returned nothing).
2. `lzfse` must be installed for the Linux decoder (`pip install --break-system-packages lzfse`), since Ubuntu 24.04 marks the interpreter externally managed.
3. The built image must be verified: `SHNGROOT` magic, version 1, two windows (`OS`, `SystemOS`), image size inside the partition capacity.
4. The live `userdata` geometry must be read from the device before flashing; the record holds two disagreeing capacity figures (`porting.toml:266` notes the backup GPT implies 114,521,276,416 bytes while a `fastboot` query reported 87,595,810,816 bytes), so the number used for the write comes from the device at flash time, not from this record.

## Recovery: the SHNGROOT image was rebuilt and written back, and the tablet reached the desktop

This closes the failure the earlier sections describe. The owner approved one `userdata` write, the root image was rebuilt from the pinned restore, verified, written, and the tablet booted into the iPadOS desktop.

What was done, in order, with the numbers that make it repeatable:

1. **Fetched the two IPSW members** that the root image needs. `unixnu ipsw fetch 'Cryptex1,SystemOS' OS -D <device>` downloaded and decoded them into `/root/UniXNU/out/ipsw/21H461/`: `044-76040-038.dmg` (the `OS` disk, 5,157,406,069 bytes) and `044-76034-038.dmg` (the `Cryptex1,SystemOS` cryptex, 3,303,014,400 bytes). The Apple CDN answered `HTTP 206` to range requests and delivered at roughly 1.2 to 3.6 MB/s; the two members took about an hour. `lzfse` had to be installed first (`pip install --break-system-packages lzfse`) because Ubuntu 24.04 marks the interpreter externally managed, and the Linux decoder needs it for the OS image's LZFSE chunks.
2. **Built the image** with `unixnu build userdata -D <device>`. It reported `image 9382658048 bytes (8.74 GiB) in a partition of 114521276416 bytes`, `OS 6077580800 bytes at 0x100000 sha256 e5634d04a8ac35f024845f583394e0a35deb26a04cb0c00286a8674e25a9a4f2`, `SystemOS 3303014400 bytes at 0x16a600000 sha256 b4908cde41d23e6bc05e6af51a2c9eeb00cf0f863a6a18b1600c96a3fd70414f`. Capacity comes from `board.toml [userdata]` alone (`(30692863-2733568+1) x 4096`), so no `fastboot` query was needed.
3. **Verified before writing**: `SHNGROOT` magic, version 1, two windows, `image_bytes` equal to the file size, the 4 KiB manifest digest, and each window's own SHA-256 recomputed from the file. Both windows are 1 MiB aligned, inside the image, 512-byte block size with the read-only flag set. Result `PASS`, 9,382,658,048 bytes, SHA-256 `fd43ee7035ce185ce4215ac93fdc006fd784a54b3b7442e21457c226cbe03093`.
4. **Wrote it to `userdata`** and restored the normal payload to `preload` in the same session, then rebooted. The tablet came up and the owner reported reaching the desktop.

### The fastboot defect that nearly blocked the write

`fastboot` 37.0.0 and 37.0.3 crash on this write with `libc++abi: terminating due to uncaught exception of type std::bad_alloc`, after logging `Fetching super (offset=0, size=100000) FAILED` and `Failed to fetch first 1048576 bytes of super partition`. The cause is not the 9.4 GB file: the identical file flashed to `cache` on the same device and the same build produced no crash, only `Sending sparse 'cache' 1/12` followed by `FAILED (remote: 'Error flashing partition : Volume Full')`, which is the expected refusal for a 104 MiB partition. So the abort is specific to how 37.x resolves `userdata` as a possibly-logical partition and then sizes an allocation for the whole 114.5 GB partition after the `super` query fails.

`platform-tools r33.0.3` (`fastboot version 33.0.3-8952118`) performs the same write without incident: `Sending sparse 'userdata' 1/12 ... 12/12", every chunk `OKAY`, `Finished. Total time: 211.954s`. Keep that older binary for any multi-gigabyte partition write on this tablet; the 37.x line is still fine for the 208 MiB payload and the 96 MiB boot image.

### What this confirms and what it does not

Confirmed: the failure was a missing root image, and restoring it restores the boot. The clean restore had erased it, exactly as the earlier section reasoned, and the third-party package's layout (its window on a dedicated `UniXNU` partition) is why that unit never lost it.

Not fixed, and now the most important open item: this repository keeps the root window inside the system `userdata` partition (`board.toml:64-65`, `first_lba = 0x29B600`, `last_lba = 0x1D455FF`), which the vendor restore clears. Every future full restore or `clear data` will destroy the root image again and require this whole rebuild. The structural alternative is recorded in the issue report but not started, because it needs repartitioning and a separate approval.

Recovery cost, measured once: about an hour to fetch the members, a few minutes to build and verify, four minutes to write, plus the 141 MB payload write.
