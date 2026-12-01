# PD PHY ownership on DBY-W09: what peripheral 0x17 is, 2026-11-30

Written against commit `38fcdfd` (`docs(repo): record workflow area ownership`). This document records
two independent subjects that were measured in the same session and must not be mixed: the identity of
the PM8150B PD PHY block that `DbyBattery` has so far declined to name, and the fact that the pre-flash
regression baseline no longer describes the tree. It changes no code, no baseline and no boot argument.

## Summary

- The SPMI census printed by `DbyBattery` on this tablet maps USID-2 peripheral `0x17` to APID 37 with
  write-EE `0x00`, i.e. the block exists on this PMIC and this execution environment is allowed to
  address it. It sits directly next to `0x15` (the Type-C block the driver already reads) and `0x16`
  (MISC). Device capture, 2026-11-30.
- Two sources name `0x17` as the PD PHY, and neither is a guess: the tablet's own vendor overlays
  declare `qcom,usb-pdphy@1700 { compatible = "qcom,qpnp-pdphy"; reg = <0x1700 0x100>; }` with the eight
  upstream PD-PHY interrupt names, and Qualcomm's upstream `pm8150b.dtsi` gives the pm8150b Type-C node
  `reg = <0x1500>, <0x1700>`.
- The two bindings are **structurally different**: on this tablet the Type-C node `qcom,typec@1500` has a
  single `reg = <0x1500 0x100>` and the PD PHY is a separate node using the older Qualcomm ABI
  `qcom,qpnp-pdphy`, whereas mainline puts both windows on one `qcom,pmic-typec` node
  (`reg = <0x1500>, <0x1700>`) driven by `qcom_pmic_typec.c`. That difference is why the register offsets
  could not simply be borrowed — so the vendor driver was located: `drivers/usb/pd/qpnp-pdphy.c` defines the
  same twelve offsets from `0x1700` as mainline does, one for one. What differs is where the base comes from
  and which driver engine owns it, not the register window.
- The vendor node also carries the tablet's default sink capability table,
  `qcom,default-sink-caps = <0x1388 0x7d0 0x2328 0x5dc>`: 5000 mV / 2000 mA and 9000 mV / 1500 mA. That
  is a declaration, not a runtime contract. **Superseded in part**: one `Source_Capabilities` has since
  been received on this device and decoded (section K, 2026-12-01) — a two-object table, 5 V / 3.0 A and
  9 V / 2.22 A from an Apple 20 W adapter — while no `RDO`, `Accept` or `PS_RDY` has been observed,
  because the read-only image that received it sends no `Request`.
- What is measured on the device is the block's *existence, this EE's write permission and three of its
  bytes*: `msgcfg`, `txctl` and `enctl` were read on 2026-11-30 and answered `0x01`, `0x00` and `0x00`
  (see the last section), so the block is a configured PD 2.0 sink that was never enabled. No PD policy
  exists in this image. The plan gains an owner and a readable block; it does not gain a contract.
- The 7 pre-flash gate FAILs of run `46312249201` are explained one by one below. None of them is an
  artifact regression; the baseline files date from the 2026-11-08/09 accepted boot. No baseline was
  re-recorded, because re-recording needs a boot that reaches the desktop.

## What was measured on the device

Capture: `C:\Users\BangBang\Desktop\dby-w09-tools\boot-com3-060153.log`, 3,967,517 B, 66,584 lines,
COM3 at 115200 with DTR and RTS asserted, opened by the banner `QCOM XNU USB CDC ACM v1`. The file lives
outside the repository; every row quoted here is copied verbatim from it.

Payload identity: `payload.img` 218,103,808 B, sha256
`dee18f759c7ba0a2213180bb6ace1fa1d145225dc16bd259aff2feaaa24a52f0` (recomputed and cross-checked against
`payload.json` in `C:\Users\BangBang\Desktop\dby-w09-tools\wsl-payload-verify.log:18-19`), kernel
`bf04fa9c0da1c4e2fe5dfd73196ac8f06d9ccac0541903079a3ed1142305145a`, 54 kernel arguments. The image booted
on hardware and reached the iPadOS desktop.

The three rows the identity argument rests on (`boot-com3-060153.log:180`, `:181`, `:285`):

```
DbyBattery: arb=50010000 slots=512 usid2=67 ee0-owned=28 irq-owner=63 fg[wee=0 iq=1] chgr=30 dcdc=31 usb=33 pdet=32 info=48 usbwe=0 misc=36 miscwe=0
DbyBattery: usid2map=0x01:206/ee=0x04,...,0x15:35/ee=0x00,0x16:36/ee=0x00,0x17:37/ee=0x00,0x18:38/ee=0x00,...
DbyBattery: published soc=100 mv=4344 ma=22 plug=1 on=1 en=0 sus=0 st=7
```

Read narrowly, those rows say: the arbiter window at `0x50010000` holds 512 slots, 67 of them belong to
USID 2, 28 are owned by this EE, and the selected peripheral map contains `0x15:35`, `0x16:36`,
`0x17:37` — three consecutive SPMI peripherals with consecutive APIDs, all with write-EE `0x00`.

Why `0x17` and the register base `0x1700` are the same address, stated as arithmetic rather than as
belief: `package/DbyBattery.cpp:204` fixes `kPmicUsid = 2`, and the file's PPID constants are
`(kPmicUsid << 8) | peripheral` — `:213 kPpidMisc = 0x216`, `:218 kPpidTypec = 0x215`. The low byte is
the SPMI peripheral and the high byte is the USID, so peripheral `0x17` is addressed as `0x1700` and the
census line and the device-tree node are talking about the same block without an extra hypothesis. At
`38fcdfd` the file defines no constant for `0x17` and issues no transaction against it.

Boundary on this capture, because it is easy to over-read: the census is a table walk over the arbiter's
own window and issues no SPMI transaction (`package/DbyBattery.cpp:1716` says so and `:1660-1675` is the
walk), but the boot itself ran the write tier — `DbyBattery: tier=2 writes=1` at `:182`. So this capture
is evidence that the census is read-only; it is not evidence that the PMIC was never written during that
boot, and a future PD probe should run at `dby-battery=1`.

The same capture also settles two statements that were carried as open:

- The CDC console was still carrying kernel rows long after userspace started: the file continues to
  `[ 1238.500987]: DbyBattery: #630 ...` (`:1541`) and ends on storage retries. That contradicts the
  2026-11-30 handoff's "the gadget is a boot-phase-only channel" (§6.1 of
  `docs/reviews/2026-11-30-handoff.md`), which was written from an earlier boot. Recorded as measured,
  not generalised: whether it survives to the desktop again is a per-boot observation.
- Userspace stops early on purpose. `launchd` started — the capture carries
  `com.apple.xpc.launchd|... boot-args = ...` at `:1771`, whose line holds `dby-battery=2`,
  `sheng-log=1`, `sheng-log-replay=1` and no `sheng-data-persist=` or `sheng-data-reset=` — and then the
  Data volume refuses writes: `disk1: device is not ready.` / `executeRequest: request failed to start!`
  at `:450-451`, `:1772-1778` and the tail. This configuration deliberately removed
  `sheng-data-persist=2`, so Data has only the read-only seed (`PersistOverlay` Kept, state 7). That is
  the price of the userdata write boundary, not a regression. There is no panic in the file: 19 lines
  match `panic`, of which 2 are `debug_log_init: Error!! gPanicBase is still not initialized`, 16 are
  `panic-on-crash disabled via boot-arg`, and 1 is the `launchd` boot-args row that carries
  `panic_on_crash_disabled=1`.

## Upstream evidence

### The tablet's own device tree (read this round, not upstream)

The owner's stock restore left the vendor `dtbo.img` on this host. Canonical copy:
`C:\Users\BangBang\Desktop\UniXNU-dby_w09-full-stock-restore\images\dtbo.img`, 25,165,824 B, sha256
`ca515681ea8ecfc1d3ea48dfad8980b21afa351b7c9ec8e2939b28b363a185f0`. Two byte-identical redundant copies
exist and are listed only so a future reader does not think a second image was found:
`C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438\stock-boot\dtbo.img` and
`C:\Users\BangBang\Downloads\dbyw09_harmonyos2\images\dtbo.img` (same size, same sha256). The DTBO header
(big-endian, as the Android format specifies) reads magic `0xd7b7ab1e`, `total_size` 2,788,251,
`entry_count` 9, `page_size` 4096; every entry begins with a valid FDT magic `0xd00dfeed` and sizes
309,509-309,853 B.

Decoding the structure block of that binary (read-only; these are the bytes Huawei's ABL applies on the
stock device) gives the nodes below. The full walk was done on overlay 0 (offset 320) and overlay 4
(offset 1,239,380); each of the nine blobs was also read on its own to confirm it carries the
`qcom,usb-pdphy@1700`, `qcom,qpnp-pdphy`, `typec@1500` and `qcom,default-sink-caps` strings. Under
fragment `qcom,pm8150b@2`:

```
qcom,usb-pdphy@1700
  compatible        = "qcom,qpnp-pdphy"
  reg               = <0x1700 0x100>
  interrupts        = <2 0x17 0x00 1>,<2 0x17 0x01 1>,<2 0x17 0x02 1>,<2 0x17 0x03 1>,
                      <2 0x17 0x04 1>,<2 0x17 0x05 1>,<2 0x17 0x06 1>,<2 0x17 0x07 1>
  interrupt-names   = sig-tx, sig-rx, msg-tx, msg-rx, msg-tx-failed,
                      msg-tx-discarded, msg-rx-discarded, fr-swap
  qcom,default-sink-caps = <0x1388 0x07d0 0x2328 0x05dc>
  vdd-pdphy-supply  = <0xffffffff>   (PHANDLE_NONE)
  vbus-supply       = <0x08>  vconn-supply = <0x09>

qcom,qpnp-smb5/qcom,typec@1500
  reg               = <0x1500 0x100>
  interrupts        = <2 0x15 0x00 1>,<2 0x15 0x01 3>,... <2 0x15 0x07 1>
  interrupt-names   = typec-or-rid-detect-change, typec-vpd-detect, typec-cc-state-change,
                      typec-vconn-oc, typec-vbus-change, typec-attach-detach,
                      typec-legacy-cable-detect, typec-try-snk-src-detect
```

Decoded, `qcom,default-sink-caps` is the tablet's own default sink table: 5000 mV / 2000 mA and
9000 mV / 1500 mA. It supersedes the third-party status of this number: until this read, "stock sink PDOs
5 V/2 A and 9 V/1.5 A" was only a same-tablet Linux board record (`docs/pd-upstream-development-2026-11-28.md`,
P0, citing `youzjuzi/dby-w09-kernel`'s `dts/provenance.md`). Now it is declared by the tablet's own device
tree, so the 13.5 W ceiling on that table has an in-device DT basis. It is still only a declaration: the
DT says what the PMIC would advertise if a policy ran, and no policy runs in this image.

### The two device trees are structurally different, and that limits what may be reused

This is the part of the evidence that decides the next step, so it is stated plainly. On this tablet:

- `qcom,typec@1500` has **one** `reg` entry, `<0x1500 0x100>`, and lives under `qcom,qpnp-smb5`;
- the PD PHY is a **separate** node `qcom,usb-pdphy@1700`, compatible `"qcom,qpnp-pdphy"`,
  `reg = <0x1700 0x100>`, with its own eight interrupts on peripheral `0x17`/offsets `0x00..0x07`;
- the Type-C node's eight interrupts are on peripheral `0x15`/offsets `0x00..0x07`.

Mainline (`pm8150b.dtsi` + `qcom_pmic_typec.c`) instead puts the Type-C port in one node whose `reg` lists
**both** windows, `<0x1500>, <0x1700>`, and hands the second base to `qcom_pmic_typec_pdphy_probe()`; its
`qcom_pmic_typec_pdphy.c` then addresses `MSG_CONFIG 0x40`, `TX_SIZE 0x42`, `TX_CONTROL 0x44`,
`EN_CONTROL 0x46`, `RX_SIZE 0x48`, `RX_STATUS 0x4A`, `RX_ACK 0x4B`, `BIST 0x4E`, `TX_BUFFER_HDR 0x60`,
`RX_BUFFER 0x80` from that base.

`qcom,qpnp-pdphy` is the *older* Qualcomm USB-PD ABI, not mainline's tcpm binding, and its property set
(`qcom,default-sink-caps`, `vbus-supply`, `vconn-supply`) is not the mainline one either. That structural
difference was the reason the offsets above could not be assumed to apply here, so the vendor driver was
then located and read.

**Vendor register definition, obtained.** The binding `qcom,qpnp-pdphy` is implemented by
`drivers/usb/pd/qpnp-pdphy.c` (`CONFIG_QPNP_USB_PDPHY`, `obj-$(CONFIG_QPNP_USB_PDPHY) += qpnp-pdphy.o`),
readable at
[git.codelinaro.org/clo/la/kernel/msm-4.19 LA.UM.9.12.c25](https://git.codelinaro.org/clo/la/kernel/msm-4.19/-/raw/LA.UM.9.12.c25/drivers/usb/pd/qpnp-pdphy.c);
the same file is byte-identical on LA.UM.8.12.c25, LA.UM.9.15.c25, LA.UM.10.2.1.c25 and LA.UM.11.2.1.c26
(sha256 prefix `a439a4f5c8ba`). It defines, from the same `0x1700` base, `MSG_CONFIG 0x40`, `TX_SIZE 0x42`,
`TX_CONTROL 0x44`, `EN_CONTROL 0x46`, `RX_SIZE 0x48`, `RX_STATUS 0x4A`, `RX_ACKNOWLEDGE 0x4B`,
`FRAME_FILTER 0x4C`, `BIST_MODE 0x4E`, `TX_BUFFER_HDR 0x60/0x62`, `RX_BUFFER 0x80` — **the same twelve
offsets as mainline, one for one.** What differs between the two bindings is where the base comes from
(here the node's own `reg`, upstream the second `reg` of `typec@1500`) and which driver structures the
engine (here `usbpd_create()`, upstream tcpm); the register window is the same block either way.

Two consequences follow for a probe, and both are narrower than "must wait for a definition":

- The offsets are usable with a citation. What remains unproven is narrower: that this unit's firmware
  drove the block at all, and whether any byte of it behaves as read-to-clear.
- The vendor driver's `pdphy_probe` performs **no register I/O whatsoever** — it allocates, takes the
  parent regmap, reads `reg`, gets `vdd-pdphy`, requests seven interrupts by name (`fr-swap` is not
  requested) and calls `usbpd_create()`. There is therefore no identity register to imitate; the first
  access happens in `pd_phy_open` on attach. The only "clear" in this block is the **write** of
  `RX_ACKNOWLEDGE 0x4B = 0`, which hands the receive buffer back to the hardware; whether a *read* of
  `0x4B` also drops the pending-message token is not proven by the source. `0x48`/`0x4A` only carry
  meaning inside the message interrupts, and `0x60/0x62/0x80` are the FIFO window, whose reads can move a
  pointer. A read-only probe should therefore stay on `0x40`, `0x44` and `0x46` — the bytes whose reads
  the drivers themselves perform or whose value is stable configuration — and leave the rest alone.

Nothing in this image binds either binding: `dts/dby_w09.dts` is the board's own hand-written tree and
carries no pm8150b Type-C or PD-PHY node, so the ADT handed to XNU says nothing about these blocks at
all. A future component should follow the vendor node, not the upstream compatible, and must not assume
an interrupt exists until one is attached.

Nothing in this image binds either binding: `dts/dby_w09.dts` is the board's own hand-written tree and
carries no pm8150b Type-C or PD-PHY node, so the ADT handed to XNU says nothing about these blocks at
all. A future component should follow the vendor node, not the upstream compatible, and must not assume
an interrupt exists until one is attached.

### Qualcomm's upstream pm8150b definition

Public GPL sources, each retrievable from the path shown after `torvalds/linux.git/plain/`:

- `arch/arm64/boot/dts/qcom/pm8150b.dtsi` —
  `pm8150b_typec: typec@1500 { compatible = "qcom,pm8150b-typec"; reg = <0x1500>, <0x1700>; ... }`,
  with eight interrupts `<0x2 0x17 0x00..0x07>` named `sig-tx`, `sig-rx`, `msg-tx`, `msg-rx`,
  `msg-tx-failed`, `msg-tx-discarded`, `msg-rx-discarded`, `fr-swap`.
- `Documentation/devicetree/bindings/usb/qcom,pmic-typec.yaml` — `reg` is "Type-C port and pdphy SPMI
  register base offsets"; the pm8150b branch requires `reg maxItems: 2` and `vdd-pdphy-supply`.
- `drivers/usb/typec/tcpm/qcom/qcom_pmic_typec.c` — reads the second `reg` entry and calls
  `qcom_pmic_typec_pdphy_probe(...)`; the pm8150b `.pdphy_res` names the pdphy resource, while the pmi632
  entry carries `/* PD PHY not present */` as the counter-example.
- `drivers/usb/typec/tcpm/qcom/qcom_pmic_typec_pdphy.c` — the register window this base opens:
  `MSG_CONFIG 0x40`, `TX_SIZE 0x42`, `TX_CONTROL 0x44`, `EN_CONTROL 0x46`, `RX_SIZE 0x48`,
  `RX_STATUS 0x4A`, `RX_ACK 0x4B`, `BIST 0x4E`, `TX_BUFFER_HDR 0x60`, `RX_BUFFER 0x80`.

URLs: `https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/arch/arm64/boot/dts/qcom/pm8150b.dtsi`,
`.../Documentation/devicetree/bindings/usb/qcom,pmic-typec.yaml`,
`.../drivers/usb/typec/tcpm/qcom/qcom_pmic_typec.c`,
`.../drivers/usb/typec/tcpm/qcom/qcom_pmic_typec_pdphy.c`.

The two sources agree on the fact this round needed — the PD PHY is the SPMI window at `0x1700` whose
eight interrupts are exactly `sig-tx ... fr-swap`, addressed by peripheral `0x17` in both trees. They
differ on the compatible (`qcom,qpnp-pdphy` vs `qcom,pm8150b-typec`), on the node grouping (two nodes vs
one node with two `reg` entries), and on which peripheral carries the Type-C interrupts.

## What is still not evidence

1. **A definition is not a measurement — but three bytes since were.** Every word above about `0x1700`
   describes what Qualcomm's and Huawei's device trees say the block is; on 2026-11-30 three of its bytes
   were also read on this tablet (`msgcfg`, `txctl`, `enctl`), which is recorded in the last section. The
   gaps that remain are exactly three and no wider: (i) only those three offsets have been read, and
   nothing about the message path (`0x48`/`0x4A`/`0x4B`) or the FIFO window is measured; (ii) this host
   holds the tablet's device tree only as the DTBO binary — no DT *source*, and the decompiled tree was
   not kept; (iii) the image's own ADT (`dts/dby_w09.dts`) contains no pm8150b Type-C or PD-PHY node, so
   the kernel is told nothing about the block.
2. **The register map is now known, and it agrees with mainline.** The vendor binding `qcom,qpnp-pdphy`
   is implemented by `drivers/usb/pd/qpnp-pdphy.c`, whose twelve offsets from `0x1700` are identical to
   mainline's `qcom_pmic_typec_pdphy.c` (see the structural section above). The census proves the
   peripheral is present, mapped and writable by this EE. What is still unproven is that this unit's
   firmware ever drove the block, and whether any byte of it is read-to-clear.
3. **There is no vendor device-tree source, only the binaries.** The overlays were read from the binary and
   are not part of this repository; the base DTB they apply to (the stock kona DTB, 541,809 B) is not
   tracked here either. Anyone re-deriving this must start from the canonical path and sha256 above.
4. **Sink capability is a default table, not an observed contract.** `qcom,default-sink-caps` is what the
   PMIC would advertise if a policy ran. No Source_Capabilities, Request, Accept, PS_RDY or VBUS reading
   has been captured on this device, and the running image has no PD policy engine at all.
5. **The census capture is not a write-free boot** (`tier=2 writes=1`, see above), so it cannot be cited
   as evidence about a PMIC that was never written.
6. **`irq-owner=63` is unexplained.** The census prints an interrupt owner of 63, and no PMIC interrupt
   is attached on this board (`native_battery_stats[9] = 0` in earlier rounds). This document does not
   interpret that number; it is recorded so that the next reader does not mistake a census field for an
   attached IRQ.

## Consequences for the PD plan

What changes: P0 of `docs/pd-upstream-development-2026-11-28.md` ("identify the PD owner") is answered at
the device-tree level. The owner is the `0x1700` SPMI window of the PM8150B at USID 2, it is the same
block that carries the Type-C state machine, this EE may write it, and the tablet's own default sink
table is 5 V/2 A plus 9 V/1.5 A. That table caps a defensible fixed-PD request at 13.5 W; the owner's
22.5 W ceiling stays a ceiling, not a target, and the 5 V fallback stays the first checkpoint.

What does not change, and is the reason this round stops where it does:

- Three of the block's bytes have since been read (`msgcfg=0x01`, `txctl=0x00`, `enctl=0x00`, all
  answering), so the offsets are confirmed by a measurement rather than only by a citation. What the read
  does not buy is a contract: the block is a configured PD 2.0 sink that has never been enabled, no
  Source_Capabilities/RDO/Accept/PS_RDY has been observed, and enabling it is a write this record is only
  now authorized to make. `0x48`/`0x4A` (meaningful only inside the message interrupts), `0x4B` (the token
  the driver clears by writing zero, with no proof a read leaves it alone) and the FIFO window
  `0x60`/`0x62`/`0x80` (reads can move a pointer) stay unread, because reading an unknown offset in a
  block like this can consume state instead of observing it.
- Success for that probe is every byte answering with `why=ok`, and `msgcfg` reporting a spec revision and
  role rather than an all-ones or all-zeros default; a `why` other than ok means this EE's ownership differs
  from the vendor's and the plan stops there. The probe prints the failure reason per byte and never a zero
  for an unanswered read.
- Reading those registers will still not negotiate anything. A contract needs a TCPM/PD policy that does
  not exist in this image; `DbyBattery`'s ICL ladder remains an APSD/AICL current limit and is not a PD
  request. The five prohibitions recorded in the power area (no PMIC configuration write, no charger
  configuration, no bark/bite, no invented logging, no invented capacity) are untouched.
- Port type already has a second source inside the same tree: the vendor node's Type-C interrupt names
  and `qcom,default-sink-caps`. What is still missing is a live reading of the port's role and the
  attached source's capabilities, which is a measurement, not a document.

## Gate baseline drift

Run `46312249201` (checked out `38fcdfd1670aef43eaae76aee63d50638c19a86e`, `runlog-46312249201.txt:98`,
`:129`) built every target successfully and then the pre-flash gate printed `checks=93 pass=86 fail=7`
(`runlog-46312249201.txt:2491`), with these seven rows at `:2484-2490`:

| FAIL row | Attribution |
| --- | --- |
| `标记串 触摸面板厂商路径 'Novatek' x0` | stale baseline marker. The payload that did reach the desktop on 2026-11-29 (`6b0cc6ca…`, the `payload.img` in this tree, 218,103,808 B) contains `Novatek` 0 times, `DbyTouch` 106 times and `NVT` 5 times — the vendor literal was renamed and the marker at `scripts/check-regression.py:189` was not. |
| `将刷镜像含 触摸面板厂商路径 'Novatek' x0` | the same marker read from `payload.img` instead of the kernel; same cause. |
| `对照已验收基线没有丢参数 sheng-data-persist=2` | the one owner-approved exception: this round is SHLOG-only and the argument was removed on purpose (`2a70f8d`). |
| `payload 输入 trust_cache_sha256 与基线一致` | per-run input. The owner trust key and the addon CDHash are generated each run; baseline pins `400d5667…` (`scripts/regression-baseline.json:67`), this run produced `0f16008c…`. |
| `payload 输入 gpu_addon_sha256 与基线一致` | same; baseline `a267725c…` (`:68`) vs run `d69b8e98…`. |
| `payload 输入 data_ramdisk_sha256 与基线一致` | same; baseline `423d4000…` (`:69`) vs run `3071d9c3…` (a new Data seed). |
| `ADT 与已验收启动只差 /chosen random-seed 长度 15020 != 14736` | three differences, all explained: `/chosen/random-seed` 64 B -> 256 B (`+192`; core `scripts/unixnu/devicetree.py:308-309` writes `os.urandom(256)` and its comment records that xnu-12377 panics with fewer), the `/product/camera` node (`+92`; `board.toml:957` `[adt.product.camera.u32] flash = 1`, which the 2026-11-08 accepted boot obviously cannot contain), and `/chosen/unique-chip-id`, whose value is a build input (a CI secret) and whose length does not change. `+284 = +192 + 92`, no other difference. |

The baseline is dated: `scripts/regression-baseline.json:72` says the accepted boot is 2026-11-08
(`ord203`) with the three carriers re-recorded on 2026-11-09 for run 42504049040, and
`scripts/regression-baseline-adt.adt` is 14,736 B. The last commit that touched either file is `590e72d`
(2026-11-26). So the gate is currently comparing a 2026-11-30 tree against a 2026-11-08 boot, and none of
the seven rows is an artifact regression.

No baseline was re-recorded and `scripts/check-regression.py` was not edited. Re-recording means pinning a
boot that works — the last one is the 2026-11-29 payload, which is not this configuration — so the honest
state is "gate red for known, dated reasons", not a green gate obtained by moving the reference. Until a
boot from the current configuration reaches the desktop, every future gate run must be read against the
table above rather than against its exit code.

Two corrections to that table from the later run `46320451278` (`461ad37`), both narrowing rather than
widening it: the capital-N `Novatek` literal is genuinely absent while lowercase `novatek` appears once,
inside the touch controller's device-tree `compatible` string next to `spi` and `huawei,thp` — so the marker
did not merely move, it changed case with the binding rename — and in that run the `/chosen/unique-chip-id`
and `/product/camera` rows did not fail at all, leaving only the `random-seed` length as the ADT difference.
The gate therefore is not even deterministic across runs about which of the explained differences it prints.

## Reproducibility boundary: the payload's embedded kernel

The kernel the payload actually boots is not the `kernel.macho` the run publishes, and this is by design
rather than corruption. In run `46320451278` the artifact's `kernel.macho` is
`14e08bb2ce63b0ed6d49f716f4b5851f90c735fbe72fec365ca71d0c8db83dec`, while `EFI/UNIXNU/Payloads/kernel.macho`
inside `payload.img` is `4dca7e03d79bd61c051a36e4a37b0fbb8b2ff2776e184293075baa525d625317`. Both are
126,947,328 B and differ in 2,454 bytes across 309 runs, every one of them inside `__TEXT_EXEC`;
`__DATA_CONST`, the `__PRELINK_*` sections, `__LINKEDIT` and the tail are byte-identical.

`scripts/patch-xnu-entry-probe.py --panic-screen --no-reset` is what changes those bytes: it rewrites two
4-byte branches — in `_panic` (`0xc080f88`) and `_panic_trap_to_debugger` (`0xb899500`) — to jump into a
0xac7-byte routine placed in a `__TEXT_EXEC` cave at `0xc119270`, which paints a format string into the
framebuffer and stops. It does not alter kernel logic.

Re-running that patch here does **not** reproduce the embedded bytes: with the same script (md5
`a016c6f3…`), the same `xnu-panic-screen.c` (md5 `524d0863…`), the same arguments recorded in the build log
and the same input kernel, this host's clang 18.1.3 produced `e59e044db06830b1a48f37dd6082650377167680a500ebe98c4d2e0ee782277c`.
The residual is 2,312 bytes across 250 runs, and it too lies entirely inside that 0xac7-byte block; outside
it the two kernels are byte-identical, and the cave base, all four branch sites and the stage-1/stage-2
colour writes match. Two consecutive local runs agree with each other, so the local result is deterministic:
the difference is code generation by two different clang versions, not a different input, argument or
random seed.

The boundary to record is therefore narrower than "the payload is not reproducible" and wider than nothing:
**the board's source, arguments and payload layout are reproducible; the embedded kernel's bytes are not,
because a C translation unit is compiled at payload-build time by whatever clang the host has.** Any future
check that compares payload kernels across machines must expect this and compare the patched routine's
semantics, not its bytes.

## What this round did not do

Nothing was flashed from this evidence: the read-only `pdphy` probe landed in `461ad37` and its payload
exists (`9960c342c6c2068d885820bb36fec3af7887dbfd21689ae17311ad6aaf0bec6c`), but flashing it requires the
tablet in fastboot and this host cannot move it there without a manual key combination. The block's
behaviour — whether `msgcfg`/`txctl`/`enctl` answer at all — is still unmeasured, and no PD contract was
negotiated, requested or claimed.

## What the vendor DT adds

The section above quoted two nodes out of the owner's `dtbo.img`
(`C:\Users\BangBang\Desktop\UniXNU-dby_w09-full-stock-restore\images\dtbo.img`, 25,165,824 B, sha256
`ca515681ea8ecfc1d3ea48dfad8980b21afa351b7c9ec8e2939b28b363a185f0`). Reading the rest of that same
file answers questions that were still open, and none of it needed the tablet: these are the bytes
Huawei's ABL applies on the stock device, the container is Android DTBO v2 (magic `0xd7b7ab1e`) with
9 entries, and every entry is a legal FDT (magic `0xd00dfeed`).

### The nine entries are nine hardware versions of one model

They are not nine copies of one tree: their `board-id`s span `0x2008` to `0x206e`, their `board_name`s
run `DBY_W09_VA` through `DBY_W09_VH`, and each entry carries its own `hardware_version`. A merge has to
treat them as variants of this tablet, not as redundancy.

What does *not* vary is the charge path. The raw block of each of the three PD nodes —
`qcom,usb-pdphy@1700`, `qcom,typec@1500` and `qcom,qpnp-smb5` — hashes to the same sha256 in all nine
entries. The PD and charger configuration is therefore independent of the board variant, and no future
reader has to condition a PD decision on `board-id`.

### `qcom,usb-pdphy@1700`: all nine properties

| Property | Value in the DTBO | What it is |
| --- | --- | --- |
| `compatible` | `"qcom,qpnp-pdphy"` | the older Qualcomm USB-PD ABI, not mainline tcpm |
| `reg` | `<0x1700 0x100>` | the 0x100-byte window on USID-2 peripheral `0x17` |
| `interrupts` | `<2 0x17 0x00..0x07 1>` | eight entries, one per PD-PHY interrupt |
| `interrupt-names` | `sig-tx`, `sig-rx`, `msg-tx`, `msg-rx`, `msg-tx-failed`, `msg-tx-discarded`, `msg-rx-discarded`, `fr-swap` | the eight names above, in order |
| `qcom,default-sink-caps` | `<0x1388 0x7d0 0x2328 0x5dc>` | 5000 mV / 2000 mA and 9000 mV / 1500 mA |
| `vbus-supply` | `qcom,smb5-vbus` (`<0x08>`) | the SMB5 boost vote |
| `vconn-supply` | `qcom,smb5-vconn` (`<0x09>`) | the SMB5 VCONN switch |
| `vdd-pdphy-supply` | external label `pm8150_l2`, i.e. the base DTB's `rpmh-regulator-ldoa2` / `regulator-pm8150-l2` (`qcom,resource-name = "ldoa2"`, 3.072 V) - **PM8150 LDOA2, not a PM8150L part**: this row said "PM8150L LDO2" until 2026-12-01, and the letter after `ldo` names the PMIC (see H5); the overlay's own slot is `PHANDLE_NONE` (`0xffffffff`) | a reference that lives outside the overlay and is backfilled when it is applied |
| `phandle` | `<0x19>` | the node's own handle |

Two rows of that table decide the ceiling, and the first is an absence:

- There is **no `qcom,default-src-caps`**. The node declares a sink table and nothing else, so this is a
  sink-only design: the PHY is not meant to present source capabilities at all.
- The sink table holds exactly two PDOs, 5 V / 2 A and 9 V / 1.5 A. There is **no PPS APDO and no
  12 V, 15 V or 20 V fixed PDO**, so 13.5 W is everything the tablet's own tree can defend as a
  fixed-PD contract, and a request above it has no in-device DT basis.

### The charger node's own numbers (`qcom,qpnp-smb5`)

| Property | Value | Reading |
| --- | --- | --- |
| `qcom,thermal-mitigation` | 10 steps, `0x5140c8` down to `0x7a120` | 5.325, 4.5, 4, 3.5, 3, 2.5, 2, 1.5, 1, 0.5 A |
| `qcom,chg-term-current-ma` | `-178` | termination current, with the gauge's sign convention |
| `qcom,charger-temp-max` | `0x320` | 80.0 °C |
| `qcom,smb-temp-max` | `0x320` | 80.0 °C |
| `qcom,sec-charger-config` | `1` | a secondary charger is present: SMB1390 |
| `qcom,auto-recharge-soc` | `0x62` | 98 % |
| `qcom,otg-cl-ua` | `0x16e360` | 1.5 A of OTG current limit |
| `qcom,wd-bark-time-secs` | `0x10` | 16 s watchdog bark |
| `qcom,sw-jeita-enable`, `qcom,fcc-stepping-enable`, `qcom,suspend-input-on-debug-batt` | bool | all three present |
| `usb-thd-bc-12` | bool | present once in each of the nine entries |

`usb-thd-bc-12` is the row that mattered most. Until this read it rested on a vendor source comment;
it is now a property of this unit's own device tree, so the fact that APSD classification is disabled
on this tablet is a board fact rather than an upstream inference.

The absent properties are as load-bearing as the present ones, because a reader who assumes them
would calibrate against registers this charger does not have: there is **no `qcom,usb-icl-ua`, no
`qcom,fcc-max-ua`, no `qcom,fv-max-uv`, no `qcom,step-charging-enable`, no `qcom,hvdcp-*`, no
`qcom,float-option` and no `qcom,weak-charger`**. Input current, fast-charge current and float voltage
are runtime policy on this tablet, not device-tree constants.

### `qcom,typec@1500`

`reg = <0x1500 0x100>`, on USID-2 peripheral `0x15`, with eight interrupts `<2 0x15 0x00>` through
`<2 0x15 0x07>` whose trigger types mix `1` and `3`. The names include
`typec-or-rid-detect-change`, `typec-cc-state-change`, `typec-vconn-oc`, `typec-vbus-change`,
`typec-attach-detach`, `typec-legacy-cable-detect` and `typec-try-snk-src-detect`.

The node carries **no `compatible`**, and none of `typec-power-opmode`, `typec-polarity` or any
`qcom,typec-*` property — those words occur only inside `interrupt-names`. So this is a bare register
and interrupt declaration: role, polarity, power-opmode and try-sink-source policy are all left to a
driver that does not exist in this image, and a future component that needs one has to own the
decision and cite its source.

## What was ruled out: the VADC

The PD plan keeps listing `mid_voltage`, `usb_in_current`, `sbux_res`, `vph_voltage` and `chg_temp` as
if they were free telemetry beside the SPMI arbiter reads. They are not, and the reason is written in
the same device tree and in the driver that reads it. Recorded here so the next round does not
re-derive it with a probe.

`qcom,qpnp-smb5` binds all five:

```
io-channels      = <3 0x1e>, <3 0x07>, <3 0x99>, <3 0x83>, <3 0x09>
io-channel-names = "mid_voltage", "usb_in_current", "sbux_res", "vph_voltage", "chg_temp"
```

Every one of them points at `vadc@3100`: `compatible = "qcom,spmi-adc5"`, USID-2 peripheral `0x31`,
base `0x3100`, PPID `0x231`. The second `0x3700` segment of the same entry is the CAL region. The five
channels decode as:

| name | channel | ADC5 channel |
| --- | --- | --- |
| `mid_voltage` | `0x1e` | `ADC5_MID_CHG_DIV6` |
| `usb_in_current` | `0x07` | `ADC5_USB_IN_I` |
| `sbux_res` | `0x99` | `ADC5_SBUx` |
| `vph_voltage` | `0x83` | `ADC5_VPH_PWR` |
| `chg_temp` | `0x09` | `ADC5_CHG_TEMP` |

The blocker is not the SPMI transaction, which the battery producer already performs; it is that
**ADC5 has no free-run mode**. A conversion has to be requested: write `CONV_REQ 0x47` bit 7, and CAF's
own path first writes `0x42`, `0x43`, `0x44`, `0x45` and `0x46 = 0x80`, then polls `STATUS1 0x08` until
`(v & 3) == 1`, then reads `DATA0`/`DATA1` at `0x50`/`0x51`. Those are PMIC configuration registers. So
the VADC cannot join a read-only telemetry tier: using it widens the write set to `0x42`–`0x47`, and
that is still a configuration write on the PMIC, owing the same approval as any other charger write.

There is no read-only equivalent either, and each candidate was checked rather than waved away:

- `ICL_MAX_STATUS` and `AICL_ICL_STATUS` carry the current limit (raw × 50 mA), not a measured current.
- `POWER_PATH_STATUS` and `USBIN_PLUGIN` carry presence only, with no VBUS number.
- Temperature in that window is the too-cold/too-hot threshold bits of `BATTERY_CHARGER_STATUS_7`; the
  numeric value lives in the fuel gauge's SRAM behind a write handshake.
- VPH has no register there at all.

`sbux_res` is the trap in the list, because its name reads like Type-C. It is bound to the `chg_sbux`
voltage channel, and `smblib_rsbux_low()` writes `TYPE_C_SBU_CFG_REG` to select the SBU1 or SBU2 current
source before it measures, so what it reports is the low resistance on **SBU1/SBU2 — not a CC
resistance**. It can neither replace the APSD classification that `usb-thd-bc-12` turns off (SDP, CDP,
DCP) nor identify a PD source. The second source of port type this record keeps asking for is
therefore still missing: the device tree names no policy, the node's own property disables the
classification that would have provided it, and the one channel that looked like a substitute measures
a different pair of pins.

Sources, all public: the DTBO above (path and hash in this section); `vadc@3100`, the five ADC5 channel
names and the conversion sequence in
[qcom-spmi-adc5.c](https://git.codelinaro.org/clo/la/kernel/msm-4.19/-/raw/LA.UM.9.12.c25/drivers/iio/adc/qcom-spmi-adc5.c),
those channel names being the ones the mainline binding
[qcom,spmi-vadc.yaml](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/Documentation/devicetree/bindings/iio/adc/qcom,spmi-vadc.yaml)
documents; the `io-channels` map, the status and limit registers and `smblib_rsbux_low()` in
[qpnp-smb5.c](https://git.codelinaro.org/clo/la/kernel/msm-4.19/-/raw/LA.UM.9.12.c25/drivers/power/supply/qcom/qpnp-smb5.c)
and
[smb5-lib.c](https://git.codelinaro.org/clo/la/kernel/msm-4.19/-/raw/LA.UM.9.12.c25/drivers/power/supply/qcom/smb5-lib.c)
at the same LA.UM.9.12.c25 tag that carries `qpnp-pdphy.c`; the PD-PHY and Type-C node contents in
[pm8150b.dtsi](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/arch/arm64/boot/dts/qcom/pm8150b.dtsi)
for the structural comparison this document already draws.

None of this was measured on the tablet, and it claims nothing about behaviour: it is a reading of the
stock image and of the drivers that consume the same declarations. What it buys is that two future
rounds are pre-answered — a plan needing the ADC must budget a configuration write at `0x42`–`0x47`,
and a plan needing port type must find a source outside this device tree.

## First read of the PD PHY registers

The sections above stopped at a plan: they fixed the three offsets a read-only probe may touch, the failure
reason each byte must print instead of a zero, and what would count as success. That probe has now run on
the tablet, so `0x1700` has a register reading and the block's behaviour is no longer entirely undeclared.
Nothing below is a contract, and the two halves stay apart as they do above: what the registers answered,
and what that does not yet buy.

### The image and the boot

- **Payload** `9960c342c6c2068d885820bb36fec3af7887dbfd21689ae17311ad6aaf0bec6c`, 218,103,808 B, built
  from commit `461ad37` — the first image whose `DbyBattery` carries the read-only PD PHY probe.
- **Flash**: to `preload` on device `-s W3VBB22117206180`; `Sending` and `Writing` both answered `OKAY`,
  5.7 s. The pre-flash readback was `product=kona` and `battery-voltage: 3836`.
- **Capture**: after `fastboot reboot` COM3 re-enumerated as `1209:316D`, and
  `C:\Users\BangBang\Desktop\dby-w09-tools\pdphy-131947.log` holds 3,579,150 B. The probe's rows sit near
  byte offset 11824.

### The reading

Verbatim, including the missing newline that joins the census row to the read row — the capture reads that
way and it is not edited here:

```
DbyBattery: usid2map=…,0x15:35/ee=0x00,0x16:36/ee=0x00,0x17:37/ee=0x00,…
DbyBattery: pdphy apid=37DbyBattery: read opcode=1 sid=0 answered ppid=0x217 addr=0x40
 msgcfg=0x01 txctl=0x00 enctl=0x00
```

The read row names its own success: `opcode=1 sid=0 answered ppid=0x217 addr=0x40` records the first read
that came back, against this window (`0x217` is USID-2 peripheral `0x17`, the PD PHY at `0x1700`), and the
address it landed on is `msgcfg`. The three bytes print as values rather than as `-1(why=N)`, so all three
answered `why=ok`: this execution environment's read path to the block works.

| offset | register | value | decode |
| --- | --- | --- | --- |
| `0x40` | `msgcfg` | `0x01` | bits[1:0] = `01` → PD specification **2.0**; bit 2 = 0 → `PR = 0`, **sink**; bit 3 = 0 → `DR = 0`, UFP |
| `0x44` | `txctl` | `0x00` | neither `SEND_MSG` nor `SEND_SIGNAL` set — no message is being transmitted |
| `0x46` | `enctl` | `0x00` | `CONTROL_ENABLE` clear — **the PHY is not enabled** |

### What the three bytes say

- **`msgcfg = 0x01` is a configuration, not a default.** A revision field of `01` with both role bits
  clear is the shape of a block that has been told it is a PD 2.0 sink. Something configured it, and this
  image contains no PD policy engine that would. This is the first byte in the record that says the block
  was configured rather than merely present.
- **`txctl = 0x00`** is the quiet state: no message and no signal in flight. It says nothing about
  capability, only that the transmitter was idle at the moment of the read.
- **`enctl = 0x00`** is the decisive one and has to be read as expected rather than as a fault: with no PD
  policy engine in this image, nothing would ever set `CONTROL_ENABLE`, so a set bit here would have been
  the surprising result. The block is present, addressable, configured — and not running.
- **Success, against the condition this document set before the flash**: every byte answered `why=ok`, and
  `msgcfg` reported a specification revision and a power role rather than an all-ones or all-zeros
  default. The two failures that condition was written to catch — an EE that cannot read the window, and a
  block that is not there — are both excluded by the row above.

### What this closes, and the contract it still does not produce

In one sentence: **the block exists, the AP can access it, it has already been configured as a PD 2.0 sink,
and it has never been enabled** — the hardware path is intact and what is missing is software.

Against the plan that is a closure one level deeper than the sections above could reach. P0 of
`docs/pd-upstream-development-2026-11-28.md` ("identify the PD owner") was answered at the device-tree level
by naming the window; the register read closes the same question at the register level, because the owner
is now not only named and readable but observed in a defined state.

It still does not produce a PD contract, and the wording matters: **no `Source_Capabilities`, no `RDO`, no
`Accept` and no `PS_RDY` has been seen on this device.** A read is not a negotiation. The vendor node's
5 V/2 A and 9 V/1.5 A sink table stays a declaration and the 13.5 W ceiling it implies stays a ceiling;
`msgcfg` says what the block was configured as, not what any source offered or what this board accepted.

The step that would move from observation to a port state machine is a write: setting `CONTROL_ENABLE` at
`0x46`. That write is outside the read-only probe this round was authorized for and outside the ICL-only
write tier `DbyBattery` runs, so it needs the owner's separate approval. The five prohibitions this area
records are untouched by everything above.

### The rest of the same capture

Recorded because it is the boot the reading came from, and because none of it is about the PD PHY:

- `DbyBattery: published soc=52 mv=3838 ma=2 plug=1 on=1 en=0 sus=0 st=7` — the gauge's own dictionary
  from the same boot.
- `[charger] port=? apsd=ffffffff res=ffffffff il=0 cfg=-1 iclmax=-1 applied=-1 want=-1 flt=-1 susp=0
  rt=10 stage=7 en=0 ma=983 …` — the port type is still `?`, and APSD and ICL read back as failure
  values, which is the `usb-thd-bc-12` and undriven-FSA9685 state described above. The row continues past
  the last field quoted here.
- `disk1: device is not ready` appears **27,931** times and `launchd` **83** times, so userland again stops
  after `launchd` because Data is read-only — consistent with the SHLOG-only configuration this payload
  was built with (no `sheng-data-persist`), and not something the read changed.
- **3** lines contain `panic`, all of them `debug_log_init: Error!! gPanicBase is still not initialized`
  and launchd's boot-args line. There is no panic in this capture.
- `DbyBattery: tier=2 writes=1` — this boot ran the `dby-battery=2` write tier, so the ICL write path was
  enabled even though the probe's own accesses are reads. The capture is therefore **not** a write-free
  boot, and it is not offered as evidence about a PMIC that was never written.

## Capturing the CDC console, and how it fails

This section is capture discipline, not a port result. A round of payload attempts was lost to the host side of the
console rather than to the image, and the same three mistakes are available to whoever reads this next. Nothing
below changes code, the baseline or a boot argument; every claim is something this round observed, with the files
named.

### C1. The console is reachable, but only near the start of a boot

The payload this document already identifies (`dee18f75…`) produced **3,967,517 bytes** in
`C:\Users\BangBang\Desktop\dby-w09-tools\boot-com3-060153.log`, opened after the port appeared and read to the end.
That file carries `DbyBattery: usid2map=`, `DbyBattery: arb=`, `DbyBattery: published` and `[charger]` rows.

The following payload (`870f1937…`) went through the same procedure and produced **0 bytes**, three times:
`pdenable-145712.log`, `pdenable2-150311.log` and `pd3-150416.log` are all empty even though `1209:316D` was
enumerated the whole time. The difference between the two rounds is not the device and not the payload: it is when
the port was opened, and whether the handle was still attached to a live CDC interface.

### C2. Repeated close/open kills the device-side CDC

After several `SerialPort.Open()` / `Close()` cycles, `Open()` begins failing with the Windows error
"A device attached to the system is not functioning.". The port is still in
`HKLM:\HARDWARE\DEVICEMAP\SERIALCOMM` and `VID_1209&PID_316D` is still in the device list, but the interface can no
longer be opened.

The only recovery is USB re-enumeration, which means a device restart or a cable replug. That re-enumeration also
ends the boot whose rows were being captured, so that boot's kprintf is gone permanently.

### C3. What the capture misses cannot be replayed

`pdphy enable …` is kprintf, and the sentence that stood here - that such a row is never written to the SHLOG
window - is wrong; section F corrects it from measurement rather than from argument. `package/BootLog.c:1595`
`copy_msgbuf()` copies XNU's own message buffer into the window (`:1784`), and the row section F quotes is that
copy of a kprintf row. What survives a dead console is therefore the window and not the CDC, and
`sheng-log-replay=1` still replays only what the window holds: a row that no round captured, or that the ring had
already wrapped past, is gone, and re-reading an old one still means a new boot.

### C4. A handle opened across the UEFI→XNU re-enumeration reads nothing

If the listener opens the port the moment it appears, that open can belong to UEFI's enumeration. XNU then
re-enumerates USB and the old handle reads 0 bytes from that point on without ever raising an error: the process is
still running and the log file stays at 0 bytes. That is the shape of the three empty captures in C1.

### C5. The discipline this leaves

1. Open once and read to the end of the boot; never `Close()` and `Open()` during a capture.
2. The listener must be in place before the boot it is meant to record. Re-enumeration is handled by watching for
   the port to disappear and discarding the handle, not by closing it on purpose.
3. If the port produces no bytes 3-5 seconds after it appears, treat the handle as an enumeration-crossing one,
   discard it and wait for the new port instead of continuing to read.
4. One attempt per boot. A failed capture is retried by restarting the device, never inside the same boot.
5. A failed capture damages nothing: after every one of these attempts the device still booted normally, and
   `fastboot` and the images were unaffected.

## The enable-and-watch result: the block works, nothing is being said to it

The sections above stop at a read and at a plan for one write. That write has now been made on the
tablet and the receiver was watched afterwards, so what this section answers is not "is the block there"
and not "may this EE touch it" but "does enabling it produce a message". In this boot it does not, and
the two halves are kept apart here exactly as the measurement and the declaration are kept apart above.

### E1. The log, and why it could be read

- File: `C:\Users\BangBang\Desktop\dby-w09-tools\pdenable-145712.log`, **20,065 bytes**, read to its end.
- The same path had answered **0 bytes** while the listening process still held it. Once that process
  ended the file was readable at its full length: the capture was there and the handle was still open.
  That 0-byte reading is the empty capture C1 lists; it was not an empty boot.
- It belongs to the boot that followed flashing payload
  `870f1937071dabdf94fbd00786a136aea1ad2d515aba2077e96f13bc2421cb52` and issuing `fastboot reboot`:
  reboot at 14:57:28, log mtime 14:57:47.

### E2. The rows, verbatim

In time order and unedited. The first row runs into the second because the CDC stream merged them; that
is how the capture reads and it is not repaired here.

```
DbyBattery: pdphy apid=37DbyBattery: read opcode=1 sid=0 answered ppid=0x217 addr=0x40
 msgcfg=0x01 txctl=0x00 enctl=0x00
DbyBattery: tier=2 writes=1
DbyBattery: pd=1 pdphy_watch=1
DbyBattery: rw channel ppid=0x213 apid=33 at 0xc810000 mapped
DbyBattery: rw channel ppid=0x216 apid=36 at 0xc840000 mapped
DbyBattery: rw channel ppid=0x217 apid=37 at 0xc850000 mapped
DbyBattery: write opcode=0 sid=0 answered addr=0x46
DbyBattery: pdphy enable cur=0x00 now=0x01 token=0 polls=32
```

### E3. What each row says, and no more

- `rw channel ppid=0x217 apid=37 at 0xc850000 mapped` - the PD PHY's request channel is mapped under
  this EE, which is the direct result of `openWriteChannels()`'s third pass. A write needs that mapping,
  and the mapping exists.
- `write opcode=0 sid=0 answered addr=0x46` - the SPMI write to `EN_CONTROL 0x46` was accepted by the
  hardware. It neither timed out nor was refused on ownership.
- `cur=0x00 now=0x01` - `0x00` read before the sequence, `0x00` stored with the bit cleared, `0x01`
  stored with the bit set, `0x01` read back afterwards. `now` is the value the block returned rather than
  the constant that was written, so the enable bit landing on the block is confirmed at the hardware
  level.
- `token=0 polls=32` - over 32 rounds of 100 ms (3.2 s) `RX_BUFFER_TOKEN` in `RX_ACKNOWLEDGE 0x4B` was
  zero. `token` is `0` and not `-1`, so every one of those rounds read successfully and the value really
  was zero; a failed read would have been recorded as a failure and not as an absent message.
- Together: the block exists, is readable, is writable, accepts being enabled and the listen path works
  - and in this boot the charger delivered no PD message at all.

### E4. Three readings of `token=0`, and which of them the later boot closes

In the order of the evidence behind them. **Which of the three holds is not decided by this capture**, which is
why section F reopens it: the boot that followed read `FRAME_FILTER 0x4C` as `0x00` before writing it, so the
silence read here belongs to a closed receiver. The readings are kept as the reasoning a silent poll can and
cannot carry, not as the result of this boot.

1. **The port never established PD communication.** This unit's DTBO turns the PMIC's BC1.2/APSD
   classification off through `usb-thd-bc-12` and leaves the port decision to an FSA9685 that nothing in
   this image drives. If `Rd` is not presented on CC as a source expects, the source has no reason to
   enter negotiation and no `Source_Capabilities` is sent.
2. **The attached supply is not a PD source.** A Huawei 40 W adapter is USB-A with SCP/FCP and does not
   speak USB-PD, which would make `token=0` the only possible outcome. Which charger was connected is not
   something this capture establishes.
3. **The enable sequence is incomplete.** The vendor `pd_phy_open` writes more than `0x46`: it also
   writes the `0x4C` frame filter and a `0x4B` acknowledge. Both were skipped here on purpose, because
   `0x4C` is TCPM's receive policy and writing `0x4B = 0` would discard a message the poll has not taken.
   By that reasoning the omission can only affect whether a received message is taken correctly and not
   whether one arrives - which is why this reading is listed third and not why it is excluded.

**Superseded 2026-11-30 by section F.** The 3.2 s of this capture ran with `FRAME_FILTER 0x4C = 0x00`, i.e.
with the receiver filtered closed, so none of the three readings above is decidable from it: a receiver that
was never allowed to latch a frame cannot report on the source, the cable or the port. The next boot completed
the open sequence - `0x4C = 0x21` read back as `0x21` - and still returned `token=0`, which closes reading 3;
readings 1 and 2 are not conclusions a silent listen can reach at all (section F3).

### E5. What is still missing

- No `Source_Capabilities`, no `RDO`, no `Accept` and no `PS_RDY` has been observed, here or in any
  earlier capture, so the runtime sink PDO table still has no evidence behind it.
- The device tree's 5 V / 2 A and 9 V / 1.5 A remain a declaration.

## The SHLOG boot: the receive filter was closed, and that voids the earlier negatives

Round of 2026-11-30 at HEAD `78e8a3f`, after `1615c9c` added the `0x4C` and `0x4B` writes and `c67f811`
recorded them. Unlike every capture above, this one did not come from the CDC: the row was read out of the
SHLOG message window, so a console that never answered cost nothing. What it measures is the first fact in
this document that separates "the source said nothing" from "the receiver was not listening", and it does so
against the earlier rounds rather than in their favour.

### F1. The boot, the window and the one row

- Payload `d07e27bf37f172c15a489f320a125fcdbe68d9d68ea9cf71b2ba7075133f5faa` - the first image that carries
  both the `0x4C` frame-filter write and the `0x4B` acknowledge; kernel `f570beb7…` (truncated in this record,
  not by the build).
- SHLOG header of that boot: `boot_id=0x17347517`, `msg_bytes=37852`, `slots_written=97`, `uptime_s=192`,
  `state=2`. The fields are the writer's own (`package/BootLog.c:245-257`, and the state values at
  `package/BootLog.c:1738-1808`): 37,852 bytes of message text, 97 slot rounds written, 192 s of uptime at
  the last header write, state 2 = writing normally.
- The message ring holds one `pdphy` row, verbatim:

```
[22.458223]: DbyBattery: pdphy enable cur=0x00 now=0x01 filter=0x00 fset=0x21 token=0 polls=32
```

- The row is `package/DbyBattery.cpp:1298`, printed once the loop at `:1285-1297` has finished, and every field
  in it came back from a read: `cur` and `now` from `EN_CONTROL 0x46` (`:1199`, `:1231`), `filter` from
  `FRAME_FILTER 0x4C` read *before* the write (`:1248`), `fset` from the same byte read back *after*
  `0x4C = 0x21` (`:1259`), and `token` from `RX_ACKNOWLEDGE 0x4B` polled 32 times (`:1287`). A byte that did
  not answer would have printed `-1` for the token (`:1290`) or stopped the sequence with a `why=` row, and
  neither appears.
- Timing, as arithmetic and not as observation: the loop polls, breaks on a set token, and sleeps 100 ms
  between polls (`:1296`), so a `polls=32` row carries 31 sleeps - about 3.1 s - and its own timestamp is the
  end of the window. The window therefore ran from about 19.3 s to 22.46 s after the message buffer opened.
- Timeline, because two payloads will otherwise be confused: `d07e27bf…` is the last image that only
  *receives*, and its judge is the `filter`/`fset`/`token` row above and nothing else. The round that
  follows adds a transmit - a sink-side `Get_Source_Cap` - in a new payload that supersedes this one for
  every question about the source, so a later `token=` is read against that image's own row and never
  compared with this one: the two differ in exactly the variable that matters, whether the port speaks.

### F2. What the row establishes

1. **`FRAME_FILTER 0x4C` is `0x00` in the cold state, which is a closed receiver.** The byte read before any
   write on this boot is `0x00`. In this register a set bit *enables* that frame type - bit 0 is `EN_SOP`,
   bit 5 is `EN_HARD_RESET` (`usbpd.h:52-55`, the same two bits downstream and upstream) - so a clear byte
   filters every SOP frame out, and every frame a sink is ever sent is an SOP frame. No image before
   `1615c9c` wrote `0x4C` at all, so every earlier `token=0` experiment, the `870f1937…` boot of section E2
   included, ran against a filtered receiver and is **void as evidence about the source**: its silence says
   nothing about the charger, the cable or the port.
2. **Our writes reach the hardware.** `cur=0x00` before and `now=0x01` after the read-modify-write of
   `EN_CONTROL` (`:1204-1236`), `filter=0x00` before and `fset=0x21` after the `0x4C` write (`:1253-1269`).
   Both `now` and `fset` are read-backs of the byte as the block returns it, not the constants that were
   stored, so the write channel mapped at `0xc850000` and the write transaction itself are sound.
3. **With the filter open and the block enabled, the 3.2 s window still latched nothing.** `fset=0x21` was
   read back before the `0x4B = 0` and before the poll began, so the receiver that polled had its SOP filter
   on and its enable set, and `token=0 polls=32` is that receiver's answer.

### F3. Why the window was empty: the protocol's own send schedule

What F2's third item could not yet justify is now established from the implementation of the protocol
rather than from the silence. The reference is Linux mainline's `tcpm.c` and `pd.h`; the line numbers are
from `torvalds/linux` at `master` on 2026-11-30, and they are cited so the next reader checks them instead
of trusting them.

4. **Source_Capabilities has exactly two send sites, and neither is a timer.**
   `tcpm_pd_send_source_caps()` is defined at `tcpm.c:1433` and called from `tcpm.c:4332`, which answers a
   received `Get_Source_Cap` (the receive case is `tcpm.c:3787-3789`), and from `tcpm.c:5556`, inside
   `SRC_SEND_CAPABILITIES`. That state is entered from `SRC_STARTUP` on attach (`tcpm.c:5546-5547`), after
   a Hard Reset (`tcpm.c:6133-6142` returns to `SRC_STARTUP` at `tcpm.c:6848-6849`) and after a Soft Reset
   (`tcpm.c:3968-3971`). No other path in the file sends capabilities, and none of the four is periodic.
5. **The handshake window is seconds long, and every branch of it ends in silence.** Attempts are bounded
   by `PD_N_CAPS_COUNT`, which is `PD_T_NO_RESPONSE` 5000 ms over `PD_T_SEND_SOURCE_CAP` 150 ms - about 33
   (`pd.h:701`, both terms at `pd.h:663-665`). The counter is checked at `tcpm.c:5550-5553`, which falls
   through to `SRC_READY`; a send that fails is retried at the 150 ms step (`tcpm.c:5561-5562`), while a
   message that is sent but not answered does not repeat 33 times - it waits `PD_T_SENDER_RESPONSE`
   (`tcpm.c:5572-5573`) and then escalates through two Hard Reset attempts (`tcpm.c:5590-5598`).
   `SRC_READY` (`tcpm.c:5627`) and the sink's `SNK_READY` (`tcpm.c:6685-6709`) carry no send and no timer,
   `Ping` is ignored on receipt exactly like `GoodCRC` (`tcpm.c:3784-3786`), and `GoodCRC` is generated by
   the PHY rather than by a policy thread. The source is therefore quiet from a few seconds after attach
   until detach, a reset, or a `Get_Source_Cap` asks it to speak again - and this payload's window is
   19-22 s after the message buffer opened, far outside that. **The empty window is necessary at the
   protocol level, which makes it evidence about the schedule and not about the source.**
6. **Ruled out as the reason for the silence: "the attached supply is not a PD source."** Nothing measured
   supports it and nothing needs it, because a PD 2.0 source that finished its handshake before this
   kernel started is silent for the same reason a non-PD adapter is. Whether the attached supply speaks PD
   is still unmeasured (F4), so this is a rule-out about the explanation of the silence and not a claim
   that the charger is a PD source. The same reasoning removes "the port never presented Rd" as an
   explanation of this observation - which is not the same as having shown that the port did present it.
7. **Corroboration, and it is inference: this image never answered.** Every `pdphy` boot in this record
   read `enctl=0x00` before its own enable and `filter=0x00`, the state the vendor `pd_phy_open()` never
   leaves behind - so no software in this image ever opened the block, no `GoodCRC` went back on the
   source's retries, and a source that gets no answer gives up and leaves the port at the Type-C default
   5 V. That is consistent with the "no contract" position this document has recorded from its first
   section, and it is offered as consistency only: the source's own view is not in this record.

### F4. What is not established

8. **No PD frame has ever been received.** There is no runtime sink PDO reading on this device, the receive
   status at `RX_STATUS 0x4A` has never been recorded holding a stale message, and `RX_BUFFER 0x80` has never
   been read (a read there moves the pointer, which is why the probe leaves it alone).
9. **Nothing here says whether the laptop's USB-C port or a PD charger negotiated before the kernel started.**
   That would need the source's own view, an attach event inside a window, or a `Get_Source_Cap` round, and
   this record holds none of the three.

### F5. What this supersedes, and what it leaves

Section E4 is the one part of this document that a later measurement overturns, and it is corrected
beside itself rather than rewritten: reading 3 there is what the `0x4C` default explains, and readings 1
and 2 are not reachable by a silent listen at all. The event-driven reading that F2 could only call
inference is established in F3 from `tcpm.c` and `pd.h`, which also rules out "the source is not a PD
source" as the reason for the silence. Section C3's kprintf sentence is corrected in place. Section E5
stands unchanged - no Source_Capabilities, no RDO, no Accept and no PS_RDY has been observed - and the
device tree's 5 V/2 A and 9 V/1.5 A stay a declaration.

## The panel's `time=4s` is a stopped render, not a stopped kernel

The boot-diagnostics screen paints `time=%us` at `package/BootProgress.c:279`, and the number is `seconds()`,
which `package/BootProgress.c:219-221` defines as counter ticks since `boot_progress_epoch`: the screen's own
age since BootProgress initialised, not XNU's uptime and not a hang account. A value that stops advancing
therefore says the render round stopped, and only then whether the kernel did.

- The monitor thread calls `boot_progress_poll()` and then `boot_log_tick(now)` on the same `now`
  (`package/BootProgress.c:1294-1298`), while the poll returns without drawing when
  `!enabled || state.frozen || !take()` (`package/BootProgress.c:866`). The log tick sits after that return,
  so a closed render gate freezes the painted number and leaves the window writer running.
- This boot is that shape, and both halves are in one file: the panel read `time=4s` while the same boot's
  SHLOG header reads `uptime_s=192` with `slots_written=97` (section F1) - about 2 s per slot round, which is
  the writer's cadence. The screen stopped at 4 s; the boot was alive at 192 s and wrote 97 rounds.
- The touch bring-up does not overturn that, and the blocking mechanism a first reading of the panel suggests
  is not the one the numbers support. `boot_progress_poll()` does enter `dby_touch_probe_entry()` on the
  caller's thread (`package/BootProgress.c:860`, and the monitor's own call at `:1342`), and that entry maps
  windows, runs the pin and clock census and starts the stage-2 ladder
  (`package/DbyTouch/DbyTouch.cpp:5493-5634`, the thread start at `:5616-5627`), whose firmware upload sleeps
  through `dbyBusDelay()` -> `IOSleep()` (`:1994-1999`, upload at `:3421-3437`). A round held there would
  have frozen the slot writer as well, and 97 slots say it did not, so on this boot the render stopped for a
  reason inside the gate at `:866`; which of the gate's three conditions closed is not recorded.
- `pdphyListen` cannot explain the 4 s on any reading: its window ends at 22.458 s (section F1), after the
  number the panel froze on.

Where the boot actually stops is userland, and it stops on purpose in this configuration: `launchd` starts
and Data refuses writes because this SHLOG-only payload carries neither `sheng-data-persist` nor
`sheng-data-reset`. That is the price of the userdata write boundary and not a regression, and the earlier
CDC captures show the same stop; nothing in this round's numbers moves it.

## The console and fastboot fail for one reason, and evidence goes through EDL

A round of console captures was lost to a Windows error that reads like a fastboot defect and is not one.
Because the CDC is the only live channel this board has, that loss decides where evidence is taken from.

### The error, decoded

- `fastboot` prints `Status read failed (Too many links)`. In AOSP's `fastboot/usb_windows.cpp`, `Write()` and
  `Read()` both do `errno = GetLastError();` and then print through `strerror(errno)`, so a Win32 status is
  translated by the C runtime's table instead of the system table. `strerror(31)` is "Too many links" - the
  *CRT's* errno 31 - while the value that was stored is Win32 31, `ERROR_GEN_FAILURE`, whose text is "A device
  attached to the system is not functioning." The printed sentence and the real condition are two different
  error spaces.
- It is **not** `ERROR_TOO_MANY_LINKS`, which is 1142, and **not** `ERROR_CRC`, which is 23. Both numbers sit
  in the same neighbourhood of Windows literature as that message, and neither is what happened here.
- The serial port answers in the same words: `SerialPort.Open()` raises "A device attached to the system is
  not functioning.", which is Win32 31 spelled correctly. The console failure and the fastboot failure are
  therefore one condition on the device's USB interfaces rather than two independent faults.
- `fastboot: FAILED (Write to device failed (no link))` is the same path one write later - a bulk-out that
  failed, with `errno = GetLastError()` and `strerror()` again. The bracketed text is a CRT string too:
  measured on this host the runtime's table over 1-300 carries "link" in four entries, 18 "Improper link",
  31 "Too many links", 114 "too many symbolic link levels" and 121 "no link" - so "no link" is errno 121, and
  Win32 121 is `ERROR_SEM_TIMEOUT`, which is what a bulk-out that timed out would leave behind. That pairing
  is the inference and not the measurement, because the transcript prints no code; the earlier guess that
  this wording was a libusb backend string is withdrawn in favour of it.

### What it changes

- kprintf output is not a durable record of a boot, and a dead CDC handle takes the live stream with it.
  The window survives that, because `package/BootLog.c:1595` `copy_msgbuf()` copies XNU's message buffer into
  it (`:1784`) - which is how section F1's row was obtained from a boot whose console never answered.
- Evidence is therefore read in EDL with `fh_loader` against the SHLOG window instead of from a serial
  handle, and `fastboot oem edl` is the software route into EDL when the normal path is the broken thing.
- A dead serial interface recovers only by USB re-enumeration - a device restart or a cable replug - and that
  re-enumeration ends the boot whose output was being captured. Sections C2 and C5 stand unchanged.

Sources: [fastboot/usb_windows.cpp](https://android.googlesource.com/platform/system/core/+/refs/heads/main/fastboot/usb_windows.cpp)
and the [system error codes 0-499](https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-)
table that gives `ERROR_GEN_FAILURE` its text.

## G. The transmit round: what `79834d6` does, and the record it contradicted

This section is appended to a document written against `38fcdfd`; the preamble's "changes no code" applies to
sections A-F. What follows was written the same evening, after `79834d6` landed and an independent review of it
returned, and it describes code rather than a measurement - no image carrying the transmit stage had been flashed
when it was written.

### G1. The mechanism, and the complete write set

`package/DbyBattery.cpp`'s `pdphyGetSourceCap()` runs three stages under `dby-pd=1`, after `pdphyListen()` has
opened the block in `pd_phy_open()`'s order:

- **Stage A** re-reads the three preconditions this file is about to rely on - `MSG_CONFIG 0x40`,
  `EN_CONTROL 0x46`, `FRAME_FILTER 0x4C` - stores only what disagrees with the masked value, reads each one back,
  and takes any frame that was already latched on `0x4B` before the stage (`rx-resid`).
- **Stage B** stores the frame: header `0x60 = 0x47` (type 7 in bits 4:0, revision 1 in bits 7:6), header
  `0x61 = (msgid << 1) & 0x0e`, `TX_SIZE 0x42 = 0x01`, then `TX_CONTROL 0x44 = 0x00`, a 3 ms settle, and
  `0x44 = 0x61` (SEND_MSG bit 0, frame type 0 in bits 3:2, retry 3 in bits 7:5). It then polls `0x4B` 50 times at
  10 ms for an answer, and repeats at most `kPdTxAttempts = 3` times with message ids 0, 1 and 2.
- **Stage C** listens ten more seconds and prints an unprompted re-send on its own `rx-late` row (that is
  the `79834d6` shape; the 2026-12-01 round widened the window to sixty seconds, prints one row per frame,
  re-sends every 8 s and removed the `rx-late` row - see H1).

The write set is closed and is worth stating as a set, because the previous record said it was empty:

| byte | what `dby-pd=1` may do to it |
| --- | --- |
| `0x40` MSG_CONFIG | read-modify-write of bits 3:0 only, and only when those bits are not already `0b0001` |
| `0x42` TX_SIZE | write `0x01` |
| `0x44` TX_CONTROL | write `0x00`, then `0x61` |
| `0x46` EN_CONTROL | two stores, CONTROL_ENABLE cleared then set, each read back |
| `0x4B` RX_ACKNOWLEDGE | write `0x00` only |
| `0x4C` FRAME_FILTER | write `0x21` |
| `0x60`, `0x61` TX header | the two header bytes of that frame |

Reads stay bounded at `0x80 + 29 = 0x9d`. `0x62` - the byte after the two header bytes, and the first data-object
byte - is never written, which is the same statement as "this file builds no data object". Nothing follows the
frame: no Request, no Soft_Reset, no Hard_Reset, so VBUS stays on whatever contract the source already had.

### G2. What the independent review said, and what this round does about it

The review found **0 P0 and 0 P1 in the code** and still judged the change **FAIL**, on one ground: this
repository's record contradicted the code. `porting.toml`'s power area said *"TX_SIZE 0x42, TX_CONTROL 0x44 and
TX_BUFFER_HDR 0x60/0x62 are never written, so no PD message can leave this port"*, and `board.toml`'s `dby-pd=1`
comment said the same thing, while the commit it was describing had been storing exactly those registers. A reader
of the record would have concluded the gate could not transmit.

Four smaller defects were listed beside it, all P2/P3, and all four are fixed in the same round as this section:

1. `pdTakeFrame()`'s `taken` byte count was discarded at both call sites - an unused-variable risk that also threw
   away the one number that says whether a FIFO read stopped early. The `rx` and `rx-late` rows now carry
   `bytes=%u` beside `size=%d` (the `rx-late` row was removed on 2026-12-01; see H1).
2. The header comment and this document's own prose said the gate sends *exactly ONE* frame. The code sends up to
   three identical control frames (message ids 0/1/2), each with the PHY's own retry-3, and then nothing. Both
   places now say that.
3. The 30-byte FIFO bound and the 64-byte hex buffer were tied together by a comment. They are now tied by a
   `static_assert(kPdMaxRxBytes * 2u + 1u <= 64u, ...)`, so an edit that outgrows the buffer fails to compile.
4. The cost was described as "the first sample about 15 s later". It is not that narrow; see G5.

The record itself is corrected in place rather than annotated: `porting.toml`'s boundary sentence now lists the
write set above, `board.toml`'s comment describes what the gate does, and the two other areas that own
`board.toml` record that the file changed by comment only.

### G3. The new `no-answer` observation, and the assumption it exists to test

The stage B poll reads one byte, `0x4B`, and treats RX_BUFFER_TOKEN as "a frame is latched". One assumption was
never tested and would make every silent result a lie: **reading `0x4B` may itself consume the token it reports.**
If it does, the poll consumes the answer on its first read and then reads 0 for the rest of the window, so an
answered frame and a silent source produce the same row.

The poll loop was deliberately **not** changed - adding a second byte per poll would have added an unmeasured side
effect to every poll instead of one observation after the last one. Instead:

- `pdWaitToken()` still reads only `0x4B`, and hands its caller the last value that byte actually returned.
- On the single path where every frame was stored and no token ever appeared (`rc == 0 && sent == 0`), **after all
  polling has stopped**, `pdphyGetSourceCap()` reads `RX_STATUS 0x4A` exactly once and prints:

  `DbyBattery: pdphy tx no-answer attempts=3 ack=0x00 status=0x00`

How to read it:

| row | meaning |
| --- | --- |
| `status` non-zero, `ack=0x00` | the block had latched something and the `0x4B` read consumed it - the poll is the defect, not the source |
| `status=0x00`, `ack=0x00` | nothing arrived; this is a real negative about the source or the CC path |
| `status=0xff` | the single `0x4A` read failed; the `read 0x4a why=` row immediately before it names the reason |

`0xff` is "this byte was never read" and is never printed as if it were a register value. The observation is one
transaction on one path, so it costs nothing on a boot that answers.

### G4. What only the tablet can decide - nine questions

Each of these changes how a row is read, and none of them can be settled on this host:

1. **`TX_SIZE 0x42 = 0x01`.** Is the size field count-minus-one, so that `0x01` means two header bytes and no data
   object? If it is a plain count, the value should be `0x02`; both send a control frame, so no row would show
   which encoding the block wanted.
2. **Header `0x60`, `0x61` as two single-byte stores.** Mainline writes the same two bytes as one 2-byte burst and
   this file does not. Is a byte-addressed FIFO header equivalent, or does the header only assemble on a burst? If
   it does not, the wrong message type goes on the wire while both stores still returned DONE.
3. **Does reading `0x4B` consume the token?** This is the assumption G3 exists to test, not one this round settled.
4. **Bits 3:0 of `0x40`.** Revision in bits 1:0, power role in bit 2, data role in bit 3 is the vendor and upstream
   decoding. On this unit only `msgcfg=0x01` reading as "PD 2.0 sink" is measured - consistent with that decoding,
   which does not establish it.
5. **The retry field in `0x44`.** Is retry really bits 7:5, and does 3 mean three retries after the first
   transmission? The bit order is quoted, never varied.
6. **`RX_SIZE 0x48`.** Count-minus-one or count? Taken as count-minus-one every row prints the two header bytes of a
   control message; taken as a count, every row prints one byte too few.
7. **Can the frame provoke the peer?** Whether an unexpected sink-side Get_Source_Cap can push the source into a
   Hard Reset is unknown here, and no row in this file would distinguish it - the only trace would be the source
   re-attaching, which is what the tail is for (sixty seconds since 2026-12-01; see H1).
8. **Did the frame leave the PHY at all?** No transmit register is read back; `sent` says the frame was *stored*,
   and the store's verdict is the arbiter's DONE. A silent row still cannot separate "never transmitted" from
   "transmitted and ignored", which is why question 3 is asked first.
9. **Does a source answer a sink-initiated Get_Source_Cap, and with what?** This is the contract question the whole
   round is for: no Source_Capabilities, RDO, Accept or PS_RDY from this board has been observed, and the answer's
   contents would be the first live capability table to compare against the DT's declared 5 V/2 A and 9 V/1.5 A.

### G5. Where the 65 s is actually spent

The cost is not "the first sample is late", which is how the previous wording read. The chain is synchronous all
the way into kernel configuration:

`sheng_battery_probe()` (`package/BatteryProbe.cpp:40`) is called by `native_legacy_display_late_probe()`
(`package/LegacyDisplayProbe.cpp:940`), and `bsd_init.c:1314-1315` calls that function **inside `bsd_autoconf()`**.
Nothing in the two one-shots yields to the boot: `pdphyListen()` sleeps up to `32 * 100 ms = 3.2 s`,
`pdphyGetSourceCap()` adds up to `3 * (500 ms + 20 ms) ~= 1.5 s` of frame attempts and `600 * 100 ms = 60 s` of tail
(ten seconds when this section was written; the 2026-12-01 round widened it, see H1).

So on a boot that passes both gates - and `board.toml` passes `dby-battery=2` and `dby-pd=1` - roughly **65 s of
wall clock land inside `bsd_autoconf()`**, before the kernel finishes configuring itself, and boot and userland
startup both move about 65 s later. It is not reported anywhere: nothing times out, nothing fails, and the only
symptom is a tablet that takes longer to reach the desktop. That is the price of the evidence, it is paid once per
boot, and it is why the observation in G3 is worth having on the very first boot that carries the gate.

## H. The 2026-12-01 round: a sixty-second window and the first read of the interrupt page

This section is appended on the same terms as G: it describes code and offline evidence, not a device
reading. The change is one file, `package/DbyBattery.cpp`, and it answers a question G leaves open in a way
G did not anticipate - not by listening differently, but by giving the window enough time for a person to
produce the event it is waiting for.

### H1. The tail is sixty seconds, and every frame in it gets a row

The window is `kPdTailPolls = 600` polls at `kPdTailMs = 100`, i.e. sixty seconds; the two constants are the
old `kPdLatePolls`/`kPdLateMs` pair renamed with the count raised from 100. The reason is the experiment and
not the arithmetic. The last two rounds answered "what is the block" and "does a silent window mean
anything"; what remains is G4's question 9 - whether the far end speaks PD at all - and the cheapest
observer of it is a person plugging a charger in after the boot has stopped moving, because attach is one of
the three events the protocol answers with `Source_Capabilities` (`tcpm.c:4332`, `:5546-5547`) and on this
tablet the first attach happened in the bootloader, before any of these windows opened. Ten seconds is
shorter than that experiment; sixty covers an unplug and a replug with room to spare.

Three things changed inside the loop and one is unchanged on purpose:

- A token is taken as soon as it appears and printed with a sequence number and the whole seconds since the
  window opened - `DbyBattery: pd tail frame#%u at=%us size=%d status=0x%02x bytes=%u data=%s` - then `0x4B`
  is released with `0` and the polling continues. G1's stage C took the first frame as *the* late frame; a
  hot-plug inside a minute produces several, and each one is evidence.
- Every 80 polls (8 s) the same `Get_Source_Cap` is sent again, message id advancing `0..6`
  (`kPdTailMsgIds = 7`, because the id is three header bits), printed as `pd tail poke#%u at=%us` or
  `... rc=%d stage=%d`. It is stage B's `pdSendFrame()`, so no register is added; the id has to advance
  because a source reads a repeat of the id it just answered as a retransmission.
- The window closes with one summary row, `pd tail done frames=%u polls=%u late-ack=0x%02x`, or the same row
  with `late-ack=0xff why=%d` when the last `0x4B` read failed, so "the window ended at zero" and "the window
  could not be read" never look alike. A take that fails prints `pd tail take failed at=%us rc=%d` on its own
  row and does not close the window.
- `0x4A` is still read once, after every window, on the silent-transmit path only. Polling it 600 times would
  multiply an observation whose side effects have never been measured.

The old `rx-late` row and the four locals that carried it are gone: there is no longer a single late frame
whose semantics a reader has to reconstruct, because every frame now has its own row.

### H2. The interrupt page: `0x10` is read, `0x18` is the latch, and this version reads `0x11`

The round's design intent is one sentence: the block's latched interrupt status is a statement about the PHY's
analog front end that no frame row can make, because a PHY cannot latch an edge it never received. A bit set
there after a hot plug would say the front end was powered and listening at some point; a page that reads zero
after a hot plug would most likely describe a block with no power or no receiver. That is worth a read even
when no frame ever arrives.

The offsets are not interchangeable, and the first draft of this section had them wrong:

| offset | register |
| --- | --- |
| `0x10` | `INT_RT_STS`, the real-time status byte |
| `0x11` | `INT_SET_TYPE`, the edge/level configuration byte |
| `0x14` | `INT_LATCHED_CLR`, write one to clear |
| `0x18` | `INT_LATCHED_STS`, the latched status |

(`drivers/spmi/spmi-pmic-arb.c:655-664`; `0x10` is the same byte the pinctrl block spells `PMIC_MPP_REG_RT_STS`
at `drivers/pinctrl/qcom/pinctrl-spmi-gpio.c:48`.)

**This version's code reads `0x10` and `0x11`** (`kAdPdIntRtSts` and `kAdPdIntLatchedSts`, the second printed as
`lat=`), so the second byte is the interrupt's edge/level configuration and not a latch: it cannot prove or
disprove anything about the front end, and the `lat=` values from this commit are to be read as unknown-address
readings. That is an implementation error, stated plainly rather than left to be inferred: this version reads
`0x11` (INT_SET_TYPE), the correct offset is `0x18` (INT_LATCHED_STS), and the code fix is its own commit. The
record keeps the sentence in the language the correction was raised in: 「本版代码读 0x11（INT_SET_TYPE），属实现错误；
正确地址为 0x18（INT_LATCHED_STS），修正见后续提交」.

What does stand from this round is the discipline around the read, and it survives the address correction
unchanged. The pair is read once at the very start of `pdphyListen()` before that function's first store
(`pdIntRow("pre")`, `package/DbyBattery.cpp:1380`) and once when the tail closes (`pdIntRow("post")`, `:1694`);
each byte prints as `0x%02x` when it answered and as `-1(why=%d)` when it did not, so an answered zero and an
unreadable byte never look alike; and when the second byte is non-zero a second row decodes it bit by bit
(`pdphyrq latched`, `b%u=%s`) against eight names taken from the DT node's own IRQ order (`sig-tx`, `sig-rx`,
`msg-tx`, `msg-rx`, `msg-tx-failed`, `msg-tx-discarded`, `msg-rx-discarded`, `fr-swap`), a mapping inferred
from that order and never measured one name at a time. Until the address moves to `0x18` that decode runs on a
configuration byte and is meaningless as an edge history.

Nothing in the page is ever written, and that is a design constraint rather than an omission: `0x14`
`INT_LATCHED_CLR` is a write-one-to-clear byte, a clear would erase exactly the history the read exists to
recover, and `0x14` - like the rest of the page - is outside this file's write list. The count is the proof:
`writeByte`/`maskedWrite` call sites are 19 + 15 = 34 in `HEAD` and 34 in the working tree item for item, the ten
calls that address the PD PHY are the same ten, their address set is still
`{0x42, 0x44, 0x46, 0x4B, 0x4C, 0x60, 0x61}`, and the two new constants appear in two `readByte()` calls and
nowhere else (`:1857-1858`).

### H3. The price moved from ~15 s to ~65 s, and the boot path did not

`pdphyListen()` still sleeps up to `32 * 100 ms = 3.2 s`, stage B still costs up to
`3 * (500 ms + 20 ms) ~= 1.5 s`, and the tail is now `600 * 100 ms = 60 s`. A boot that passes
`dby-battery=2` and `dby-pd=1` therefore reaches userland roughly **65 s** later than one without the gate -
G5's 15 s replaced by 65 s. The chain is unchanged and still synchronous: `sheng_battery_probe()`
(`package/BatteryProbe.cpp:40`) <- `native_legacy_display_late_probe()` (`package/LegacyDisplayProbe.cpp:940`)
<- `bsd_init.c:1314-1315` inside `bsd_autoconf()`. Moving the tail onto a timer was considered and refused
for the reason this file has already been fixed once: sixty seconds of polls on the default IOKit work loop
is a hold every other driver shares, and the one-shot on the boot thread costs boot time instead of runtime.

### H4. The write set did not grow, and the check is a count

`writeByte`/`maskedWrite` call sites are 19 + 15 = 34 in `HEAD` and 34 in the working tree, item for item.
The ten calls that address the PD PHY are the same ten, covering `{0x42, 0x44, 0x46, 0x4B, 0x4C, 0x60, 0x61}`
exactly as G1's table lists them (`0x40` is still reached only through `pdShape()`, on both sides), and the
two new constants appear in two `readByte()` calls and nowhere else (`:1857-1858`). G1's boundary table
therefore stands as current behaviour rather than as a historical statement: `dby-pd=1` writes the same bytes
it wrote before, and the sixty-second window reads more than it used to without writing anything new.

### H5. What the device tree says about the PHY's own supply

The PHY's own supply is not this driver's to switch, and the tablet's own device tree says so. Parsed offline
from the stock firmware package this area already used (the `dbyw09_harmonyos2` images tree: the `dtbo.img`
whose sha256 `ca515681ea8ecfc1d3ea48dfad8980b21afa351b7c9ec8e2939b28b363a185f0` this record cites, and its
`boot.img`): `qcom,usb-pdphy@1700`'s `vdd-pdphy-supply` is a phandle that resolves through the overlay's
`__fixups__` entry `pm8150_l2` to the base DTB's `/soc/rsc@18200000/rpmh-regulator-ldoa2/regulator-pm8150-l2` -
`regulator-name = "pm8150_l2"`, `qcom,resource-name = "ldoa2"`, and `regulator-min-microvolt` /
`regulator-max-microvolt` both `0x2ee000` = 3.072 V, a fixed rail. That node declares no
`regulator-always-on` and no `regulator-boot-on`, and the absence is tree-wide rather than local: the string
`regulator-always-on` occurs **zero** times in the whole base DTB.

| consumer | node |
| --- | --- |
| `vdda33-supply` | `hsphy@88e3000` |
| `vdda33-supply` | `hsphy@88e4000` |
| `vdd-pdphy-supply` | `usb-pdphy@1700` |

So the PD PHY has no independent supply switch: its analog front end is powered exactly when another
consumer - above all a USB2 HS PHY - has this rail open. That makes one readable prediction: this board's USB
console runs on `hsphy@88e3000`, so a boot whose console enumerates is a boot in which that rail was powered,
and a latched byte that stays zero is not automatically a dead front end. If the rail is off, the probe cannot
rescue itself either: it is an RPMh regulator under the applications processor's RSC (USID 0), while the window
`DbyBattery` writes is SPMI USID 2, and the file has no legal path from its SPMI arbiter to that regulator.

One correction of this repository's own earlier prose belongs here, because a wrong resource name fails
silently. The nine-property table above called `pm8150_l2` a "PM8150L LDO2"; it is not. The letter after `ldo`
names the PMIC implementation - this repository's codec rail is `ldob15`, i.e. `vreg_l15b_1p8` on PM8150B
(`package/AudioProbe.cpp:773-784`) - so `ldoa2` is the **PM8150's own LDOA2**, and a PM8150L rail would be a
`ldoc*` resource. A future round that votes this rail through the RSC has to look up `ldoa2`; a similar-looking
name would return no resource and fail without an error.

### H6. What carries it, and what is still unmeasured

The build compiled exactly these bytes: the assembled `kits/dby_w09/DbyBattery.cpp` is byte-identical to this
commit's `package/DbyBattery.cpp` (md5 `123bd83afbd1f65655a8ad4c99e89d87`), under the recorded
`IOPlatformExpert.cpo.json` command plus the board warning set (`-Wall -Wextra -Werror`,
`scripts/build-gop-legacy-display.py:306`, replayed for this file at `:493-496`), and the object is a
389,776-byte Mach-O 64-bit arm64 object. A standalone replay of the same command with clang-24 and the real
XNU and IOKit headers answers `-fsyntax-only` and a real `-c` with exit 0 and no diagnostics. The
kernel-then-payload entry published `kernel_sha256`
`27ad27fc406483144b1f07c9922326236cf664ffd7dcc791801777648528c636` and `payload_sha256`
`74bd1963620162e84f2224adb5f87254729197a55245007828833f6056bd28cc` for a 218,103,808-byte image, and the
new format strings (`pd tail frame#`, `pdphyrq at=`, `pdphyrq latched at=`, `pd tail poke#`,
`pd tail done frames=`, `pd tail take failed`) are in both the object and that image.

None of it is a device result. The payload report still says `hardware_tested: false`; no boot has printed a
`pd tail` or `pdphyrq` row; whether a hot-plug lands inside sixty seconds, whether the latched status at `0x18`
reads non-zero (once the address is corrected) on this unit, whether the poke's rotating id is answered, and
whether the `lat` names match the bits (H2) are all open. The instrument exists; the rows do not.

## I. The request round: a contract is asked for, and two red lines are crossed

This section is appended on the terms of G and H: code, host checks and one built image, not a device
reading. It is the first round in which `package/DbyBattery.cpp` asks a source for a contract instead of
only listening to one, and it supersedes three sentences of H - the latch address in H2, the unchanged
write set in H4, and the interval H1 records. The diff against `3ed570b` is 917 insertions and 165
deletions in that one file, which is the whole commit.

### I1. The mechanism: caps, choice, RDO, Request, Accept, PS_RDY

A `Source_Capabilities` - data message type 1 with a non-zero object count in header bits 14:12 - is
walked object by object, and only a Fixed PDO (type 0) with a non-zero voltage and a non-zero maximum
current counts as an offer. The choice is the highest voltage inside 9.000-9.500 V; if nothing falls in
that band, the 5 V object in 5.000-5.200 V with the largest current. The ceiling is the sink's own table
and not the source's: the 9 V operating current is `min(the object's maximum, 1500 mA)` and the 5 V one
`min(the object's maximum, 2000 mA)`, the 9 V/1.5 A and 5 V/2 A this unit's device tree declares.

The Request's data object follows the RDO layout the same header page documents: object position 1-based
in bits 31:28, USB Communications Capable in bit 25, No USB Suspend in bit 24, operating current in bits
19:10 and maximum in bits 9:0, both in 10 mA units. The header is `0x1042 | msgid << 9` - one data object,
revision 1 (PD 2.0), power role 0 (sink), data role 0 (UFP), type 2 - and its two bytes are stored low
first at 0x60/0x61. The MessageID comes from `pdNextMsgId()`, the single counter every frame shares,
because the Request must carry the id *after* the `Get_Source_Cap` it answers and a source drops a repeated
id as a retransmission. `TX_SIZE 0x42` keeps the address it always had and takes a second value: `0x01`
(2 header bytes - 1) for every control frame, `0x05` (2 header + 4 data - 1) for this one data-object
frame. The object itself is written to `0x62..0x65`, little endian, low byte first (`:2302-2306`).

The reply is followed to the end: `Accept` (3) opens the second 500 ms window and `PS_RDY` (6) makes the
contract, with the row printing the voltage and current the Request asked for. A `Reject` (4), `Wait` (12)
or `Not_Supported` (16) is printed and *nothing is re-sent* - the answer to a refused Request is to wait
for the source's next capabilities, not to try another PDO. A `PS_RDY` also stops the tail's 8 s pokes and
clears `pdAwaitCaps`; the window keeps listening and would still answer a *new* `Source_Capabilities`,
because that is a renegotiation and not a retry. No `Soft_Reset` and no `Hard_Reset` is ever sent.

### I2. One answer path replaced five copies of "take the frame"

The first independent review failed this work on one point (P0), and it was a path rather than a parser:
stage B - the one place a healthy source is *guaranteed* to answer, because it answers the probe's own
`Get_Source_Cap` - took the frame and dumped its hex without replying. A source waits `tSenderResponse`
(24-30 ms) for a Request and then resets the port, so on every boot a compliant charger was being reset by
this file and the recovery then produced more resets. Stage A and the tail carried the same shape, and the
Request could only ever go out from whichever of them happened to run first.

The fix separates the four steps and makes every caller use them: `pdTakeFrameFast()` (`:2253`) is the
hardware take and prints nothing; `pdChooseCaps()` (`:2437`) is pure memory and prints nothing;
`pdAnswerCaps()` (`:2488`) chooses and stores the Request; `pdCapsRows()` (`:2506`) is the only printer. All
five places now go through that path: stage A's stale token (`:1797`), stage B's own answer (`:1834`), the
tail's ordinary 10 ms poll (`:2714` through `pdTailToken()`), the tight 500 ms window a poke opens (the same
`pdTailToken()`), and the handshake's wait (`:2581`, which shares the take and `pdAnswerCaps()` and keeps
its own Accept/PS_RDY rows). The old `pdTakeFrame()` and `pdHex()` are deleted from the file, not renamed
and kept.

Three other defects were fixed in the same round. A received Hard Reset used to be answered by a 1700 ms
blind sleep that woke after the source had already re-announced its capabilities, so the caps sat latched
and unanswered and the recovery manufactured the next reset; `pdHardResetRecover()` (`:2378`) now writes the
vendor's own enable pair - a read-modify-write 0 -> 1 edge on 0x46 with the other seven bits carried through
both stores unchanged, 0x4C = 0x21, 0x4B = 0 - then waits 50 ms and returns, leaving the tail's polls
listening when the announcement arrives. The tail asks on its own only after 2 s with no frame of any kind
(`kPdQuietAskMs`). "No logging inside the window" became a mechanism: `pdQuiet` gates the ladder diagnostics
in `writeByte()`/`readByte()` on `changed && !pdQuiet` (`:1025`), every return path clears it, and
`pdAnswerFrame()` clears it once more unconditionally so it cannot stick. A failed take now attempts the
0x4B release on every early path (best effort, its verdict printed as `rel=`), and consecutive failures
back off 50 polls, then 200, then write the receiver off - at most three "take failed" rows and one
"rx stuck" row, which is what keeps a broken receiver from flooding a ring that holds a few hundred lines.

The tail's interval is 10 ms, not 100 ms (`kPdTailPolls = 6000`, `kPdTailMs = 10`, `:572`), and H1's
`600 x 100 ms` is superseded: a hand-plugged charger announces itself with a single `Source_Capabilities`
and waits 24-30 ms for the Request, so a 100 ms poll answers structurally outside the budget. The window is
still 60 s, and a read of 0x4A is still made once after it, not once per poll.

### I3. The latch address moves from 0x11 to 0x18, and 0x14 is never written

H2 recorded that this version read `0x11` for the latched status and called it an implementation error;
this commit is that correction. `kAdPdIntLatchedSts` is `0x18` (`:434`), `INT_LATCHED_STS`; `0x11` is
`INT_SET_TYPE`, an edge/level configuration byte, and `0x14` is `INT_LATCHED_CLR`, a write-one-to-clear
register that is never written here because a clear would destroy exactly the history the read exists to
recover (`drivers/spmi/spmi-pmic-arb.c:655-664` names all four offsets). The bit names the decode uses
remain the device tree's eight interrupt names in order - bit0 `sig-tx`, bit1 `sig-rx`, bit2 `msg-tx`,
bit3 `msg-rx`, bit4 `msg-tx-failed`, bit5 `msg-tx-discarded`, bit6 `msg-rx-discarded`, bit7 `fr-swap` -
and that order is still an inference from the DT, not a measurement one name at a time. The pair is read
before the open, when the tail closes and after every Request that leaves (`pdIntRow()`, `pdTxLatchRow()`),
and never written.

### I4. The two red lines, and the authorisation that is not in hand

Two boundaries this record had stated are crossed by this commit, and the second one is not covered by the
authorisation this file holds:

```
「不发任何数据对象」        「0x62 永不写」
```

The file now sends one data object - the Request's RDO - and writes its four bytes at `0x62..0x65`. The
reason is structural rather than convenient: a `Request` is a frame with exactly one data object, the
object starts at 0x62, and without it there is no 9 V contract and no PD charging to observe at all. The
alternative was a probe that can ask a source for its capabilities and never answer them.

The owner's authorisation so far is *extend the write set to the PD PHY*, and sending a data frame is
strictly outside that sentence. This commit's state is therefore: the code is written, host-compiled with
zero diagnostics, and built into `payload-request4.img` (sha256 `7948ee64…`, kernel `295b8bb9…`), and **no
owner authorisation to write a data object exists yet**. The record update this section and the `power`
findings belong to is the first thing that was owed; it is not that authorisation. The payload carrying
`Request` must not be flashed until the owner's authorisation is given and written into `porting.toml` as
its own entry.

**Update, 2026-12-01 11:57.** Everything above describes the state at 2026-12-01 04:0x and is kept as that
history. At 2026-12-01 11:57 the owner explicitly authorised writing the PD data object at `0x62..0x65` - the
four bytes of the `Request`'s RDO - and therefore sending a `Request` frame and attempting the 9 V contract,
and the authorisation is recorded in `porting.toml` as its own findings entry in the `power` area rather than
inside a limit. The sentence above that the payload must not be flashed is lifted at that moment, and the
image the authorisation is executed with is `payload-request6.img` (payload sha256 `e061d788…`), written to
the `preload` partition and to no other. The scope is exactly those four bytes and that one frame: the
interrupt enable `INT_EN_SET 0x15`, `0x11` (`SET_TYPE`), `0x14` (`LATCHED_CLR`), `0x16` (`EN_CLR`), any write
in the TYPEC block at peripheral `0x15`, VADC/ADC5 including the `0x42..0x47` sequence a VBUS voltage reading
would need, the PM8150 RPMh regulator `ldoa2` that powers this PHY at 3.072 V, and `userdata` all stay
unauthorised, each needing its own sentence before it is written. And it is an authorisation, not a
measurement: no boot has printed `pd ps-rdy`, no contract has been observed, and `hardware_tested` stays false
for this image.

`0x42` is the one place where "the write set grew" needs a qualifier, and it is not a new address: the size
register keeps its address and its values grow from `0x01` to `0x01` or `0x05` - a control frame or a frame
with exactly one data object. That is a second call site, not a new address. The rest of the list is
unchanged: `{0x40 through pdShape()'s masked read-modify-write, 0x42, 0x44, 0x46, 0x4B (0x00 only), 0x4C,
0x60, 0x61, 0x62..0x65}`, and `0x11`, `0x14`, `0x15` and `0x16` are written nowhere.

### I5. The two independent reviews: FAIL first, then PASS-WITH-MINOR

The first round failed on the P0 of I2 (stage B did not answer) and on one P1 (the 1700 ms blind sleep
would amplify a reset into a loop). The second round, against the corrected tree, returned
PASS-WITH-MINOR: all six must-fix items were confirmed closed and it raised no P0. The P1/P2/P3 it added
were then fixed in a third revision, which is the tree this commit carries: the handshake type-checks a
data message before treating it as capabilities, a failed take releases 0x4B and backs off instead of
re-reporting the same frame, and a contract stops the pokes. The PASS-WITH-MINOR verdict predates those
three edits; what covers the final bytes is the compile and the write-set audit of I6, not a third
protocol review.

### I6. What was checked without the tablet

Compile: the recorded `IOPlatformExpert.cpo.json` command replayed with clang-24, the real XNU and IOKit
headers and the board warning set (`-Wall -Wextra -Werror` plus its `-Wno` list, the recipe
`scripts/build-gop-legacy-display.py:306` appends and `:493-496` uses for this file) answers both
`-fsyntax-only` and a real `-c` with exit 0 and an empty log. The object is a 425,480-byte Mach-O 64-bit
arm64 (magic `0xfeedfacf`, `cputype 0x0100000c`), and it was built from a staged copy whose md5
`2544a93bb7bc3d902f4c8fdcdad27d45` is byte-identical to this commit's `package/DbyBattery.cpp`, 3,482
lines.

Write set: every `writeByte()`/`maskedWrite()` call that addresses the PD PHY covers exactly
`{0x40 (only through pdShape()'s masked read-modify-write), 0x42 (0x01 and 0x05), 0x44 (0x00 and 0x61),
0x46, 0x4B (0x00 only), 0x4C (0x21), 0x60, 0x61, 0x62..0x65}`. `0x11`, `0x14`, `0x15` and `0x16` are
written nowhere; the interrupt pair `0x10`/`0x18` is the only address outside `0x40..0x9d` this path reads,
and it is never written.

Image: the kernel-then-payload entry published `payload_sha256`
`7948ee64931cfbab38ebe2bf3812129509267fc3165771b5427d0c09d639f7ba` for a 218,103,808-byte
`payload-request4.img` and `kernel_sha256`
`295b8bb9157934458054d5299275ba43398c11f264afe101481db8562ccf33c2` for the kernel it linked, with
`dby-pd=1` and `dby-battery=2` on the 55-argument line. The embedded kernel's own hash differs from the
built one (`payload_kernel_sha256 93f9837e…`), which is the host-to-host non-reproducibility this record
already documents and not a different input. The report still says `hardware_tested: false`.

### I7. Seven assumptions, and what each one would change

| # | assumption | what a wrong answer changes |
| --- | --- | --- |
| 1 | The PHY answers a received frame with GoodCRC in hardware | This file builds only types 7 and 2 and never one; if software must send it, a compliant source retransmits and finally hard-resets. The fallback is one control frame (type 1, `TX_SIZE 0x01`) and needs no new write address. |
| 2 | `0x18` is `INT_LATCHED_STS` and the eight bit names match the hardware | The `lat=` decode is an inference from the DT interrupt order; a wrong name misreads which side of the link failed. |
| 3 | Reading `0x4B` may consume the token it reports | The one `0x4A` read after the polls exists only to separate "the block latched something and the read ate it" from "nothing arrived", and neither history has been seen. |
| 4 | `RX_STATUS[2:0]` reports a Hard Reset as a non-SOP frame type | If it does not, a reset would be parsed as a message header and could be answered with a Request. |
| 5 | The block accepts `TX_SIZE 0x05` with its object at `0x62..0x65` | A block that wanted a burst store or another size would put a malformed Request on the wire while both stores still answered DONE. |
| 6 | The answer fits `tSenderResponse` 24-30 ms: 13+N transactions plus the 3 ms settle | Four fixed take stores plus N frame bytes plus nine Request stores is arithmetic; one SPMI transaction's real duration has never been measured on this board. |
| 7 | The source re-announces caps inside the tail's 2 s wait after a hard reset | If it does not, the tail asks once, and where that ask lands against the source's own timer is unmeasured. |

### I8. What only the tablet can answer

No row of this round has ever been printed: `pdphyrq`, `pd src-cap`, `pd chose`, `pd request sent` and
`pd ps-rdy` are format strings in a compiled object and in one payload, and the report still says
`hardware_tested: false`. The first boot that runs this code answers, in this order: whether the latched
bits say the front end heard anything (with `msg-tx` set and an `Accept`, a real PD source answered the
Request); whether the three `Get_Source_Cap`s are answered at all
(`pdphy tx no-answer attempts=3 ack=0x00 status=0x00` says they are not); whether a hot-plug inside sixty
seconds produces a frame; and whether the exchange ends in `pd ps-rdy ... contract=9000mV/1500mA`. A
`lat=0x00` after a hot-plug says nothing until assumption 2 is tested. Nothing in this section authorises
a flash; I4 does, and it says not yet.

## J. The fifth round: a false premise removed, and a contract still out of reach

This section is appended on the terms of G, H and I: code, host checks and one built image, not a device
reading. It records the five repair rounds that followed `28b3244` - the commit I describes - and the
independent reviews that produced them. The diff against this branch's HEAD (`fcde7b8`) is 178 insertions
and 32 deletions in `package/DbyBattery.cpp`, 3,628 lines, and that file is the whole of the code change:
`03a3f80` and `fcde7b8` between them touched only the record. No authorisation moved (J6), no payload was
flashed, and every row this code can print is still a format string rather than an observation (J9).

### J1. The MessageID check rested on a false premise, and this commit deletes it

The previous revision added a validation: an incoming `Accept`, `PS_RDY`, `Reject`, `Wait` or
`Not_Supported` whose header MessageID did not equal the id of this sink's `Request` was judged stale and
discarded. **The premise of that check is wrong.** USB PD numbers each port's *own* transmissions; the id
is a per-port send sequence, not an echo of the requester's id, and comparing the two is not a rule the
protocol has.

The evidence is the same in both implementations this record already cites for everything else. Linux
tcpm sends every frame with `port->message_id` and advances it only after a send completes (on the
GoodCRC), keeping the id of what it *receives* in a separate `rx_msgid`. ChromiumEC's `send_control()`
takes `pd[port].msg_id`, `pd_transmit_complete()` calls `inc_id()` only on success, and the id of a
received frame goes to `last_msg_id`, where it is used for duplicate discard and nothing else. PD 1.3
§6.7.1 requires each SOP* to keep only the last MessageID *received*; the one place the specification
does require a frame to carry the id of the frame it answers, and the answerer to have that id checked,
is **GoodCRC** - and GoodCRC is the PHY's message, not a policy message.

The consequence was reasoned out before any boot, and it is worse than a stable failure. When the
`Request` leaves, it carries the next number of *this sink's* counter (id 2 in the exchange this round
walked through); an ordinary charger answers with its *own* counter, which is very often 0 or 1, because
that port has barely transmitted. A perfectly legal `Accept` is then judged stale, `pdHandshake()` waits
out its window and the row says `pd handshake timeout`; the contract never forms on this side even though
the source believes it formed, and the tail then re-sends `Get_Source_Cap` every 8 s to a source that is
already in contract with us. The failure is **intermittent**, not deterministic: it passes on the boots
where the two counters happen to coincide, which is exactly the shape that is hardest to diagnose from a
handful of captures.

What replaces it is the rule the specification actually states - **discard a repeated frame**. A new
member `int pdRxLastId = -1` (`:976`) holds the last MessageID received on SOP, and `pdDuplicateRx()`
(`:2597`) applies it in both receive paths, `pdHandleFrame()` (`:2649-2652`) and `pdHandshake()`
(`:2729-2734`), after the header is parsed and *before* any state-machine action. An id equal to the
recorded one prints one row, `DbyBattery: pd duplicate id=%u type=%u at=%us`, and returns without moving
the handshake; any other id is recorded and the frame proceeds exactly as before. Two implementation
details are load-bearing rather than cosmetic:

* **The GoodCRC exemption tests `type` AND object count** (`n == 0u`, `gcnt == 0u` at `:2649` and
  `:2729`). GoodCRC is control type 1 and `Source_Capabilities` is data type 1; exempting "type 1"
  alone would have removed every capabilities frame from the duplicate rule, which is the opposite of
  what the rule is for.
* **A hard reset clears `pdRxLastId` to -1** (`:2445`, inside `pdHardResetRecover()`). A source restarts
  its own counter when it resets, so the first frame after a hard reset can legitimately repeat the id
  this sink saw immediately before it. Without the clear, that first `Source_Capabilities` would be
  eaten as a duplicate and the recovery would be deaf by construction.

What the duplicate rule still catches is what it should: a source that retransmits because it never saw
our GoodCRC, and a `Source_Capabilities` that arrives twice. What it can no longer do is reject a
response for carrying the source's id instead of ours.

### J2. The stand-down is counted in polls, and nowhere else

The previous revision tied the decrement of `pdTakeBackoff` to the *token* event, while `pdTailToken()`
is only called when a token is set. The common failure is a take that fails but *releases* (`rel == 0`):
the token is already clear, the stand-down value is frozen at 50 or 200 polls, and the next frame - which
may be the only `Source_Capabilities` of the boot - sits latched for 0.5-2 s before anyone reads it, far
past `tSenderResponse` (24-30 ms). The back-off was therefore measuring the wrong thing, and it did so
precisely on the failure that must be retried immediately.

The decrement now lives in the poll body and nowhere else: `if (pdTakeBackoff > 0u) --pdTakeBackoff;`
(`:1890`), one occurrence in the whole file, on the 10 ms tail loop. Strikes are counted, and a
stand-down armed, **only when `tf.rel != 0`** - the release failed too, so the token is still set and no
new frame can be latched anyway. When `rel == 0` the whole ladder is cleared and the function returns
(`:2850-2858`), so after such a failure the next frame is taken within one poll, **≤10 ms**, which is
inside the sender's budget instead of two orders of magnitude outside it. The prediction this round makes
is testable on the first boot that prints a `pd tail take failed ... rel=0` followed by a frame: the frame
row's `at=` must be the same second or the next one, never 0.5-2 s later.

The same correction removed a second copy of the decrement that the previous revision had put inside the
tight window a poke opens. That loop re-reads `0x4B` with **no sleep** after a token, so fifty fast reads
would have consumed a 0.5 s stand-down in microseconds and the sentence "the back-off is measured in
10 ms polls" would have become false. There is no decrement there now, the comment at `:1917-1922` says
why, and the arrangement is safe in the other direction as well: while `rel != 0` the buffer is
software-owned and no new frame can be latched, so a stand-down that runs a little long costs no frame.

### J3. A written-off receiver is no longer written off for the boot

The previous revision latched `pdTakeStuck` for the remainder of the boot. One stuck take therefore made
the probe permanently deaf - including the hard-reset recovery, which can only be reached *through* a
take, so the recovery was unreachable exactly when it was needed. The write-off now lasts one stand-down:
after the third consecutive failure the tail stops for `kPdTakeStuckPolls = 200` polls (`:532`, 200 x
10 ms = 2 s) and then **forces one retry**. A retry that succeeds prints `pd rx recovered at=%us
strikes=%u` and clears every piece of ladder state (`:2841-2848`); a retry that fails is silent, buys
another 2 s and leaves the already-printed `pd rx stuck` row as the only sign of the episode
(`if (!pdTakeStuck)`, `:2862-2866`). The silence is a member rather than a flag argument passed four
levels deep: `pdRetrySilent` is set only for the forced retry (`:2837`) and gates the take-failed row
(`:2618`).

### J4. One row budget for the ladder - and what it does not cover

`recovered`, `stuck` and `duplicate` were outside the budget the `take failed` row obeyed, so a receiver
that alternated "fail, recover, fail, recover" could print about 127 rows in the 60 s window and push the
rows that explain the boot out of the SHLOG message region (32 blocks, about 128 KB). `kPdTakeRows = 6`
(`:538`) is now issued through `pdTakeRowAllowed()` (`:2577`) and shared by **all four** kinds of ladder
row - take failed, rx stuck, rx recovered, duplicate - and the first refused row prints the single notice
`DbyBattery: pd take rows capped; later ones are silent` (`:2581`).

The ceiling this establishes is **6 + 1 = 7 rows per 60 s window, and that bound covers the ladder rows
only.** It does **not** cover the evidence rows that grow with the number of frames - `pd tail frame#`,
`pd src-cap`, `pd tail poke#` and the `pd re-request` row (J7, minor 2) - which are deliberately outside
the budget because they are the measurement. A window that sees many frames prints many of them; what
cannot happen is a broken receiver spending the ring on the ladder.

### J5. Five review rounds, three FAILs - and one of the FAILs was the instruction

| round | verdict | the substantive problem it caught |
| --- | --- | --- |
| 1 | **FAIL** | stage B took a `Source_Capabilities` and did not answer it with a `Request`, and stage B is the one place a healthy source is guaranteed to answer; a compliant charger waited `tSenderResponse` and then hard-reset the port on every boot. |
| 2 | PASS-WITH-MINOR | the handshake did not type-check a data message before treating it as capabilities, and a failed take did not release `0x4B`, so 6000 polls would have written one row each into a 128 KB ring. |
| 3 | **FAIL** | the stand-down counter's unit was wrong: decremented on a token event that a successful release had already cleared, which froze 50/200 polls and delayed the only caps by 0.5-2 s (J2). |
| 4 | **FAIL** | **the review refused the author's instruction**, not the implementation: PD MessageID is not an echo of the requester's id, so the check that had been ordered was itself the defect (J1). |
| 5 | PASS-WITH-MINOR | three fixes confirmed present; the duplicate rule does not kill a legitimate `Source_Capabilities`; five minors, none blocking (J7). |

Three of the five rounds returned FAIL, and the fourth round's P0 was an error of **instruction**, not of
implementation. The instruction came from this record's author, in the round that followed review 3: add
a check that a control response carries the MessageID of the `Request` it answers, and treat a mismatch as
stale. The reviewer refused the premise and answered it with the protocol's own numbering rule - tcpm's
`port->message_id`, ChromiumEC's `pd[port].msg_id`, PD 1.3 §6.7.1, and GoodCRC as the only id the
specification echoes - which is the evidence J1 now carries. That is the first round in this branch where
a review finding was itself the defect, and it is recorded as the author's mistake rather than as a bug
found in the file: had the check stayed in, the fix for it would have been a regression introduced from
the review's own answer. The lesson this section takes from it is narrower than "reviews are wrong" and
wider than "be careful": a reviewer can reject an instruction, and a round that treats its own order as
evidence is a round that ships the order's errors.

### J6. The two red lines of I4, and the authorisation that is still not in hand

I4 recorded two boundaries this record had stated, and that both were crossed by the request round: the
file sends one data object and writes its four bytes at `0x62..0x65`. Neither boundary has moved back and
neither has been authorised since. The owner's authorisation is still exactly *extend the write set to
the PD PHY*, and:

> writing `0x62..0x65` (the RDO data object) and sending a data frame remain outside that authorisation,
> so a payload carrying `Request` **must not be flashed** until the owner authorises it explicitly and
> that authorisation is recorded in `porting.toml` as its own entry.

This commit adds no write byte at all - 0 `writeByte()`/`maskedWrite()` calls added and 0 removed
against HEAD, and the PD PHY address set is unchanged - but that is a statement about the diff, not about
the authorisation. The code that would ask for a 9 V contract has been in the tree since `28b3244`, the
payload that carries it exists, and **landing this round in Git is not authorisation to flash.** The
`power` findings entry that accompanies this section is also not that authorisation; it is the record
update that was owed. A flash needs the owner's sentence and its own `porting.toml` entry first, exactly
as I4 said.

On 2026-12-01 the owner took the other branch of that decision: **he does not authorise writing a data
object.** The image that will actually be flashed is a read-only variant - no `0x62..0x65` write and no
`Request` frame - and the `Request` implementation in this commit stays in the repository as the basis of
a later stage rather than as the content of this on-device round. In the language the decision was taken:

> 2026-12-01 04:0x，owner 选择不授权数据对象写入，实际刷机走只读变体；本提交的 `Request` 实现保留在仓库中作为后续阶段的基础，但不作为本次上机内容。

That does not retract a sentence above: a payload that sends a data object still has no authorisation,
and the `porting.toml` entry that would constitute one still does not exist. It only records that this
round does not depend on it - the question the branch has been waiting on is read-only in the literal
sense (does a source answer the probe, and does the receive path work), and a payload that never writes
`0x62..0x65` can answer all of it. What the on-device round therefore proves, if it proves anything, is
the receive ladder and the reply path up to the point where a `Request` would leave; the negotiation
itself remains a host-compiled artefact until the owner's sentence exists.

**Update, 2026-12-01 11:57.** The paragraphs above record the 2026-12-01 04:0x decision and are kept as that
history rather than rewritten. At 2026-12-01 11:57 the owner took the branch this section left open: he
explicitly authorised writing the PD data object at `0x62..0x65` - the `Request`'s four RDO bytes - and
therefore sending one `Request` frame and attempting the 9 V contract. That is the entry I4 and this section
said was owed, and it is written into `porting.toml` as its own findings entry in the `power` area; the
read-only variant described above is no longer the image this round executes, and `payload-request6.img`
(payload sha256 `e061d788…`) is written to `preload` and to no other partition. The boundary the authorisation
does not cross is repeated here so it cannot be read as wider than it is: `INT_EN_SET 0x15`, `0x11`
(`SET_TYPE`), `0x14` (`LATCHED_CLR`), `0x16` (`EN_CLR`), any write in the TYPEC block at peripheral `0x15`,
VADC/ADC5 including the `0x42..0x47` sequence a VBUS reading would need, the PM8150 RPMh regulator `ldoa2`,
and `userdata` remain unauthorised, each needing its own. It is still an authorisation and not a result: the
rows this section names as missing - `pd ps-rdy`, a contract, any current attributable to PD - are still
missing, and `hardware_tested` stays false until one prints.

### J7. Five known minors, deliberately kept

1. `pd duplicate` (and the `capped` notice it can trigger) prints before `pdQuiet` is cleared, which
   literally violates the "no printing between token and Request" discipline this record states for the
   answer window. The frame that produces it has already released its buffer and owes no answer, so the
   `tSenderResponse` window is untouched - the row costs console time and not protocol time.
2. The `pd re-request` row (`:2764`) is outside the row budget. It prints at most once per answered
   `Source_Capabilities` seen inside a handshake, and it is accounting for a renegotiation.
3. The phrasing of item J2's second half is imprecise about its own diff: the change is "per-token ->
   per-poll", and the tight window never had an independent decrement line of its own in the previous
   revision either - the deletion is of one line inside a comment-justified block. The effect is the one
   stated (the stand-down can no longer be consumed by fast reads); only the description of what was
   deleted is looser than the diff.
4. A repeated `Source_Capabilities` postpones the 2 s silent ask by one quiet period. It is bounded by
   the wait itself and cannot repeat without end, because the repeat is what the duplicate rule counts.
5. If the PHY does not answer a received frame with GoodCRC in hardware, and the source's id therefore
   does not advance, the duplicate rule weakens the 8 s ask's ability to recover a session the PHY cannot
   complete on its own. **This is a hardware dependency, not a code defect.** Assumption 1 of I7 is
   exactly this question, and it is still unmeasured.

All five are kept on purpose; this is a decision, not an omission. None of them changes whether the
protocol can form a contract, and every rebuild is another chance to introduce a defect - this branch has
already spent two rounds on "fixed one thing, broke another" (the round-4 premise, and the stand-down
unit). The five are therefore recorded rather than patched, and a future round that changes one of them
has the reason it was left alone in front of it.

### J8. What was checked without the tablet

Compile: the recorded `IOPlatformExpert.cpo.json` command replayed with clang-24, the real XNU and IOKit
headers and the board warning set (`-Wall -Wextra -Werror` plus its `-Wno` list, the recipe
`scripts/build-gop-legacy-display.py:306` appends and `:493-496` uses for this file) answers both
`-fsyntax-only` and a real `-c` with exit 0 and no diagnostics at all. The object is a **429,400-byte**
Mach-O 64-bit arm64, and it was built from a staged copy of this commit's `package/DbyBattery.cpp`.

Write set: 0 `writeByte()`/`maskedWrite()` calls added and 0 removed against HEAD, and the address set is
byte-identical to HEAD - `{0x40` through `pdShape()`'s masked read-modify-write, `0x42`, `0x44`, `0x46`,
`0x4B` (`0x00` only), `0x4C`, `0x60`, `0x61`, `0x62..0x65`}`. Nothing new is written and nothing that
was written is gone.

Image: the kernel-then-payload entry built `payload-request6.img`; `payload.img` is
`e061d7888b3711166978d72b95700852994f34ad95b81ecd713138402ec2ebf1` and `kernel_sha256` is
`d17f5d3e382ab6a5a3f83a8aaa55646695ec93ad57221d3551f47a86433fea52`. `strings` over the built artefacts
answers the two questions this round's diff asks: `pd stale control` occurs **0** times (the
premise-based check is gone) and `pd duplicate` occurs **1** time (the replacement is present). The image
is not in this repository and none of these hashes is a device result.

### J9. What only the tablet can answer

`hardware_tested` is still false, and no row of this round has ever been printed: `pdphyrq`, `pd
src-cap`, `pd ps-rdy` - and now `pd duplicate`, `pd rx recovered`, `pd rx stuck`, `pd take rows capped` -
are format strings in a compiled object and in one payload. Three of the five minors are hardware
questions in disguise rather than code questions: whether the duplicate rule's GoodCRC exemption matches
a PHY that answers in hardware (J7, minor 5), whether a legitimate caps ever repeats an id because the
source did not advance its counter, and whether the row budget of J4 is ever reached in a real window.
The first boot that runs this code answers, in this order: whether a hot-plug inside sixty seconds
produces a frame at all; whether a `Source_Capabilities` is answered with a `Request` and the `Accept`
that follows is *not* rejected - which is the single sentence J1 exists to make true; whether the tail's
frames arrive within one poll of a `rel=0` take failure (J2); and whether the exchange ends in
`pd ps-rdy ... contract=9000mV/1500mA`. Nothing in this section authorises a flash; J6 does, and it says
not yet.

## K. The read-only boot: the first PD frame this port received, and a latch that read zero

`payload-latch.img` is the first image in this port's history that has carried a PD frame in either
direction, and it is the **read-only** variant: it decodes and logs whatever arrives, and it sends no data
object at all, so `0x62..0x65` are not written by this build. This section records the boot, the frame,
what that frame proves and what it does not. It is written after the fact — the commit that carries this
section builds nothing, flashes nothing and changes no code.

### K1. The image, the conditions, and the one provenance fact that must not be blurred

- Image: `payload-latch.img`. `payload.img` sha256
  `26781d7006a47d36410d76043a4a288b86e4d9331218928e45604950f986e55f`, **218,103,808 B**, and
  `kernel_sha256` `276225390474bebc14b45b90631b8f8b0735f287e00f2cb974f02b56eab9acc2`.
- It was built from the **uncommitted** working-tree `package/DbyBattery.cpp` of the checkout that flashed
  it — the read-only variant. The build says so itself, in its own closing row: `pd readonly build: no
  request sent caps=1`. So this boot is evidence about a source file that exists in no commit, which is
  why this section cites rows and an image hash rather than a revision, and why the code change behind the
  variant is owed its own commit.
- Attached supply: an **Apple 20 W USB-C power adapter**, C-to-C — a standard fixed-PDO PD source, not the
  Huawei SCP/FCP head the earlier rounds were attached to. The tablet was cold started.
- The panel row's `time=` was frozen at **78 s**. That is the boot page's own render counter and not XNU
  uptime (see the section on `time=4s`), so it says the render round stopped while the kernel kept going:
  the SHLOG message window kept writing, and that window is where every row below was read from.

### K2. The rows, verbatim

In the order the window offered them, unedited. The stamps are not monotonic — `91.429557` follows
`91.429834` — and they are reproduced exactly as printed.

```
[   91.429744]: DbyBattery: pdphy tx src-cap cfg=0x01 en=0x01 filter=0x21 resid=0 sent=1
[   91.429834]: DbyBattery: pdphy rx size=9 status=0x00 bytes=10 data=61252c910108ded00200
[   91.429557]: DbyBattery: pdphyrq at=post rt=0x00 lat=0x00
[   91.429656]: DbyBattery: pd tail done frames=0 polls=6350 late-ack=0x00
[   91.429902]: DbyBattery: pd readonly build: no request sent caps=1
[   91.430062]: DbyBattery: pd typec vbus=1 cc=1 att=1 rp=3a ori=1 dfp=0 legacy=0 type=ocp
[   91.430095]: DbyBattery: pd typec raw rt=0x10 snk=0x02 sm=0x23 misc=0x39 leg=0x04 apsd=0x01 res=0x02 reads=7
```

The tail's seven pokes follow, and none of them was answered. Every one takes the un-suffixed spelling
(`at=%us`), which is the row the send path prints when it succeeded — the failure spelling carries `rc=`
and `stage=`, and none of these rows carries either — so each poke was stored and left the port.

```
[   30.341633]: DbyBattery: pd tail poke#0 at=8s
[   39.675770]: DbyBattery: pd tail poke#1 at=16s
[   49.025114]: DbyBattery: pd tail poke#2 at=24s
[   58.392082]: DbyBattery: pd tail poke#3 at=32s
[   67.764829]: DbyBattery: pd tail poke#4 at=40s
[   77.124141]: DbyBattery: pd tail poke#5 at=48s
[   86.487004]: DbyBattery: pd tail poke#6 at=56s
```

Immediately after each of the seven, the transmit path reads the interrupt pair, and all seven read the
same two zeroes: `DbyBattery: pd tx-latch at=after-poke rt=0x00 lat=0x00`.

### K3. What the frame is: one header, two objects, and arithmetic that leaves nothing to taste

`data=61252c910108ded00200` is ten bytes, which fits exactly: a two-byte header and two four-byte data
objects (eight bytes of objects). Header `0x2561`, little endian `61 25`:

| field | expression | value | reading |
| --- | --- | --- | --- |
| object count | `(0x2561 >> 12) & 7` | `2` | two data objects, 2 + 8 = 10 bytes |
| MessageID | `(0x2561 >> 9) & 7` | `2` | the *source's* own counter, not an echo of ours |
| power role | `(0x2561 >> 8) & 1` | `1` | bit 8 is Port Power Role, `0` = Sink / `1` = Source, so the peer is the **Source** |
| specification revision | `(0x2561 >> 6) & 3` | `1` | PD 2.0 |
| message type | `0x2561 & 0x1f` | `1` | **`Source_Capabilities`** |

**Correction, 2026-12-01.** This table first printed the power role as `0` while claiming in the same row
that the peer was the Source, and it was wrong twice: `0x2561 >> 8 = 0x25` ends in `1`, so the bit is `1`
and not `0`; and header bit 8 is the Port Power Role, defined `0` = Sink / `1` = Source in the PD
specification, so `1` is the value that carries the reading. The corrected expression is
`pwr = (0x2561 >> 8) & 1 = 1` → the peer is the Source. The conclusion is unchanged — so are the two PDO
decodes, the Apple 20 W identification and the RDO in K8 — because what the wrong bit broke was the
evidence and not the result: a reader who applied this document's own `0 = Sink / 1 = Source` rule to the
old `0` would have concluded the far end was a Sink and had reason to distrust the whole decode. The other
four header fields were recomputed in the same pass and are correct as printed: object count `2`,
MessageID `2`, revision `1`, type `1`. The object size in the sentence above the table was corrected in the
same pass for the same reason: a PD data object is four bytes, so two of them are the eight bytes that make
the frame ten, and the sentence first read `two eight-byte data objects`, which would have been eighteen.

The MessageID is worth its own sentence because it is the mistake J1 removed: `2` is the source's next
transmission number, and a sink that matched it against the id of its own `Get_Source_Cap` would have read
a legal frame as stale. Nothing here counts as a duplicate match.

Object #1, `2c 91 01 08` = `0x0801912C`:

| field | expression | value |
| --- | --- | --- |
| supply type | `(>>30) & 3` | `0` Fixed Supply |
| unconstrained power | bit 27 | set — an external supply, not a battery |
| voltage | `((>>10) & 0x3ff) * 50 mV` | `100 * 50` = **5000 mV** |
| maximum current | `(& 0x3ff) * 10 mA` | `300 * 10` = **3000 mA** |

⇒ **5 V / 3.0 A**.

Object #2, `de d0 02 00` = `0x0002D0DE`:

| field | expression | value |
| --- | --- | --- |
| voltage | `((>>10) & 0x3ff) * 50 mV` | `180 * 50` = **9000 mV** |
| maximum current | `(& 0x3ff) * 10 mA` | `222 * 10` = **2220 mA** |

⇒ **9 V / 2.22 A**.

Those two pairs are the Apple 20 W USB-C power adapter's published output — 5 V 3 A and 9 V 2.22 A — so
the far end is identified as a standard fixed-PDO PD source and not a private-protocol head. The
arithmetic above is done by hand from the ten `data=` bytes, so it is repeatable from the row without
trusting a decoder; the read-only variant computes and prints the RDO a `Request` would have carried, and
that row is not part of this argument because the RDO in K8 is also computed by hand.

### K4. What the rows establish, and where the boundary is

Established, each with the row that carries it:

1. **The transmit path works.** The source answered *this* file's `Get_Source_Cap`. A PD source sends
   `Source_Capabilities` on attach, after a reset, or in answer to a `Get_Source_Cap` and never on a timer
   (section F3). The boot-time attach was long gone: the PHY is not enabled until roughly uptime 22 s
   (`pd tail poke#0 at=8s` prints at 30.3 s, so the tail opened near 22 s), while the source's own
   post-attach send budget is about five seconds (`PD_T_NO_RESPONSE` 5000 ms over `PD_T_SEND_SOURCE_CAP`,
   about 33 attempts). A caps table at 91 s can only exist because our control frame was received.
2. **The receive path works.** Ten bytes came back complete: `bytes=10` is what the take read, `size=9` is
   the size byte's count-minus-one, and `status=0x00` with `reads=7` says the framing was clean. `resid=0`
   says stage A had found no stale byte in the FIFO, so this frame is the answer to the frame just sent
   and not a leftover. `sent=1` is stage B's poll seeing a latched frame — the row's own definition.
3. **The peer is a real PD source**, and the frame is internally complete — two declared objects, two
   decoded, ten bytes accounted for (K3).
4. **GoodCRC is produced by the PHY in hardware.** This is the assumption this document carried as its
   head risk — I7(i) listed it first because, if it were false, every compliant source would retransmit
   and finally reset, and this file would have to build the control frame itself. It is now measured, and
   one frame proves it: the source treated the `Get_Source_Cap` as *validly received* and replied to it. A
   source discards a frame whose `GoodCRC` it never saw, so the reply is evidence that the ack went out;
   our file builds no `GoodCRC` and has no register that could have sent one, so the ack came from the
   block. `0x62..0x65` are not written by this build, so nothing about a data object rides on this.
5. **`FRAME_FILTER = 0x21` means "set bit receives", as F recorded.** If a clear bit had been the enabling
   value, this frame could not have entered the receiver; `filter=0x21` is a read-back and the frame
   arrived with it in place.
6. **The earlier `sent=0` rows were a property of that boot's peer, not of this port.** The explanation (b)
   of that earlier entry — the BMC transceiver unpowered, because this file never touches `vdd-pdphy` — is
   excluded for this image: a block that received a frame and had it accepted with a `GoodCRC` that the
   source honoured has a working front end. Explanation (a) is not generalised: nothing here says the
   Huawei head speaks PD, and the earlier entry was right to refuse that conclusion. What is settled is
   narrower and is exactly what that entry would not claim then — the empty result belonged to the far end.

Not established, and not to be written as established:

1. **`Request` → `Accept` → `PS_RDY` has never run.** This variant sends no data object by design. No part
   of a contract has been requested, granted or observed, and no charging current is attributable to PD in
   this boot.
2. **The interrupt-latch criterion is unavailable** (K6, and it is a limit in the record because a real
   event left the registers at zero).
3. **Whether a hard reset returns this link to a negotiable state** is not decided by these rows (K7).
4. **The closing port rows are not decoded bit by bit.** `type=ocp` and `misc=0x39` are traces of the
   reset/power cycle this round went through, recorded raw (K7).
5. **The bit order of `0x18` against the DT interrupt order** is still unobserved, and this boot weakens
   rather than strengthens it.

### K5. Why this frame is the `GoodCRC` proof, and what it is not

The chain is short and each link is either measured or documented. Our file stores one control frame into
the transmit FIFO (`0x60`, `0x61` header, `0x42` size, `0x44` send) and never touches the receive ack. The
source received it — no other reading produces a caps table at 91 s (K4.1). For a source to act on a
received frame it must first have transmitted `GoodCRC`, because the sender-side rule is that a frame the
receiver does not acknowledge is discarded and the message is retransmitted; a source that never saw the
ack would have gone on retransmitting an unanswered `Get_Source_Cap` rather than answering it. So the
`GoodCRC` exists, this file did not build it, and `sent=1` is the block's own report that a frame was
latched. The one thing this does **not** say is which interrupt bit reports it: the latch pair read `0x00`
through the whole boot, which is the next subsection and not a footnote.

### K6. The latch read `0x00` in a boot where events are known to have happened

`0x10` `INT_RT_STS` is what is pending now and `0x18` `INT_LATCHED_STS` is what the block remembers (I3).
In this boot, at the same instant, one control frame was stored and sent and one ten-byte frame was
received and acked. The pair read:

- `pdphyrq at=post rt=0x00 lat=0x00` — the row that closes the sixty-second window;
- `pd tx-latch at=after-poke rt=0x00 lat=0x00`, seven times, after seven frames that each left the port.

Both registers read zero every time they were read. Two mutually exclusive explanations survive and no row
in this window separates them:

- **(a)** `0x18` is not this peripheral's latched-status register — the offset, or the page of the window it
  lands in, is wrong.
- **(b)** the offset is right, and the block records nothing there until the interrupt is enabled, i.e.
  `INT_EN_SET 0x15` must be written first.

What follows from the observation is a rule, and it is the reason this document now treats the latch as a
limit rather than as an instrument: **a zero from this pair must be read as "the criterion did not fire",
never as "nothing happened".** The one-way inference the pair was installed for — a set bit would prove the
front end was powered and listening without depending on the boot's timing — has still never produced a
bit, and this boot shows the converse is unavailable too. Resolving (b) means writing `0x15`, which is a
new write address and outside this file's set; resolving (a) means re-deriving the offset from the vendor
driver's table and matching it against this window, which is a read and a review. Neither is done here, and
the bit names stay exactly what they were: the DT node's eight interrupt names in order, inferred and not
measured.

### K7. The tail: sixty seconds, seven pokes, and a reset that decides nothing by itself

The source answered the caps frame and then, per the protocol, waited `tSenderResponse` (24-30 ms) for a
`Request` that this build never sends and reset the port. What the tail records is
`pd tail done frames=0 polls=6350 late-ack=0x00`: **no frame at all** in sixty seconds, and seven pokes
that each left the port (K2) and were each unanswered. Why the frame went unanswered is not recorded
here; the shape is this: the tail opened at roughly 22 s, so the source's reset — and any re-announcement
of its capabilities that followed it, six hundred to a thousand milliseconds later — fell between the
exchange and the tail's first poll, and the window therefore starts after the interesting edge.

That silence is consistent with a sink that never answers a caps frame, which is what this variant is. It
does not settle the hard reset. Whether the source's re-announcement was simply missed in that gap, or
whether the recovery did not return the link to a negotiable state, is not separated by any row here, and
the seven unanswered pokes are the only hint that the port was not talking any more.

Two more observations are recorded rather than interpreted. The closing port rows read `type=ocp` with
`res=0x02` — the `APSD_RESULT_STATUS` OCP classification (`kOcpResultBit`) — and `misc=0x39`, which carries
bit 4, the header's `VBUS_ERROR`; both are traces of this round's reset and power cycle on this unit and
neither has been confirmed bit by bit. And `vbus=1 cc=1 att=1 rp=3a ori=1 dfp=0 legacy=0` says the socket
was attached as a sink throughout, so the silence is not a detached cable.

Where the boundary sits, in one sentence: **the port can receive, transmit and ack a PD frame; it has not
been shown to be able to finish a negotiation, and nothing here says it cannot.** No row in this document
supports reading this boot as "the device does not support PD" — it is the counter-example to that
sentence, and the earlier entry that refused that conclusion stands.

### K8. The next step: PDO #2 at 1500 mA, and the authorisation it needs

The adapter offers `9 V / 2.22 A` in object #2 and this unit's DT sink table stops at `9 V / 1.5 A`
(`qcom,default-sink-caps`), so the `Request` should name object position 2 at 1500 mA. With object position
1-based in bits 31:28, USB Communications Capable in bit 25, No USB Suspend in bit 24, operating current in
bits 19:10 and maximum in bits 9:0, all in 10 mA units (I1):

```
RDO = (2 << 28) | (1 << 25) | (1 << 24) | (150 << 10) | 150 = 0x23025896
```

`0x23025896` is the same value the fifth review round at `9c5596b` computed by hand. The contract it would
ask for is 9 V × 1.5 A = **13.5 W**, this unit's fixed-PD ceiling and not the adapter's 20 W.

Executing it is a write to `0x62..0x65` — the first four data-object bytes — and that write is **outside
the owner's authorisation**, which has not been given: the authorisation in hand covers enabling the block
and its transmit path, not a data object. So the next step is blocked on that line rather than on code, and
the record must not quietly absorb it. If the authorisation is given, the same round has to decide what it
does with the answer: `Accept` opens the second 500 ms window, `PS_RDY` makes the contract (`pd ps-rdy ...
contract=9000mV/1500mA` is the row that would prove it), and `Reject`, `Wait` or `Not_Supported` ends the
attempt with nothing re-sent.

**Update, 2026-12-01 11:57.** This section describes the state at 2026-12-01 04:0x and is kept as that history.
At 2026-12-01 11:57 the owner authorised the write this paragraph says was not authorised - `0x62..0x65` and
the `Request` frame that would carry the `0x23025896` RDO computed above - recorded as its own findings entry
in the `power` area of `porting.toml`, so the next step is no longer blocked on that line and the image being
executed is `payload-request6.img` (payload sha256 `e061d788…`). What the source answers remains unmeasured,
and nothing here claims a contract.

### K9. What this round did not do

No build and no flash are part of the commit that carries this section: the boot predates it and every
number above is quoted from an image that already exists. Nothing at `0x62..0x65`, `0x4E`, `0x48`, `0x4A`,
`0x15`, `0x14` or `0x11` was written by this boot; the only new reads this variant adds are the interrupt
pair and the port block, and both of those are read-only by construction.
The latch question is recorded as a limit, not resolved; the hard-reset question is recorded as open; and
no contract, no charge and no current is claimed.
