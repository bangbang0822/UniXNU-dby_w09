# Review of the external UFS remediation plan

Reviewed document: `DBY-W09-UniXNU-UFS问题解决方案.md` (19179 bytes), written by an outside model from the issue report `docs/reviews/2026-11-29-issue-ufs-bringup.md`.
Verdict: the diagnostic method is sound and its ranking of hypotheses matches this board's record, but four of its steps cannot run on this unit as written, because it assumes a log/read path that does not exist here. Two of its assumptions are also already answered by measurements we hold.

---

## 1. Where the plan is right

* It refuses to treat the Data UUID as the cause and explicitly forbids using `28344E62-…` as the volume identity (its §2.2 item 4). That matches the withdrawal recorded in `docs/reviews/2026-11-29-upstream-boot-chain-review.md`.
* It separates "controller never came up" from "storage came up, later stage failed", which is the correct first discrimination (`§1`, `§3.1` table).
* It insists on one variable per flash and on recording boot/payload hashes every round, which is this repository's own rule.
* Its EDL advice agrees with tonight's measurements and refuses write commands on an unproven session (`§8`).

## 2. Four steps that cannot run here

**2.1 The plan never establishes a read path, but relies on one in five places.** `§3.1` step 4 ("若设备能进入其他可读环境，再只读导出 userdata 尾部日志窗口"), `§4.1` (record HCS/HCE/DME values), `§4.3` (snapshot at handoff), `§5.1` (print stream IDs and SMMU faults) and `§6.1` (re-read the live GPT) all end in "read the value back". On this unit there is no such reader today:

* `fastboot boot <image>` fails on this ABL for both the 219 MB package image and an 8.4 MB image: `Failed to load/authenticate boot image: Load Error`. A reader image cannot be started in memory.
* EDL reaches `9008` (`fastboot oem edl` → `OKAY`), the vendor driver gives `COM5`, `QSaharaServer` transfers `dby-w09-4.2.bin` and logs `Sahara protocol completed`, but with `is_ack_successful:1387 Invalid status field 40` and `SAHARA_RESET`; a hand-written firehose client then wrote a 53-byte `<read>` request successfully and received 0 bytes, after which the port could not be reopened.
* The CDC console enumerates (`1209:316D`, COM3) but cannot be configured: `SetCommState` → `31`, `EscapeCommFunction(SETDTR)` → `31`, `IOCTL_SERIAL_SET_BAUD_RATE(3000000)` → `121`, `IOCTL_SERIAL_SET_LINE_CONTROL(8N1)` → `121`, and 160 seconds of reading after a successful `IOCTL_SERIAL_SET_DTR` returned 0 bytes.

So `§3.2`'s "RAM stage ring buffer" needs a reader that does not exist either; the only readouts available are the **panel** and a **UEFI-side tool**.

**2.2 `§3.3` is already spent.** It proposes exactly one more attempt at "keep 115200, raise DTR at enumeration, read raw bytes, stop if 0". That attempt was made tonight and returned 0 bytes over a 160-second window opened 16 seconds after the reboot.

**2.3 `§4.3`'s question is partly answered, in the opposite direction.** The plan wonders whether ABL/UEFI leave the controller unusable for XNU. But UEFI itself reads storage on this unit: the boot menu and the payload come from the FAT volume on `preload`, and the kernel only started after that volume was rewritten. The platform FDF (`Platforms/Huawei/dby_w09Pkg/dby_w09.fdf`) ships only `RamManagerDxe`, `SmbiosDxe`, `SmBiosTableDxe`, `AcpiTableDxe`, `AcpiPlatformDxe`, `UniXNU`, `UniXNUDxe`, `KeypadDeviceDxe`, `KeypadDxe` and `Sec` — no Shell and no separate FAT/Partition driver — so the block and file access is whatever the UniXNU/Mu stack provides, and it demonstrably works after ABL hands over. That weakens "ABL leaves an unusable link state" and points at XNU's own adopt path (clock/reset ownership, SMMU context, queue setup) rather than at the hardware or the handoff.

**2.4 Iteration cost is inverted.** Every change in `§4.1`, `§4.2`, `§5` and `§7` lives in the XNU kernel and therefore costs a full CI run (measured 42 minutes for a green run tonight, with several failures at 20–50 minutes) plus a 218 MB payload flash. A change in the UEFI firmware costs 22 seconds in WSL plus a 9 MB `boot` flash. Any diagnostic that can live in UEFI — reading the `userdata` tail, dumping the GPT, printing stage codes to the panel — should live there, not in the kernel.

## 3. One unresolved conflict in the plan

`§2.2` forbids writing `userdata`, but `§3.1` recommends `sheng-log=1`, and that writer's window **is** the last 8192 4 KiB blocks of `userdata` (`drivers/ShengUfs/NativeUfs.cpp:1275`, `:1471`). The payload flashed tonight already carries it (`payload-shenglog.img`, SHA-256 `fb23d5ca…571b3a`). That is a deliberate, bounded reservation rather than a root write, but the plan should say so instead of listing both as compatible.

## 4. Recommended order for this unit

1. **Panel first, no build.** `panic_screen = true` is set and the port already draws diagnostic rows there (`BootProgress.c`), so the cheapest discriminator is the text on the panel. It separates "panic before storage" from "storage stage failed" without a single flash.
2. **Move the readout into UEFI.** Build the same DEBUG image with an added DXE driver that, before `ExitBootServices`, reads the last 32 MiB of `userdata` through the block protocol, parses `struct boot_log_header` (`package/BootLog.c`: magic `SHLOG001`, `msg_first = 1`, `msg_blocks = 32`, `slot_first = 33`, `slot_blocks = 16`) and prints `magic`, `boot_id`, `state`, `rounds`, `write_errors`, `gpt_open`, `gpt_last` plus a few message bytes to the panel. This answers "did XNU's UFS ever open the window" without XNU changes, without CI, and in a 22-second build loop. The same driver can dump the live GPT, which settles the `[userdata]` window question (`first_lba = 0x29B600`, `last_lba = 0x1D455FF`, `lba_bytes = 4096` in `board.toml`).
3. **Only then touch the kernel.** Add panel-visible stage codes at the UFS probe, after `DME_GET`, after the first UTP command, at GPT open, at root-window open and at Data mount, so each CI run is informative rather than binary.
4. **Keep EDL as a fallback only**, and only after the loader/firehose handshake is proven on this model with a read that returns bytes.

## 5. What the plan should not be allowed to cause

* No `program`, `erase`, `patch` or `setbootablestoragedrive` in EDL.
* No change to the partition table, and no widening of the root window past `userdata`.
* No "disable several probes at once" round: the plan itself warns about this in `§7.1`, and it is the easiest mistake to make after a run of failures.
