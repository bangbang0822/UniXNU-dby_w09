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

**(b) Persistent boot log.** The writer exists in this tree: `drivers/ShengUfs/NativeUfs.cpp:1471` `native_ufs_log_open`, window = last 8192 4 KiB blocks of `userdata` (`kLogReserveBlocks` at `:1275`), with a 65536-block export region below it (`:1278`). Header layout is `struct boot_log_header` in `package/BootLog.c` (magic `SHLOG001`, `msg_first = 1`, `msg_blocks = 32`, `slot_first = 33`, `slot_blocks = 16`, plus `rounds`, `write_errors`, `state`, `gpt_open`, `gpt_last`).

Correction to an earlier reading in this report: the shipped `payload.img` **already carries** `sheng-log=1` and `sheng-log-replay=1` together with `dby-torch=1` (995 characters, 56 arguments, measured from `UNIXNU.TOM` inside the payload FAT). An earlier step in this session replaced `dby-torch=1` with a second `sheng-log=1` on the false premise that logging was off; that produced a duplicate token and no extra capability. The shipped payload is therefore already writing the log window when the UFS root opens, and `sheng-log-replay=1` would print the previous run's rows on the next boot — yet the CDC console produced 0 bytes, which again points at the console path rather than at the writer. **But the window only opens if the storage driver opens it**, which is exactly the failure under investigation, and reading it still requires a storage reader.

A read-only diagnostic payload has been prepared for the SHNGROOT question: `payload-ufsprobe10.img`, 218,103,808 bytes, SHA-256 `a5a185485c2dceae177d87d38ac124c16fd7786285131be42f16d79d6562a9bd`. It is byte-identical to `payload.img` except inside the 1389-byte boot configuration: `native-ufs-root=1` was replaced by `native-ufs-probe=10` (args 997 characters, still under the 1000-byte gate), and the FAT directory entry length was updated from 1389 to 1391. `dby-torch=1`, `sheng-log=1` and `sheng-log-replay=1` are untouched. The probe path reads controller state, READ CAPACITY, the live GPT and the first userdata block, then prints `manifestStatus`, magic words and the SMMU/controller snapshot through `panic()` (`drivers/ShengUfs/NativeUfs.cpp:2717-2810`). It issues no write.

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
| Userdata root image missing after clean restore | **leading explanation for the new regression; live block not yet read** | the owner-run toolkit used `clean, keep_unlock` and logged `清除数据成功` (`20261129.log:13,125-129`). The prior working state required a SHNGROOT image on userdata; the standard package artifact has no `userdata-root.img`. |

## 6.1 Root-cause update: clean restore likely erased the UniXNU root image

This is the strongest explanation found so far, and it explains why the board previously reached user space but stopped doing so after the official clean restore.

1. There is concrete earlier hardware evidence of a successful root path: `porting.toml:314` records UFS requests, `verified4K=356076`, `failures=0`, `published=2`, `root=1`, then `/sbin/launchd` accepted. The board status records OS/SystemOS and Data mounted and launchd reached (`README.md:220-231`).
2. Later, the owner-run MatePad toolkit selected `基础刷机 (模式: clean, keep_unlock)` (`MatePad11Toolkit_v3.3.4/logs/20261129.log:13`), reported `清除数据成功` (`:125-126`), and 43 partitions success / 0 failed (`:127-129`). This was the intervening state-changing operation.
3. UniXNU does not put the OS and SystemOS root windows in `boot` or `preload`. The core build guide says the separate userdata image holds the unchanged OS/SystemOS disk images behind a `SHNGROOT` manifest and outputs `userdata-root.img` (`UniXNU/docs/building.md:312-316`). The core guide defines the manifest at offset zero and the OS window from offset `0x100000` (`UniXNU/docs/guide/userdata.md:105-124`). The successful run artifact on this machine contains boot/payload images but no `userdata-root.img`; searches of the artifact, device repository and core checkout found no such image.
4. The current payload selects `native-ufs-root=1` (`board.toml:474`). `findRootLayout()` reads LUN 0's live GPT, locates the partition named `userdata`, then reads its first block expecting `SHNGROOT` (`drivers/ShengUfs/RootLayout.h:92-98,141-175,182-200`). If the first block is not a valid manifest, `manifestStatus` stays nonzero. `NativeUfs::startRoot()` explicitly refuses to publish root windows when that happens and logs `NativeUfs: no valid root manifest in userdata ...` (`drivers/ShengUfs/NativeUfs.cpp:2921-2944`). XNU then has no OS/SystemOS root device, which presents as “UFS/root did not mount” even if the UFS controller can read the GPT successfully.
5. The later recovery flashed boot, dtbo, super, vbmeta and other vendor images but did not flash a UniXNU `userdata-root.img`; the toolkit's clean step then cleared userdata. That makes it very likely the previous `SHNGROOT` manifest and its OS/SystemOS windows were erased. This is a stronger causal explanation than a newly broken UFS controller and matches the exact timing of the regression.

**Confidence:** high-probability, and it can be settled **without any flash**, because the panel already reports the stage. `NativeUfs::startRoot()` records `native_ufs_root_step` before each stage (1 before `hostBringUp`, 2 before `findRootLayout`, 3 before the manifest test; `NativeUfs.cpp:2924,2930,2938`), stores a short reason through `rootDiagnosticFailure()` (`:2025-2028`), and `package/BootProgress.c:285-290` prints both on panel row 2 whenever nothing has been published:

```text
UFS requests=... published=0 | probe=N match=N root=STEP <reason, 40 chars>
```

That single row decides between the candidate causes:

| panel row 2 | meaning | consequence |
| --- | --- | --- |
| `root=3 root manifest rejected` | the UFS host came up and the GPT parsed; the first userdata block is not a valid manifest | clean-restore erasure **confirmed** |
| `root=2 ...` (reason names GPT/entries/`no userdata partition`) | failure is in GPT parsing | investigate the partition table, not the root image |
| `root=1 ...` (reason names bring-up/`LUN 0 not ready`) | the transport never became usable | UFS adopt/SMMU/clock path is the fault |
| `probe=0 match=0`, no `root=` figure | the driver personality never matched | the fault is earlier than storage |

If row 2 is unreadable, the prepared `payload-ufsprobe10.img` gives the same answer with more detail: `native-ufs-root=1` became `native-ufs-probe=10`, so the probe reads controller state, READ CAPACITY, the live GPT and the first userdata block and prints `manifestStatus` plus the magic words through `panic()` (`NativeUfs.cpp:2717-2810`), issuing no write.

There is a policy conflict to resolve before remediation: this repository's README says never re-image userdata because it holds the root volume (`README.md:206-214`), while the upstream UniXNU installation guide's standard procedure is to build `userdata-root.img` and `fastboot flash userdata` (`UniXNU/docs/guide/userdata.md:92-101`). No userdata write has been performed by this investigation. Do not restore the root image there unless the owner explicitly approves that write and the repository's safety rule is reconciled.

This finding supersedes the old §6 table row saying “Full stock firmware restore incomplete — ruled out.” A clean restore can correctly restore all vendor images and still erase the separate UniXNU SHNGROOT root image.

---

## 6.2 Why another DBY-W09 package does not hit this: the root window lives on a different partition

The owner supplied a third-party package, `DBY_W09_UNIXNU_BETA1.zip` (99,417,939 bytes, 639 entries). It answers the "others did not hit this" question, and the answer is not a different kernel or different boot arguments.

**The image is not the difference.** Its `images/payload.img` is 218,103,808 bytes with SHA-256 `3189d99900620b85541bb20cf26ab0f7d5e4a34ca110b5dbe46dbbe6b254589e` (ours is `6b0cc6ca…a3a770ef`, so the two payloads are not byte-identical), but the boot configuration inside it is **identical to ours**: `EFI/UniXUN/UNIXNU.TOM`, 1389 bytes, SHA-256 prefix `f5c1e479`, 995 characters, 56 arguments, and it carries the same `native-ufs-root=1`, `offline-apfs-load=1`, `sheng-data-persist=2` and `sheng-data-reset=1`. It also ships the same `seed/data.dbr` size (1,073,280 bytes, `DBRDISK1`) and a `kernel.macho` of the same 126,947,328 bytes. So the third-party image expects a `SHNGROOT` root image exactly as ours does.

**The configuration difference is the partition the window points at.** Comparing the `[userdata]` tables of the two device repositories:

| | BETA1 (`device/board.toml`) | This repository (`board.toml`) |
| --- | --- | --- |
| `first_lba` | `4476928` | `2733568` (`0x29B600`) |
| `last_lba` | `17589247` | `30692863` (`0x1D455FF`) |
| partition it names | a dedicated **`UniXNU`** partition | the system **`userdata`** partition |

Their `docs/刷机步骤.md:9-15` states the target machine's own table: `sda40` is userdata (6.66 GiB), **`sda42` is `UniXNU`** — 53,687,091,200 bytes (50 GiB), `PARTUUID d01fb686-…`, LBA 4,478,464–17,585,663 — and `sda43` is Ubuntu (50 GiB). Their line 27 assigns `userdata-root.img` to `sda42`, and line 30 says the image size follows `board.toml`'s `[userdata]`, "so it must be built with the configuration that points at the UniXNU interval".

Their documentation also warns explicitly against the command that the core prints: `unixnu build userdata` ends by printing `fastboot flash userdata …`, and line 32 says **that line must not be copied on their machine because it targets `sda40`, the HarmonyOS data partition**; the image goes to `sda42` through 9008 or `dd` instead. Line 88 repeats it in the "never do this" table. Verification is line 64: read the first 8 bytes of the target and expect `SHNGROOT`.

**Consequence.** The third-party build keeps its root image in a partition that a vendor recovery never writes, so a stock restore cannot destroy it. This repository's window (`2733568`–`30692863`) is the system `userdata` partition, which is exactly what the owner's `clean` toolkit run cleared (`MatePad11Toolkit_v3.3.4/logs/20261129.log:13,125-129`). The same kernel, the same arguments and the same `SHNGROOT` requirement, but the root image sits inside the one partition that a factory restore wipes — that is why this tablet failed where the other did not.

Two options follow, and they are not equivalent:

* **Immediate recovery (owner-approved):** rebuild `userdata-root.img` against this board's `[userdata]` window and write it to `userdata`. This restores the port but keeps the fragility: every future stock restore or `clear data` erases the root image again.
* **Structural fix (not approved, not started):** move the window to a dedicated partition, as BETA1 does. This tablet's GPT has no `UniXNU` partition (`porting.toml:1345` lists every LUN 0 entry and none is named that), so it would require repartitioning, which is a destructive, separately-approved operation.

The rest of this document keeps the recovery path. The structural option is recorded so the fragility is not rediscovered after the next stock restore.

---

## 7. Remaining hypotheses after the clean-restore regression

**H1 — `userdata` no longer begins with a valid SHNGROOT v1 manifest (leading; unconfirmed by live read).** Verify with the read-only `native-ufs-probe=10` path above. Do not begin with controller cold-init.

**H2 — the live GPT/root-window geometry changed.** The old backup record says `[userdata] first_lba = 0x29B600`, `last_lba = 0x1D455FF`, `lba_bytes = 4096` (`board.toml:63-66`), but `NativeUfs` parses the live GPT dynamically (`RootLayout.h:92-98,113-175`). Compare the read-only probe's live GPT and the root image manifest's bounds; do not change the GPT.

**H3 — UFS transport/adopt or SMMU failure (still possible, but only after H1/H2).** If the probe can read GPT and the first userdata block and sees a valid manifest, follow `docs/porting/ufs.md:64-78,143-153`: record HCS/HCE, DME link attributes, GCC gates, stream IDs, and first UTP completion.

**H4 — a failure after root publication.** Only if the read-only probe shows a valid SHNGROOT manifest and two windows, inspect the panel for VerifiedRoot, AppleKeyStoreState (`sheng-aks=1`), RamBlock/Data mount errors, or another early panic. The seed UUID itself matches the kernel and seed metadata; do not re-open that withdrawn hypothesis without new evidence.

---

## 8. What the reviewer's help is wanted for

1. Given the toolkit's `clean` mode explicitly cleared userdata and `startRoot()` requires a SHNGROOT manifest at its first block, is the likely failure sequence correct: clean restore removes the old manifest/root windows; UFS can still read GPT and the first block; `manifestStatus != 0` prevents OS/SystemOS publication; XNU then waits for a root device?
2. Does the existing read-only `native-ufs-probe=10` branch (`NativeUfs.cpp:2717-2810`) provide enough on-screen data to confirm or falsify that explanation without writing userdata?
3. The repository README says never re-image userdata, while upstream's standard installation guide instructs flashing a generated `userdata-root.img`; what is the safe, board-policy-compliant way to restore the SHNGROOT OS/SystemOS windows after an approved clean wipe?
4. Only if the live first block has valid SHNGROOT magic and the manifest is valid: which HCS/HCE/DME/GCC/SMMU values best discriminate ShengUfs adopt failure from a stream/window mismatch on SM8250?
5. Is there a reliable EDL/firehose read-only sequence for this Huawei SM8250 unit? The toolkit's 4.2 loader transferred but returned Sahara status 40/reset; custom `<read>` wrote 53 bytes and received 0 bytes.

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
