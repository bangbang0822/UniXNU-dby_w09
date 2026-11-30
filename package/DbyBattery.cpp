// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// DbyBattery.cpp — the battery iOS sees on DBY-W09 (SM8250 / kona), read off the PM8150B over SPMI.
//
// WHAT THIS FILE IS
//   An IOPMPowerSource whose values come from the PM8150B's gen4 fuel gauge and SMB5 charger. powerd
//   finds every IOPMPowerSource attached to the platform, reads CurrentCapacity/MaxCapacity,
//   IsCharging, ExternalConnected, Voltage, Amperage and BatteryInstalled out of the IORegistry and
//   listens for the message updateStatus() sends; the status bar, the lock-screen charging state and
//   Settings > Battery follow from that. IOPMPowerSource is already in this kernel — llvm-nm on
//   kernel.macho has __ZN15IOPMPowerSource13setPSPropertyEPK8OSSymbolP8OSObject as an external — so
//   this adds no IOKit object to the link.
//
//   The transport is the SPMI arbiter itself, not the audio DSP. The official SM8250 board this port
//   follows (upstream alioth) reads its battery in package/ShengBattery.cpp over PMIC GLINK on an ADSP
//   channel named "PMIC_RTR_ADSP_APPS". That path cannot exist on this tablet: this image has no ADSP
//   stack (AdspProbe, QcomGlink, QcomSmem, QcomSmp2p, QcomQmp and QcomRpmh are in no tree here), no
//   *.mbn ADSP firmware anywhere on the build machine or in the device's own images, and the board's
//   firmware never mentions a PMIC RTR — the stock DTBO for this unit has zero hits for `glink`, `rtr`
//   or `pmic_rr`. What that DTBO does carry, at b01.dts:574-620, is `qpnp,fg { compatible =
//   "qcom,fg-gen4"; }` with blocks at 0x4000/0x4100/0x4200/0x4300, and `qcom,qpnp-smb5` at
//   b01.dts:447-470: the gauge and the charger as plain SPMI peripherals of USID 2 (vendor
//   pm8150b.dtsi:11-13). So this file keeps the official class, the official stats ABI and the official
//   property set, and changes only the bus underneath them.
//
// READ-ONLY UNLESS A GATE SAYS OTHERWISE
//   With every gate absent, the only words this file writes to hardware are observer command words
//   carrying a READ opcode (kOpForms), no request channel is mapped, and the charger's enable bit is
//   read without ever being written. Two gates are the whole exception, each narrow and each listed at
//   the constants it uses: `dby-battery=2` writes the SMB5 input-current block, and `dby-pd=1` opens
//   the PD PHY, watches its receiver, and (owner authorisation 2026-11-30) sends one Get_Source_Cap so
//   this board's source has something to answer - the same control frame at most three times, message
//   ids 0, 1 and 2, each copy carrying the PHY's own retry-3 and after the third nothing more is sent
//   until the tail's own 8 s cadence asks again. That frame is a control message with no data objects
//   and, on its own, moves nothing. What can move the port contract is the answer to it: a
//   Source_Capabilities is now parsed on the spot and answered with one Request (fixed supply, one data
//   object) inside tSenderResponse, and the Accept/PS_RDY pair that follows is waited for and reported.
//   That is the sink side of the negotiation, and it is the whole of it - no Soft_Reset, no Hard_Reset,
//   no PR_Swap or DR_Swap is ever sent, and a Hard Reset received from the source is repaired, never
//   answered. SMB5's bark/bite
//   watchdog is never touched, and whether the cell is being charged, and how hard, stays the
//   firmware's decision; nothing here can start, stop or bias it.
//
// NO NUMBER IS INVENTED
//   A field that did not answer is absent from the published dictionary and -1 in
//   native_battery_stats[], never 0. IOPMPowerSource::init() creates only the OSSymbols: the properties
//   dictionary starts empty and updateStatus() publishes exactly the keys that were set, so omitting a
//   setter is how "unknown" is said, and it is what makes this rule implementable. One key the official
//   driver sets is published as upstream's own unknown instead of dropped: TimeRemaining is set to
//   0xffff, exactly what ShengBattery.cpp:105-106 does when the gauge gave no minutes. The rest stay
//   out because reading them here would mean writing to the PMIC. Temperature, DesignCapacity and the
//   full/raw mAh pair all live in the gen4 gauge's interleaved SRAM behind fg_sram_read()
//   (qpnp-fg-gen4.c:874-878 and :913-917), and AdapterDetails because the charger facts readable
//   without a write are USBIN_PLUGIN, POWER_PATH_STATUS, USBIN_CMD_IL and the ICL status bytes - a
//   cable, whether it feeds the board, whether its input is suspended and how hard it may pull - but
//   not a family code, watts or current; an empty adapter dictionary is worse than none. The health
//   bits the status rule needs are plain registers and are read (smb5-reg.h:56/:57).
//
// WHAT DECIDES "CHARGING"
//   Not this file. It is the compiled branch of smblib_get_prop_batt_status() in this tablet's own
//   kernel - Huawei's, because arch/arm64/configs/merge_kona_defconfig:5912 sets
//   CONFIG_HUAWEI_POWER_EMBEDDED_ISOLATION=y - which reads usb_present, input_suspend, the charge-enable
//   votable and the battery health, and does not look at the SMB5 3-bit regulation stage at all
//   (drivers/power/supply/qcom/smb5-lib.c:2111-2162). ExternalConnected is that file's usb_online
//   (:3556-3560), FullyCharged its charge_done (:2549) gated on being plugged, with upstream's
//   ShengBattmgr.c:158 percent==100 term.
//
// BOOT ARGUMENT
//   `dby-battery=1` starts the service (package/BatteryProbe.cpp) read-only; `dby-battery=2` also
//   lets it write the USBIN input-current registers: it measures what the cable gives before it
//   arms anything, arms only a value from the vendor's own table, and puts HW_AUTO_MODE back if the
//   hardware says the source refused. Absent, or 0, that file returns
//   before mapping anything and the image behaves exactly like today's. The name is this board's dby-
//   convention (dby-bl, dby-pa) rather than the handover's `sheng-battery`, measured against the
//   1000-byte command-line cap in core/scripts/unixnu/payload.py:35 — see board.toml's comment on the
//   argument for the byte count.
//
//   `dby-pd=1` is a second gate, parsed separately and deliberately narrower than the tier above, and
//   it is the only thing in this file that writes the PD PHY (USID 2 peripheral 0x17, window 0x1700).
//   It opens the block in the vendor's own pd_phy_open() order - EN_CONTROL 0x46 cleared then set,
//   FRAME_FILTER 0x4C = 0x21, the receive buffer released with 0x4B = 0 - polls RX_ACKNOWLEDGE 0x4B for
//   a waiting token, and then sends a Get_Source_Cap (a control frame, no data objects) up to
//   kPdTxAttempts = 3 times, message id 0, 1 and 2, and takes whatever the source answers during a
//   sixty-second tail in which the same control frame is re-sent every 8 s, so a charger attached by
//   hand after the boot has stopped moving can still be asked for its capabilities. A
//   Source_Capabilities received in that window is parsed and answered once with a Request - one data
//   object, the four bytes at 0x62..0x65, which are the only write this round adds - and the
//   Accept/PS_RDY pair that follows is followed to the end; a Reject or a Wait is recorded and the
//   source is left to send its capabilities again. Soft_Reset and Hard_Reset are never sent, and a Hard
//   Reset received from the source is repaired rather than answered. The block's interrupt pair
//   0x10/0x18 is read twice plus once per answered frame - before the open, when the tail closes, and
//   right after every Request that leaves - and never written, so the one history that predates this
//   boot - a latched edge, i.e. proof the PHY's front end was alive at some point - survives instead of
//   being cleared by it.
//   After that last copy it reads the Type-C port's own state once - VBUS, CC attach, the Rp the source
//   advertises, the attach state machine and the legacy-cable bits, every one of them a status byte that
//   driver tree only ever reads - because a port with no PD engine behind it and a PD source that will
//   not answer look identical from the PHY's side. Absent or 0, that window is not written at all and
//   the boot reads exactly like the 2026-11-30 probe.
//   The cost is not free and is not deferred: this file's two one-shots run synchronously inside
//   bsd_autoconf() (see pdphyGetSourceCap()'s doc comment), so a boot with this gate reaches userland
//   roughly 65 s later than one without it - 3.2 s of listening, up to 1.5 s of transmit attempts, and
//   the 60 s tail. That price was taken deliberately to buy the hot-plug experiment.
//
// WHERE THE RESULT IS VISIBLE
//   native_battery_stats[16], the official ABI, is what powerd and the IORegistry consumers read.
//   The array does have the official printer in this image, and that was re-measured on 2026-11-14:
//   llvm-ar t on build/boot-progress/libBootProgress.a lists AdspFirmware.o, BootFaultProbe.o,
//   BootLog.o, BootProcessProbe.o, BootProgress.o, BootUiTraceProbe.o, BootWatchdogPolicy.o,
//   FatVolume.o and QcomMdt.o, and scripts/build-boot-progress.py:115 compiles BootLog.c into it, so
//   BootLog.c:1083 reads this array and renders the `[battery]` row. The 2026-11-06 reading (five
//   objects, no BootLog.o, and a script that never names BootLog.c) was taken against the working
//   branch this port grew up on, before feat(repo) eada6c5 carried that tree into the repository; it
//   is kept in the record as history, not as the shape of this image.
//   Two slots do not carry upstream's meaning and the row says so: [14] holds the stacked
//   shadow|range refusal counts and [15] holds noApid|noMap, both 16 bits per half (written where the
//   sample loop fills the array), where upstream's labels for those two slots are the dropped|ignored
//   pair and the send-refusal count this transport does not have. BootLog.c's row names them why/why2
//   for that reason. Everything else is upstream's index meaning (ShengBattery.cpp:34-37), re-pointed
//   at this transport and listed where it is written.
//   This file's own rows go out through kprintf as well. Why kprintf and not IOLog is a measurement,
//   not a preference: the 2026-11-06 USB capture carried 418 lines, every [touch] and [pa] kprintf row
//   in it, and not one IOLog-family row anywhere - this
//   board's COM4 mirrors kprintf only. Census and per-sample detail therefore goes to kprintf, on the
//   console this board has carried since the 2026-11-05 round (board.toml:221 `serial=3`; the host
//   reader must set DtrEnable/RtsEnable).
//
// UNVERIFIED — read this before believing any of the above
//   * No battery row has reached a console yet. The 2026-11-06 boot did carry `dby-battery=1` and
//     printed nothing battery-shaped, which the sink finding above explains - every line this file
//     wrote went to IOLog, and IOLog does not reach COM4 - so that boot answers nothing about the
//     PMIC in either direction. The neighbouring path has run: package/DbyTouch/DbyTouch.cpp
//     dbyPmicUp/dbyPmicRead drives this exact observer engine, on this exact tablet, from XNU, for the
//     PON and GPIO6 reads. What has never been read on this board is the arbiter's core/cnfg table
//     windows, or any channel of a fuel-gauge PPID.
//   * The APIDs are whatever firmware left in the map at hand-off, and `qcom,ee = <0>` (kona.dtsi:3492)
//     is the DT's claim about this EE, not a measurement. The ownership table is what makes a mismatch
//     visible, which is why census() reports it rather than trusting it.
//   * The command-word spelling is derived, not guessed — see kOpForms. Whether firmware leaves this
//     EE's observer channels usable at this boot stage is what the first boot answers; the ladder costs
//     at most three timeouts on one byte, ends that cycle, and is walked again by the next one.
//   * Every decode constant is quoted from the vendor driver for this PMIC and has not been compared
//     against Android's reading of the same registers on this unit. The range gates are the guard
//     against that being silently wrong.
//
// Sibling references, all in the same force-loaded archive: the volatile 32-bit MMIO read is
// package/CpuFreqProbe.cpp:53; the window mapping is CpuFreqProbe.cpp:78-84 (IODeviceMemory::withRange
// then map(kIOMapAnywhere | kIOMapInhibitCache), kept for the life of the boot); the entry point and
// the class-registration sequence are package/BatteryProbe.cpp, copied from upstream's
// package/BatteryProbe.cpp.

#include <IOKit/IOService.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <IOKit/pwr_mgt/IOPMPrivate.h>   // kIOPMSetValue (:156), kIOPMSetACAdaptorConnected (:160)
#include <IOKit/pwr_mgt/RootDomain.h>    // IOPMrootDomain::receivePowerNotification (:266)
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSymbol.h>
#include <pexpert/pexpert.h>

// The official ABI. Declared, not defined: package/BootProgressStubs.c:209 holds the one weak
// definition this tree gives every native_* stats array, package/BootLog.c:108 reads it as int32_t[16],
// and AppleARMBacklight.cpp:54 and upstream's ShengBattery.cpp:34 are extern-only for the same reason.
extern "C" {extern volatile int32_t native_battery_stats[16];}
namespace {

// ---- the arbiter, from the vendor DT ---------------------------------------------------------------
//
// PM8150B (USID 2) is reachable only through the SPMI PMIC arbiter. The windows are verbatim from
// arch/arm64/boot/dts/vendor/qcom/kona.dtsi:3523-3529: "core" 0x0c440000 +0x1100,
// "chnls" 0x0c600000 +0x2000000, "obsrvr" 0x0e600000 +0x100000, "intr" 0x0e700000 +0xa0000,
// "cnfg" 0x0c40a000 +0x26000. `chnls`, the request-side engine, stays unmapped unless a write tier
// asks for it: with dby-battery=1 every word this file sends carries a read opcode. Under
// dby-battery=2 it maps the USBIN input block and the MISC block, the two peripherals the vendor's own
// input-current path writes; under dby-pd=1 it also maps the PD PHY block, because enabling that block
// is a write. Three windows at most, and each only after the ownership table says this EE holds that
// channel's write path.
constexpr uint64_t kCoreBase = 0x0C440000ull, kCoreSize = 0x1100ull;   // kona.dtsi:3484
constexpr uint64_t kCnfgBase = 0x0C40A000ull;
// The DT declares 0x26000 for cnfg (kona.dtsi:3488); the ownership table read here ends at
// 0x700 + 4*512 = 0xEFC, so one page is the whole requirement and mapping less than the DT declares is
// intentional.
constexpr uint64_t kCnfgSize = 0x1000ull;
constexpr uint64_t kObsBase = 0x0E600000ull, kObsSize = 0x100000ull;   // kona.dtsi:3527 "obsrvr"

// The request side, from the same node: "chnls" is kona.dtsi:3526 and spmi-pmic-arb.c binds it as
// wr_base (:1234-1236). A write is pmic_arb_write_cmd() (:391-446) and its order is not negotiable:
// the channel offset is 0x10000 * apid for PMIC_ARB_CHANNEL_RW (pmic_arb_offset_v5, :1013) after the
// write_ee check at :1007-1011 returns -EPERM for any other EE; the data byte goes to WDATA0 first,
// packed little-endian into a u32 by pmic_arb_write_data() (:232-239); only then the command word at
// +0x00; and the DONE poll runs on that same request channel (:243-275). CMD/STATUS/RDATA keep the
// offsets the observer side already uses (:26-32), WDATA0 is 0x10.
constexpr uint64_t kChnlsBase = 0x0C600000ull;
constexpr uint64_t kChnlsRegionSize = 0x2000000ull;   // the chnls window size the dts gives
constexpr uint32_t kChnlsSize = 0x100ull;      // one channel: CMD 0x00 through WDATA1 0x14
constexpr uint64_t kRwStride = 0x10000ull;     // 0x10000 * apid (spmi-pmic-arb.c:1013)
constexpr uint32_t kRegWdata0 = 0x10u;         // PMIC_ARB_WDATA0 (:29)

// The v5 APID -> PPID map and the per-APID write-EE table (all drivers/spmi/spmi-pmic-arb.c):
//   0x900 + 4*n  pmic_arb_apid_map_offset_v5, :1113-1116
//   0x700 + 4*n  SPMI_OWNERSHIP_TABLE_REG,    :50
constexpr uint32_t kApidMapBase = 0x900u, kOwnershipBase = 0x700u;
constexpr uint32_t kRegVersion = 0x0000u;          // PMIC_ARB_VERSION, :20
constexpr uint32_t kVersionV5Min = 0x50000000u;    // PMIC_ARB_VERSION_V5_MIN, :23
constexpr uint32_t kVersionMaxExclusive = 0x70000000u;
constexpr uint32_t kPpidMask = 0xFFFu;             // PMIC_ARB_PPID_MASK, :97
constexpr uint32_t kPpidShift = 8u;                // ppid = (regval >> 8) & PMIC_ARB_PPID_MASK, :917
constexpr uint32_t kApidIrqOwnerBit = 1u << 24;    // PMIC_ARB_CHAN_IS_IRQ_OWNER, :46 / :918
constexpr uint32_t kWriteEeMask = 0x7u;            // SPMI_OWNERSHIP_PERIPH2OWNER, :51
constexpr unsigned kMaxApids = 512u;               // PMIC_ARB_MAX_PERIPHS, :92

// Observer-channel geometry: 0x10000 * ee + 0x80 * apid (spmi-pmic-arb.c:1000-1004) with
// CMD/STATUS/RDATA0 at 0x00/0x08/0x18 (:27, :29, :32); STATUS DONE is bit 0 and
// FAILURE|DENIED|DROPPED are bits 1..3 (:55-58).
constexpr uint32_t kObsEeStride = 0x10000u, kObsApidStride = 0x80u;
constexpr uint32_t kRegCmd = 0x00u, kRegStatus = 0x08u, kRegRdata0 = 0x18u;
constexpr uint32_t kStatusDone = 1u << 0, kStatusErrorMask = 0xeu;
// The vendor's own wait is "u32 timeout = PMIC_ARB_TIMEOUT_US" (:93, which is 1000) decremented once
// per readl_relaxed(), with udelay(1) between the reads (:247-283): one millisecond of polling per
// transaction. The 200000 free-running reads this file used instead are not in that shape, and on a
// silent engine they held this service's timer thread - which is the default work loop, shared with
// every other driver - for hundreds of milliseconds per cycle.
constexpr unsigned kPolls = 1000u;

// The EE the DT says the AP is (kona.dtsi:3492 `qcom,ee = <0>`), used only to prefer this EE's own
// APID when a PPID is mapped more than once — pmic_arb_read_apid_map_v5's "First PPID mapping or one
// for this EE" (spmi-pmic-arb.c:930-932).
constexpr unsigned kOwnEe = 0u;

// ---- the peripherals this service reads ------------------------------------------------------------
//
// PPID = (USID << 8) | (peripheral address >> 8) — spmi-pmic-arb.c:977 (v2) and :996 (v5). USID 2 and
// the block addresses are vendor pm8150b.dtsi: :11-13 (`qcom,pm8150b@2`), :97-98 (charger 0x1000),
// :138 (0x1200), :157-158 (usb 0x1300), :310-312 (fg-batt-soc 0x4000), :336 (batt-info 0x4100).
constexpr uint32_t kPmicUsid = 2u;
constexpr uint32_t kPpidChgr = (kPmicUsid << 8) | 0x10u;      // 0x210 SMB5 charger
constexpr uint32_t kPpidPdet = (kPmicUsid << 8) | 0x12u;      // 0x212 monitor / presence block
constexpr uint32_t kPpidUsb = (kPmicUsid << 8) | 0x13u;       // 0x213 USBIN
constexpr uint32_t kPpidDcdc = (kPmicUsid << 8) | 0x11u;      // 0x211 DCDC (smb5-reg.h:12)
constexpr uint32_t kPpidFgSoc = (kPmicUsid << 8) | 0x40u;     // 0x240 fg-batt-soc
constexpr uint32_t kPpidFgInfo = (kPmicUsid << 8) | 0x41u;    // 0x241 fg-batt-info
// AICL_CMD_REG is MISC_BASE 0x1600 + 0x44 (smb5-reg.h:14 and :528), so the peripheral that carries
// it is USID 2's 0x16. It is the second of the three peripherals this file is allowed to write; the
// third is the PD PHY at 0x17, behind its own dby-pd gate and with a one-register write set.
constexpr uint32_t kPpidMisc = (kPmicUsid << 8) | 0x16u;      // 0x216 MISC (AICL_CMD_REG lives here)
// TYPEC_BASE is 0x1500 (smb5-reg.h:16), so the sink-status byte is USID 2's 0x15 + 0x06
// (TYPE_C_SNK_STATUS_REG, smb5-reg.h:352).  It is read, never written: the first thing
// smblib_set_icl_current() does is return without configuring a limit when that byte says a
// debug-accessory sink (smb5-lib.c:1498-1500), so no software ICL is legal until it is known.
constexpr uint32_t kPpidTypec = (kPmicUsid << 8) | 0x15u;     // 0x215 TYPEC (read only)
constexpr uint8_t kAdTypecSnkStatus = 0x06u;
constexpr uint8_t kSnkDamMask = 0x70u;  // SNK_DAM_MASK GENMASK(6,4), smb5-reg.h:354

// ---- the port's own state, read-only (the dby-pd=1 row) --------------------------------------------
//
// Why these bytes and no others. Two boots in a row stored three Get_Source_Cap frames and read back
// `ack=0x00 status=0x00`, and the one-shot 0x4A read on that path returned 0x00, which removed the last
// instrumented explanation of the silence. What no row carries is the PORT: a Type-C socket that
// presents +5 V and an Rp but has no PD policy engine behind it - a laptop's USB-C port, a 5 V-only
// adapter - is a legal BC1.2 source and never sends Source_Capabilities, and nothing read above can
// tell that apart from a PD source that is refusing to answer. These bytes are that question, and they
// are all status: smblib_dump_registers() prints 0x1506..0x151B as "TYPEC Status" and 0x1542..0x1572 as
// "TYPEC Config" (smb5-lib.c:3832-3836), and every write this driver makes in the block is on the
// Config half - TYPE_C_MODE_CFG_REG 0x44 (:6880, :9513-9529, :11307), TYPE_C_VCONN_CONTROL_REG 0x46
// (:2296-2314), CCOUT/SBU/CRUDE_SENSOR/DEBOUNCE/EXIT_STATE. Each read below is a plain smblib_read():
//   0x06 TYPE_C_SNK_STATUS_REG           smblib_get_prop_ufp_mode() smb5-lib.c:6011-6016
//   0x09 TYPE_C_STATE_MACHINE_STATUS_REG typec_attach_detach_irq_handler() :10032-10039
//   0x0B TYPE_C_MISC_STATUS_REG          smblib_get_prop_typec_mode() :6096-6102, the same handler
//                                        :10044-10049, and the orientation getter :5978-5986
//   0x0D LEGACY_CABLE_STATUS_REG         typec_src_insertion() :9461-9468 and, on every call,
//                                        smblib_get_charge_current() :7316-7321 (a power-supply getter)
// None of the four is read-clear on that evidence: the driver re-reads the attach and misc bytes on
// every attach event and the legacy byte on every property read, which is only sound for bytes a read
// leaves where they were. 0x08 TYPE_C_SRC_STATUS_REG is the DFP mirror of 0x06 and is not read - on a
// cable in this port the vendor only consults it to name what was plugged into a powered port.
//
// Bits, from smb5-reg.h in the lineage-20 revision of this driver (fetched 2026-12-01; the Huawei
// tree's copy carries the same macros at other lines):
//   0x06 DETECTED_SRC_TYPE_MASK GENMASK(6,0) :348. The decode is one-hot, the switch
//        smblib_get_prop_ufp_mode() runs (:6018-6033): SNK_RP_STD_BIT BIT(3) :353 = Rp default USB,
//        SNK_RP_1P5_BIT BIT(2) :354 = 1.5 A, SNK_RP_3P0_BIT BIT(1) :355 = 3 A, SNK_RP_SHORT_BIT BIT(0)
//        :356 = a non-compliant source, and SNK_DAM_500MA/1500MA/3000MA BIT(6..4) :350-352 = the
//        debug-accessory currents the same switch reports as "default".
//   0x09 TYPEC_ATTACH_DETACH_STATE_BIT BIT(5) :371, the state machine's own "attached" - the bit
//        typec_attach_detach_irq_handler() branches on. Bits 3:0 are its state number; the only value
//        this header names is TYPEC_ATTACHWAIT_SRC 0x05 :372, so they are printed, not decoded.
//   0x0B CC_ATTACHED_BIT BIT(0) :380, CC_ORIENTATION_BIT BIT(1) :379, SNK_SRC_MODE_BIT BIT(6) :376
//        (set = the port is a source/DFP, clear = a sink/UFP), TYPEC_VBUS_ERROR_STATUS_BIT BIT(4) :377.
//   0x0D TYPEC_LEGACY_CABLE_STATUS_BIT BIT(1) :383, TYPEC_NONCOMP_LEGACY_CABLE_STATUS_BIT BIT(0) :384.
//        This is the pair PD hangs on in the vendor's own path: typec_src_insertion() sets
//        chg->ok_to_pd = false for a legacy cable (:9468-9473) and the PD policy engine is gated on
//        ok_to_pd (:6357), so a legacy cable cannot reach a PD contract at all.
//
// Three things are deliberately NOT read here. 0x48/0x4A/0x4B and the FIFO belong to the PD PHY window
// above; its stage B/C poll owns them, and 0x4B in particular is not touched because whether reading it
// consumes a token is still unmeasured - a read here would race the poll that follows. The TYPEC block's
// own interrupt bytes (0x1510 INT_RT_STS, 0x1512 INT_SET, 0x1513 INT_CLEAR) are not read: the driver
// consumes them only as edge-triggered interrupts (qpnp-smb5.c:4607-4633 names all eight), their level
// semantics for "VBUS present" are documented nowhere in this tree, and VBUS presence has a byte that
// IS documented - USBIN_PLUGIN_RT_STS_BIT, which this file already reads every cycle. 0x44 TYPE_C_MODE_CFG
// is a command register (the role switch) and is out of bounds twice over.
constexpr uint8_t kAdTypecStateMachine = 0x09u;   // TYPE_C_STATE_MACHINE_STATUS_REG
constexpr uint8_t kAdTypecMiscStatus = 0x0Bu;     // TYPE_C_MISC_STATUS_REG
constexpr uint8_t kAdTypecLegacyCable = 0x0Du;    // LEGACY_CABLE_STATUS_REG
constexpr unsigned kTypecAttachDetachBit = 5u, kTypecSnkSrcModeBit = 6u;
constexpr unsigned kTypecCcOrientationBit = 1u, kTypecCcAttachedBit = 0u;
constexpr unsigned kTypecLegacyCableBit = 1u, kTypecNonCompliantCableBit = 0u;
constexpr uint8_t kTypecDetectedSrcMask = 0x7Fu;
constexpr uint8_t kTypecRpStd = 0x08u, kTypecRp1p5 = 0x04u, kTypecRp3p0 = 0x02u, kTypecRpShort = 0x01u;
constexpr uint8_t kTypecDam500 = 0x40u, kTypecDam1500 = 0x20u, kTypecDam3000 = 0x10u;
// The PD PHY. This unit's vendor DTBO carries it as its own node rather than as the second reg of
// typec@1500: `qcom,usb-pdphy@1700 { compatible = "qcom,qpnp-pdphy"; reg = <0x1700 0x100>; }` with
// its eight interrupts on peripheral 0x17 offsets 0x00..0x07, and the census below shows that
// peripheral mapped and owned by this EE. The downstream driver (drivers/usb/pd/qpnp-pdphy.c) and
// the upstream one (qcom_pmic_typec_pdphy.c) use the same offsets from that base, so the numbers
// are not a guess; what is still unproven is that this unit's firmware drove the block at all.
//
// Only three bytes are read by the census probe, and the choice is deliberate. 0x40 MSG_CONFIG is the
// byte the upstream driver reads and rewrites (spec revision in bits 1:0, power role bit 2, data role
// bit 3), so a read is known harmless. 0x44 TX_CONTROL is read back by the upstream driver as a delay.
// 0x46 EN_CONTROL tells whether anything enabled the block. 0x48/0x4A only mean something inside the
// message interrupts, and 0x60/0x62/0x80 are the FIFO window whose reads can move a pointer. None of
// those are touched by the probe.
//
// `dby-pd=1` (owner authorisation 2026-11-30) widens that list in two stages - the vendor open
// sequence, then the frame - and the list below is the complete set of bytes this file may ever touch
// in this window:
//   read  0x10 INT_RT_STS        dby-pd=1 only: at the very start of pdphyListen(), again when its
//   read  0x18 INT_LATCHED_STS   tail closes, and a third time right after a Request leaves (see
//                               pdTxLatchRow()). Nothing in this file writes either byte, and the
//                               block's INT_SET_TYPE (0x11), INT_LATCHED_CLR (0x14) and the two
//                               configuration bytes beside them (0x15/0x16) are outside the span below
//                               entirely - a clear would destroy the one piece of history that outlives
//                               this boot's own listening. spmi-pmic-arb.c:655-664 is the offset table
//                               that names all four; see their constants for the read.
//   read  0x40 MSG_CONFIG       by the census, and again before the transmit stage rewrites it.
//   write 0x40 MSG_CONFIG       dby-pd=1 only, one value and only when bits 3:0 are not already
//                               0b0001: the byte with bits 3:0 replaced by 0b0001 (spec revision 1 =
//                               PD 2.0 in bits 1:0, power-role bit 2 and data-role bit 3 clear = sink).
//                               Written as a read-modify-write so bits 7:4 keep the firmware's values.
//   read  0x44 TX_CONTROL       by the census only; the transmit stage writes it without reading it
//                               back, because the vendor driver uses a read there as a delay rather
//                               than as a value and the store's verdict is the arbiter's DONE.
//   write 0x44 TX_CONTROL       dby-pd=1 only, two values: 0 (quiesce the transmitter) and the one
//                               frame control this file ever asks for.
//   read  0x46 EN_CONTROL       before the enable, and after each of the two stores.
//   write 0x46 EN_CONTROL       dby-pd=1 only, two store values and no others: the byte with
//                               CONTROL_ENABLE cleared (the driver's `0x46 = 0` step, kept as a
//                               read-modify-write because the other seven bits are not ours to name),
//                               then the same byte with bit 0 set (CONTROL_ENABLE).
//   write 0x42 TX_SIZE          dby-pd=1 only, two values: 0x01 = header (2 bytes) + data objects (0)
//                               - 1, the size of every control message this file sends, and 0x05 =
//                               header (2) + one data object (4) - 1, the size of the one Request. The
//                               ADDRESS is unchanged - 0x42 was written before this round and is still
//                               the only size register - and the two values are the two frame classes:
//                               a control frame and a frame with exactly one data object. The second
//                               value therefore needed a second call site; it did not need a new
//                               address.
//   write 0x60/0x61 TX_HEADER   dby-pd=1 only, the two header bytes of the frame.
//   write 0x62..0x65 TX_DATA    dby-pd=1 only, the four bytes of the one data object this file ever
//                               sends: the Request's RDO, little endian, low byte first. These four
//                               addresses are the only write this round adds and they exist for exactly
//                               one message type; 0x66 and above stay out, because no frame here carries
//                               a second data object.
//   read  0x48 RX_SIZE          only after 0x4B says a frame is latched, and only to learn how many
//   read  0x4A RX_STATUS        FIFO bytes to take and what the block thought of the frame. 0x4A is
//                               also read exactly once more, after every poll has finished, on the one
//                               path where the frame was stored but no token ever appeared: there it
//                               distinguishes "the block did latch something and reading 0x4B cleared
//                               it" from "nothing arrived". Outside those two uses they mean nothing,
//                               which is why the census never reads them.
//   read  0x4B RX_ACKNOWLEDGE   bit 0 = RX_BUFFER_TOKEN, "a message is waiting". The driver CONSUMES
//                               the token by writing 0 after it has taken the message.
//   write 0x4B RX_ACKNOWLEDGE   0x00 only, and only after the frame (or a stale one) has been taken.
//   read  0x4C FRAME_FILTER     before the write, so the original receiver policy is on the row.
//   write 0x4C FRAME_FILTER     dby-pd=1 only, one value: 0x21 = EN_SOP | EN_HARD_RESET, the vendor
//                               sink open's own filter. The bits are enables, so a clear one DROPS that
//                               frame type - and every Source_Capabilities a sink is sent is SOP.
//   read  0x80..0x9d RX_BUFFER  the FIFO body, at most 30 bytes, and only for a frame whose token was
//                               taken above. Reading it moves the read pointer, so it is read once per
//                               token, never by the census, and never from a larger size than 30.
// Everything else is out of bounds by construction. 0x62..0x65 is the one data object of the one
// Request and is written only on that path; 0x66 and above stay out because no frame here has a second
// object. 0x4E BIST stays untouched, and no register outside the
// 0x40..0x9d span above is read or written by any gate. None of the ten transmit bytes is read back
// after its store: the vendor driver's send path only writes them, a read of the FIFO header has no
// documented effect, the store's own verdict is the arbiter's DONE status (which writeByte returns),
// and the frame's verdict is the answer row. A silent answer has three histories and the row now names
// the one it can: the frame never left, the source did not understand it, or the poll's own read of
// 0x4B consumed the token it was waiting for - which is why that path reads 0x4A once, after polling
// has stopped, and prints it beside the last 0x4B value.
constexpr uint32_t kPpidPdphy = (kPmicUsid << 8) | 0x17u;    // 0x217 PD PHY
constexpr uint8_t kAdPdMsgConfig = 0x40u, kAdPdTxSize = 0x42u;
constexpr uint8_t kAdPdTxControl = 0x44u, kAdPdEnControl = 0x46u;
constexpr uint8_t kAdPdRxSize = 0x48u, kAdPdRxStatus = 0x4Au;
constexpr uint8_t kAdPdRxAcknowledge = 0x4Bu, kAdPdFrameFilter = 0x4Cu;
constexpr uint8_t kAdPdTxBufferHdr = 0x60u, kAdPdTxBufferHdrHi = 0x61u;
// 0x62..0x65: the four bytes of the ONE data object this file ever sends - the Request's RDO, little
// endian, low byte first. 0x62 is also the third header byte: the block's transmit FIFO is
// header-then-object with no padding, which is what makes TX_SIZE 5 = (2 + 4) - 1 for that frame.
constexpr uint8_t kAdPdTxBufferData = 0x62u;
constexpr uint8_t kAdPdRxBuffer = 0x80u;
// The block's interrupt page, at the four offsets every QPNP sub-block lays its interrupts out at,
// quoted from the arbiter's own decoder (spmi-pmic-arb.c:655-664):
//   0x10 INT_RT_STS       real-time level: what is pending NOW.
//   0x11 INT_SET_TYPE     the edge/level CONFIGURATION of each bit. Not a status byte, and the one this
//                         file used to read here. A bit set in it says how that interrupt is armed, not
//                         that it ever fired, which is why the row carried no diagnostic value.
//   0x14 INT_LATCHED_CLR  write-1-to-clear. NEVER written by any gate: one store there erases exactly
//                         the history the other two reads exist to recover.
//   0x18 INT_LATCHED_STS  the latched status - the byte this row was always meant to read.
// The pair this file reads is therefore 0x10 and 0x18. 0x11, 0x14, 0x15 and 0x16 are configuration or
// clear registers and are written by nothing here, at any gate.
//
// What they buy is the one fact no other row can produce. 0x18 is a LATCH: a bit set there says the
// PHY heard that event at some point since the last clear, which is a statement about the analog front
// end having been powered and working, independent of when this file happens to be listening. So
//   lat != 0                      -> the PHY has heard something; the "vdd-pdphy was never up"
//                                    explanation for a silent frame is excluded, and the silence is
//                                    either a source that does not speak PD or a dead transmitter.
//   lat == 0 && rt == 0 && still no frame after a hot-plug -> the PHY most likely had no power or no
//                                    receiver at all, and the frame rows describe a block that could
//                                    not have answered anything.
//   rt  != 0                      -> an event is pending right now, i.e. something just happened.
// The bit-to-name mapping below comes from the DT node's IRQ order (eight interrupts on <0x2 0x17 n>)
// and is inferred, not measured one name at a time.
constexpr uint8_t kAdPdIntRtSts = 0x10u, kAdPdIntLatchedSts = 0x18u;
constexpr unsigned kPdIntBits = 8u;
constexpr uint8_t kPdEnControlEnableBit = 0u, kPdRxBufferTokenBit = 0u;
// FRAME_FILTER bit0 EN_SOP, bit5 EN_HARD_RESET (usbpd.h:52-55, the same two bits in the downstream and
// the upstream driver): set means "receive this frame type", clear means "filter it out". 0x21 is what
// the vendor sink open writes (policy_engine.c:2617-2618, qcom_pmic_typec_pdphy.c:453-476).
constexpr uint8_t kPdFrameFilterSopBit = 0u, kPdFrameFilterHardResetBit = 5u;
constexpr uint8_t kPdFrameFilterSinkValue =
    static_cast<uint8_t>((1u << kPdFrameFilterSopBit) | (1u << kPdFrameFilterHardResetBit));
// MSG_CONFIG bits 3:0 as the transmit stage requires them, quoted from the same field the census note
// names: revision 1 (PD 2.0) in bits 1:0, power-role bit 2 clear (sink), data-role bit 3 clear (UFP).
constexpr uint8_t kPdMsgConfigSinkValue = 0x01u;
// The one frame this file sends, spelled from the same field names the header comment of the stage
// uses: Get_Source_Cap is message type 7, the frame is SOP with frame type 0, and the header's low byte
// is the type in bits 4:0 with the revision in bits 7:6 (0x47). TX_SIZE for header(2) + data(0) is 1-1
// = 0, plus the "minus one" encoding = 1. TX_CONTROL is frame type 0 in bits 3:2, SEND_MSG in bit 0 and
// retry 3 in bits 7:5 = 0x61. The message id is the attempt number in header bits 11:9, i.e. bits 3:1
// of the second header byte.
constexpr uint8_t kPdMsgTypeGetSourceCap = 7u, kPdSpecRev2 = 0x01u;
constexpr uint8_t kPdTxSizeHeaderOnly = 0x01u;
constexpr uint8_t kPdTxControlSend = static_cast<uint8_t>((3u << 5) | 0x01u);

// ---- the sink side of the negotiation -----------------------------------------------------------
//
// What this file is on the dby-pd=1 path, now: a PD 2.0 sink that answers Source_Capabilities. The
// message table, the header fields and the two object formats below are pd.h's (the same numbers the
// downstream policy_engine.c and the upstream tcpm use), and every constant is one field of one of
// those four structures rather than a number this file made up.
//
// Message types in play: control GoodCRC 1, Accept 3, Reject 4, PS_RDY 6, Get_Source_Cap 7, Wait 12,
// Soft_Reset 13, Not_Supported 16; data Source_Capabilities 1, Request 2.
constexpr uint8_t kPdMsgTypeSourceCap = 1u, kPdMsgTypeRequest = 2u;
constexpr uint8_t kPdMsgTypeGoodCrc = 1u;
constexpr uint8_t kPdMsgTypeAccept = 3u, kPdMsgTypeReject = 4u, kPdMsgTypePsRdy = 6u;
constexpr uint8_t kPdMsgTypeWait = 12u, kPdMsgTypeNotSupported = 16u;
// The header's own field positions (pd.h's PD_HEADER_*): object count in bits 14:12, message id in
// 11:9, power role in 8, revision in 7:6, data role in 5, type in 4:0.
constexpr unsigned kPdHdrCntShift = 12u, kPdHdrIdShift = 9u, kPdHdrTypeMask = 0x1fu;
constexpr unsigned kPdHdrCntMask = 0x07u, kPdHdrIdMask = 0x07u;
// A Fixed Supply PDO, source side (pd.h's struct pd_fixed_supply_pdo): the type sits in bits 31:30
// with 0 = Fixed, the voltage in 19:10 in 50 mV units, and the maximum current in 9:0 in 10 mA units.
// The peak-current field is bits 21:20 of the same word - NOT 29:28, which are dual-role-power and
// suspend; decoding those as current is how a source that offers one supply reads as one that offers
// none, and it is the mistake this comment exists to keep out.
constexpr uint32_t kPdPdoTypeFixed = 0u;
constexpr unsigned kPdPdoTypeShift = 30u, kPdPdoTypeMask = 0x03u;
constexpr unsigned kPdPdoVShift = 10u, kPdPdoVMask = 0x3ffu, kPdPdoIMask = 0x3ffu;
constexpr unsigned kPdPdoVPerLsb = 50u, kPdPdoIPerLsb = 10u;
// A Request RDO, fixed-supply flavour (pd.h's struct pd_rdo): the object position is 1-BASED in bits
// 31:28 (PDO #1 is 1, not 0), and the two flags a sink sets for a fixed contract are USB
// Communications Capable (bit 25) and No USB Suspend (bit 24). The operating current is bits 19:10 and
// the maximum current bits 9:0, both in 10 mA units.
constexpr unsigned kPdRdoObjPosShift = 28u, kPdRdoOpShift = 10u, kPdRdoMaxMask = 0x3ffu;
constexpr uint32_t kPdRdoUsbComm = 1u << 25, kPdRdoNoSuspend = 1u << 24;
constexpr unsigned kPdRdoIPerLsb = 10u;
// The Request's header: one data object (cnt = 1 in bits 14:12), the message id in bits 11:9, power
// role 0 (sink) in bit 8, REVISION 1 (PD 2.0) in bits 7:6 - 0x1042's low byte is 0x42 = 0100 0010, so
// bits 7:6 are 0b01 and bits 4:0 are the type - data role 0 (UFP) in bit 5 and type 2 in bits 4:0. With
// id 0 that is 0x1042, i.e. the two bytes 0x42 0x10 on the wire.
constexpr uint32_t kPdRequestHeader = 0x1042u;
static_assert(((kPdRequestHeader >> 6) & 0x03u) == 1u,
              "the Request header must carry PD revision 2.0 (bits 7:6 = 0b01), as 0x1042 does");
// The two fields that header is not free to change, checked rather than restated: a Request carries
// exactly one data object, and its type is 2. An edit that touched either would build a frame the
// source is entitled to drop, and it would do it silently.
static_assert((kPdRequestHeader >> kPdHdrCntShift & kPdHdrCntMask) == 1u,
              "a Request carries exactly one data object");
static_assert((kPdRequestHeader & kPdHdrTypeMask) == kPdMsgTypeRequest,
              "the Request header must name control message type 2");
constexpr uint8_t kPdTxSizeHeaderOneObj = 0x05u;   // header (2 bytes) + one data object (4), minus one
// The sink's own limits. The DT caps this port at 9 V, and the two tiers carry the currents the
// porting record names: 1.5 A at 9 V and 2 A at 5 V. They are the SINK's ceilings, not the source's
// offer - the operating current the RDO asks for is the lower of the two.
constexpr unsigned kPdSinkCap9vMv = 9000u, kPdSinkCap9vTopMv = 9500u;
constexpr unsigned kPdSinkCap5vMv = 5000u, kPdSinkCap5vTopMv = 5200u;
constexpr unsigned kPdSinkOp9vMa = 1500u, kPdSinkOp5vMa = 2000u;
// The control-message state machine's two deadlines, each 50 polls of 10 ms = 500 ms: one for the
// Accept that answers the Request and one for the PS_RDY that makes the contract.
constexpr unsigned kPdHandshakePolls = 50u, kPdHandshakeMs = 10u;
// A hard reset clears the frame filter in the vendor's handler and takes VBUS away for 650 ms.
// The recovery therefore does NOT sleep through the source's own recovery: a vendor source
// re-announces its capabilities 600-1000 ms after the reset and then waits tSenderResponse (24-30 ms)
// for the Request, so a blind 1700 ms sleep would land exactly past that announcement - the caps would
// already be latched and unanswered, the source would reset again, and the recovery would be a loop.
// Instead the stores are followed by kPdHardResetGuardMs of settling and a return, so the tail's polls
// are listening when the announcement arrives; kPdQuietAskMs is how long the tail waits for it before
// asking once itself.
constexpr unsigned kPdHardResetGuardMs = 50u;
constexpr unsigned kPdQuietAskMs = 2000u;
// The take-failure ladder, in polls of the tail's 10 ms: after the n-th consecutive failed take the
// tail stands down for kPdTakeBackoff[n-1], and after kPdTakeStrikes failures it stops taking for the
// rest of the window. The window is 6000 polls long and the console ring holds 32 blocks, so a stuck
// receiver must not be able to fill it: three failure rows and one "rx stuck" row is the ceiling.
constexpr unsigned kPdTakeStrikes = 3u;
constexpr unsigned kPdTakeBackoff[2] = {50u, 200u};
// The write-off itself is bounded: after this many polls the tail forces one more take. A retry that
// succeeds clears the ladder, one that fails buys another window of silence - so a receiver that
// breaks once cannot deafen the probe for the rest of the boot.
constexpr unsigned kPdTakeStuckPolls = 200u;
// How many rows the receive ladder may print in a boot, ALL KINDS TOGETHER: take failed, rx stuck, rx
// recovered and duplicate. The stand-down bounds one episode; this bounds the whole 60 s window, and it
// has to cover the recovery rows too - "fail, recover, fail, recover" would otherwise be two rows per
// cycle, about 127 in a window, which is exactly the flooding it exists to prevent. Six budgeted rows
// plus one "capped" notice is the ceiling.
constexpr unsigned kPdTakeRows = 6u;
// RX_STATUS bits 2:0 carry the received frame's TYPE (qcom_pmic_typec_pdphy.c:30,
// `#define RX_FRAME_TYPE (BIT(0) | BIT(1) | BIT(2))`): 0 is SOP, i.e. an ordinary PD message with a
// header to parse, and anything else is a Hard Reset or a cable reset, which has no such header.
constexpr unsigned kPdRxFrameTypeMask = 0x07u;
// A Source_Capabilities carries at most seven data objects - the header's count field is three bits,
// so its largest value is 7 - and the parser's stack arrays are that wide, which makes the count field
// unable to outrun them.
constexpr unsigned kPdMaxSourcePdOs = 7u;
static_assert(kPdMaxSourcePdOs >= kPdHdrCntMask,
              "the PDO parse arrays must cover every value the count field can hold");
// The polls. pdphyListen() watches for 32 * 100 ms = 3.2 s; the frame is attempted three times with 50
// token polls of 10 ms and 20 ms of space between attempts, and the tail then listens for 6000 * 10 ms
// = 60 s. Every poll is one read of 0x4B, so a silent source costs reads, not transactions elsewhere.
//
// THE TAIL'S INTERVAL IS 10 ms, NOT 100 ms, and that is a protocol requirement rather than tuning. A
// sink has to answer a Source_Capabilities inside tSenderResponse (24-30 ms), and a charger attached by
// hand after the boot has stopped moving announces itself with nothing but that frame: this file could
// not have asked for it, and the source waits 24-30 ms for a Request and then gives up (or resets the
// port). At a 100 ms interval the answer was therefore structurally impossible for exactly the scenario
// the window exists for - the frame would be taken up to 100 ms after the source started its timer.
// The cost of the finer cadence is reads, not time: 6000 reads of one byte at a nominal 200 us each is
// about 1.2 s of bus spread over 60 s, and the window still lasts 60 s because each iteration sleeps a
// tenth as long. (Two smaller consequences, both harmless: the loop counter is now 6000 so the `at=`
// columns are still whole seconds, and IOSleep()'s own granularity can stretch the 60 s by a few
// seconds in the worst case.)
//
// The tail was 10 s (kPdLatePolls/kPdLateMs; the same two constants, renamed, with the count raised
// from 100 to 600 at the old 100 ms interval, and to 6000 when the interval became 10 ms) and that
// window is the one thing this probe could not survive. The question the
// 2026-12-01 rows left is whether the far end speaks PD at all, and the cheapest way to answer it is a
// person attaching a charger AFTER the boot has stopped moving; a 10 s window closes while that hand is
// still reaching for the cable. 60 s covers an unplug and a replug with room to spare. It is a boot
// cost and not a per-sample cost - pdphyGetSourceCap()'s doc comment carries the arithmetic - which is
// why the number is spent here, once per boot, on the dby-pd=1 path only.
//
// 0x4A is deliberately NOT read by the tail's POLL. Its read may have side effects this file has
// never measured, and a 6000-iteration loop would turn one unmeasured observation into 6000 of them;
// the loop therefore polls exactly one byte, 0x4B. 0x4A is read once per TOKEN, inside the take that
// the token pays for (pdTakeFrameFast()), where it is the only way to know whether the frame is an SOP
// message or a reset signalling - and the one free 0x4A read on the silent-transmit path stays where
// it was, after every window has closed.
constexpr unsigned kPdWatchPolls = 32u, kPdWatchMs = 100u;
constexpr unsigned kPdTxAttempts = 3u, kPdTxPolls = 50u, kPdTxPollMs = 10u;
constexpr unsigned kPdTxSettleMs = 3u, kPdTxGapMs = 20u;
constexpr unsigned kPdTailPolls = 6000u, kPdTailMs = 10u;
// The tail re-sends Get_Source_Cap every 800 polls = 8 s (at 8, 16, ... 56 s) until a contract is up,
// because the hot-plug this window exists for may leave the source idle: its caps arrive on attach, but
// if this block's transmitter is alive and the far end has gone quiet, a repeat is the only thing that
// can pull them back. The sender is the same pdSendFrame() stage B uses, so the write set does not grow
// by a byte - 0x60/0x61/0x42/0x44 are all already on the list above. The message id is NOT a counter
// this loop owns any more: pdNextMsgId() owns it (see there), because the Request this file now sends
// in answer to a Source_Capabilities must carry the id AFTER the Get_Source_Cap that asked for it, and
// a second counter would sooner or later repeat one - which a source drops as a retransmission.
constexpr unsigned kPdTailPokePolls = 800u;
// The FIFO read bound. 30 bytes is 0x80 + 29 = 0x9d, the last address this file may read in the
// window, and also the longest hex string a 64-byte stack buffer can carry (60 characters + NUL).
constexpr unsigned kPdMaxRxBytes = 30u;
// The two halves of that sentence are one constraint, so it is checked rather than restated: the
// buffers pdBytesToHex() fills are char[64] (the frame row's hex), and this makes the "30 bytes fit"
// claim a compile-time fact instead of a comment a later edit can outgrow.
static_assert(kPdMaxRxBytes * 2u + 1u <= 64u, "the rx hex buffer must hold every byte plus its NUL");

// Register addresses inside those blocks, each the vendor macro with its block base folded in.
// MSOC and its copy: fg-util.c:859-910, where the vendor refuses a disagreeing pair. VBAT and VBAT_CP:
// fg-reg.h:241-242 and :254-255, converted at fg-util.c:1015-1054. IBAT and IBAT_CP: fg-reg.h:244-246
// and :256-258, converted at fg-util.c:960-1013. BATTERY_CHARGER_STATUS_1 bits 2:0: smb5-reg.h:30-41.
// CHARGING_ENABLE_CMD bit 0, read only: smb5-reg.h:66. INT_RT_STS is 0x10 inside every block
// (fg-reg.h:183-188 names the same offset for the gauge); USBIN_PLUGIN_RT_STS_BIT is BIT(4)
// (smb5-reg.h:240) and the 0x1200 block's bits 5:4 are BAT_TERMINAL_MISSING and
// BAT_THERM_OR_ID_MISSING, the two bits pm8150b.dtsi:151 names and fg-util.c checks before trusting a
// gauge at all.
constexpr uint8_t kAdSoc = 0x09u, kAdSocCp = 0x0Au;
constexpr uint8_t kAdVbatt0 = 0xA0u, kAdVbatt1 = 0xA1u;
constexpr uint8_t kAdVbattCp0 = 0xA6u, kAdVbattCp1 = 0xA7u;
constexpr uint8_t kAdIbat0 = 0xA2u, kAdIbat1 = 0xA3u;
constexpr uint8_t kAdIbatCp0 = 0xA8u, kAdIbatCp1 = 0xA9u;
constexpr uint8_t kAdChgSts1 = 0x06u, kAdChgEn = 0x42u, kAdIntRtSts = 0x10u;
constexpr unsigned kUsbinPlugBit = 4u, kBatMissingShift = 4u;

// The registers the vendor's own charge decision is read from.
//   POWER_PATH_STATUS = DCDC_BASE + 0x0b (smb5-reg.h:141): USE_USBIN bit 4 and
//   VALID_INPUT_POWER_SOURCE_STS bit 0 together are smblib_get_prop_usb_online()'s answer
//   (smb5-lib.c:3556-3560). USE_USBIN bit 4 is an enable mirror the host writes through the
//   usbin_path_enable votable, so on a board where no host driver ever writes it that bit cannot be
//   the term that says a cable has left; USBIN_PLUGIN_RT_STS bit 4 is the vendor's real-time answer.
//   USBIN_CMD_IL = USBIN_BASE + 0x40 (smb5-reg.h:244) bit 0 is USBIN_SUSPEND_BIT (:245), the only bit
//   the vendor touches there: smblib_get_usb_suspend() reads it (smb5-lib.c:418-431) and
//   smblib_set_usb_suspend() is its only writer (:770-790), which also votes icl_irq_disable while
//   suspended. The status rule at :2137 subtracts chg->input_suspend, the driver's cache of exactly
//   that bit; with no charger driver in this boot the register is the only surviving copy of whoever
//   voted last. POWER_PATH_STATUS bit 6 is the echo of the vote and stays in the row as sus=.
//   BATTERY_CHARGER_STATUS_7 = CHGR_BASE + 0x0d (smb5-reg.h:51): TOO_COLD bit 2 and TOO_HOT bit 3
//   (:56/:57) are the two health states smblib_get_prop_batt_health() reports without needing anything
//   but the byte, and smblib_get_prop_batt_status() turns either of them into NOT_CHARGING
//   (smb5-lib.c:2155-2161).
constexpr uint8_t kAdPowerPath = 0x0Bu, kAdChgSts7 = 0x0Du;
constexpr unsigned kUsbinSuspendStsBit = 6u, kUseUsbinBit = 4u, kValidInputStsBit = 0u;
constexpr unsigned kTempTooColdBit = 2u, kTempTooHotBit = 3u;

// The five bytes that between them name every official reason a cell would not take current. Each
// offset is a vendor macro with its block base folded in: USBIN_CMD_IL_REG smb5-reg.h:244,
// USBIN_CURRENT_LIMIT_CFG_REG :317, ICL_MAX_STATUS_REG :133, AICL_ICL_STATUS_REG :135,
// CHGR_FLOAT_VOLTAGE_CFG_REG :89. Only bit 0 of the first is interpreted (USBIN_SUSPEND_BIT :245)
// because nothing in this kernel's driver tree decodes its other seven bits; it prints as the byte.
// The three numbers use smblib_get_charge_param()'s own arithmetic, raw * step_u + min_u
// (smb5-lib.c:396-416), against the table this board is bound to: smb5_pm8150b_params
// (qpnp-smb5.c:128-165), selected by PMIC subtype at :349-356 - fv min 3600000 step 10000 uA,
// usb_icl and both icl statuses min 0 step 50000 uA. That table, not the PMI632 one at :45, is the
// one this tablet's driver would have used, which is why the applied limit reads 0x08 rather than
// the ICL_STATUS_REG 0x07 the other variant names.
constexpr uint8_t kAdUsbinCmdIl = 0x40u, kAdUsbinIclCfg = 0x70u;
constexpr uint8_t kAdIclMax = 0x06u, kAdIclStatus = 0x08u, kAdFloatVolt = 0x70u;
constexpr unsigned kInputSuspendBit = 0u, kIclStepMa = 50u;
constexpr unsigned kFloatBaseMv = 3600u, kFloatStepMv = 10u;

// The registers the input-current path writes, each a vendor macro with its block base folded in
// (smb5-reg.h:11-17 names USBIN_BASE 0x1300 and MISC_BASE 0x1600):
//   APSD_STATUS_REG :207, APSD_RESULT_STATUS_REG :217, USBIN_CMD_IL_REG :244, CMD_APSD_REG :247,
//   CMD_ICL_OVERRIDE_REG :250, USBIN_LOAD_CFG_REG :310, USBIN_ICL_OPTIONS_REG :312,
//   USBIN_CURRENT_LIMIT_CFG_REG :317, AICL_CMD_REG :528.
// Their bits: APSD_DTC_STATUS_DONE_BIT :214, QC_CHARGER_BIT :213, APSD_RESULT_STATUS_MASK
// GENMASK(6,0) :219, the seven result bits :220-226, USBIN_SUSPEND_BIT :245, ICL_OVERRIDE_BIT
// :251, ICL_OVERRIDE_AFTER_APSD_BIT :311, CFG_USB3P0_SEL/USB51_MODE/USBIN_MODE_CHG :313-315,
// RERUN_AICL_BIT :530 and the eight USBIN INT_RT_STS bits :235-242 (ICL_CHANGE 7,
// SOURCE_CHANGE 6, REVI 5, PLUGIN 4, OV 3, UV 2, VASHDN 1, COLLAPSE 0).
constexpr uint8_t kAdApsdStatus = 0x07u, kAdApsdResult = 0x08u;
// CMD_APSD_REG (USBIN_BASE + 0x41, APSD_RERUN_BIT smb5-reg.h:247-248) is deliberately absent
// from this table: kona/DBY/common/huawei_charger.dtsi:147 sets usb-thd-bc-12, so
// smblib_apsd_enable() clears BC1P2_SRC_DETECT_BIT on purpose (smb5-lib.c:1005-1010) and the
// adapter type arrives from the FSA9685 instead (qpnp-smb5.c:3390-3414).  Re-running PMIC
// APS-D would race that.  The only override register we touch is CMD_ICL_OVERRIDE_REG.
constexpr uint8_t kAdCmdIclOverride = 0x42u;
constexpr uint8_t kAdUsbinLoadCfg = 0x65u, kAdUsbinIclOptions = 0x66u;
constexpr uint8_t kAdAiclCmd = 0x44u;
constexpr unsigned kApsdDoneBit = 0u, kQcChargerBit = 1u;
constexpr uint8_t kApsdResultMask = 0x7Fu;
constexpr uint8_t kSdpResultBit = 0x01u, kOcpResultBit = 0x02u, kCdpResultBit = 0x04u,
                kDcpResultBit = 0x08u, kFloatResultBit = 0x10u, kQc2ResultBit = 0x20u,
                kQc3ResultBit = 0x40u;
constexpr unsigned kUsbinSuspendSetBit = 0u, kCmdIclOverrideBit = 0u,
                   kLoadCfgOverrideAfterApsdBit = 4u, kAiclRerunBit = 0u;
constexpr unsigned kIclOptionsUsb3p0Bit = 2u, kIclOptionsUsb51Bit = 1u,
                   kIclOptionsModeChgBit = 0u;
// Only two of the eight USBIN INT_RT_STS bits are used as a verdict: COLLAPSE, whose hardware
// response the driver itself arms (SUSPEND_ON_COLLAPSE_USBIN_BIT, qpnp-smb5.c:3165/:3168), and
// UV, the VBUS sag that an over-draw produces.  OV, VASHDN, PLUGIN, REVI, SOURCE_CHANGE and
// ICL_CHANGE (smb5-reg.h:235-242) are not criteria for stepping the limit, so they are not
// given names here.
constexpr unsigned kUsbinCollapseBit = 0u, kUsbinUvBit = 2u;

// The four input limits this board's own build asks a USB source for, and the only four this
// service is allowed to arm: the vote is picked out of this table by the measured ceiling, so
// an arm above what the source was measured giving is not reachable from any code path. They are the values
// update_sw_icl_max() votes per type (smb5-lib.c:6243-6275) out of the table merge_kona_defconfig:5912
// compiles - CONFIG_HUAWEI_POWER_EMBEDDED_ISOLATION=y picks the Huawei branch of smb5-lib.h:104-119,
// where SDP is 500000, FLOAT 1200000, CDP 1500000 and DCP 2300000 uA.
//
// Two numbers are deliberately absent. 900 mA is not one of them because the only way the vendor
// reaches it is Type-C Rp medium/high or a SuperSpeed enumeration (smb5-lib.c:6224-6233 and
// :6246-6248's own comment), this board's DWC3 is pinned DWC3_DCFG_HIGHSPEED
// (package/QcomXnuUsbDebug/usb/Dwc3.c:533-534, validated at :415-419) and the DT sets neither Rp
// path - so on this tablet's USB-2 host port 500 mA is the vendor's ceiling and asking above it is
// over-draw, not a fix. HVDCP's 3000000 is absent because that value is only legal after reglit has
// asked the adapter for 9 V or 12 V, and nothing in this boot drives that negotiation; writing 60
// into 0x1370 would ask a 5 V source for 3 A.
struct IclStep { const char *name; int ua; };
constexpr IclStep kIclLadder[] = {
    { "sdp",   500000 },   // SDP_CURRENT_UA, smb5-lib.h:106
    { "float", 1200000 },  // FLOAT_CURRENT_UA, :110
    { "cdp",   1500000 },  // CDP_CURRENT_UA, :107
    { "dcp",   2300000 },  // DCP_CURRENT_UA, :109 (the Huawei-isolation value)
};
constexpr unsigned kIclStepCount = sizeof kIclLadder / sizeof kIclLadder[0];   // 4 steps
// How many sample tiers to leave between the arm and the verdict.  The vendor's own window is
// ICL_CHANGE_DELAY_MS = 1000 ms (smb5-lib.c:5678, used by icl_change_irq_handler at :5682-5723 to
// re-schedule icl_change_work after an ICL change).  One tier is 2 s, so a single tick already
// exceeds it; anything more would just be slower to report.
constexpr unsigned kIclSettleTicks = 1u;
// The second verdict, and the reason it exists (2026-11-25, measured on this unit): the PMIC's own
// collapse/UV bits do NOT fire when an armed limit starves the cell - the input simply sags into the
// charger's voltage-controlled loop and the cell feeds the system. The [charger] rows from that boot
// read port=sdp, ceiling=1500 (the echo of our own override), want=1500 and then ma=-575 on the boot
// transient and ma=+29 in steady state: 29 mA into a 7150 mAh cell is ten days to full, i.e. no
// charging, with no refusal bit to show for it. So the fuel gauge is the verdict instead, over a
// WINDOW rather than one sample, because the transient is negative and the steady state is slightly
// positive. kIclStarveMa is the vendor's own "is it charging" floor rounded up from a measurable
// number: below 100 mA this path is not charging a 7150 mAh cell in any useful sense.
constexpr int kIclStarveMa = 100;
constexpr unsigned kIclStarveTicks = 15u;   // 15 status cycles = 30 s of IBAT below the floor

// apsdName() below answers the same question that smblib_get_apsd_result() does
// (smb5-lib.c:594-608): the masked result byte is compared against `.bit` exactly, OCP is its
// own type, and QC_CHARGER_BIT in APSD_STATUS forces an HVDCP name unless the byte already
// says HVDCP3.  No table is needed for that, only the bit constants above.

// The vendor's own conversions: 122070 uV per LSB and 488281 uA per LSB (fg-reg.h:110/:113, applied at
// fg-util.c:1015-1054 and :960-1013). The products do not fit 32 bits — 65535 * 122070 is 8.0e9 — so
// they are computed at 64. MSOC is not linear: 255 is full, 0 is empty, and 1..254 map onto 1..99 as
// DIV_ROUND_CLOSEST((raw-1)*(100-2), 253)+1 (fg-util.c:859-910).
constexpr uint64_t kVoltNum = 122070ull, kVoltDen = 1000000ull;
constexpr int64_t kCurrNum = 488281, kCurrDen = 1000000;
constexpr uint32_t kMsocSlope = 98u, kMsocSpan = 253u;
// The physically impossible is how a wrong decode announces itself.
constexpr int kVoltMinMv = 2500, kVoltMaxMv = 5000, kCurrMaxMa = 20000;

// The SMB5 charge stage, BATTERY_CHARGER_STATUS_1 bits 2:0 (smb5-reg.h:30-41).
enum Stage : int { kStageInhibit = 0, kStageTrickle = 1, kStagePre = 2, kStageFullOn = 3,
                   kStageTaper = 4, kStageTerminate = 5, kStagePause = 6 };

// Three spellings of the command word, all READ opcodes, in the order the evidence puts them.
//
// 1 first, and it is not a guess but what this board's own drivers send. The gauge and the charger are
//   regmap clients with 2-byte register addresses (regmap-spmi.c:118 BUG_ON(reg_size != 2)) and every
//   address in this read set is above 0xFF, so regmap_spmi_read() splits them onto
//   spmi_ext_register_readl() (:133/:145); spmi.c:189 turns that into SPMI_CMD_EXT_READL = 0x38 and the
//   arbiter maps 0x38..0x3F onto PMIC_ARB_OP_EXT_READL = 1 (spmi-pmic-arb.c:67, :361-363).
//   DbyTouch.cpp issues exactly opcode 1 on exactly this tablet (kPmicOpRead = 1 at :4640, used at
//   :4740-4741) — the only hardware answer any SPMI command on this board has.
// 15 second: PMIC_ARB_OP_READ, the direct read the same switch reaches at opc 0x60..0x7F, for the case
//   where a v5 arbiter takes the SID from the APID map and the channel already *is* the peripheral.
// 13 with the SID at bits 23:20 last, and knowingly *not* what this driver tree does on v5:
//   pmic_arb_fmt_cmd_v2 (spmi-pmic-arb.c:1025) drops the SID and only fmt_cmd_v1 (:1020) writes it. It
//   stays because this board has already shown source and hardware disagreeing about a layout — the v7
//   assumption that answered rc=2 "spmi:layout" on 2026-11-01 — and it is third so that the insurance
//   costs a timeout only once both source-derived spellings have failed.
struct OpForm { uint32_t opcode; bool withSid; };
constexpr OpForm kOpForms[] = { {1, false}, {15, false}, {13, true} };
constexpr unsigned kOpFormCount = 3u;
// The same three shapes on the write side, with the opcodes the same file's write switch produces:
// spmi_ext_register_writel() sends SPMI_CMD_EXT_WRITEL + 0 = 0x30 (spmi.c:267, include/linux/spmi.h:35)
// for any register above 0xFF because regmap-spmi.c:159-178 splits those onto the long form, and
// pmic_arb_write_cmd() maps 0x30..0x37 onto PMIC_ARB_OP_EXT_WRITEL = 0 (:415-417, :65-70). 0x40..0x5F
// would be PMIC_ARB_OP_WRITE = 14 and 0x00..0x0F PMIC_ARB_OP_EXT_WRITE = 2, so those are the second
// and third spellings; the SID rule is the read ladder's rule (fmt_cmd_v2 drops it, fmt_cmd_v1 keeps
// it - :1020-1028).
constexpr OpForm kWriteForms[] = { {0, false}, {14, false}, {2, true} };
constexpr unsigned kWriteFormCount = 3u;
// Every register the write path addresses must sit inside the one 256-byte channel that was
// mapped for it.  This is the check that would have failed the 2026-11-06 data abort at
// compile time instead of on the tablet.
static_assert(kRegWdata0 + 4u <= kChnlsSize, "write register outside the mapped channel");
constexpr uint32_t kCmdOpShift = 27u, kCmdAddrShift = 4u, kCmdSidShift = 20u;

constexpr unsigned kApidTable = 0x60u;   // the USID-2 peripheral ids in use run 0x10..0x41

// Two timers, which is upstream's own shape: ShengBattery.cpp keeps a 60 s refresh timer for the whole
// cycle and a 2 s kRequestMs beside it (ShengBattery.cpp:47 kRequestMs = 2000, kRefreshMs = 60000). The
// fast tier here re-reads only the fields the charge rule consumes and publishes them; the 60 s tier
// keeps the full official cycle. With one 60 s timer a plug or an unplug waited up to a whole cycle to
// reach powerd, which is the measured 「反应很迟钝，得等好一会才正确反馈」. The vendor never waits that
// long because its driver reacts on the usbin_change_pend interrupt; this service has no PMIC interrupt
// path at all (native_battery_stats[9] is 0 and bit 4 of [5] says notifications are not enabled), so the
// 2 s tier is the substitute until an interrupt is wired.
constexpr uint32_t kFirstMs = 250, kRefreshMs = 60000, kStatusMs = 2000;

// ---- one refresh cycle ---------------------------------------------------------------
//
// The shape is upstream's (package/ShengBattmgr.c): a cycle walks a field table, reads each field once,
// treats a field that does not answer as INVALID FOR THIS CYCLE and reads it again in the next one, and
// the snapshot reaches powerd only at the end of a whole cycle (ShengBattery.cpp:150,
// `if (result == BmCycleDone) publish()`). Nothing in that design can freeze a value in place; the
// closest upstream comes to giving up is sheng_battmgr_timeout(), which clears the bit of the one field
// it was holding and moves the cursor on (ShengBattmgr.c:99-106).
//
// A field is -1 unless the bytes answered, agreed with their shadow copy and decoded inside the
// physically possible range. `why` is one byte per field, in the table order below, so a field that is
// absent always has a non-zero reason beside it and an absent measurement never looks like a zero.
enum Why : uint32_t {
    kWhyOk = 0,        // the field holds a reading
    kWhyNoApid = 1,    // the APID map has no channel for that peripheral
    kWhyTimeout = 2,   // the transaction never signalled DONE
    kWhyShadow = 3,    // the register and its copy disagree; the vendor refuses these too
    kWhyRange = 4,     // the bytes decoded to a physically impossible number
    kWhyError = 5,     // DONE with FAILURE|DENIED|DROPPED set
    kWhyNoMap = 6,     // the observer window did not map, so no transaction can be issued at all
    kWhySlowOnly = 7,  // the field belongs to the 60 s tier; the 2 s tier left it alone this cycle
};

// In the order the vendor's status rule consumes them: the gauge numbers, then the presence and
// power-path bits that say a cable is feeding the board, then the charger's own enable, health and
// termination state, then the battery terminal and thermistor.
enum Field : unsigned { kFieldSoc = 0, kFieldV, kFieldI, kFieldPlug, kFieldOnline, kFieldSuspend,
                        kFieldInputCfg, kFieldIclCfg, kFieldIclMax, kFieldIclNow, kFieldFloatVolt,
                        kFieldEnable, kFieldHealth, kFieldStage, kFieldTerminal, kFieldTherm,
                        kFieldCount = 16u };

struct Sample {
    int soc, mv, ma, plug, online, suspend, il, iclc, iclm, icl, flt, enable, stage, cold, hot,
        terminalMissing, thermMissing, rtRaw;
    uint8_t why[kFieldCount];
    // The engine signalled neither DONE nor an error bit for any candidate spelling of one field. That
    // ends this cycle; it does not end the battery.
    bool engineSilent;
    unsigned txns, clean, timeouts, errors;
    // What the input current controller saw and asked, and what its own transactions cost. The RW
    // channel is a different channel from the observer one, so a request that does not answer is
    // counted here and never joins the read totals - a dead write path must not be allowed to make a
    // healthy read cycle look deaf, or the other way round.
    int apsd, apsr, want;
    unsigned wOps, wOk, wTimeouts, wErrors, wDenied;
};

inline void noteWhy(Sample &s, unsigned field, uint32_t reason) {
    s.why[field] = static_cast<uint8_t>(reason);
}

inline bool has(const Sample &s, unsigned field) {
    return s.why[field] == kWhyOk;
}

inline uint32_t rd32(uintptr_t base, uint32_t reg) {
    return *reinterpret_cast<volatile uint32_t *>(base + reg);
}

// Map one physical window uncached. The idiom and the lifetime policy are CpuFreqProbe.cpp:78-84: the
// IODeviceMemory is dropped as soon as the map exists and the map lives for the rest of the boot,
// because this service is never torn down — the platform's attachment keeps it, and the timer it owns
// has no other way to reach the arbiter.
volatile uint32_t *mapWindow(uint64_t base, uint64_t size, IOMemoryMap **keep) {
    IODeviceMemory *memory = IODeviceMemory::withRange(base, size);
    if (!memory) return nullptr;
    *keep = memory->map(kIOMapAnywhere | kIOMapInhibitCache);
    memory->release();
    if (!*keep) return nullptr;
    return reinterpret_cast<volatile uint32_t *>(static_cast<uintptr_t>((*keep)->getVirtualAddress()));
}

}  // namespace

// Two IOTimerEventSources on the service's own work loop - upstream's 60 s refresh and 2 s kRequestMs
// pair, split by the field set they read rather than by a request queue. There is still no inbox:
// nothing here is asynchronous, a transaction answers inside the poll in readByte() or it is dead.
class DbyBattery : public IOPMPowerSource {
    OSDeclareDefaultStructors(DbyBattery)

    IOWorkLoop *loop = nullptr;
    IOTimerEventSource *timer = nullptr, *statusTimer = nullptr;
    IOMemoryMap *coreMap = nullptr, *cnfgMap = nullptr, *obsMap = nullptr;
    volatile uint32_t *obs = nullptr;
    // USID-2 peripheral id -> APID, filled by census(). -1 means firmware left no channel for that
    // block in this view, which is a per-field reason rather than a failure of the whole sample.
    int apid[kApidTable];
    // The command-word spelling: -2 until the first transaction has tried the ladder, then the index
    // that answered, or -1 once every candidate has failed. Zero-initialising this to a real index
    // would silently skip the ladder on the first read, so the -2 is load-bearing.
    int form = -2;
    bool published = false;
    unsigned samples = 0;
    // What the root domain was last told about AC: -1 has never been told. Its own field boots true
    // (IOPMrootDomain.cpp:1667) and receivePowerNotification() is the only writer (:8459-8461), so a
    // board that never calls it reports AC attached for the whole boot no matter what the registers say.
    int acTold = -1;

    // The controller's own state, which has to survive across cycles because a limit is measured in
    // one cycle, armed in the next and judged in the one after that.
    //   phase 0 idle, 1 measure, 2 read-ceiling, 3 apply, 4 settle, 5 verify, 6 hold
    //   step is the index into kIclLadder being armed, good the index last armed without a refusal,
    //   ceiling/aicl0 are the two measurements in mA, snk is TYPE_C_SNK_STATUS raw (-1 unread, never
    //   0), reran says the AICL re-run was actually issued, and locked latches the controller off for
    //   the rest of the boot.  ibPos/ibNeg count the sign of IBAT across the cycles, which is what
    //   turns 电充不进去 into two numbers instead of an interpretation.
    bool iclWrite = false;
    unsigned iclPhase = 0, iclStep = 0, iclGood = 0, iclTicks = 0;
    bool iclLocked = false, iclReran = false;
    int iclCeiling = -1, iclAicl0 = -1, iclSnk = -1;
    unsigned ibPos = 0, ibNeg = 0;
    // Consecutive cycles whose measured IBAT stayed under kIclStarveMa while an override was armed.
    // Reset by any sample that clears the floor, so a load transient cannot accumulate into a verdict.
    unsigned iclStarveTicks = 0;
    // How many times the window closed on a starved cell and the ladder stepped down or gave up, so a
    // reader can tell "never starved" from "starved and recovered".
    unsigned iclStarveEvents = 0;
    // The command-word spelling for writes, on the same -2 rule the read ladder uses: -2 means the
    // ladder has not run, -1 means every spelling failed. Zero-initialising it would skip the ladder.
    int wForm = -2;
    bool rwTried = false;
    IOMemoryMap *rwMapUsb = nullptr, *rwMapMisc = nullptr, *rwMapPdphy = nullptr;
    volatile uint32_t *rwUsb = nullptr, *rwMisc = nullptr, *rwPdphy = nullptr;
    // dby-pd: parsed in startService(), consumed by pdphyListen() and then pdphyGetSourceCap(), each
    // exactly once and never again. Three flags rather than one because "the gate is open", "the open
    // has already run" and "the one frame has already been sent" are different facts to a reader, and
    // the last two keep a retried startService() from toggling 0x46 twice or sending a second frame.
    bool pdListen = false, pdWatched = false, pdTxRan = false;
    // The message id the NEXT frame out of 0x60 carries, and the only piece of transmit state that
    // outlives one call. The spec requires every frame's id to differ from the previous frame's (a
    // receiver drops the repeat as a retransmission), so pdNextMsgId() is the single SOURCE of ids:
    // Get_Source_Cap, the tail's repeats and the Request all take theirs from it in order, and
    // pdSendFrame()/pdSendRequest() record the id the block actually took (a store that fails half way
    // leaves the counter where it was, so it can never hand out an id twice).
    unsigned pdLastMsgId = 0;
    // True once a PS_RDY has answered this sink's Request. It stops the tail's Get_Source_Cap repeats
    // - a contract that exists does not need its capabilities asked for again - while every frame the
    // source sends later is still taken, because the tail keeps listening either way.
    bool pdContract = false;
    // The window's own switch: true from the token that announces a frame until the Request answering
    // it has been stored, during which writeByte()/readByte() print nothing at all. Their two
    // diagnostics ("opcode N answered_addr") fire when the spelling ladder changes, which is rare but
    // not impossible inside a boot - and one of them landing between the token and 0x44 = 0x61 would
    // spend tSenderResponse on the console. This makes "no logging inside the window" a mechanism
    // rather than a convention: see pdAnswerFrame() and pdHandleFrame().
    bool pdQuiet = false;
    // Milliseconds since the last frame this probe took. The tail loop keeps it, and
    // pdHardResetRecover() resets it: the recovery runs three calls deep and has to restart the clock
    // the loop owns, because it is exactly that clock the post-reset wait is measured on.
    unsigned pdQuietMs = 0;
    // True from a hard reset until the source's own Source_Capabilities has been taken (or the tail
    // stops waiting and asks once). A vendor source re-announces itself 600-1000 ms after a hard
    // reset and waits tSenderResponse for the Request; asking first, or sleeping through that
    // announcement, is how a recovery turns one reset into a loop.
    bool pdAwaitCaps = false;
    // The take-failure ladder, counted in POLLS and not in token events. pdTakeBackoff is how many
    // 10 ms polls the tail stands down for; the loop itself decrements it on every poll, so a counter
    // can never sit frozen waiting for a token that has already been released. A stand-down is armed
    // ONLY when the failed take could not release the buffer (PdFrame::rel != 0): while that token is
    // still set no new frame can be latched anyway, and when the release did land the very next frame
    // has to be taken on the next poll - it may be the only Source_Capabilities the boot ever gets.
    unsigned pdTakeBackoff = 0;
    unsigned pdTakeStrikes = 0;
    // The receiver is written off only until the stand-down expires. A write-off that never ended
    // would make one broken take deafen the probe for the rest of the boot - including the hard-reset
    // recovery, which can only be reached through a take.
    bool pdTakeStuck = false;
    // A forced retry after a write-off does not print its own failure: the episode already has its
    // rows, and the whole point of the ladder is that a broken receiver cannot fill the ring.
    bool pdRetrySilent = false;
    // ONE budget for every row the receive ladder can print - "take failed", "rx stuck", "rx
    // recovered", "duplicate" - so a receiver that flaps cannot spend the ring on two kinds of row
    // instead of one. kPdTakeRows rows plus the one "capped" notice is the whole of it: seven lines,
    // whatever the window length and whatever the failure pattern.
    unsigned pdTakeRows = 0;
    bool pdTakeRowsCapped = false;
    // The MessageID of the last message received on SOP, -1 before the first one. PD numbers each
    // port's OWN transmissions and increments only after a send succeeds, so a repeat of the last id
    // received is a retransmission the spec says to discard. This is the ONLY id rule that governs a
    // frame we RECEIVE: a response carries the SOURCE's next id, never the id of the Request it
    // answers, and checking equality against our Request was the defect this field replaces. GoodCRC is
    // exempt: its id is the id of OUR frame that it acknowledges, not the source's own counter.
    int pdRxLastId = -1;
    // Per-APID write owner, from the ownership table census() already reads: 0xff when the table did
    // not answer. spmi-pmic-arb.c will not issue a write on a channel this EE does not own (:1007-
    // 1011) and neither will this file.
    unsigned char writeEe[kApidTable];

    // ---- the bus -------------------------------------------------------------------------------

    // True only when the arbiter said DONE with no FAILURE/DENIED/DROPPED bit, which is the branch
    // structure of pmic_arb_wait_for_done() (spmi-pmic-arb.c:243-275): DONE with an error bit is a
    // failed transaction and a timeout is not a result either.
    // 1 = DONE with no error bit and data taken, 0 = never signalled DONE, -1 = DONE with an error bit.
    // The three cases are not one failure: spmi-pmic-arb.c treats them apart, and so must the caller.
    int spmiAttempt(unsigned channel, const OpForm &f, uint8_t address, uint8_t *out, Sample &s) {
        volatile uint32_t *ch = reinterpret_cast<volatile uint32_t *>(
            reinterpret_cast<uintptr_t>(obs) + kObsEeStride * kOwnEe + kObsApidStride * channel);
        uint32_t cmd = (f.opcode << kCmdOpShift) | (static_cast<uint32_t>(address) << kCmdAddrShift);
        if (f.withSid) cmd |= kPmicUsid << kCmdSidShift;
        ch[kRegCmd / 4] = cmd;                       // pmic_arb_read_cmd(), under its own spinlock
        uint32_t status = 0;
        for (unsigned poll = 0; poll < kPolls; ++poll) {
            status = ch[kRegStatus / 4];
            if (status & kStatusDone) break;
        }
        if (!(status & kStatusDone)) { ++s.timeouts; return 0; }
        if (status & kStatusErrorMask) { ++s.errors; return -1; }
        *out = static_cast<uint8_t>(ch[kRegRdata0 / 4] & 0xffu);
        return 1;
    }

    // One SPMI write, in the vendor's own order: the byte into WDATA0, then the command word, then
    // DONE on the same request channel. Only the two peripherals the input-current path touches can
    // ever reach here, and only through a channel the ownership table gave to this EE.
    // 1 = DONE clean, 0 = never signalled DONE, -1 = DONE with an error bit.
    //
    // `ch` is the channel itself.  openWriteChannels() already folded 0x10000 * apid into the
    // address it mapped, so the stride must not be applied a second time here: doing that put the
    // first WDATA0 write 0x10000 * apid past the end of a 256-byte mapping and took a kernel data
    // abort on 2026-11-06 before a single row printed.  Nothing may be addressed outside the mapped
    // size, which the static_assert by kWriteFormCount pins so this cannot come back.
    int spmiWriteAttempt(volatile uint32_t *ch, const OpForm &f,
                         uint8_t address, uint8_t value, Sample &s) {
        // bc is bits 2:0 of the command word and is len-1; one byte is therefore 0 and needs no term
        // (pmic_arb_fmt_cmd_v2, spmi-pmic-arb.c:1025).
        uint32_t cmd = (f.opcode << kCmdOpShift) | (static_cast<uint32_t>(address) << kCmdAddrShift);
        if (f.withSid) cmd |= kPmicUsid << kCmdSidShift;
        ++s.wOps;
        ch[kRegWdata0 / 4] = value;
        ch[kRegCmd / 4] = cmd;
        uint32_t status = 0;
        for (unsigned poll = 0; poll < kPolls; ++poll) {
            status = ch[kRegStatus / 4];
            if (status & kStatusDone) break;
        }
        if (!(status & kStatusDone)) { ++s.wTimeouts; return 0; }
        if (status & kStatusErrorMask) { ++s.wErrors; return -1; }
        ++s.wOk;
        return 1;
    }

    // The write-side twin of readByte(), including its ladder. Returns 0 when the byte landed; the
    // non-zero reasons are named in the row rather than smoothed over.
    int writeByte(uint32_t ppid, uint8_t address, uint8_t value, Sample &s) {
        const unsigned periph = ppid & 0xffu;
        if (!rwTried) openWriteChannels(s);
        if (periph >= kApidTable || apid[periph] < 0) { ++s.wDenied; return 1; }
        if (writeEe[periph] != kOwnEe) { ++s.wDenied; return 2; }
        volatile uint32_t *win = rwWindow(ppid);
        if (!win) { ++s.wDenied; return 3; }
        if (wForm >= 0) {
            const int r = spmiWriteAttempt(win, kWriteForms[static_cast<unsigned>(wForm)],
                                           address, value, s);
            if (r == 1) return 0;
            if (r == 0) return 4;
            wForm = -2;
        }
        for (unsigned i = 0; i < kWriteFormCount; ++i) {
            const int r = spmiWriteAttempt(win, kWriteForms[i], address, value, s);
            if (r == 1) {
                const bool changed = wForm != static_cast<int>(i);
                wForm = static_cast<int>(i);
                if (changed && !pdQuiet)
                    kprintf("DbyBattery: write opcode=%u sid=%u answered addr=0x%x\n",
                          kWriteForms[i].opcode, static_cast<unsigned>(kWriteForms[i].withSid),
                          static_cast<unsigned>(address));
                return 0;
            }
            if (r == 0) return 4;
        }
        return 5;
    }

    // regmap_update_bits() semantics, which is all smblib_masked_write() is (smb5-lib.c:86-89): read
    // the byte, keep every bit the mask does not name, write the whole byte back. A register this
    // file cannot read is a register it will not write blind.
    int maskedWrite(uint32_t ppid, uint8_t address, uint8_t mask, uint8_t value, Sample &s) {
        uint8_t cur = 0;
        const Why w = readByte(ppid, address, &cur, s);
        if (w != kWhyOk) return 100 + static_cast<int>(w);
        const uint8_t next = static_cast<uint8_t>((cur & ~mask) | (value & mask));
        return writeByte(ppid, address, next, s);
    }

    // The three windows, mapped once, here, and only under a write gate: dby-battery=2 for the two
    // input-current blocks, dby-pd=1 for the PD PHY. The offset arithmetic is the vendor's
    // (0x10000 * apid, spmi-pmic-arb.c:1013) and the ownership test is the -EPERM at :1007-1011 moved
    // in front of the map: a channel another EE owns is not even asked for. The third pass costs one
    // mapping and one row; it writes nothing itself, so it cannot enable anything on its own.
    void openWriteChannels(Sample &s) {
        rwTried = true;
        for (unsigned pass = 0; pass < 3; ++pass) {
            const uint32_t ppid = pass == 0 ? kPpidUsb : (pass == 1 ? kPpidMisc : kPpidPdphy);
            const unsigned periph = ppid & 0xffu;
            if (periph >= kApidTable || apid[periph] < 0) continue;
            // 512 channels of 0x10000 are exactly the chnls window the dts describes
            // (kona.dtsi:3523-3529), so an apid at or past the end names an address no mapping can
            // cover.  The value is read out of the arbiter, so it is range-checked, not trusted.
            if (static_cast<uint64_t>(static_cast<int>(apid[periph])) >= (kChnlsRegionSize / kRwStride)) {
                kprintf("DbyBattery: ppid=0x%x apid=%d is outside the chnls region: no channel "
                      "mapped\n", ppid, apid[periph]);
                continue;
            }
            if (writeEe[periph] != kOwnEe) {
                kprintf("DbyBattery: ppid=0x%x write ee=%u is not this EE's %u: no channel mapped\n",
                      ppid, static_cast<unsigned>(writeEe[periph]), kOwnEe);
                continue;
            }
            IOMemoryMap **keep = pass == 0 ? &rwMapUsb : (pass == 1 ? &rwMapMisc : &rwMapPdphy);
            volatile uint32_t *w = mapWindow(kChnlsBase + kRwStride *
                                                    static_cast<uint64_t>(apid[periph]),
                                             kChnlsSize, keep);
            if (pass == 0) rwUsb = w; else if (pass == 1) rwMisc = w; else rwPdphy = w;
            kprintf("DbyBattery: rw channel ppid=0x%x apid=%d at 0x%x %s\n", ppid, apid[periph],
                  static_cast<unsigned>(kChnlsBase + kRwStride * static_cast<uint64_t>(apid[periph])),
                  w ? "mapped" : "did not map");
        }
    }

    // ---- the vendor's two input-current arms, transcribed ---------------------------------------
    //
    // smblib_set_icl_current() (smb5-lib.c:1487-1564) splits by the source type. The SDP arm
    // (:1500-1519) forces the request to SDP_CURRENT_UA under Huawei isolation and calls
    // set_sdp_current() (:1427-1481), which writes USBIN_ICL_OPTIONS' two speed bits and then
    // smblib_icl_override(SW_OVERRIDE_USB51_MODE); the tail at :1541-1559 then unsuspends the input
    // and re-runs AICL. The high-current arm writes the usb_icl charge parameter - one full byte,
    // (ua - min)/step with min 0 and step 50000 (smblib_set_charge_param :730-764, table
    // qpnp-smb5.c:143-149) - and takes SW_OVERRIDE_HC_MODE, for which the source explicitly skips the
    // AICL rerun (:1557-1559).
    //
    // Both override shapes come from smblib_icl_override() (:175-222) with this board's
    // chg->usb_third_bc_12 = true, which kona/DBY/common/huawei_charger.dtsi:147 gives by setting
    // `usb-thd-bc-12` on &pm8150b_charger and qpnp-smb5.c:472 reads. That is why SW_OVERRIDE_HC_MODE
    // here sets CMD_ICL_OVERRIDE bit 0 and clears ICL_OVERRIDE_AFTER_APSD (:189-196) instead of the
    // other way round, and why smblib_apsd_enable()'s BC1P2_SRC_DETECT_BIT is never touched: under
    // the same flag that helper forces detection OFF (smb5-lib.c:1005-1010), because this tablet asks
    // an FSA9685 rather than the PMIC what is plugged in.
    //
    // set_sdp_current()'s FORCE_FLOAT_SDP write (:1460-1473) is not reproduced: it fires only when
    // chg->real_charger_type says USB while the APS-D result says FLOAT, and real_charger_type is a
    // driver variable that the FSA9685 path fills (qpnp-smb5.c:1249). No register holds it, so an
    // offline service cannot know it and will not pretend to.
    // Each arm answers with the number of writes that did not land. It is the arm's own verdict, not
    // the sample's aggregate tally: a sequence where one of the five or six writes failed leaves a
    // register state that no table describes, and reading ok>0 as "applied" would print that state
    // as an applied override.
    unsigned applySdpArm(Sample &s) {
        unsigned failed = 0;
        failed += maskedWrite(kPpidUsb, kAdUsbinIclOptions,
                        static_cast<uint8_t>((1u << kIclOptionsUsb3p0Bit) |
                                             (1u << kIclOptionsUsb51Bit)),
                        static_cast<uint8_t>(1u << kIclOptionsUsb51Bit), s) != 0;   // :1475-1477
        failed += maskedWrite(kPpidUsb, kAdUsbinIclOptions, 1u << kIclOptionsModeChgBit, 0, s) != 0;   // :208-212
        failed += maskedWrite(kPpidUsb, kAdCmdIclOverride, 1u << kCmdIclOverrideBit,
                    1u << kCmdIclOverrideBit, s) != 0;                                       // :214-218
        failed += maskedWrite(kPpidUsb, kAdUsbinLoadCfg, 1u << kLoadCfgOverrideAfterApsdBit, 0, s) != 0;  // :220-222
        failed += maskedWrite(kPpidUsb, kAdUsbinCmdIl, 1u << kUsbinSuspendSetBit, 0, s) != 0;           // :775-777
        // smblib_run_aicl() :2683-2705: no rerun while the input is still suspended, otherwise one
        // bit in MISC 0x1644. The vendor's own tail call at :1543 repeats the three override writes
        // with the same values; one pass reaches the same register state, so the second is not sent.
        uint8_t path = 0;
        if (readByte(kPpidDcdc, kAdPowerPath, &path, s) == kWhyOk &&
            ((path >> kUsbinSuspendStsBit) & 0x01u) == 0)
            failed += maskedWrite(kPpidMisc, kAdAiclCmd, 1u << kAiclRerunBit, 1u << kAiclRerunBit, s) != 0;
        return failed;
    }

    unsigned applyHcArm(int ua, Sample &s) {
        unsigned failed = 0;
        failed += writeByte(kPpidUsb, kAdUsbinIclCfg, static_cast<uint8_t>(ua / 50000), s) != 0;  // :754, full byte
        failed += maskedWrite(kPpidUsb, kAdUsbinIclOptions, 1u << kIclOptionsModeChgBit,
                    1u << kIclOptionsModeChgBit, s) != 0;                               // :208-212
        failed += maskedWrite(kPpidUsb, kAdCmdIclOverride, 1u << kCmdIclOverrideBit,
                    1u << kCmdIclOverrideBit, s) != 0;                                   // :191-196
        failed += maskedWrite(kPpidUsb, kAdUsbinLoadCfg, 1u << kLoadCfgOverrideAfterApsdBit, 0, s) != 0;
        failed += maskedWrite(kPpidUsb, kAdUsbinCmdIl, 1u << kUsbinSuspendSetBit, 0, s) != 0;
        return failed;
    }

    // HW_AUTO_MODE, the state the vendor is in when it is not overriding anything (smb5-lib.c:203-207
    // with icl_override = 0 and apsd_override = 0). This is the rollback, and it is the vendor's own
    // spelling rather than an invented "off". It answers the same way, so a rollback that did not
    // land is reported rather than assumed.
    unsigned applyHwAuto(Sample &s) {
        unsigned failed = 0;
        failed += maskedWrite(kPpidUsb, kAdUsbinIclOptions, 1u << kIclOptionsModeChgBit,
                    1u << kIclOptionsModeChgBit, s) != 0;
        failed += maskedWrite(kPpidUsb, kAdCmdIclOverride, 1u << kCmdIclOverrideBit, 0, s) != 0;
        failed += maskedWrite(kPpidUsb, kAdUsbinLoadCfg, 1u << kLoadCfgOverrideAfterApsdBit, 0, s) != 0;
        return failed;
    }

    const char *apsdName(uint8_t stat, uint8_t res) {
        if (!(stat & (1u << kApsdDoneBit))) return "not-done";
        if (res == kDcpResultBit && (stat & (1u << kQcChargerBit))) return "hvdcp2";
        if (res == (kDcpResultBit | kQc3ResultBit)) return "hvdcp3";
        if (res == (kDcpResultBit | kQc2ResultBit)) return "hvdcp2";
        switch (res) {
            case kSdpResultBit: return "sdp";
            case kOcpResultBit: return "ocp";
            case kCdpResultBit: return "cdp";
            case kDcpResultBit: return "dcp";
            case kFloatResultBit: return "float";
            default: break;
        }
        if ((stat & (1u << kQcChargerBit)) != 0) return "hvdcp2";
        return res == 0 ? "none" : "unknown";
    }

    // ---- the input-current controller ----------------------------------------------------------
    //
    // It runs on the 2 s tier because that is this tablet's own tempo for the same question:
    // bc12_change_work() retries the detection every 500 ms (qpnp-smb5.c:3390-3414) and the vendor
    // would react to the usb_plugin/apsd-done interrupts in milliseconds.
    //
    // What it does is the vendor's sequence for a plugged source, transcribed into the one state a
    // host can reach without the charger driver: check that a software limit is legal at all
    // (smb5-lib.c:1498-1500), ask the hardware what the cable gives (smblib_run_aicl(), :2683-2705),
    // read the answer back out of the two status bytes (AICL_ICL_STATUS_REG :135 and
    // ICL_MAX_STATUS_REG :133, which is what smblib_get_icl_current() reports at :1570-1580), arm
    // the largest value in this board's own table that the answer allows, and believe the
    // real-time status when it says the source refused.
    //
    // It does not climb.  The 2026-11-06 rows are why: with a free ladder the arm ended at DCP's
    // 2300 mA while the PMIC's status bytes said 500, and IBAT went from +548 mA at want=1200 to
    // -861 mA at want=2300.  An arm above what a source can give does not buy current; the input
    // sags, the charger's own voltage-controlled loop throttles to nothing, and the cell pays for
    // the system load.  The ceiling therefore picks the value and the table bounds the ceiling.
    //
    // Phases:
    //   0 idle     - no cable, or the write tier is off.  Nothing is touched.
    //   1 measure  - the DAM guard, then smblib_run_aicl(RERUN_AICL) so the status bytes are a fresh
    //                measurement of the cable that is in the port now and not Android's last latch.
    //                The input-current registers are still untouched at this point.
    //   2 ceiling  - read both status bytes; the larger is the ceiling, because a limit that some
    //                Android voter had already pulled down is not evidence that the cable cannot give
    //                more.  Neither answering is answered with SDP_CURRENT_UA, the value
    //                update_sw_icl_max() votes for an ordinary USB host port (smb5-lib.c:1516 and
    //                :6243-6248, smb5-lib.h:106).  Never 0, never "unknown".
    //   3 apply    - one arm of smblib_set_icl_current() for the voted value: the SDP/USB51 arm at
    //                500, the high-current arm above it, exactly as :1487-1564 splits them.
    //   4 settle   - kIclSettleTicks ticks without writing, so the judgement reads a settled input.
    //   5 verify   - USBIN INT_RT_STS: COLLAPSE (bit 0, whose hardware response the driver arms
    //                itself at qpnp-smb5.c:3165/:3168) or UV (bit 2) means the source refused what
    //                was just asked for, so the vote drops one table step.  A refusal at 500 - the
    //                value this board votes for a host port - ends it: HW_AUTO_MODE goes back and
    //                the controller stops for the boot, because the PMIC's own automatic limit is
    //                then the only answer left that is not mine.
    //   6 hold     - the voted value stays.  Each 60 s tier re-reads the ceiling, so a different
    //                cable re-arms; while an override is armed the status bytes echo that override,
    //                which makes the re-read stable rather than a second ladder.
    //
    // The IBAT sign tally is the outcome measure: it is the one number in this row that is not
    // produced by anything this controller wrote.
    //
    // One guard runs before any of it.  smblib_set_icl_current() refuses to configure a limit from
    // software for a debug-accessory sink (smb5-lib.c:1498-1500), and the byte that answers that
    // question is TYPE_C_SNK_STATUS_REG.  -1 means the byte never answered, which is not the same
    // statement as a DAM being present and is printed as such.
    int damSnk(Sample &s) {
        uint8_t a = 0;
        if (readByte(kPpidTypec, kAdTypecSnkStatus, &a, s) != kWhyOk) return -1;
        return static_cast<int>(a & kSnkDamMask);
    }

    // One charge-parameter status byte, decoded the way smblib_get_charge_param() decodes it:
    // raw * step_u + min_u with usb_icl min 0 step 50000 uA (smb5-lib.c:396-416 against
    // smb_pm8150b_params, qpnp-smb5.c:143-149).
    int statusMa(uint32_t ppid, uint8_t addr, Sample &s) {
        uint8_t a = 0;
        if (readByte(ppid, addr, &a, s) != kWhyOk) return -1;
        return static_cast<int>(a) * static_cast<int>(kIclStepMa);
    }

    // The last table entry at or below the ceiling.  The table is ascending, so the final match
    // wins; a ceiling under 500 answers 0 because 500 mA is what this board votes for a USB host
    // port and its table holds nothing smaller.
    unsigned voteForCeiling(int ceilingMa) {
        unsigned best = 0;
        for (unsigned i = 0; i < kIclStepCount; ++i) {
            if (kIclLadder[i].ua / 1000 <= ceilingMa) best = i;
        }
        return best;
    }

    void runIcl(Sample &s, bool full) {
        if (!iclWrite) return;
        if (s.plug < 0 || s.rtRaw < 0) return;
        if (s.plug == 0) {
            if (iclPhase != 0) {
                iclPhase = 0;
                iclReran = false;
                kprintf("DbyBattery: icl idle: input left USBIN_RT_STS at step=%u want=%d\n",
                      iclStep, kIclLadder[iclStep].ua / 1000);
            }
            // A new cable deserves a fresh verdict: the window, the ceiling and a previous lock all
            // belong to the source that just left. Without this the old cable's samples decide the
            // new cable's first hold cycle, and a lock from a starved SDP port would survive a replug
            // for the rest of the boot.
            iclStarveTicks = 0;
            iclCeiling = -1;
            iclStep = 0;
            iclGood = 0;
            iclLocked = false;
            return;
        }
        if (iclLocked) return;
        // Counted rather than sampled once: one IBAT reading is a moment inside a load transient,
        // the pair of counts over a boot is the answer to whether the armed limit charges the cell.
        if (s.ma > 0) ++ibPos;
        else if (s.ma < 0) ++ibNeg;
        // The starve window: consecutive plugged cycles in which the cell is genuinely not taking
        // current. Two conditions keep it honest, both from review:
        //   - a cycle whose IBAT read failed is NOT evidence. s.ma keeps the -1 sentinel when the gauge
        //     pair does not answer, and -1 is below the floor, so without this test a broken gauge
        //     walks the ladder to the bottom and locks the override for the boot;
        //   - a cycle in which the charger is not trying to charge is NOT evidence either: taper runs
        //     through the floor by design, terminate sits at ~0, and charge-disabled, suspended input,
        //     too-cold and too-hot all mean the same thing. Without this, a near-full boot reports
        //     "an SDP port cannot feed this board" while the cell is charging correctly.
        const bool ibatKnown = has(s, kFieldI);
        const bool trying = has(s, kFieldStage) && has(s, kFieldEnable) && s.enable != 0 &&
                            s.suspend == 0 && s.cold == 0 && s.hot == 0 &&
                            s.stage != kStageTaper && s.stage != kStageTerminate;
        if (ibatKnown && trying && s.ma < kIclStarveMa) ++iclStarveTicks;
        else iclStarveTicks = 0;

        uint8_t stat = 0, res = 0;
        Why w = readByte(kPpidUsb, kAdApsdStatus, &stat, s);
        if (w == kWhyOk) w = readByte(kPpidUsb, kAdApsdResult, &res, s);
        s.apsd = w == kWhyOk ? static_cast<int>(stat) : -1;
        s.apsr = w == kWhyOk ? static_cast<int>(res & kApsdResultMask) : -1;
        s.want = kIclLadder[iclStep].ua / 1000;
        const bool refused = ((s.rtRaw >> kUsbinCollapseBit) & 0x01u) != 0 ||
                             ((s.rtRaw >> kUsbinUvBit) & 0x01u) != 0;

        if (iclPhase == 0) {
            iclPhase = 1;
            iclTicks = 0;
        }
        if (iclPhase == 1) {
            iclSnk = damSnk(s);
            if (iclSnk > 0) {
                iclLocked = true;
                kprintf("DbyBattery: icl stopped: TYPE_C_SNK_STATUS says a debug-accessory sink "
                      "(SNK_DAM=0x%02x), so smblib_set_icl_current() would configure nothing; "
                      "registers left as they were found\n", static_cast<unsigned>(iclSnk));
                return;
            }
            // smblib_run_aicl() reads POWER_PATH_STATUS and skips the command while the input is
            // suspended (:2691-2700); the same condition is honoured here, so a suspended input is
            // not quietly measured as if it were live.
            if (s.suspend == 0) {
                maskedWrite(kPpidMisc, kAdAiclCmd, 1u << kAiclRerunBit, 1u << kAiclRerunBit, s);
                iclReran = true;
            }
            iclAicl0 = statusMa(kPpidDcdc, kAdIclStatus, s);
            iclCeiling = iclAicl0;
            iclTicks = 0;
            iclPhase = 2;
            kprintf("DbyBattery: icl measure: aicl=%d reran=%d snk=%d apsd=%s plug=%d on=%d "
                  "sus=%d writes=%u ok=%u deny=%u\n", iclAicl0, iclReran ? 1 : 0, iclSnk,
                  apsdName(stat, res & kApsdResultMask), s.plug, s.online, s.suspend,
                  s.wOps, s.wOk, s.wDenied);
            return;
        }
        if (iclPhase == 2) {
            if (++iclTicks < kIclSettleTicks) return;
            const int aicl = statusMa(kPpidDcdc, kAdIclStatus, s);
            const int iclmax = statusMa(kPpidDcdc, kAdIclMax, s);
            int ceiling = aicl > iclmax ? aicl : iclmax;
            if (ceiling < 0) ceiling = kIclLadder[0].ua / 1000;
            iclCeiling = ceiling;
            iclStep = voteForCeiling(iclCeiling);
            iclPhase = 3;
            kprintf("DbyBattery: icl ceiling: aicl=%d iclmax=%d -> %d mA, vote=%s\n", aicl, iclmax,
                  iclCeiling, kIclLadder[iclStep].name);
            return;
        }
        if (iclPhase == 3) {
            // The verdict is the arm's own count of writes that did not land. `ok > 0` is not one: an
            // arm that took one register out of six leaves a controller in a state no register table
            // describes, and advancing to settle would print it as an applied override.
            const unsigned failed = iclStep == 0 ? applySdpArm(s) : applyHcArm(kIclLadder[iclStep].ua, s);
            kprintf("DbyBattery: icl apply step=%u name=%s want=%d ceiling=%d apsd=%s "
                  "writes=%u ok=%u deny=%u failed=%u\n", iclStep, kIclLadder[iclStep].name,
                  kIclLadder[iclStep].ua / 1000, iclCeiling,
                  apsdName(stat, res & kApsdResultMask), s.wOps, s.wOk, s.wDenied, failed);
            if (s.wOps == 0 || (s.wOk == 0 && s.wDenied > 0)) {
                // No channel, or the arbiter's ownership rule refused it, or the window never mapped.
                // Saying so once and stopping is the honest answer; a controller that only counts
                // denials every two seconds is noise.
                iclLocked = true;
                kprintf("DbyBattery: icl stopped: the write path is unavailable (ops=%u denied=%u "
                      "wform=%d)\n", s.wOps, s.wDenied, wForm);
            } else if (s.wOk == 0) {
                iclLocked = true;
                kprintf("DbyBattery: icl stopped: no write answered (ops=%u to=%u er=%u wform=%d); "
                      "registers left as they were found\n", s.wOps, s.wTimeouts, s.wErrors, wForm);
            } else if (failed) {
                // A partial arm is not an arm. Put the controller back in the vendor's idle spelling
                // (HW_AUTO_MODE), say how much of the rollback also failed, and stop voting: the next
                // rung would be applied on top of a state this file cannot name.
                const unsigned rolled = applyHwAuto(s);
                iclLocked = true;
                kprintf("DbyBattery: icl partial apply step=%u name=%s failed=%u write(s) did not "
                      "land; rollback hw_auto failed=%u, ladder stopped (writes=%u ok=%u)\n", iclStep,
                      kIclLadder[iclStep].name, failed, rolled, s.wOps, s.wOk);
            } else {
                iclGood = iclStep;
                iclTicks = 0;
                iclPhase = 4;
                // The window measures THIS arm, so it starts here and not at the plug: the cycles
                // spent measuring the ceiling belong to the previous state.
                iclStarveTicks = 0;
            }
            return;
        }
        if (iclPhase == 4) {
            if (++iclTicks < kIclSettleTicks) return;
            iclPhase = 5;
        }
        if (iclPhase == 5) {
            const int armed = kIclLadder[iclStep].ua / 1000;
            if (!refused) {
                iclPhase = 6;
                kprintf("DbyBattery: icl holding want=%d (rt=0x%02x) ceiling=%d ma=%d\n", armed,
                      s.rtRaw, iclCeiling, s.ma);
                return;
            }
            if (iclStep == 0) {
                const unsigned rolled = applyHwAuto(s);
                iclLocked = true;
                kprintf("DbyBattery: icl rollback: even %d mA collapsed the input (rt=0x%02x); "
                      "HW_AUTO_MODE restored (failed=%u), controller off for this boot\n", armed,
                      s.rtRaw, rolled);
                return;
            }
            // One table step down.  The measurement said this cable could give more and the
            // hardware just said it did not, so the value below it in the same table is the one the
            // refusal actually supports.
            --iclStep;
            iclCeiling = kIclLadder[iclStep].ua / 1000;
            iclPhase = 3;
            kprintf("DbyBattery: icl refused want=%d (rt=0x%02x), re-voting %d\n", armed, s.rtRaw,
                  kIclLadder[iclStep].ua / 1000);
            return;
        }
        // hold: on the slow tier only.  Re-read the ceiling so a different cable is re-voted, and
        // step back on a refusal; an echo of the override is not a new ceiling and changes nothing.
        if (iclPhase == 6 && full) {
            const int armed = kIclLadder[iclStep].ua / 1000;
            if (refused) {
                if (iclStep == 0) {
                    const unsigned rolled = applyHwAuto(s);
                    iclLocked = true;
                    kprintf("DbyBattery: icl late rollback: %d mA collapsed the input (rt=0x%02x); "
                          "HW_AUTO_MODE restored (failed=%u)\n", armed, s.rtRaw, rolled);
                    return;
                }
                --iclStep;
                iclPhase = 3;
                kprintf("DbyBattery: icl late refusal want=%d (rt=0x%02x), re-voting %d\n", armed,
                      s.rtRaw, kIclLadder[iclStep].ua / 1000);
                return;
            }
            const int aicl = statusMa(kPpidDcdc, kAdIclStatus, s);
            const int iclmax = statusMa(kPpidDcdc, kAdIclMax, s);
            const int ceiling = aicl > iclmax ? aicl : iclmax;
            // Only a ceiling BELOW the armed value is a new fact. Once the override is written the
            // status bytes echo it (2026-11-25: armed 1500 on an SDP port, aicl0 came back 1500), so
            // equal-or-higher is this file's own writing and must not be re-voted upward from - that
            // is how a 500 mA port ended up armed at 1500 with the cell at +29 mA.
            if (ceiling >= 0 && ceiling < iclCeiling) {
                const unsigned vote = voteForCeiling(ceiling);
                kprintf("DbyBattery: icl ceiling fell %d -> %d (iclmax=%d aicl=%d)\n", iclCeiling,
                      ceiling, iclmax, aicl);
                iclCeiling = ceiling;
                if (vote != iclStep) {
                    iclStep = vote;
                    iclPhase = 3;
                }
                // Return either way: a ceiling that fell without changing the vote was still acted
                // on, and falling through would hand this cycle to the starve verdict and discard
                // the measurement that was just taken.
                return;
            }
        }
        // The starve verdict. It is checked from the hold phase and after the refusal branch, so a
        // window that closes on a port the hardware never complained about still ends the override.
        // Only ICL is written and only the gauge is read, which is the write set this work is bound to.
        if (iclPhase == 6 && !refused && iclStarveTicks >= kIclStarveTicks) {
            const int armed = kIclLadder[iclStep].ua / 1000;
            const unsigned starvedFor = iclStarveTicks;
            ++iclStarveEvents;
            iclStarveTicks = 0;
            if (iclStep == 0) {
                const unsigned rolled = applyHwAuto(s);
                iclLocked = true;
                kprintf("DbyBattery: icl starved at %d mA for %u cycles (ma=%d); an SDP port cannot "
                      "feed this board, HW_AUTO_MODE restored (failed=%u), controller off (events=%u)\n",
                      armed, starvedFor, s.ma, rolled, iclStarveEvents);
                return;
            }
            --iclStep;
            iclCeiling = kIclLadder[iclStep].ua / 1000;
            iclPhase = 3;
            kprintf("DbyBattery: icl starved at %d mA (ma=%d) for %u cycles, re-voting %d (events=%u)\n",
                  armed, s.ma, starvedFor, kIclLadder[iclStep].ua / 1000, iclStarveEvents);
            return;
        }
    }

    // Which request channel this peripheral's writes go through: USBIN, MISC and the PD PHY are the
    // only three this file ever names, and each has its own window because each has its own APID.
    // Everything that is neither of the last two still lands in the USBIN window on purpose: that is
    // the arm rwWindow() was written for, so the ICL path keeps the exact channel it had before, and a
    // PPID that is not MISC cannot be re-pointed at the PD PHY by accident.
    volatile uint32_t *rwWindow(uint32_t ppid) const {
        if (ppid == kPpidMisc) return rwMisc;
        if (ppid == kPpidPdphy) return rwPdphy;
        return rwUsb;
    }

    // ---- dby-pd=1, stage one: open the PD PHY and watch it, without sending a frame ----------------
    //
    // Why this cannot change the charging contract, which is the first question the write deserves.
    // Enabling the sink PHY only lets the block RECEIVE. In USB-PD the source states its capabilities
    // in Source_Capabilities and the port contract becomes the requested PDO only when the sink answers
    // with a Request, which the source confirms with Accept and then PS_RDY. THIS function writes no
    // transmit register at all (TX_SIZE 0x42, TX_CONTROL 0x44, TX_BUFFER_HDR 0x60/0x61, TX_DATA
    // 0x62..0x65): its only stores are the open sequence and one 0x4B = 0, which hands back a buffer
    // nothing has claimed, so no contract can move because of anything in here. The frames come later
    // and from pdphyGetSourceCap() - one Get_Source_Cap, and the Request that answers what the source
    // replies to it.
    //
    // The open sequence is now the vendor's own, in its order (qpnp-pdphy.c:391-406): 0x46 cleared,
    // 0x46 CONTROL_ENABLE set, 0x4C = 0x21, 0x4B = 0. The two 0x46 stores are the enable. 0x4C
    // FRAME_FILTER is not optional, and leaving it out was this round's defect: its bit0 is EN_SOP and
    // its bit5 is EN_HARD_RESET (usbpd.h:52-55), and each bit ENABLES a frame type, so a clear bit
    // FILTERS that type out. Every frame a sink is ever sent - Source_Capabilities above all - is an
    // SOP frame, so a block whose filter is clear receives nothing however well its enable reads back.
    // That makes "enctl=0x01, token=0 for 3.2 s" consistent with a receiver that was never allowed to
    // accept a frame, which is the hypothesis this write tests. The original filter value is read
    // first and printed, so the row can tell the two histories apart: filter=0x00 means the filter was
    // closed and this write is the fix; filter=0x21 means it was already open and the silence belongs
    // to the source or to the CC path instead. 0x40 MSG_CONFIG is not rewritten by this function (it
    // already holds this unit's PD 2.0 sink role), and 0x4E BIST, 0x48 RX_SIZE, 0x4A RX_STATUS and
    // 0x80 RX_BUFFER stay untouched here; the transmit stage below is the only thing that reads those
    // three, and only after 0x4B says a frame is latched.
    //
    // 0x4B = 0 is the only acknowledge this file writes, and it writes only 0. The byte says who owns
    // the receive buffer: 0 hands it back to the hardware, so the next frame can be latched, while a
    // non-zero value marks it as software-owned and the vendor path then answers -EBUSY until it is
    // cleared. Writing 0 is safe here and only here, because nothing has been taken: there is no
    // message to release, and the file is not claiming to hold one it never read. The token poll still
    // runs afterwards, so a frame that arrives from now on has somewhere to land.
    //
    // The enable is NOT restored to 0 at the end, and that is a decision rather than an omission. A
    // boot with this gate off still leaves enctl=0x00 (measured 2026-11-30), so a boot with it on has to
    // differ; restoring it would toggle the block 0 -> 1 -> 0 every boot, which is the re-arm churn the
    // watch exists to avoid and would also drop a receiver that a later round may want to keep. The
    // block is left enabled so that the next thing to look at it sees the same receiver this poll saw.
    //
    // Every failure answers with a number instead of returning quietly: writeByte()'s 0..5 are its own
    // ladder's verdicts (1 no APID, 2 not this EE's channel, 3 no window, 4 never DONE, 5 every spelling
    // refused) and readByte()'s are the Why enum. A byte that did not answer makes token -1 rather than
    // 0, because "no message arrived" and "the token could not be read" are different facts.
    void pdphyListen(Sample &s) {
        if (pdWatched) return;
        pdWatched = true;
        const unsigned periph = kPpidPdphy & 0xffu;
        if (periph >= kApidTable || apid[periph] < 0) {
            kprintf("DbyBattery: pdphy enable refused: apid=-1 (peripheral 0x%02x unmapped)\n", periph);
            return;
        }
        if (writeEe[periph] != kOwnEe) {
            kprintf("DbyBattery: pdphy enable refused: write ee=%u is not this EE's %u\n",
                  static_cast<unsigned>(writeEe[periph]), kOwnEe);
            return;
        }
        // First the history, then the changes: this read pair is the only row in the file that says
        // what the block heard BEFORE this boot touched it, and every store below would blur that
        // answer. It is two reads and no store, so it costs the window nothing.
        pdIntRow("pre", s);
        uint8_t cur = 0;
        Why w = readByte(kPpidPdphy, kAdPdEnControl, &cur, s);
        if (w != kWhyOk) {
            kprintf("DbyBattery: pdphy enable stopped: read enctl why=%d\n", static_cast<int>(w));
            return;
        }
        const uint8_t off = static_cast<uint8_t>(cur & ~(1u << kPdEnControlEnableBit));
        int rc = writeByte(kPpidPdphy, kAdPdEnControl, off, s);
        if (rc != 0) {
            kprintf("DbyBattery: pdphy enable stopped: write enctl=0x%02x rc=%d\n",
                  static_cast<unsigned>(off), rc);
            return;
        }
        uint8_t cleared = 0;
        w = readByte(kPpidPdphy, kAdPdEnControl, &cleared, s);
        if (w != kWhyOk) {
            kprintf("DbyBattery: pdphy enable stopped: read-back of enctl=0x%02x why=%d\n",
                  static_cast<unsigned>(off), static_cast<int>(w));
            return;
        }
        if (cleared & (1u << kPdEnControlEnableBit)) {
            kprintf("DbyBattery: pdphy enable stopped: enctl kept 0x%02x, CONTROL_ENABLE would not clear\n",
                  static_cast<unsigned>(cleared));
            return;
        }
        const uint8_t on = static_cast<uint8_t>(cleared | (1u << kPdEnControlEnableBit));
        rc = writeByte(kPpidPdphy, kAdPdEnControl, on, s);
        if (rc != 0) {
            kprintf("DbyBattery: pdphy enable stopped: write enctl=0x%02x rc=%d\n",
                  static_cast<unsigned>(on), rc);
            return;
        }
        uint8_t now = 0;
        w = readByte(kPpidPdphy, kAdPdEnControl, &now, s);
        if (w != kWhyOk) {
            kprintf("DbyBattery: pdphy enable stopped: read-back of enctl=0x%02x, enable write why=%d\n",
                  static_cast<unsigned>(on), static_cast<int>(w));
            return;
        }
        if (!(now & (1u << kPdEnControlEnableBit))) {
            kprintf("DbyBattery: pdphy enable stopped: enctl=0x%02x, CONTROL_ENABLE did not stick\n",
                  static_cast<unsigned>(now));
            return;
        }
        // The vendor open's remaining two steps, preceded by the read that gives them a meaning.
        // The filter is read BEFORE it is written because its original value is the one fact that
        // separates "the source never sent anything" from "this block dropped everything it was sent",
        // and the summary row carries it either way. No write follows a failed read: the point of the
        // row is the state this boot found, not the state this file would like.
        uint8_t filter = 0;
        w = readByte(kPpidPdphy, kAdPdFrameFilter, &filter, s);
        if (w != kWhyOk) {
            kprintf("DbyBattery: pdphy filter: read 0x4c why=%d\n", static_cast<int>(w));
            return;
        }
        rc = writeByte(kPpidPdphy, kAdPdFrameFilter, kPdFrameFilterSinkValue, s);
        if (rc != 0) {
            kprintf("DbyBattery: pdphy filter stopped: write 0x4c=0x21 rc=%d\n", rc);
            return;
        }
        uint8_t fset = 0;
        w = readByte(kPpidPdphy, kAdPdFrameFilter, &fset, s);
        if (w != kWhyOk) {
            kprintf("DbyBattery: pdphy filter stopped: read-back of 0x4c why=%d\n",
                  static_cast<int>(w));
            return;
        }
        if (fset != kPdFrameFilterSinkValue) {
            kprintf("DbyBattery: pdphy filter stopped: 0x4c=0x%02x, expected 0x21\n",
                  static_cast<unsigned>(fset));
            return;
        }
        // Only 0, and only because nothing has been taken: 0 hands the receive buffer back to the
        // hardware so the next frame is latched. A non-zero value would claim software ownership of a
        // message this file never read, and the vendor path answers -EBUSY while that claim stands.
        rc = writeByte(kPpidPdphy, kAdPdRxAcknowledge, 0x00u, s);
        if (rc != 0) {
            kprintf("DbyBattery: pdphy ack stopped: write 0x4b=0 rc=%d\n", rc);
            return;
        }
        // Listening, and nothing else. The only byte read in this loop is 0x4B, whose RX_BUFFER_TOKEN
        // bit is set by the block when a message has been received; the vendor driver clears it by
        // writing 0 after take_msg(), so a read leaves the message where it is. 0x48 RX_SIZE, 0x4A
        // RX_STATUS and the FIFO body at 0x80 are not read: the first two are only meaningful inside
        // the message interrupts this service does not own, and a FIFO read moves the read pointer.
        int token = 0;
        unsigned polls = 0;
        while (polls < kPdWatchPolls) {
            uint8_t ack = 0;
            const Why aw = readByte(kPpidPdphy, kAdPdRxAcknowledge, &ack, s);
            ++polls;
            if (aw != kWhyOk) {
                token = -1;    // unknown, not "no message": the reason is on the next row
                kprintf("DbyBattery: pdphy watch: read 0x4b why=%d at poll %u\n",
                      static_cast<int>(aw), polls);
                break;
            }
            if (ack & (1u << kPdRxBufferTokenBit)) { token = 1; break; }
            if (polls < kPdWatchPolls) IOSleep(kPdWatchMs);
        }
        kprintf("DbyBattery: pdphy enable cur=0x%02x now=0x%02x filter=0x%02x fset=0x%02x token=%d polls=%u\n",
              static_cast<unsigned>(cur), static_cast<unsigned>(now), static_cast<unsigned>(filter),
              static_cast<unsigned>(fset), token, polls);
    }

    // ---- dby-pd=1, second stage: one Get_Source_Cap, and the answer ----------------------------------
    //
    // What this sends, and why it cannot move the contract. Get_Source_Cap is a control message of the
    // sink's policy engine: it asks the source to repeat the Source_Capabilities it already sent when
    // the port attached. It carries no data object, and on its own it moves nothing: the source answers
    // one GoodCRC and one Source_Capabilities and its port stays on the contract it already had. What
    // DOES move the contract is the answer this file now gives to that Source_Capabilities, the
    // Request - and it is built only there, only once per message, with the RDO the negotiation section
    // below spells. The Get_Source_Cap that this stage sends is unchanged and still moves nothing;
    // Soft_Reset and Hard_Reset are never sent in any direction, and a Hard Reset received is repaired
    // rather than answered.
    //
    // Stage A is the block's own preconditions, each read first and read back after the store:
    //   0x40 MSG_CONFIG     bits 3:0 = 0b0001: revision 1 (PD 2.0) in bits 1:0, power-role bit 2 and
    //                       data-role bit 3 clear. Written only when the byte disagrees, and only in
    //                       those four bits.
    //   0x46 EN_CONTROL     bit 0 CONTROL_ENABLE. pdphyListen() has already put it up; this checks it
    //                       rather than assuming, because a disabled block cannot answer.
    //   0x4C FRAME_FILTER   0x21 = EN_SOP | EN_HARD_RESET, again pdphyListen()'s write, verified here
    //                       because a closed SOP filter makes the poll below meaningless.
    //   0x4B RX_ACKNOWLEDGE a token still set here is a frame latched before this stage's own. It is
    //                       taken through the same take-and-answer path every other frame uses
    //                       (pdAnswerFrame()): the source's capabilities may already be in it, and in
    //                       that case a hex dump would leave the source waiting for a Request. It is
    //                       then released with 0, so the poll below cannot mistake it for an answer to a
    //                       frame this stage did not send.
    //
    // Stage B is the frame, at most kPdTxAttempts times:
    //   header 0x60 = 0x47 = type 7 in bits 4:0 | revision 0b01 in bits 7:6
    //   header 0x61 = (msgid << 1) & 0x0e, the message id in header bits 11:9
    //   TX_SIZE 0x42 = 0x01 = header (2 bytes) + data objects (0) - 1
    //   TX_CONTROL 0x44 = 0, a settle, then SOP/SEND_MSG/retry-3 (frame type 0 in bits 3:2, SEND_MSG
    //   bit 0, retry 3 in bits 7:5). The 0-then-send pair and the delay between them are the vendor
    //   driver's own shape around that register; the 3 ms is its settle and nothing here measures it.
    // The message id comes from pdNextMsgId(), the same single counter every other frame uses. An
    // attempt number spelled here instead would make pdLastMsgId go backwards the first time this loop
    // runs, and "the next frame's id differs from the last one's" is the one guarantee a source relies
    // on when it decides a frame is a retransmission. Each attempt still costs one id, which is why the
    // three of them are 1, 2, 3 rather than 0, 1, 2.
    //
    // A token is the answer: RX_SIZE 0x48, RX_STATUS 0x4A, at most kPdMaxRxBytes of RX_BUFFER 0x80,
    // then 0x4B = 0 to hand the buffer back. The FIFO bound is a constant, so a size byte that
    // disagrees with the block's state cannot walk the read past 0x9d. Every take prints both the size
    // byte and the number of bytes it actually read, because a FIFO read that stops answering yields
    // fewer bytes than the size byte promised and the difference is the only evidence of that.
    //
    // A token that never appears is the case the row has to make interpretable, and one assumption is
    // open: reading 0x4B may consume the token the poll is waiting for, which would produce a silent
    // result from an answered frame. The loop is therefore left as it was - one read of 0x4B per poll,
    // no second byte - and after the last poll, only on the rc == 0 && sent == 0 path, one single read
    // of RX_STATUS 0x4A is printed beside the last 0x4B value. A non-zero status there says the block
    // did latch something and the 0x4B read took it; two zeroes say nothing arrived. That read is an
    // observation, not a poll: it runs once, after every window has closed, so it cannot alter a window.
    //
    // Stage C is sixty seconds of listening after the frame, whatever stage B said, and it is the stage
    // this file's question now hangs on. The window is for a PERSON: the 2026-12-01 rows cannot say
    // whether the far end speaks PD, and the experiment that settles it is a charger attached by hand
    // after the boot has stopped moving. Ten seconds was shorter than that experiment; sixty covers an
    // unplug and a replug. Three things happen in it.
    //   - Every poll reads 0x4B and nothing else (see the constant note for why 0x4A is excluded).
    //     A token sets: the frame is handed to pdAnswerFrame() at once, which takes it, prints its rows
    //     with its sequence number and the seconds since the window opened, answers a
    //     Source_Capabilities with one Request, and follows that Request to Accept/PS_RDY. The LOOP
    //     CONTINUES - a hot-plug during the window produces several frames, and breaking on the first
    //     would throw away the rest.
    //   - Every 8 s the same Get_Source_Cap is sent again with the next message id, because an idle
    //     source whose caps this sink missed will not volunteer them and a live transmitter is the only
    //     thing that can ask. These sends use the stage-B sender and add no register: the write set is
    //     still 0x60/0x61/0x42/0x44. They stop as soon as PS_RDY has made a contract - there is then
    //     nothing left to ask - while the window keeps listening.
    //     Each ask still opens a 500 ms tight window (kPdHandshakePolls reads of 0x4B at kPdHandshakeMs,
    //     no sleep at all after a token). It is no longer needed for the 24 ms budget - the window
    //     itself now polls at that interval - but it is kept, because it is the one place that reads
    //     0x4B again with ZERO delay after taking a frame, and the GoodCRC a source sends before its
    //     Source_Capabilities shares the single receive buffer with it. Ten milliseconds is inside the
    //     budget but it is also ten milliseconds of a 24 ms one; nothing buys them back more cheaply.
    //   - The window closes with one summary row: how many frames were taken, how many polls ran, and
    //     the last 0x4B byte. A failed last read prints 0xff plus its Why on that same row, so "the
    //     window ended closed" and "the window could not be read" never look alike.
    // The interrupt pair is read once more as the window closes (pdIntRow("post")), and the two rows
    // together say whether anything reached the block's front end while the 60 s were running.
    //
    // Failure is a row, not a guess. 1..4 name the four stage-A bytes, 5..7 the three stores of the
    // frame, 8 the answer poll and 9 the take; rc is 10+Why for a read, 20+writeByte()'s rc for a store,
    // and 30 for a read-back that disagreed with what was just written. The three stage-A bytes are read
    // back and their values are on the row; the ten transmit bytes are not, for the reason the constant
    // list gives. No frame is sent after a failed stage-A byte, and no stage is retried on its own.
    //
    // Cost, and it is a boot cost rather than a first-sample cost. 3.2 s in pdphyListen(), then up to
    // 1.5 s of three 500 ms attempts, then the 60 s tail - about 65 s, all of it on the caller's thread,
    // and the caller is not a timer: sheng_battery_probe() (package/BatteryProbe.cpp:40) is called
    // synchronously by native_legacy_display_late_probe() (package/LegacyDisplayProbe.cpp:940), which
    // bsd_init.c:1314-1315 calls inside bsd_autoconf(). So this cost is spent before the kernel finishes
    // configuring itself: a boot with dby-pd=1 and dby-battery=2 - the two the shipped argument line
    // passes - reaches launchd, and therefore the first published sample, roughly 65 s later than one
    // without the gate. A source that does answer adds at most a second of Accept/PS_RDY per
    // Source_Capabilities on top of that, and a hard reset adds only kPdHardResetGuardMs (50 ms): the
    // recovery deliberately does NOT sleep through the source's own re-announcement, which is what an
    // earlier 1700 ms sleep did - it settled past the caps the source had just sent, so the source
    // reset again and the recovery manufactured resets. What it costs instead is wall time inside the
    // tail, and the tail's polls never stand still for it. That is the price of the evidence, paid once
    // per boot, and it is not visible anywhere as a timeout or an error. The last 0x4B byte read, the
    // last two interrupt bytes and, on the silent path, one reading of 0x4A are carried out so the rows
    // can be interpreted (see stage B below and pdIntRow()).
    void pdphyGetSourceCap(Sample &s) {
        if (pdTxRan) return;
        pdTxRan = true;
        // 0xff is "this row never got that byte", which is not a register value. resid is how many
        // stale FIFO bytes stage A took and sent is 1 when stage B's poll saw a latched frame; the two
        // sizes are how many FIFO bytes each take actually read, which can be fewer than the size byte
        // promised when a read stops answering. The tail's own frames are not carried in these locals:
        // each one prints where it is taken, so the slot that used to hold "the" late frame is gone.
        uint8_t cfg = 0xffu, en = 0xffu, filter = 0xffu;
        int resid = 0, sent = 0, rxSize = -1;
        unsigned rxStatus = 0xffu, rxBytes = 0;
        int stage = 1, rc = 0;
        char hex[64] = "--";

        // ---- stage A: the four bytes that have to agree before a frame may be sent -----------------
        rc = pdShape(kAdPdMsgConfig, 0x0fu, kPdMsgConfigSinkValue, &cfg, s);
        if (rc == 0) {
            stage = 2;
            rc = pdShape(kAdPdEnControl, static_cast<uint8_t>(1u << kPdEnControlEnableBit),
                         static_cast<uint8_t>(1u << kPdEnControlEnableBit), &en, s);
        }
        if (rc == 0) {
            stage = 3;
            rc = pdShape(kAdPdFrameFilter, 0xffu, kPdFrameFilterSinkValue, &filter, s);
        }
        bool opened = rc == 0;
        if (opened) {
            stage = 4;
            uint8_t ack = 0;
            const Why aw = readByte(kPpidPdphy, kAdPdRxAcknowledge, &ack, s);
            if (aw != kWhyOk) {
                rc = 10 + static_cast<int>(aw);
                opened = false;
            } else if ((ack & (1u << kPdRxBufferTokenBit)) != 0) {
                // A token already set before this stage's own frame is one the block latched on its
                // own - and it can be the Source_Capabilities this probe exists for. It goes through
                // the same take-and-answer path stage C uses, not through a raw hex dump: dumping it
                // would leave the source waiting out tSenderResponse for a Request that never comes,
                // and that is a hard reset the probe itself provoked.
                PdFrame f;
                if (pdAnswerFrame(0, 0, &f, s) == 0) {
                    rc = f.rc;
                    opened = false;
                }
                resid = static_cast<int>(f.bytes);
            }
        }
        if (!opened) {
            kprintf("DbyBattery: pdphy tx src-cap cfg=0x%02x en=0x%02x filter=0x%02x resid=%d sent=0\n",
                  cfg, en, filter, resid);
            kprintf("DbyBattery: pdphy tx abort stage=%d rc=%d\n", stage, rc);
            return;
        }

        // ---- stage B: the frame, at most kPdTxAttempts times ---------------------------------------
        // txAck is the last byte actually read out of 0x4B by the last attempt's poll: 0 means the
        // window really was closed, 0xff means the poll never got a byte through at all (which the
        // rc != 0 path below reports instead, so the two cannot be confused on the row).
        int why = 0;
        unsigned txAck = 0xffu;
        for (unsigned attempt = 0; attempt < kPdTxAttempts && !sent; ++attempt) {
            rc = pdSendFrame(pdNextMsgId(), &stage, s);
            if (rc != 0) break;
            stage = 8;
            const int token = pdWaitToken(kPdTxPolls, kPdTxPollMs, &why, &txAck, s);
            if (token < 0) { rc = 10 + why; break; }
            if (token == 0) {
                if (attempt + 1u < kPdTxAttempts) IOSleep(kPdTxGapMs);
                continue;
            }
            sent = 1;                    // a frame was latched: that is the answer, taken or not
            stage = 9;
            // The answer to our own Get_Source_Cap is the most likely frame in the whole boot to BE the
            // Source_Capabilities, so it is answered here rather than dumped: pdAnswerFrame() takes it,
            // parses it in memory and, when it is a caps, puts the Request on the wire. `rxSize` is the
            // byte that framed it (-1 when RX_SIZE did not answer) and `hex` feeds the summary row.
            PdFrame f;
            if (pdAnswerFrame(0, 0, &f, s) == 0) rc = f.rc;
            rxSize = f.size == 0xffu ? -1 : static_cast<int>(f.size);
            rxStatus = f.status;
            rxBytes = f.bytes;
            pdBytesToHex(f.raw, f.bytes, hex);
            break;
        }

        // ---- stage C: the sixty-second window, whether or not stage B got an answer ------------------
        // One read of 0x4B per poll and nothing else. A token is taken at once and handed to
        // pdAnswerFrame(), which prints the frame's rows, answers a Source_Capabilities with one
        // Request and follows that to Accept/PS_RDY; the loop then goes on, because a hot-plug inside
        // the window produces several frames and every one of them is evidence, so breaking on the
        // first would throw the experiment away. A read that stops answering ends the window instead of
        // spending 60 s on a block that cannot be read, and the summary row below then prints 0xff plus
        // that Why rather than a value.
        unsigned tailAck = 0xffu, tailFrames = 0, tailPolls = 0, tailPokes = 0;
        int tailWhy = static_cast<int>(kWhyOk);
        for (unsigned poll = 0; poll < kPdTailPolls; ++poll) {
            const unsigned at = (poll * kPdTailMs) / 1000u;   // whole seconds since the window opened
            // The stand-down is counted HERE, once per 10 ms poll, and nowhere else. Counting it per
            // token instead would leave it frozen the moment a failed take released the token, and the
            // next frame - possibly the only Source_Capabilities in the boot - would wait out 0.5-2 s
            // before anyone read it, which is far past tSenderResponse.
            if (pdTakeBackoff > 0u) --pdTakeBackoff;
            // Every 800 polls = 8 s, the same control frame goes out again with the next message id.
            // Nothing new is written: pdSendFrame() is stage B's sender, byte for byte. Once a contract
            // is up the repeats stop - there is nothing left to ask a source whose capabilities this
            // sink is already running on - while the window keeps listening either way.
            //
            // `resetAsk` is the one exception to the 8 s cadence, and it exists because of the hard
            // reset: a source re-announces its capabilities ~600-1000 ms after one, so the probe must
            // listen first and ask second. If kPdQuietAskMs passes with no frame of any kind, one ask
            // goes out and the ordinary cadence takes over again. It is gated on pdAwaitCaps, so a
            // window that has never seen a reset keeps exactly the 8 s shape it had.
            const bool resetAsk = pdAwaitCaps && pdQuietMs >= kPdQuietAskMs;
            if (!pdContract && poll != 0 && (poll % kPdTailPokePolls == 0 || resetAsk)) {
                int pokeStage = 5;
                const int prc = pdSendFrame(pdNextMsgId(), &pokeStage, s);
                pdAwaitCaps = false;   // one ask; either the caps comes back or the 8 s cadence resumes
                pdQuietMs = 0u;
                if (prc == 0) {
                    kprintf("DbyBattery: pd tail poke#%u at=%us\n", tailPokes, at);
                    // The tight window this ask opens. The tail's own interval is now 10 ms, so this
                    // loop is no longer what makes tSenderResponse reachable - it is what makes the
                    // SECOND frame cheap. A source answers with a GoodCRC and then its
                    // Source_Capabilities within microseconds, and both share one receive buffer, so
                    // the re-read after a token is deliberately not delayed at all: the caps behind the
                    // GoodCRC is taken with the buffer still hot and pdAnswerFrame() then runs the whole
                    // Request/Accept/PS_RDY exchange from it.
                    for (unsigned ask = 0; ask < kPdHandshakePolls && !pdContract; ++ask) {
                        // NO stand-down decrement here. These iterations are not 10 ms apart: after a
                        // token there is no sleep at all, so fifty fast 0x4B reads would eat a 0.5 s
                        // stand-down in microseconds and break "the back-off is measured in 10 ms
                        // polls". Only the outer loop decrements it, and it is bounded either way:
                        // while `rel != 0` the buffer is software-owned and no new frame can be
                        // latched, so a stand-down that runs a little long costs no frame.
                        uint8_t askAck = 0;
                        const Why aw2 = readByte(kPpidPdphy, kAdPdRxAcknowledge, &askAck, s);
                        ++tailPolls;
                        if (aw2 != kWhyOk) {
                            tailAck = 0xffu;
                            tailWhy = static_cast<int>(aw2);
                            break;
                        }
                        tailAck = static_cast<unsigned>(askAck);
                        if ((askAck & (1u << kPdRxBufferTokenBit)) != 0) {
                            pdTailToken(at, &tailFrames, s);
                            continue;   // no sleep: the answer to the GoodCRC may be right behind it
                        }
                        IOSleep(kPdHandshakeMs);
                    }
                } else {
                    kprintf("DbyBattery: pd tail poke#%u at=%us rc=%d stage=%d\n", tailPokes, at, prc,
                          pokeStage);
                }
                ++tailPokes;
                if (tailWhy != static_cast<int>(kWhyOk)) break;
            }
            uint8_t ack = 0;
            const Why aw = readByte(kPpidPdphy, kAdPdRxAcknowledge, &ack, s);
            ++tailPolls;
            if (aw != kWhyOk) {
                tailAck = 0xffu;
                tailWhy = static_cast<int>(aw);
                break;
            }
            tailAck = static_cast<unsigned>(ack);
            if ((ack & (1u << kPdRxBufferTokenBit)) != 0) pdTailToken(at, &tailFrames, s);
            pdQuietMs += kPdTailMs;
            if (poll + 1u < kPdTailPolls) IOSleep(kPdTailMs);
        }
        // The second interrupt row closes the window: the pair of them is what says whether the block's
        // front end heard anything during these 60 s, which the frame rows alone cannot say.
        pdIntRow("post", s);
        if (tailWhy != static_cast<int>(kWhyOk)) {
            kprintf("DbyBattery: pd tail done frames=%u polls=%u late-ack=0xff why=%d\n", tailFrames,
                  tailPolls, tailWhy);
        } else {
            kprintf("DbyBattery: pd tail done frames=%u polls=%u late-ack=0x%02x\n", tailFrames,
                  tailPolls, tailAck);
        }

        // ---- the silent-transmit observation --------------------------------------------------------
        // Only on the one path where every frame was stored and no token ever appeared (rc == 0 &&
        // sent == 0) and only after every poll has stopped, one read of RX_STATUS 0x4A. It exists to
        // tell two histories apart that the 0x4B poll cannot: if the block had latched the answer but
        // reading 0x4B clears the token, this byte is non-zero and ack is 0; if the source never
        // answered, both are 0. It is deliberately NOT another poll - reading 0x4A inside the loop
        // would be a new transaction per poll with side effects of its own that nothing here measured.
        // 0xff means that single read failed, and the why is on its own row right after, so 0xff is
        // never read as a register value. It runs after stage C, so when the tail did take frames this
        // row describes stage B only - the tail's own frame rows are the ones that decide there.
        if (rc == 0 && sent == 0) {
            unsigned status = 0xffu;
            uint8_t st = 0;
            const Why sw = readByte(kPpidPdphy, kAdPdRxStatus, &st, s);
            if (sw == kWhyOk) status = static_cast<unsigned>(st);
            else kprintf("DbyBattery: pdphy tx no-answer: read 0x4a why=%d\n", static_cast<int>(sw));
            kprintf("DbyBattery: pdphy tx no-answer attempts=%u ack=0x%02x status=0x%02x\n",
                  kPdTxAttempts, txAck, status);
        }

        kprintf("DbyBattery: pdphy tx src-cap cfg=0x%02x en=0x%02x filter=0x%02x resid=%d sent=%d\n",
              cfg, en, filter, resid, sent);
        kprintf("DbyBattery: pdphy rx size=%d status=0x%02x bytes=%u data=%s\n", rxSize, rxStatus,
              rxBytes, hex);
        if (rc != 0) kprintf("DbyBattery: pdphy tx abort stage=%d rc=%d\n", stage, rc);
    }

    // ---- dby-pd=1, third row: what the port itself says --------------------------------------------
    //
    // The two stages above describe this file's PD attempt; they cannot say whether the far end was a PD
    // source at all. That is the ambiguity the 2026-11-30/12-01 rows left: three stored frames, no token,
    // `ack=0x00 status=0x00`, and one read of 0x4A after the polls that was also 0x00. A Type-C socket
    // that presents +5 V and an Rp with no policy engine behind it - a laptop's USB-C port, a 5 V-only
    // adapter - is a legal BC1.2 source and never sends Source_Capabilities, so it and a silent PD source
    // produce exactly the same PHY rows. The port's own bytes separate them, and this is the only place
    // they are read: once, after the frame stages, on the dby-pd path. Nothing is written here, nothing
    // is polled, and no byte read here is in the TYPEC block's command half (see the constants note).
    //
    // The fields, and what an answer of -1 means:
    //   vbus   USBIN INT_RT_STS bit 4 = USBIN_PLUGIN_RT_STS_BIT, the vendor's usb_present
    //          (smblib_get_prop_usb_present(), smb5-lib.c:5479-5493). vbus=1 with cc=0 is the
    //          legacy-cable shape; vbus=0 with cc=1 is a port whose Rp arrived but whose VBUS did not.
    //   cc     TYPE_C_MISC_STATUS CC_ATTACHED_BIT (:380). 0 means the Type-C block saw no attach on
    //          either CC pin, so there is no cooperation channel for a PD source to talk over.
    //   att    the attach-detach state machine's own bit (:371), which is what the vendor's attach
    //          handler branches on (:10039). It and cc are two views of one event, so a row where they
    //          disagree is itself the finding.
    //   rp     the Rp threshold measured on the sink side, decoded the way :6018-6033 decodes it: the
    //          current the far end advertises before any PD negotiation - default USB, 1.5 A, 3 A, or a
    //          non-compliant short. This is the field that says "a normal host port" without a PD frame.
    //   ori    CC orientation, 1 or 2 while attached, 0 when not.
    //   dfp    1 when the port is in source mode (:376), in which case this device is not a PD sink at
    //          all and a Get_Source_Cap had nowhere to land.
    //   legacy 1 when either legacy-cable bit is up (:383-384). The vendor's own typec_src_insertion()
    //          clears ok_to_pd on that bit (:9468-9473) and the PD engine is gated on ok_to_pd (:6357),
    //          so legacy=1 says no PD contract is possible on this cable whatever the far end can do.
    //   type   the BC1.2 answer from APS-D in apsdName()'s vocabulary, the name the [charger] row uses,
    //          so the two rows can be read side by side; "not-done" is the vendor's own pre-detection
    //          state and "?" is a byte that did not answer.
    // Every byte starts at 0xff, which is not a register value: it means this probe never got that byte,
    // so an answered zero and an unanswered read never print the same token.
    void pdPortStatus(Sample &s) {
        uint8_t rt = 0xffu, snk = 0xffu, sm = 0xffu, misc = 0xffu, leg = 0xffu;
        uint8_t apsd = 0xffu, res = 0xffu;
        const unsigned before = s.txns;
        const Why wRt = readByte(kPpidUsb, kAdIntRtSts, &rt, s);
        const Why wSnk = readByte(kPpidTypec, kAdTypecSnkStatus, &snk, s);
        const Why wSm = readByte(kPpidTypec, kAdTypecStateMachine, &sm, s);
        const Why wMisc = readByte(kPpidTypec, kAdTypecMiscStatus, &misc, s);
        const Why wLeg = readByte(kPpidTypec, kAdTypecLegacyCable, &leg, s);
        const Why wApsd = readByte(kPpidUsb, kAdApsdStatus, &apsd, s);
        // One transaction rather than two when the status byte did not answer: the result byte means
        // nothing before APS-D says it is done (:564-567), and its Why would be the status byte's anyway.
        const Why wRes = wApsd == kWhyOk ? readByte(kPpidUsb, kAdApsdResult, &res, s) : wApsd;

        const int vbus = wRt == kWhyOk ? static_cast<int>((rt >> kUsbinPlugBit) & 0x01u) : -1;
        const int cc = wMisc == kWhyOk ? static_cast<int>((misc >> kTypecCcAttachedBit) & 0x01u) : -1;
        const int att = wSm == kWhyOk ? static_cast<int>((sm >> kTypecAttachDetachBit) & 0x01u) : -1;
        const int dfp = wMisc == kWhyOk ? static_cast<int>((misc >> kTypecSnkSrcModeBit) & 0x01u) : -1;
        const int ori = (wMisc == kWhyOk && cc == 1)
            ? static_cast<int>(((misc >> kTypecCcOrientationBit) & 0x01u) + 1u) : 0;
        const int legacy = wLeg == kWhyOk
            ? static_cast<int>(((leg >> kTypecLegacyCableBit) & 0x01u) |
                               ((leg >> kTypecNonCompliantCableBit) & 0x01u)) : -1;
        const bool apsdKnown = wApsd == kWhyOk && wRes == kWhyOk;
        const char *type = apsdKnown ? apsdName(apsd, static_cast<uint8_t>(res & kApsdResultMask)) : "?";
        const char *rp = wSnk == kWhyOk ? typecRpName(snk) : "?";

        kprintf("DbyBattery: pd typec vbus=%d cc=%d att=%d rp=%s ori=%d dfp=%d legacy=%d type=%s\n",
              vbus, cc, att, rp, ori, dfp, legacy, type);
        kprintf("DbyBattery: pd typec raw");
        printRegByte(" rt", rt, wRt);
        printRegByte(" snk", snk, wSnk);
        printRegByte(" sm", sm, wSm);
        printRegByte(" misc", misc, wMisc);
        printRegByte(" leg", leg, wLeg);
        printRegByte(" apsd", apsd, wApsd);
        printRegByte(" res", res, wRes);
        kprintf(" reads=%u\n", s.txns - before);
    }

    // One byte on the raw row: 0xNN when the transaction answered, -1(why=N) when it did not. The two
    // are different facts and the row must not let them share a token: 0 is a real register value here
    // (CC_ATTACHED clear, an Rp of none), while the Why names which failure it was instead - 1 no APID,
    // 2 no DONE, 5 the arbiter's error bit, 6 no observer window at all.
    void printRegByte(const char *name, uint8_t value, Why w) {
        if (w == kWhyOk) kprintf("%s=0x%02x", name, static_cast<unsigned>(value));
        else kprintf("%s=-1(why=%d)", name, static_cast<int>(w));
    }

    // The detected-source decode smblib_get_prop_ufp_mode() performs (smb5-lib.c:6018-6033): the masked
    // byte is compared against one bit at a time, because the block reports the Rp threshold one-hot.
    // "none" is a zero mask - the byte answered and the port measured no source - and "other" is a value
    // none of the seven vendor names takes, which is a decode this file will not invent a meaning for.
    const char *typecRpName(uint8_t snk) {
        switch (snk & kTypecDetectedSrcMask) {
            case kTypecRpStd: return "default";     // SNK_RP_STD_BIT :353, Rp default USB (500/900 mA)
            case kTypecRp1p5: return "1p5a";        // SNK_RP_1P5_BIT :354
            case kTypecRp3p0: return "3a";          // SNK_RP_3P0_BIT :355
            case kTypecRpShort: return "short";     // SNK_RP_SHORT_BIT :356, non-compliant source
            case kTypecDam500: return "dam500";     // SNK_DAM_500MA_BIT :350, debug accessory
            case kTypecDam1500: return "dam1500";   // SNK_DAM_1500MA_BIT :351
            case kTypecDam3000: return "dam3000";   // SNK_DAM_3000MA_BIT :352
            default: break;
        }
        return (snk & kTypecDetectedSrcMask) == 0u ? "none" : "other";
    }

    // ---- dby-pd=1: the interrupt pair, the block's own history --------------------------------------
    //
    // 0x10 INT_RT_STS is what is pending now; 0x18 INT_LATCHED_STS is what was pending at some point
    // since the last clear, and it is the reason this row exists. The PHY's silence has two candidate
    // explanations that no frame row can separate - the far end does not speak PD, or this block's
    // analog front end was never powered (the vendor pd_phy_open()'s first step enables `vdd-pdphy`,
    // which this file has never done). A non-zero latched byte rules the second one out without needing
    // a single correct frame: the PHY cannot latch an edge it never received, so a bit set there says
    // it was powered and listening at that moment. The pair is read at the opposite ends of the long
    // window and once more right after a Request (pdTxLatchRow()), so a difference between the rows is
    // an event this boot actually lived through.
    //
    // Nothing is ever written here. The latched byte is left exactly as the hardware set it: the
    // block's INT_LATCHED_CLR (0x14, and 0x15/0x16 beside it) is not on this file's write list and must
    // not be added, because clearing it would erase the only record that predates this boot. 0x11
    // INT_SET_TYPE is not read either: it is the edge/level configuration, not a status.
    //
    // `at` is the caller's label ("pre" before pdphyListen()'s first store, "post" once the tail has
    // closed, "after-request" from the transmit path). A byte that did not answer prints -1 with its
    // Why instead of a value, because 0x00 is both a real answer and here the most interesting one; the
    // two must never look alike.
    void pdIntRow(const char *at, Sample &s) {
        uint8_t rt = 0, lat = 0;
        const Why wRt = readByte(kPpidPdphy, kAdPdIntRtSts, &rt, s);
        const Why wLat = readByte(kPpidPdphy, kAdPdIntLatchedSts, &lat, s);
        kprintf("DbyBattery: pdphyrq at=%s rt=", at);
        if (wRt == kWhyOk) kprintf("0x%02x", static_cast<unsigned>(rt));
        else kprintf("-1(why=%d)", static_cast<int>(wRt));
        kprintf(" lat=");
        if (wLat == kWhyOk) kprintf("0x%02x", static_cast<unsigned>(lat));
        else kprintf("-1(why=%d)", static_cast<int>(wLat));
        kprintf("\n");
        if (wLat != kWhyOk || lat == 0) return;
        pdLatchNames(at, lat);
    }

    // The bit decode the interrupt rows share: one line naming every set bit and, from the DT node's
    // IRQ order, the event it stands for. The DT declares eight interrupts on <0x2 0x17 n>, so the
    // block has eight bits and these names are in the order the node lists them. That order is
    // inferred from the DT and not measured one name at a time: a set bit is a fact, the name beside
    // it is the best available reading.
    void pdLatchNames(const char *at, uint8_t lat) {
        static const char *const kIrqNames[kPdIntBits] = {
            "sig-tx", "sig-rx", "msg-tx", "msg-rx",
            "msg-tx-failed", "msg-tx-discarded", "msg-rx-discarded", "fr-swap"};
        unsigned set = 0;
        for (unsigned i = 0; i < kPdIntBits; ++i) if (((lat >> i) & 1u) != 0) ++set;
        kprintf("DbyBattery: pdphyrq latched at=%s set=%u", at, set);
        for (unsigned i = 0; i < kPdIntBits; ++i)
            if (((lat >> i) & 1u) != 0) kprintf(" b%u=%s", i, kIrqNames[i]);
        kprintf("\n");
    }

    // One byte of the PD PHY's preconditions: read it, and when the masked bits are not already the
    // wanted ones, store the whole byte (the bits outside `mask` stay as the block left them) and read
    // it back. 0 = the byte agrees, 10+Why = a read did not answer, 20+writeByte()'s rc = the store did
    // not land, 30 = the read-back disagreed with what was just written.
    int pdShape(uint8_t address, uint8_t mask, uint8_t value, uint8_t *seen, Sample &s) {
        uint8_t cur = 0;
        Why w = readByte(kPpidPdphy, address, &cur, s);
        if (w != kWhyOk) return 10 + static_cast<int>(w);
        *seen = cur;
        const uint8_t want =
            static_cast<uint8_t>((cur & static_cast<uint8_t>(~mask)) | (value & mask));
        if (want == cur) return 0;
        const int rc = writeByte(kPpidPdphy, address, want, s);
        if (rc != 0) return 20 + rc;
        uint8_t back = 0;
        w = readByte(kPpidPdphy, address, &back, s);
        if (w != kWhyOk) return 10 + static_cast<int>(w);
        *seen = back;
        return back == want ? 0 : 30;
    }

    // The three stores and the two-delay shape that put one Get_Source_Cap on the wire. `stage` is
    // advanced to the caller's numbering of the store being attempted (5 header, 6 size, 7 control), so
    // an abort names the register rather than the function. Answers 0 or 20+writeByte()'s rc, and
    // records the id the block actually took, so pdNextMsgId() can hand the next frame the one after it.
    int pdSendFrame(unsigned msgid, int *stage, Sample &s) {
        const uint8_t hdrLo = static_cast<uint8_t>(kPdMsgTypeGetSourceCap | (kPdSpecRev2 << 6));
        const uint8_t hdrHi = static_cast<uint8_t>((msgid << 1) & 0x0eu);
        *stage = 5;
        int rc = writeByte(kPpidPdphy, kAdPdTxBufferHdr, hdrLo, s);
        if (rc != 0) return 20 + rc;
        rc = writeByte(kPpidPdphy, kAdPdTxBufferHdrHi, hdrHi, s);
        if (rc != 0) return 20 + rc;
        *stage = 6;
        rc = writeByte(kPpidPdphy, kAdPdTxSize, kPdTxSizeHeaderOnly, s);
        if (rc != 0) return 20 + rc;
        *stage = 7;
        rc = writeByte(kPpidPdphy, kAdPdTxControl, 0x00u, s);
        if (rc != 0) return 20 + rc;
        IOSleep(kPdTxSettleMs);
        rc = writeByte(kPpidPdphy, kAdPdTxControl, kPdTxControlSend, s);
        if (rc != 0) return 20 + rc;
        pdLastMsgId = msgid & kPdHdrIdMask;
        return 0;
    }

    // 1 = a frame is latched, 0 = the window closed with no frame, -1 = the token byte stopped
    // answering (its Why lands in *why, so the row says a read failed instead of guessing "nothing").
    // *lastAck is how the caller can tell a closed window from a poll that never read a byte: it keeps
    // the last value 0x4B actually returned, and stays 0xff when no read succeeded, which is not a
    // register value. Nothing else is read here - the loop is one byte, so a silent window costs reads
    // of 0x4B and no transaction anywhere else. In particular 0x4A is not touched: whether reading
    // 0x4B consumes the token is unmeasured, and adding a second byte per poll would have added an
    // unmeasured side effect to every poll instead of one observation after the last one.
    int pdWaitToken(unsigned polls, unsigned ms, int *why, unsigned *lastAck, Sample &s) {
        *lastAck = 0xffu;
        for (unsigned poll = 0; poll < polls; ++poll) {
            uint8_t ack = 0;
            const Why w = readByte(kPpidPdphy, kAdPdRxAcknowledge, &ack, s);
            if (w != kWhyOk) { *why = static_cast<int>(w); return -1; }
            *lastAck = static_cast<unsigned>(ack);
            if ((ack & (1u << kPdRxBufferTokenBit)) != 0) return 1;
            if (poll + 1u < polls) IOSleep(ms);
        }
        return 0;
    }

    // ---- dby-pd=1, the sink side: Source_Capabilities -> Request -> Accept -> PS_RDY --------------
    //
    // THE WINDOW. A sink has to answer a Source_Capabilities inside tSenderResponse, which the spec
    // puts at 24-30 ms (pd.h:666 spells 60 ms and says in the same comment that the value is relaxed;
    // the vendor policy engine uses 26 ms). Everything between the token appearing in 0x4B and the
    // store that hands the Request to the block therefore happens in ONE pass, with no logging in it
    // and no register read twice:
    //
    //   1  0x44 = 0          quiesce the transmitter FIRST, so the block's own settle overlaps the FIFO
    //                        reads instead of following them
    //   1  0x48 RX_SIZE      the frame's length (count-1, the "+1" upstream's driver applies)
    //   1  0x4A RX_STATUS    the frame type in bits 2:0; anything but SOP is a reset, not a message
    //   N  0x80..0x80+N-1    the frame itself, at most 30 bytes, one transaction per byte
    //   1  0x4B = 0          hand the receive buffer back BEFORE the Request: the vendor and the kernel
    //                        both refuse a transmit while this byte is non-zero, and until it is zero
    //                        a token still claims the buffer for software
    //   2  0x60/0x61         the Request's header
    //   4  0x62..0x65        its one data object, the RDO, little endian
    //   1  0x42 = 5          header (2 bytes) + one object (4), minus one
    //   1  0x44 = 0          the vendor's own pre-send quiesce
    //   1  0x44 = 0x61       SOP, retry 3, SEND_MSG
    //
    // That is 13 + N transactions: 27 for a three-PDO answer, at most 43 at the 30-byte ceiling. One
    // SPMI transaction is a command word plus a bounded DONE poll with no sleep in it (spmiAttempt(),
    // kPolls), so the window is microseconds of bus plus the 3 ms settle - inside 24 ms unless a
    // transaction ever waits out its whole DONE poll, which would be a dead arbiter rather than a
    // slow one. The frame is parsed out of the stack copy pdTakeFrameFast() made; nothing re-reads the
    // FIFO, and every kprintf for this frame happens after the Request has been handed to the block.
    //
    // THE CHOICE, deliberately the simplest rule that lands on this port's own caps:
    //   1. walk every object, keep the Fixed ones (type 0); a non-Fixed object is printed and skipped
    //   2. prefer the HIGHEST voltage in 9.0-9.5 V (the DT caps this port at 9 V, the band absorbs a
    //      source that rounds), and fall back to the 5 V supply - the highest-current one of those
    //   3. op = min(that PDO's maximum current, this sink's ceiling for the tier: 1.5 A at 9 V, 2 A at
    //      5 V); max = op, because a sink that asks for exactly what it will draw never over-commits
    //   4. RDO = (position)<<28 | USB_COMM | NO_SUSPEND | (op/10)<<10 | (max/10)
    // The position is the object's place in the message, 1-BASED, and it is what the RDO must carry;
    // an off-by-one here asks for a supply the source does not have and earns a Reject.
    //
    // WHAT IS NOT DONE. A rejected Request is never retried with another PDO: the spec's answer to a
    // Reject is to wait for new capabilities, and a sink that walks its own list is arguing with the
    // source. No Request is sent twice - the block's retry-3 is the only retransmission. Soft_Reset,
    // Hard_Reset, PR_Swap and DR_Swap are never sent, and a Hard Reset RECEIVED is repaired by
    // pdHardResetRecover() rather than answered.

    // The message id the next frame that leaves has to carry, and the only writer of pdLastMsgId. The
    // spec requires an id different from the previous frame's (a receiver drops the repeat as a
    // retransmission), and the field is three bits wide, so it wraps 0..7.
    unsigned pdNextMsgId() {
        pdLastMsgId = (pdLastMsgId + 1u) & kPdHdrIdMask;
        return pdLastMsgId;
    }

    // One received frame, straight out of the FIFO. `raw` is the whole message including its header,
    // so the parser never touches a register; `size` and `status` keep 0xff when their read failed,
    // which is not a register value, and `bytes` is how many FIFO bytes actually answered. `rel` is the
    // verdict of the best-effort 0x4B release this take attempts after a failure: 0 when it landed (or
    // when it was the take's own final store), 1..5 when writeByte() refused even that.
    struct PdFrame {
        unsigned size;
        unsigned status;
        unsigned bytes;
        uint8_t raw[kPdMaxRxBytes];
        int rc;
        int rel;
    };

    // Hand the receive buffer back, and answer writeByte()'s verdict instead of swallowing it. Only
    // ever 0x00: until this store the token is software-owned, and a take that ends without it leaves
    // the SAME token set for the next poll. At 10 ms and 6000 polls that is not one stuck frame, it is
    // thousands of identical rows in a console ring that holds a few hundred - which would push the
    // rows that actually matter out of the record.
    int pdReleaseRx(Sample &s) {
        return writeByte(kPpidPdphy, kAdPdRxAcknowledge, 0x00u, s);
    }

    // The receive half, in the order the window above names. Answers 0, 10+Why or 20+writeByte()'s rc,
    // and always fills `f`, so a failed take can still print what it did get. EVERY failure path
    // releases the buffer before returning: see pdReleaseRx() for why that is not optional.
    int pdTakeFrameFast(PdFrame *f, Sample &s) {
        f->size = 0xffu;
        f->status = 0xffu;
        f->bytes = 0;
        f->rc = 0;
        f->rel = 0;
        int rc = writeByte(kPpidPdphy, kAdPdTxControl, 0x00u, s);
        if (rc != 0) { f->rc = 20 + rc; f->rel = pdReleaseRx(s); return f->rc; }
        uint8_t sz = 0, st = 0;
        Why w = readByte(kPpidPdphy, kAdPdRxSize, &sz, s);
        if (w != kWhyOk) {
            f->rc = 10 + static_cast<int>(w);
            f->rel = pdReleaseRx(s);
            return f->rc;
        }
        w = readByte(kPpidPdphy, kAdPdRxStatus, &st, s);
        if (w != kWhyOk) {
            f->rc = 10 + static_cast<int>(w);
            f->rel = pdReleaseRx(s);
            return f->rc;
        }
        f->size = static_cast<unsigned>(sz);
        f->status = static_cast<unsigned>(st);
        unsigned n = static_cast<unsigned>(sz) + 1u;
        if (n > kPdMaxRxBytes) n = kPdMaxRxBytes;
        for (unsigned i = 0; i < n; ++i) {
            uint8_t v = 0;
            if (readByte(kPpidPdphy, static_cast<uint8_t>(kAdPdRxBuffer + i), &v, s) != kWhyOk) break;
            f->raw[f->bytes++] = v;
        }
        // The release is neither optional nor deferrable: while 0x4B is non-zero the token still claims
        // the buffer, nothing new can be latched into it, and the transmit path is refused. The store's
        // verdict is the last thing this take can fail on, and it fails BEFORE a Request is built.
        rc = pdReleaseRx(s);
        f->rel = rc;
        if (rc != 0) { f->rc = 20 + rc; return f->rc; }
        return 0;
    }

    // The Request, in the window's order. `wr` is the writeByte() verdict of the store that failed (0
    // when the frame went out), which is what the caller's row prints. Answers 0 or 20+writeByte()'s rc.
    int pdSendRequest(unsigned msgid, uint32_t rdo, int *wr, Sample &s) {
        const uint8_t hdrLo = static_cast<uint8_t>(kPdRequestHeader & 0xffu);
        const uint8_t hdrHi = static_cast<uint8_t>(((kPdRequestHeader >> 8) & 0xf0u) |
                                                   ((msgid << 1) & 0x0eu));
        int rc = writeByte(kPpidPdphy, kAdPdTxBufferHdr, hdrLo, s);
        if (rc != 0) { *wr = rc; return 20 + rc; }
        rc = writeByte(kPpidPdphy, kAdPdTxBufferHdrHi, hdrHi, s);
        if (rc != 0) { *wr = rc; return 20 + rc; }
        for (unsigned i = 0; i < 4u; ++i) {
            rc = writeByte(kPpidPdphy, static_cast<uint8_t>(kAdPdTxBufferData + i),
                           static_cast<uint8_t>((rdo >> (8u * i)) & 0xffu), s);
            if (rc != 0) { *wr = rc; return 20 + rc; }
        }
        rc = writeByte(kPpidPdphy, kAdPdTxSize, kPdTxSizeHeaderOneObj, s);
        if (rc != 0) { *wr = rc; return 20 + rc; }
        rc = writeByte(kPpidPdphy, kAdPdTxControl, 0x00u, s);
        if (rc != 0) { *wr = rc; return 20 + rc; }
        IOSleep(kPdTxSettleMs);
        rc = writeByte(kPpidPdphy, kAdPdTxControl, kPdTxControlSend, s);
        *wr = rc;
        if (rc != 0) return 20 + rc;
        pdLastMsgId = msgid & kPdHdrIdMask;
        return 0;
    }

    // The hex string the rows print, for a frame that is already on the stack: two characters per byte,
    // the same form the old FIFO read produced, "--" for no bytes, so a row looks the same whichever
    // path took the frame. `hex` is 64 bytes because the FIFO bound is kPdMaxRxBytes = 30
    // (static_assert above).
    void pdBytesToHex(const uint8_t *raw, unsigned count, char *hex) {
        static const char kDigits[] = "0123456789abcdef";
        unsigned at = 0;
        for (unsigned i = 0; i < count; ++i) {
            hex[at++] = kDigits[raw[i] >> 4];
            hex[at++] = kDigits[raw[i] & 0x0fu];
        }
        if (count == 0u) { hex[0] = '-'; hex[1] = '-'; at = 2; }
        hex[at] = 0;
    }

    // The interrupt pair immediately after a frame leaves, and the row that separates "the source never
    // heard us" from "the block never sent us": msg-tx (bit 2) set means the frame went out, msg-tx-
    // failed (bit 4) or msg-tx-discarded (bit 5) means it did not, and msg-rx (bit 3) set means an
    // answer was already latched by the time this row was read. A byte that did not answer prints
    // -1(why=N) instead of a value, the same rule every other row here follows.
    void pdTxLatchRow(Sample &s) {
        uint8_t rt = 0, lat = 0;
        const Why wRt = readByte(kPpidPdphy, kAdPdIntRtSts, &rt, s);
        const Why wLat = readByte(kPpidPdphy, kAdPdIntLatchedSts, &lat, s);
        if (wRt == kWhyOk && wLat == kWhyOk) {
            kprintf("DbyBattery: pd tx-latch at=after-request rt=0x%02x lat=0x%02x\n",
                  static_cast<unsigned>(rt), static_cast<unsigned>(lat));
        } else {
            kprintf("DbyBattery: pd tx-latch at=after-request rt=");
            if (wRt == kWhyOk) kprintf("0x%02x", static_cast<unsigned>(rt));
            else kprintf("-1(why=%d)", static_cast<int>(wRt));
            kprintf(" lat=");
            if (wLat == kWhyOk) kprintf("0x%02x", static_cast<unsigned>(lat));
            else kprintf("-1(why=%d)", static_cast<int>(wLat));
            kprintf("\n");
        }
        if (wLat == kWhyOk && lat != 0) pdLatchNames("after-request", lat);
    }

    // A Hard Reset - and why this function has to exist at all. It is not a PD message: it is a
    // signalling level on the CC lines, reported as a non-SOP frame type in RX_STATUS rather than as a
    // header, and the vendor's handler answers it by clearing FRAME_FILTER 0x4C to 0 and letting
    // pd_phy_open() put it back. This probe never runs the open flow, so after a hard reset the SOP
    // filter would stay closed and every later frame would be dropped in silence - exactly the failure
    // the 0x4C = 0x21 write was added to fix.
    //
    // The stores are the vendor open's own, and 0x46 is written as the vendor writes it: CONTROL_ENABLE
    // is CLEARED and then SET, not merely OR-ed. The block wants the 0 -> 1 edge (the vendor's open is
    // exactly that pair, qpnp-pdphy.c:391-406), so an OR would leave a disabled block looking enabled
    // in the readback while its state machine never restarted.
    //
    // What it deliberately does NOT do is sleep through the source's recovery. A vendor source
    // re-announces its capabilities 600-1000 ms after the reset and then waits tSenderResponse for the
    // Request; a blind 1700 ms sleep, which this function used to do, wakes up after that announcement
    // has been latched and ignored, so the source resets again and the recovery becomes a loop that
    // manufactures resets. Instead the function settles for kPdHardResetGuardMs and returns, leaving the
    // waiting to the tail's polls; the tail asks once itself only if kPdQuietAskMs passes with no frame
    // at all (pdAwaitCaps). pdLastMsgId is stepped so the Request that answers the re-announced
    // capabilities still carries an id no earlier frame used.
    void pdHardResetRecover(Sample &s) {
        uint8_t en = 0;
        const Why w = readByte(kPpidPdphy, kAdPdEnControl, &en, s);
        int rc = 0;
        if (w != kWhyOk) rc = 10 + static_cast<int>(w);
        else {
            // The edge the block wants: clear bit 0, then set it. The other seven bits are the
            // firmware's and are carried through both stores unchanged.
            const uint8_t off = static_cast<uint8_t>(en & ~(1u << kPdEnControlEnableBit));
            const uint8_t on = static_cast<uint8_t>(off | (1u << kPdEnControlEnableBit));
            rc = writeByte(kPpidPdphy, kAdPdEnControl, off, s);
            if (rc == 0) rc = writeByte(kPpidPdphy, kAdPdEnControl, on, s);
            if (rc == 0) rc = writeByte(kPpidPdphy, kAdPdFrameFilter, kPdFrameFilterSinkValue, s);
            if (rc == 0) rc = writeByte(kPpidPdphy, kAdPdRxAcknowledge, 0x00u, s);
        }
        kprintf("DbyBattery: pd hreset recovered\n");
        if (rc != 0) kprintf("DbyBattery: pd hreset recover rc=%d\n", rc);
        pdContract = false;
        pdAwaitCaps = true;
        pdQuietMs = 0u;
        pdLastMsgId = (pdLastMsgId + 1u) & kPdHdrIdMask;
        // A hard reset restarts the source's own MessageID counter, so the id of the first frame after
        // it can legitimately repeat the last one this sink saw before it. Forgetting the history here
        // is what keeps the duplicate rule from eating that first Source_Capabilities.
        pdRxLastId = -1;
        IOSleep(kPdHardResetGuardMs);
    }

    // ── the one receive path ────────────────────────────────────────────────────────────────────────
    // Every place that can be handed a frame - the stale token stage A finds before its own ask,
    // stage B's own answer, the tail's polls, and a frame that arrives while the handshake is waiting -
    // goes through pdAnswerFrame(): the hardware take (pdTakeFrameFast, silent), then pdHandleFrame
    // (memory, then a Request, then the rows). The old shape, where stage A and stage B only dumped the
    // frame's hex and left the answer to the tail, was a defect and not a simplification: the one path
    // GUARANTEED to carry Source_Capabilities is stage B's own answer to Get_Source_Cap, and a hex dump
    // there leaves a healthy source waiting out tSenderResponse and then resetting the port, on every
    // boot, forever. A frame is answered wherever it is found, or it is not answered at all.

    // One Source_Capabilities, decoded, plus the Request that answers it. Stack only, and filled without
    // a single kprintf: everything the rows need survives in here, which is what lets the rows be printed
    // after the frame has left instead of inside the window.
    struct PdCaps {
        unsigned n;        // objects the header claims
        unsigned id;       // the source's message id for this caps frame
        unsigned objs;     // objects actually decoded (a short read ends the walk)
        unsigned raw[kPdMaxSourcePdOs];
        unsigned type[kPdMaxSourcePdOs];
        unsigned mv[kPdMaxSourcePdOs];
        unsigned ma[kPdMaxSourcePdOs];
        unsigned idx;      // 1-based position of the chosen object, 0 = nothing usable
        unsigned v;        // the chosen voltage, mV
        unsigned pdoMa;    // that object's own maximum current, mA
        unsigned op;       // what the RDO asks for, mA
        unsigned max;      // the RDO's maximum, mA (== op)
        unsigned msgid;    // the id the Request carries
        uint32_t rdo;
        int src;           // pdSendRequest()'s verdict: 0 = the frame went out
        int wr;            // the store that failed, 0 = all of them landed
    };

    // Decode the objects and choose a supply. Pure: no register access, no printing. A Fixed PDO whose
    // voltage or current decodes to zero is not an offer and is skipped - an RDO built on one would ask
    // for a supply the source does not have, which is a Reject at best and a reset at worst.
    void pdChooseCaps(const PdFrame &f, unsigned hdr, PdCaps *c) {
        c->n = (hdr >> kPdHdrCntShift) & kPdHdrCntMask;
        c->id = (hdr >> kPdHdrIdShift) & kPdHdrIdMask;
        unsigned bestIdx = 0, bestMv = 0, bestMa = 0;
        unsigned fiveIdx = 0, fiveMv = 0, fiveMa = 0;
        for (unsigned i = 0; i < c->n && i < kPdMaxSourcePdOs; ++i) {
            const unsigned off = 2u + 4u * i;
            if (off + 4u > f.bytes) break;
            const uint32_t pdo = static_cast<uint32_t>(f.raw[off]) |
                                 (static_cast<uint32_t>(f.raw[off + 1u]) << 8) |
                                 (static_cast<uint32_t>(f.raw[off + 2u]) << 16) |
                                 (static_cast<uint32_t>(f.raw[off + 3u]) << 24);
            const unsigned pt = static_cast<unsigned>((pdo >> kPdPdoTypeShift) & kPdPdoTypeMask);
            const unsigned v = pt == kPdPdoTypeFixed
                ? ((pdo >> kPdPdoVShift) & kPdPdoVMask) * kPdPdoVPerLsb : 0u;
            const unsigned a = pt == kPdPdoTypeFixed
                ? (pdo & kPdPdoIMask) * kPdPdoIPerLsb : 0u;
            c->raw[c->objs] = pdo;
            c->type[c->objs] = pt;
            c->mv[c->objs] = v;
            c->ma[c->objs] = a;
            ++c->objs;
            if (pt != kPdPdoTypeFixed) continue;
            if (v == 0u || a == 0u) continue;
            if (v >= kPdSinkCap9vMv && v <= kPdSinkCap9vTopMv) {
                if (v > bestMv || (v == bestMv && a > bestMa)) {
                    bestIdx = i + 1u; bestMv = v; bestMa = a;
                }
            } else if (v >= kPdSinkCap5vMv && v <= kPdSinkCap5vTopMv) {
                if (fiveIdx == 0u || a > fiveMa) { fiveIdx = i + 1u; fiveMv = v; fiveMa = a; }
            }
        }
        unsigned idx = 0, v = 0, ma = 0;
        if (bestIdx != 0u) { idx = bestIdx; v = bestMv; ma = bestMa; }
        else if (fiveIdx != 0u) { idx = fiveIdx; v = fiveMv; ma = fiveMa; }
        c->idx = idx;
        c->v = v;
        c->pdoMa = ma;
        if (idx == 0u) return;
        const unsigned cap = (v >= kPdSinkCap9vMv && v <= kPdSinkCap9vTopMv)
            ? kPdSinkOp9vMa : kPdSinkOp5vMa;
        c->op = ma < cap ? ma : cap;
        c->max = c->op;
        c->rdo = (static_cast<uint32_t>(idx) << kPdRdoObjPosShift) | kPdRdoUsbComm |
                 kPdRdoNoSuspend |
                 (((c->op / kPdRdoIPerLsb) & kPdRdoMaxMask) << kPdRdoOpShift) |
                 ((c->max / kPdRdoIPerLsb) & kPdRdoMaxMask);
    }

    // The answer itself: choose, then put the Request on the wire. No kprintf - the rows are the caller's
    // and they run after this returns, which is what keeps the window to register traffic.
    void pdAnswerCaps(const PdFrame &f, unsigned hdr, PdCaps *c, Sample &s) {
        pdChooseCaps(f, hdr, c);
        if (c->idx == 0u) return;
        c->msgid = pdNextMsgId();
        c->src = pdSendRequest(c->msgid, c->rdo, &c->wr, s);
    }

    // The one row every taken frame gets, whatever it turns out to be.
    void pdFrameRow(unsigned frameNo, unsigned at, const PdFrame &f) {
        char hex[64] = "--";
        pdBytesToHex(f.raw, f.bytes, hex);
        kprintf("DbyBattery: pd tail frame#%u at=%us size=%u status=0x%02x bytes=%u data=%s\n", frameNo,
              at, f.size, f.status, f.bytes, hex);
    }

    // Every row of one caps answer, in the order this file has always printed them. Only ever called
    // after pdAnswerCaps(), i.e. after the Request has been stored or refused - and `sent` is printed
    // only when it really was sent, so a failed store never appears as a sent frame.
    void pdCapsRows(unsigned frameNo, unsigned at, const PdFrame &f, unsigned hdr, const PdCaps &c,
                    Sample &s) {
        pdFrameRow(frameNo, at, f);
        kprintf("DbyBattery: pd src-cap n=%u hdr=0x%04x id=%u\n", c.n, hdr, c.id);
        for (unsigned i = 0; i < c.objs; ++i)
            kprintf("DbyBattery: pd pdo#%u type=%u v=%umV i=%umA raw=0x%08x\n", i + 1u, c.type[i],
                  c.mv[i], c.ma[i], c.raw[i]);
        if (c.idx == 0u) {
            kprintf("DbyBattery: pd no-pdo n=%u objs=%u\n", c.n, c.objs);
            return;
        }
        kprintf("DbyBattery: pd chose idx=%u v=%umV op=%umA max=%umA rdo=0x%08x\n", c.idx, c.v, c.op,
              c.max, c.rdo);
        if (c.src != 0) {
            kprintf("DbyBattery: pd request abort rc=%d wr=%d\n", c.src, c.wr);
            return;
        }
        kprintf("DbyBattery: pd request sent msgid=%u wr=%d\n", c.msgid, c.wr);
        pdTxLatchRow(s);
    }

    // True while the ladder's shared row budget has room. When it does not, the first refused row
    // prints the one "capped" notice and every later one is silent - silence only, never a slower
    // take, because the budget exists to protect the ring and not to change the timing.
    bool pdTakeRowAllowed() {
        if (pdTakeRows < kPdTakeRows) { ++pdTakeRows; return true; }
        if (!pdTakeRowsCapped) {
            pdTakeRowsCapped = true;
            kprintf("DbyBattery: pd take rows capped; later ones are silent\n");
        }
        return false;
    }

    // Applies the only MessageID rule that governs a frame we RECEIVE: if it repeats the id of the last
    // message received on SOP it is a retransmission, and the spec says to discard it. Returns true when
    // the caller must drop the frame; otherwise records the id.
    //
    // There is deliberately NO comparison against the id of this sink's Request. Each port numbers its
    // OWN transmissions (tcpm: port->message_id, incremented only after a send completes; ChromiumEC:
    // pd[port].msg_id, inc_id() on transmit success), so a source's Accept or PS_RDY carries the next
    // number of the SOURCE's counter, never the id of the Request that prompted it. The only place an id
    // is echoed and checked is GoodCRC, which answers one of OUR frames with that frame's id - and
    // GoodCRC is exempt here, because its id belongs to our counter and would otherwise collide with
    // the source's.
    bool pdDuplicateRx(unsigned id, unsigned type, unsigned at, Sample &s) {
        if (pdRxLastId >= 0 && id == static_cast<unsigned>(pdRxLastId)) {
            if (pdTakeRowAllowed())
                kprintf("DbyBattery: pd duplicate id=%u type=%u at=%us\n", id, type, at);
            return true;
        }
        pdRxLastId = static_cast<int>(id);
        return false;
    }

    // The frame, once it is on the stack. `frameNo` is the tail's counter (0 for a frame taken before the
    // window opened) and `at` is the whole seconds since the window opened; both only reach rows that
    // print after the Request. pdQuiet is set by the caller and is cleared here the moment the window is
    // over - at the first row, or before the first early return, whichever comes first.
    void pdHandleFrame(unsigned frameNo, unsigned at, const PdFrame &f, Sample &s) {
        if (f.rc != 0) {
            pdQuiet = false;
            // `rel` is the best-effort 0x4B release the failed take attempted (pdTakeFrameFast), so a
            // row that says "the take failed" also says whether the buffer went back. A forced retry
            // after a write-off stays silent (pdRetrySilent), and the shared budget keeps a receiver
            // that fails on every frame from writing one row per frame.
            if (!pdRetrySilent && pdTakeRowAllowed())
                kprintf("DbyBattery: pd tail take failed at=%us rc=%d rel=%d\n", at, f.rc, f.rel);
            return;
        }
        pdQuietMs = 0u;    // any frame, of any kind, restarts the post-reset wait
        if ((f.status & kPdRxFrameTypeMask) != 0u) {
            // Not SOP, so not a message with a header: a Hard Reset (or a cable reset) was signalled.
            // Checked FIRST - a hard reset carries no header at all, so the frame can be shorter than two
            // bytes, and a byte pattern that happens to parse as a caps header must never be answered
            // with a Request.
            pdQuiet = false;
            pdFrameRow(frameNo, at, f);
            kprintf("DbyBattery: pd reset frame-type=%u at=%us\n", f.status & kPdRxFrameTypeMask, at);
            pdHardResetRecover(s);
            return;
        }
        if (f.bytes < 2u) {
            pdQuiet = false;
            kprintf("DbyBattery: pd short frame at=%us bytes=%u\n", at, f.bytes);
            return;
        }
        const unsigned hdr =
            static_cast<unsigned>(f.raw[0]) | (static_cast<unsigned>(f.raw[1]) << 8);
        const unsigned n = (hdr >> kPdHdrCntShift) & kPdHdrCntMask;
        const unsigned type = hdr & kPdHdrTypeMask;
        // The id rule, before anything acts on the frame. GoodCRC is exempt - see pdDuplicateRx() - and
        // it is identified by BOTH fields: control messages have no data objects, and GoodCRC shares its
        // type number (1) with Source_Capabilities, so "type 1" alone would exempt every caps frame from
        // the duplicate rule. A duplicate is dropped before the state machine sees it, so a
        // retransmitted caps cannot start a second negotiation and a retransmitted control cannot move
        // the handshake.
        const bool goodCrc = n == 0u && type == kPdMsgTypeGoodCrc;
        if (!goodCrc && pdDuplicateRx((hdr >> kPdHdrIdShift) & kPdHdrIdMask, type, at, s)) {
            pdQuiet = false;
            return;
        }
        if (n == 0u || type != kPdMsgTypeSourceCap) {
            pdQuiet = false;
            pdFrameRow(frameNo, at, f);
            kprintf("DbyBattery: pd control type=%u hdr=0x%04x at=%us\n", type, hdr, at);
            return;
        }
        // The window: decode, choose, send - and not one kprintf until the frame has left.
        PdCaps c = {};
        pdAnswerCaps(f, hdr, &c, s);
        pdQuiet = false;
        pdCapsRows(frameNo, at, f, hdr, c, s);
        if (c.idx == 0u || c.src != 0) return;
        pdHandshake(at, c.msgid, c.v, c.op, s);
    }

    // Accept first, PS_RDY second, each with its own 500 ms; a Reject, Wait or Not_Supported ends this
    // attempt and sends nothing, because the answer to a refused Request is to wait for the source's next
    // capabilities. The handshake is NOT a privileged state: a Source_Capabilities that arrives while the
    // wait is running goes through pdAnswerCaps() exactly like every other frame, and a Request that goes
    // out from it restarts the Accept clock - that is what "the same path" means here.
    //
    // `reqId` is bookkeeping only. Responses are NOT validated against it: PD numbers each port's own
    // transmissions, so a source's Accept or PS_RDY carries the next number of the SOURCE's counter and
    // has nothing to do with the id of the Request it answers (see pdDuplicateRx()). The only id rule
    // applied to what arrives is the duplicate-frame one, and it is applied to every frame above.
    void pdHandshake(unsigned at, unsigned reqId, unsigned mv, unsigned op, Sample &s) {
        // curId is the id of the Request now outstanding, kept so a re-negotiation inside this loop can
        // be reported and so the accounting is visible in the rows; it never gates anything.
        unsigned curId = reqId, curMv = mv, curOp = op;
        unsigned stage = 1, waited = 0, elapsedMs = 0, total = 0;
        const unsigned totalCap = 4u * kPdHandshakePolls;   // ~2 s, so no frame stream can hold us
        while (waited < kPdHandshakePolls && total < totalCap) {
            ++total;
            uint8_t a = 0;
            const Why w = readByte(kPpidPdphy, kAdPdRxAcknowledge, &a, s);
            if (w != kWhyOk) {
                kprintf("DbyBattery: pd handshake read 0x4b why=%d stage=%u\n", static_cast<int>(w),
                      stage);
                return;
            }
            const unsigned sec = at + elapsedMs / 1000u;
            if ((a & (1u << kPdRxBufferTokenBit)) != 0) {
                PdFrame g;
                pdQuiet = true;
                pdTakeFrameFast(&g, s);
                if (g.rc != 0) {
                    pdQuiet = false;
                    kprintf("DbyBattery: pd handshake take rc=%d rel=%d stage=%u\n", g.rc, g.rel, stage);
                    return;
                }
                if ((g.status & kPdRxFrameTypeMask) != 0u) {
                    pdQuiet = false;
                    pdFrameRow(0, sec, g);
                    kprintf("DbyBattery: pd reset frame-type=%u at=%us stage=%u\n",
                          g.status & kPdRxFrameTypeMask, sec, stage);
                    pdHardResetRecover(s);
                    return;
                }
                if (g.bytes < 2u) {
                    pdQuiet = false;
                    kprintf("DbyBattery: pd short frame at=%us bytes=%u\n", sec, g.bytes);
                    ++waited;
                    elapsedMs += kPdHandshakeMs;
                    continue;
                }
                const unsigned ghdr =
                    static_cast<unsigned>(g.raw[0]) | (static_cast<unsigned>(g.raw[1]) << 8);
                const unsigned gtype = ghdr & kPdHdrTypeMask;
                const unsigned gcnt = (ghdr >> kPdHdrCntShift) & kPdHdrCntMask;
                const unsigned gid = (ghdr >> kPdHdrIdShift) & kPdHdrIdMask;
                // The same id rule the tail applies, and the only one: a repeat of the last id received
                // on SOP is a retransmission. GoodCRC is exempt and is identified by both fields (a
                // control message carries no data objects; type 1 is GoodCRC as a control and
                // Source_Capabilities as data). It gates nothing else - see pdDuplicateRx() for why an
                // id is not, and must not be, compared with the id of this sink's Request.
                const bool gGoodCrc = gcnt == 0u && gtype == kPdMsgTypeGoodCrc;
                if (!gGoodCrc && pdDuplicateRx(gid, gtype, sec, s)) {
                    pdQuiet = false;
                    ++waited;
                    elapsedMs += kPdHandshakeMs;
                    continue;
                }
                if (gcnt != 0u) {
                    if (gtype != kPdMsgTypeSourceCap) {
                        // A data message this sink has no business answering: only Source_Capabilities
                        // may reach the negotiation, exactly as in pdHandleFrame(). Building an RDO out
                        // of any other object would ask for a supply that is not on the table, which is
                        // a Reject at best and a hard reset at worst - from inside the handshake that is
                        // already trying to finish a contract.
                        pdQuiet = false;
                        pdFrameRow(0, sec, g);
                        kprintf("DbyBattery: pd data type=%u at=%us stage=%u ignored\n", gtype, sec,
                              stage);
                        ++waited;
                        elapsedMs += kPdHandshakeMs;
                        continue;
                    }
                    // A Source_Capabilities while the wait is running - a re-negotiation, or the answer
                    // to an earlier ask. Same path as any other caps: decode, choose, send, report. A
                    // Request that goes out restarts the Accept clock; one that does not costs a poll.
                    PdCaps c = {};
                    pdAnswerCaps(g, ghdr, &c, s);
                    pdQuiet = false;
                    pdCapsRows(0, sec, g, ghdr, c, s);
                    if (c.idx != 0u && c.src == 0) {
                        stage = 1;
                        waited = 0;
                        // Accounting only: the row says which Request the Accept clock was restarted
                        // for and which one it replaced. Nothing downstream compares this id with
                        // anything the source sends.
                        kprintf("DbyBattery: pd re-request at=%us id=%u was=%u\n", sec, c.msgid, curId);
                        curId = c.msgid;
                        curMv = c.v;
                        curOp = c.op;
                    } else {
                        ++waited;
                        elapsedMs += kPdHandshakeMs;
                    }
                    continue;
                }
                pdQuiet = false;
                if (gtype == kPdMsgTypeAccept) {
                    kprintf("DbyBattery: pd accept at=%us\n", sec);
                    stage = 2;
                    waited = 0;
                    continue;
                }
                if (gtype == kPdMsgTypePsRdy) {
                    kprintf("DbyBattery: pd ps-rdy at=%us contract=%umV/%umA\n", sec, curMv, curOp);
                    pdContract = true;
                    pdAwaitCaps = false;
                    return;
                }
                if (gtype == kPdMsgTypeReject || gtype == kPdMsgTypeWait ||
                    gtype == kPdMsgTypeNotSupported) {
                    kprintf("DbyBattery: pd reject type=%u at=%us\n", gtype, sec);
                    return;
                }
                kprintf("DbyBattery: pd control type=%u at=%us stage=%u\n", gtype, sec, stage);
                ++waited;
                elapsedMs += kPdHandshakeMs;
                continue;
            }
            ++waited;
            elapsedMs += kPdHandshakeMs;
            if (waited < kPdHandshakePolls) IOSleep(kPdHandshakeMs);
        }
        kprintf("DbyBattery: pd handshake timeout stage=%u\n", stage);
    }

    // The one receive path: the hardware take (silent), then the frame (memory, then a Request, then the
    // rows). Answers 1 when a frame was taken, 0 when the take itself failed. pdQuiet brackets all of it,
    // so the two ladder diagnostics writeByte()/readByte() can print cannot land between the token and
    // the Request that answers it.
    int pdAnswerFrame(unsigned frameNo, unsigned at, PdFrame *f, Sample &s) {
        pdQuiet = true;
        const int rc = pdTakeFrameFast(f, s);
        pdHandleFrame(frameNo, at, *f, s);
        pdQuiet = false;
        return rc == 0 ? 1 : 0;
    }

    // One token seen by the tail: take and answer it, or stand down for a while.
    //
    // The stand-down exists because of the console, not because of the protocol. A take that fails on
    // 0x48/0x4A/0x80 attempts the 0x4B release itself (pdReleaseRx), and in the common failure that
    // release LANDS: the token is clear, nothing is holding the buffer, and standing down would be
    // pure loss - the next frame may be the only Source_Capabilities the boot ever gets, and it waits
    // tSenderResponse (24-30 ms) for its Request. So a failure with `rel == 0` resets the ladder and
    // the next poll takes the next frame, 10 ms later.
    //
    // Only a take whose release ALSO failed - `rel != 0`, the same token still set - stands down, and
    // then skipping costs nothing: while the buffer is software-owned no new frame can be latched into
    // it. That skip is measured in polls by the loop (pdTakeBackoff), never in token events, so it
    // cannot freeze with no token left to tick it down.
    //
    // A receiver that keeps failing is written off, but only for kPdTakeStuckPolls: the forced retry
    // either clears the ladder or buys another 2 s of silence, and its own failure is silent
    // (pdRetrySilent). Every row this ladder can emit - taken, stuck, recovered - comes out of the one
    // shared budget (pdTakeRowAllowed), so a flapping receiver cannot cost more than kPdTakeRows rows
    // plus the single "capped" notice in the whole window.
    void pdTailToken(unsigned at, unsigned *frames, Sample &s) {
        if (pdTakeBackoff > 0u) return;
        pdRetrySilent = pdTakeStuck;
        PdFrame tf;
        const int taken = pdAnswerFrame(*frames + 1u, at, &tf, s);
        pdRetrySilent = false;
        if (taken != 0) {
            ++*frames;
            if ((pdTakeStuck || pdTakeStrikes > 0u) && pdTakeRowAllowed())
                kprintf("DbyBattery: pd rx recovered at=%us strikes=%u\n", at, pdTakeStrikes);
            pdTakeStrikes = 0;
            pdTakeStuck = false;
            pdTakeBackoff = 0;
            return;
        }
        if (tf.rel == 0) {
            // The buffer went back: this was a bad frame, not a broken receiver. Nothing to stand down
            // for, and any write-off is over the moment a take can release the buffer again.
            if (pdTakeStuck && pdTakeRowAllowed())
                kprintf("DbyBattery: pd rx recovered at=%us strikes=%u\n", at, pdTakeStrikes);
            pdTakeStrikes = 0;
            pdTakeStuck = false;
            pdTakeBackoff = 0;
            return;
        }
        ++pdTakeStrikes;
        if (pdTakeStrikes >= kPdTakeStrikes) {
            if (!pdTakeStuck) {
                pdTakeStuck = true;
                if (pdTakeRowAllowed())
                    kprintf("DbyBattery: pd rx stuck at=%us strikes=%u\n", at, pdTakeStrikes);
            }
            pdTakeBackoff = kPdTakeStuckPolls;
            return;
        }
        pdTakeBackoff = kPdTakeBackoff[pdTakeStrikes - 1u];
    }

    // One byte of one USID-2 peripheral, and the reason it did not come back.
    //
    // A failure gives up on the FIELD, the way sheng_battmgr_timeout() gives up on one field and lets
    // the next cycle read it again (ShengBattmgr.c:99-106). There is no boot-long latch any more, and
    // that is the fix for "the percentage is different every boot": one arbiter error bit at sample #62
    // of the 2026-11-06 capture (op=1 tx=1 clean=0 to=0 err=1) used to freeze every later read at tx=0,
    // so the published dictionary kept whatever the last live sample said - and which sample is the last
    // live one is not the same number on two boots.
    //
    // DONE with an error bit is the arbiter's own failure: the spelling goes back to the ladder. Only a
    // transaction that never signals DONE at all ends the cycle, and the cycle costs at most
    // kOpFormCount polls per field, never a whole boot.
    Why readByte(uint32_t ppid, uint8_t address, uint8_t *out, Sample &s) {
        if (!obs) return kWhyNoMap;
        const unsigned periph = ppid & 0xffu;
        if (periph >= kApidTable || apid[periph] < 0) return kWhyNoApid;
        const unsigned channel = static_cast<unsigned>(apid[periph]);
        ++s.txns;
        if (form >= 0) {
            const int r = spmiAttempt(channel, kOpForms[static_cast<unsigned>(form)], address, out, s);
            if (r == 1) { ++s.clean; return kWhyOk; }
            if (r == 0) { s.engineSilent = true; return kWhyTimeout; }
            form = -2;
        }
        for (unsigned i = 0; i < kOpFormCount; ++i) {
            const int r = spmiAttempt(channel, kOpForms[i], address, out, s);
            if (r == 1) {
                const bool changed = form != static_cast<int>(i);
                form = static_cast<int>(i);
                ++s.clean;
                if (changed && !pdQuiet)
                    kprintf("DbyBattery: read opcode=%u sid=%u answered ppid=0x%x addr=0x%x\n",
                          kOpForms[i].opcode, static_cast<unsigned>(kOpForms[i].withSid), ppid,
                          static_cast<unsigned>(address));
                return kWhyOk;
            }
            if (r == 0) { s.engineSilent = true; return kWhyTimeout; }
        }
        return kWhyError;
    }

    // False from the moment a transaction stops answering at all: the rest of the cycle would only cost
    // polls, and its fields are reported as timeouts rather than prettied up.
    bool live(Sample &s, bool &over) {
        if (over) return false;
        if (!s.engineSilent) return true;
        over = true;
        kprintf("DbyBattery: engine silent, cycle %u ends early; the next cycle re-walks the ladder\n",
              samples + 1u);
        return false;
    }

    // Two bytes little endian, plus the vendor's two refusal conditions: the shadow copy must agree
    // (fg-util.c reads both and returns -EINVAL when they do not) and the result must be possible.
    Why readPair16(uint32_t ppid, uint8_t lo, uint8_t hi, uint8_t cpLo, uint8_t cpHi, uint32_t *raw,
                   Sample &s) {
        uint8_t a = 0, b = 0, c = 0, d = 0;
        Why w = readByte(ppid, lo, &a, s);
        if (w == kWhyOk) w = readByte(ppid, hi, &b, s);
        if (w == kWhyOk) w = readByte(ppid, cpLo, &c, s);
        if (w == kWhyOk) w = readByte(ppid, cpHi, &d, s);
        if (w != kWhyOk) return w;
        if (a != c || b != d) return kWhyShadow;
        *raw = (static_cast<uint32_t>(b) << 8) | a;
        return kWhyOk;
    }

    // ---- one pass over the gauge and the charger ---------------------------------------------------

    // `full` is the 60 s tier: everything. The 2 s tier reads the presence, power-path, enable, health,
    // termination and current fields only, and every field it left alone carries kWhySlowOnly, so a fast
    // row can never be mistaken for a cycle whose slow fields timed out.
    void sample(bool full) {
        Sample s = {};
        for (unsigned f = 0; f < kFieldCount; ++f) noteWhy(s, f, full ? kWhyTimeout : kWhySlowOnly);
        s.soc = s.mv = s.ma = s.plug = s.online = s.suspend = s.enable = s.stage = -1;
        s.il = s.iclc = s.iclm = s.icl = s.flt = -1;
        s.cold = s.hot = s.terminalMissing = s.thermMissing = -1;
        // USBIN INT_RT_STS is one byte that carries PLUGIN bit 4, COLLAPSE bit 0, VASHDN bit 1, UV
        // bit 2 and OV bit 3 (smb5-reg.h:236-239), so the presence read below is also the byte the
        // input-current controller judges; keeping it costs the controller no extra transaction.
        s.rtRaw = -1;
        s.apsd = s.apsr = s.want = -1;
        s.engineSilent = false;
        bool over = false;
        uint8_t a = 0, b = 0;
        uint32_t raw = 0;
        Why w;

        // MSOC and its copy, fg-util.c:859-910. The slow tier's field.
        w = full ? readByte(kPpidFgSoc, kAdSoc, &a, s) : kWhySlowOnly;
        if (w == kWhyOk) w = readByte(kPpidFgSoc, kAdSocCp, &b, s);
        if (w != kWhyOk) noteWhy(s, kFieldSoc, w);
        else if (a != b) noteWhy(s, kFieldSoc, kWhyShadow);
        else {
            if (a == 255u) s.soc = 100;
            else if (a == 0u) s.soc = 0;
            else s.soc = static_cast<int>((((a - 1u) * kMsocSlope) + kMsocSpan / 2u) / kMsocSpan + 1u);
            noteWhy(s, kFieldSoc, kWhyOk);
        }

        // Voltage, VBAT against VBAT_CP.
        if (!full) w = kWhySlowOnly;
        else if (!live(s, over)) w = kWhyTimeout;
        else w = readPair16(kPpidFgInfo, kAdVbatt0, kAdVbatt1, kAdVbattCp0, kAdVbattCp1, &raw, s);
        if (w == kWhyOk) {
            const int mv = static_cast<int>(static_cast<uint64_t>(raw) * kVoltNum / kVoltDen);
            if (mv < kVoltMinMv || mv > kVoltMaxMv) noteWhy(s, kFieldV, kWhyRange);
            else { s.mv = mv; noteWhy(s, kFieldV, kWhyOk); }
        } else noteWhy(s, kFieldV, w);

        // Current. Negative means discharging, so the sign is part of the measurement and cannot
        // double as "no value".
        if (!live(s, over)) w = kWhyTimeout;
        else w = readPair16(kPpidFgInfo, kAdIbat0, kAdIbat1, kAdIbatCp0, kAdIbatCp1, &raw, s);
        if (w == kWhyOk) {
            int32_t signedRaw = static_cast<int32_t>(raw);
            if (signedRaw & 0x8000) signedRaw -= 0x10000;              // sign_extend32(raw, 15)
            const int ma = static_cast<int>(static_cast<int64_t>(signedRaw) * kCurrNum / kCurrDen);
            if (ma < -kCurrMaxMa || ma > kCurrMaxMa) noteWhy(s, kFieldI, kWhyRange);
            else { s.ma = ma; noteWhy(s, kFieldI, kWhyOk); }
        } else noteWhy(s, kFieldI, w);

        // Is a cable in? USBIN_PLUGIN_RT_STS bit 4 of the 0x1300 block's INT_RT_STS, which is the
        // vendor's usb_present (smblib_get_prop_usb_present, smb5-lib.c:3495 region).
        if (!live(s, over)) w = kWhyTimeout;
        else w = readByte(kPpidUsb, kAdIntRtSts, &a, s);
        if (w == kWhyOk) {
            s.plug = static_cast<int>((a >> kUsbinPlugBit) & 0x01u);
            s.rtRaw = static_cast<int>(a);
        }
        noteWhy(s, kFieldPlug, w);

        // Is that cable actually feeding the board, and has something suspended the input? Both come out
        // of one byte: POWER_PATH_STATUS. This is the official ExternalConnected, and it is NOT the plug
        // bit - the vendor keeps those apart on purpose (smb5-lib.c:3515-3560 vs usb_present).
        if (live(s, over)) {
            w = readByte(kPpidDcdc, kAdPowerPath, &a, s);
            if (w == kWhyOk) {
                s.online = static_cast<int>(((a >> kUseUsbinBit) & 0x01u) &&
                                            ((a >> kValidInputStsBit) & 0x01u));
                s.suspend = static_cast<int>((a >> kUsbinSuspendStsBit) & 0x01u);
                noteWhy(s, kFieldOnline, w);
                noteWhy(s, kFieldSuspend, w);
            } else {
                noteWhy(s, kFieldOnline, w);
                noteWhy(s, kFieldSuspend, w);
            }
        }

        // Whether the input is suspended by vote rather than by echo, what the input limit was asked
        // to be, what ceiling the source detection allows, what the hardware applied, and where the
        // termination threshold sits. Read whether or not a cable is in, and none of them written:
        // this is the first time anything on this board has looked, and 电充不进去 has exactly four
        // official candidate answers - input_suspend left voted by the last Android pass, an ICL of
        // tens of milliamps, charging disabled, or a float voltage already under the cell.
        if (live(s, over)) {
            w = readByte(kPpidUsb, kAdUsbinCmdIl, &a, s);
            if (w == kWhyOk) s.il = static_cast<int>(a);
            noteWhy(s, kFieldInputCfg, w);
        }
        if (full && live(s, over)) {
            w = readByte(kPpidUsb, kAdUsbinIclCfg, &a, s);
            if (w == kWhyOk) s.iclc = static_cast<int>(a) * static_cast<int>(kIclStepMa);
            noteWhy(s, kFieldIclCfg, w);
        }
        if (full && live(s, over)) {
            w = readByte(kPpidDcdc, kAdIclMax, &a, s);
            if (w == kWhyOk) s.iclm = static_cast<int>(a) * static_cast<int>(kIclStepMa);
            noteWhy(s, kFieldIclMax, w);
        }
        if (full && live(s, over)) {
            w = readByte(kPpidDcdc, kAdIclStatus, &a, s);
            if (w == kWhyOk) s.icl = static_cast<int>(a) * static_cast<int>(kIclStepMa);
            noteWhy(s, kFieldIclNow, w);
        }
        if (full && live(s, over)) {
            w = readByte(kPpidChgr, kAdFloatVolt, &a, s);
            if (w == kWhyOk)
                s.flt = static_cast<int>(kFloatBaseMv) +
                        static_cast<int>(a) * static_cast<int>(kFloatStepMv);
            noteWhy(s, kFieldFloatVolt, w);
        }

        // The charger's health, enable and termination stage — all read, never written.
        // CHARGING_ENABLE_CMD bit 0 means enabled; the voter writes `chg_disable ? 0 : BIT(0)`
        // (smb5-lib.c:1812-1814), so the register mirror is read as the same polarity.
        if (live(s, over)) {
            w = readByte(kPpidChgr, kAdChgSts7, &a, s);
            if (w == kWhyOk) {
                s.cold = static_cast<int>((a >> kTempTooColdBit) & 0x01u);
                s.hot = static_cast<int>((a >> kTempTooHotBit) & 0x01u);
                noteWhy(s, kFieldHealth, w);
            } else noteWhy(s, kFieldHealth, w);
        }
        if (live(s, over)) {
            w = readByte(kPpidChgr, kAdChgEn, &a, s);
            if (w == kWhyOk) { s.enable = static_cast<int>(a & 0x01u); noteWhy(s, kFieldEnable, w); }
            else noteWhy(s, kFieldEnable, w);
        }
        // BATTERY_CHARGER_STATUS_1 bits 2:0. The vendor uses this byte for exactly one thing in the
        // status path: charge_done, i.e. stage == TERMINATE_CHARGE (smblib_get_prop_batt_charge_done,
        // smb5-lib.c:2533-2549). It is not a charging test on this board - see publish().
        if (live(s, over)) {
            w = readByte(kPpidChgr, kAdChgSts1, &a, s);
            if (w == kWhyOk) { s.stage = static_cast<int>(a & 0x07u); noteWhy(s, kFieldStage, w); }
            else noteWhy(s, kFieldStage, w);
        }

        // Battery and thermistor presence. BatteryInstalled derives from this and never from a gauge
        // that happened to return nothing.
        if (!live(s, over)) {
            noteWhy(s, kFieldTerminal, full ? kWhyTimeout : kWhySlowOnly);
            noteWhy(s, kFieldTherm, full ? kWhyTimeout : kWhySlowOnly);
        } else if (!full) {
            noteWhy(s, kFieldTerminal, kWhySlowOnly);
            noteWhy(s, kFieldTherm, kWhySlowOnly);
        } else {
            w = readByte(kPpidPdet, kAdIntRtSts, &a, s);
            if (w == kWhyOk) {
                s.terminalMissing = static_cast<int>((a >> kBatMissingShift) & 0x01u);
                s.thermMissing = static_cast<int>((a >> (kBatMissingShift + 1u)) & 0x01u);
            }
            noteWhy(s, kFieldTerminal, w);
            noteWhy(s, kFieldTherm, w);
        }

        // The controller is the last thing in the cycle: it judges the bytes this cycle read and its
        // own transactions are counted separately, so a row always says what was asked and what the
        // real-time status said afterwards.
        runIcl(s, full);

        ++samples;
        // Publish once per cycle and no more often: upstream's only publish point is the end of a cycle
        // (ShengBattery.cpp:150). That is the half of the charging-icon fix that has nothing to do with
        // which bits are read - a load transient shorter than a cycle cannot reach powerd at all.
        publish(s);
        logSample(s, full);
    }

    // The vendor's rule, transcribed, not re-derived. From the compiled branch of
    // smblib_get_prop_batt_status() in this tablet's own kernel (smb5-lib.c:2111-2162, Huawei's branch
    // because merge_kona_defconfig:5912 sets CONFIG_HUAWEI_POWER_EMBEDDED_ISOLATION=y):
    //
    //   status = (usb_present && !usb_icl_change_irq_enabled && !input_suspend)
    //            ? (chg_enable ? CHARGING : NOT_CHARGING) : DISCHARGING
    //   with health COLD or OVERHEAT (and OVERVOLTAGE, conditionally) rewritten to NOT_CHARGING.
    //
    // The SMB5 3-bit regulation stage is not in this rule - which is exactly what was wrong here. The
    // code this file carried tested `stage >= Trickle && stage <= Taper` and then `stage != Terminate`;
    // a load step such as the brightness slider walks that stage through INHIBIT or PAUSE for a sample
    // at a time, so the icon switched off while the cell was still taking current. The stage stays good
    // for one thing only: saying the cell is full.
    //
    // Of the terms that can produce CHARGING, two are invisible from here: the direct-charge stage
    // window (direct_charge_get_stage_status(), a driver-internal state machine) and the wireless
    // adapter type (chg->real_charger_type). Dropping a term from a disjunction can only answer
    // NOT_CHARGING where the vendor would say CHARGING, which is the safe direction for an icon - it
    // can lag a real charge, it cannot invent one.
    //
    // usb_icl_change_irq_enabled is not dropped but read as false, and that is the vendor's own steady
    // state rather than an assumption: SMB5's smblib_set_usb_suspend() suspends the ICL-change
    // interrupt through icl_irq_disable_votable (smb5-lib.c:767-785) and never touches this field, so
    // it keeps its zero-initialised false unless a writer sets POWER_SUPPLY_PROP_HIZ_MODE
    // (qpnp-smb5.c:2322). The third term is therefore the live path for a wired charge, which is what
    // makes it worth transcribing and what the 2026-11-06 icon loss had removed.
    //
    // The OVERVOLTAGE health term is left out. smblib_get_prop_batt_health() concludes OVERVOLTAGE
    // from the raw BAT_OV bit only after comparing the gauge's VOLTAGE_NOW with the float-voltage
    // votable plus 40 mV (smb5-lib.c:2413-2429); with no votable to read, honouring the bit would
    // assert a state the vendor itself refuses to. COLD (bit 2) and OVERHEAT (bit 3) need nothing but
    // STATUS_7, and both are read.
    bool chargingOf(const Sample &s) const {
        if (!has(s, kFieldPlug) || !has(s, kFieldEnable) || !has(s, kFieldInputCfg) ||
            !has(s, kFieldHealth))
            return false;
        // The vendor's rule, transcribed and nothing added to it. Under
        // CONFIG_HUAWEI_POWER_EMBEDDED_ISOLATION (merge_kona_defconfig:5912) the CHARGING branch of
        // smblib_get_prop_batt_status() is (smb5-lib.c:2129-2157):
        //     (dc stage in [ADAPTER_DETECT, CHARGE_DONE]) || wireless ||
        //     (usb_present && !chg->usb_icl_change_irq_enabled && !chg->input_suspend)  (:2137)
        //       -> chg_enable ? CHARGING : NOT_CHARGING
        //     health OVERVOLTAGE/OVERHEAT/COLD -> NOT_CHARGING
        // There is no fuel-gauge current anywhere in it, and the earlier `ma <= 0` veto that used to
        // sit here was the owner's 2026-11-06 complaint: on a 500 mA host port IBAT crosses zero with
        // every load transient, so the badge was erased a cycle after the AC notification raised it.
        // The gauge still answers for the capacity and the voltage; it just does not get a vote on
        // whether the charger is charging.
        //
        // chg->usb_icl_change_irq_enabled is declared at smb5-lib.h:582 and, grepped across the whole
        // qcom power tree, the smb5 driver writes it in exactly one place: qpnp-smb5.c:2323, a
        // power-supply property setter. It is not a register and it starts zero at probe, so in a boot
        // with no charger driver the term is false by construction rather than by assumption. The two
        // Huawei direct-charge terms are absent because direct_charge_get_stage_status() is a software
        // stage machine, and POWER_SUPPLY_TYPE_WIRELESS needs the wireless RX driver - neither is a
        // byte a host can read.
        const bool inputSuspend = ((s.il >> kInputSuspendBit) & 1) != 0;
        return s.plug != 0 && !inputSuspend && s.enable != 0 && s.cold == 0 && s.hot == 0;
    }

    // Upstream's external is the USB-online answer (ShengBattmgr.c:154, smb5-lib.c:3556-3560), but one
    // of its two terms is an enable mirror that nothing in this boot writes, so it cannot fall when
    // the cable does. The vendor keeps the real-time presence bit apart for exactly that case, so
    // external is the AND of the two hardware terms and says "no adapter" the moment plug does.
    bool externalOf(const Sample &s) const {
        // Presence, in the vendor's own sense: smblib_get_prop_usb_present() is USBIN INT_RT_STS
        // bit 4 and nothing else (smb5-lib.c:3499-3513), and it is that term - not usb_online - that
        // the charging test at :2137 gates on.  POWER_PATH_STATUS's USE_USBIN bit is the mirror of
        // the usbin_path_enable votable, i.e. a bit the charger driver writes; smblib_get_prop_-
        // usb_online() (:3515-3560) reads it because in Android the driver that answers for it is
        // running.  On this tablet with no charger driver in the boot it is whoever set it last, and
        // the owner's 2026-11-06 report is what that costs: the badge followed the first plug and
        // unplug pair, then a replug left the mirror down while VBUS came back, so external went
        // false and the charging icon vanished on a cable that was in.  online= stays in the row as
        // the mirror's own answer; it is simply no longer what says a cable is feeding the board.
        return has(s, kFieldPlug) && s.plug != 0;
    }

    // FullyCharged = feeding the board and (the vendor's charge_done stage, or 100 percent), which is
    // ShengBattmgr.c:158 with smb5-lib.c:2549's TERMINATE_CHARGE in place of the firmware's status 4.
    bool fullOf(const Sample &s) const {
        return externalOf(s) && ((has(s, kFieldStage) && s.stage == kStageTerminate) ||
                                 (has(s, kFieldSoc) && s.soc == 100));
    }

    // What powerd sees. Only fields with a reading are set — IOPMPowerSource's dictionary starts empty
    // and updateStatus() publishes exactly the keys that were set, so leaving a setter out is how
    // "unknown" is said. registerService() happens once, after the first dictionary is in place, the
    // way upstream's publish() does it (ShengBattery.cpp:136-141).
    void publish(const Sample &s) {
        if (!has(s, kFieldSoc) && !has(s, kFieldV) && !has(s, kFieldI) && !has(s, kFieldStage) &&
            !has(s, kFieldPlug) && !has(s, kFieldOnline) && !has(s, kFieldTerminal)) {
            return;   // nothing answered, so there is no power source to describe
        }
        // Upstream's order of dependency (ShengBattmgr.c:154-158): the cable decides everything else,
        // `charging = external && status == 1`. chargingOf() below is the vendor's own CHARGING-vs-
        // NOT_CHARGING rule (smb5-lib.c:2129-2157), in which the enable mirror only ever gets to say
        // "inhibited"; it cannot say "charging" with no input, which is why it sits behind this term.
        const bool external = externalOf(s);
        const bool charging = external && chargingOf(s);
        const bool full = fullOf(s);
                /* P0 of the charging specification: one greppable line every tenth cycle (a 2 s cycle, so about every 20 s).
         * The same facts are in the #N row, but that row is one diagnostic dump per cycle; this line exists to be read
         * back out of the log-replay buffer after a run with a wall charger attached, when no host is on the port and
         * the BootLog text block - which prints once per boot - cannot carry it. Read-only, and the port name is
         * apsdName()'s own verdict, so a wrong name cannot come from here. */
        {
            static unsigned chargerTick;
            if (++chargerTick % 10u == 0u) {
                const char *port = (s.apsd < 0 || s.apsr < 0)
                    ? "?" : apsdName(static_cast<uint8_t>(s.apsd), static_cast<uint8_t>(s.apsr));
                kprintf("[charger] port=%s apsd=%x res=%x il=%d cfg=%d iclmax=%d applied=%d want=%d"
                        " flt=%d susp=%d rt=%x stage=%d en=%d ma=%d step=%u stv=%u ev=%u\n",
                        port, s.apsd, s.apsr, s.il, s.iclc, s.iclm, s.icl, s.want, s.flt, s.suspend,
                        s.rtRaw, s.stage, s.enable, s.ma, iclStep, iclStarveTicks, iclStarveEvents);
            }
        }

        if (has(s, kFieldTerminal)) {
            setBatteryInstalled(s.terminalMissing == 0);
            if (s.terminalMissing) {
                const OSSymbol *error = OSSymbol::withCString("BatteryMissing");
                if (error) { setErrorCondition(const_cast<OSSymbol *>(error)); error->release(); }
            }
        }
        // The three presence booleans go out on every cycle, which is what upstream does with them
        // (ShengBattery.cpp:96-98) on a snapshot where an unreported property decodes as false rather
        // than as "keep the last value" (ShengBattmgr.c:152-159). Gating them on their reads is the
        // defect being fixed: a cycle in which the charger block did not answer left the previous
        // ExternalConnected/IsCharging=true pair published, and the only thing that could clear it was
        // another answered cycle - the icon outlived the cable. The numbers keep the opposite rule, an
        // unanswered field stays out of the dictionary, because those are the ones that must not be
        // invented.
        setExternalConnected(external);
        setExternalChargeCapable(external);
        setIsCharging(charging);
        setPSFlag("FullyCharged", full);
        if (has(s, kFieldSoc)) {
            setCurrentCapacity(static_cast<unsigned>(s.soc));
            setMaxCapacity(100);
        }
        // Upstream's critical (ShengBattmgr.c:159): on the battery and at or under two percent.
        if (has(s, kFieldTerminal) && has(s, kFieldOnline) && has(s, kFieldSoc))
            setAtCriticalLevel(s.terminalMissing == 0 && !external && s.soc <= 2);
        // Time to empty and time to full both live in the gauge's interleaved SRAM, read through
        // fg_sram_read() (qpnp-fg-gen4.c:874-878, :913-917), which this file must not write. 0xffff is
        // not a sentinel of mine: it is upstream's own unknown for this key (ShengBattery.cpp:105-106).
        setTimeRemaining(0xffffu);
        if (has(s, kFieldV)) setVoltage(static_cast<unsigned>(s.mv));
        if (has(s, kFieldI)) {
            setAmperage(s.ma);
            // The telemetry daemons read InstantAmperage rather than Amperage; it is the same
            // measurement, which is why upstream publishes both (ShengBattery.cpp:118).
            setPSNumber("InstantAmperage", s.ma);
        }

        // Upstream's gate, same shape as ShengBattery.cpp:139 (`!published && !s.charge_known`): do
        // not put a power source in front of powerd before the gauge has actually answered for its
        // state of charge. With CurrentCapacity absent, iOS falls back to its own voltage-curve guess,
        // which is why the first boots of this port showed a different number every time.
        if (!published && !has(s, kFieldSoc)) return;
        if (!published) {
            published = true;
            registerService();
            native_battery_stats[0] = 4;
            kprintf("DbyBattery: published soc=%d mv=%d ma=%d plug=%d on=%d en=%d sus=%d st=%d\n",
                  s.soc, s.mv, s.ma, s.plug, s.online, s.enable, s.suspend, s.stage);
        }
        updateStatus();

        // Telling the registry is not telling the OS: updateStatus()'s message has no consumer in this
        // kernel (IOPMPowerSource.cpp:211 is the only sender, IOPM.h:865 the only other mention), and the
        // path that does reach userland is the root domain's AC branch, which posts
        // IOUserServer::powerSourceChanged() (IOPMrootDomain.cpp:8472, IOUserServer.cpp:5496-5509).
        // receivePowerNotification() queues onto pmPowerStateQueue (:8311) rather than doing the work on
        // this work loop, so the call is safe from the timer. Driven by presence, on an edge only.
        if (acTold != (external ? 1 : 0)) {
            IOPMrootDomain *root = getPMRootDomain();
            if (root) {
                root->receivePowerNotification(kIOPMSetACAdaptorConnected |
                                               (external ? kIOPMSetValue : 0u));
                acTold = external ? 1 : 0;
            }
        }

        // Upstream's indices (ShengBattery.cpp:34-37), re-pointed at this transport: [4] temperature,
        // [10] adapter type, [11] full mAh, [12] design mAh and [13] cycles are the five the header
        // says this path cannot read, so they stay -1 rather than taking a plausible value.
        // A 2 s cycle does not read the gauge numbers, and writing -1 over a measured one would make the
        // array disagree with the dictionary the UI is showing. Slots that were not read keep their value.
        if (has(s, kFieldSoc)) native_battery_stats[1] = s.soc;
        if (has(s, kFieldV)) native_battery_stats[2] = s.mv;
        if (has(s, kFieldI)) native_battery_stats[3] = s.ma;
        native_battery_stats[4] = -1;
        // Upstream's bit meanings unchanged (ShengBattery.cpp:131): present, external, charging, full,
        // notifications enabled. Bit 4 is 0 because no PMIC interrupt path reaches this service - the
        // periodic cycle is the only thing that refreshes it - and bit 2 is now the vendor's rule rather
        // than the stage window it used to restate.
        native_battery_stats[5] = (has(s, kFieldTerminal) && !s.terminalMissing)
            | (external ? 1 : 0) << 1
            | (charging ? 1 : 0) << 2
            | (full ? 1 : 0) << 3;
        native_battery_stats[6] = static_cast<int32_t>(samples);
        native_battery_stats[7] = static_cast<int32_t>(s.clean);
        native_battery_stats[8] = static_cast<int32_t>(s.timeouts | (s.errors << 16));
        native_battery_stats[9] = 0;     // no PMIC interrupt path is wired to this service yet
        native_battery_stats[10] = -1;
        native_battery_stats[11] = -1;
        native_battery_stats[12] = -1;
        native_battery_stats[13] = -1;
        // These two slots are board-local, not upstream's: [14] is shadow|range and [15] is
        // noApid|noMap, 16 bits per half, because what this transport refuses is more useful than the
        // dropped|ignored pair and the send-refusal count upstream puts here. BootLog.c's `[battery]`
        // row prints them as why/why2 so the labels say what the numbers are.
        native_battery_stats[14] = static_cast<int32_t>(countWhy(s, kWhyShadow) |
                                                        (countWhy(s, kWhyRange) << 16));
        native_battery_stats[15] = static_cast<int32_t>(countWhy(s, kWhyNoApid) |
                                                        (countWhy(s, kWhyNoMap) << 16));
    }

    static unsigned countWhy(const Sample &s, uint32_t reason) {
        unsigned n = 0;
        for (unsigned field = 0; field < kFieldCount; ++field) {
            if (s.why[field] == reason) ++n;
        }
        return n;
    }

    void setPSFlag(const char *key, bool value) {
        const OSSymbol *symbol = OSSymbol::withCString(key);
        if (symbol) setPSProperty(symbol, value ? kOSBooleanTrue : kOSBooleanFalse);
        OSSafeReleaseNULL(symbol);
    }

    void setPSNumber(const char *key, int64_t value) {
        const OSSymbol *symbol = OSSymbol::withCString(key);
        OSNumber *number = OSNumber::withNumber(static_cast<unsigned long long>(value), 32);
        if (symbol && number) setPSProperty(symbol, number);
        OSSafeReleaseNULL(number);
        OSSafeReleaseNULL(symbol);
    }

    // One line per sample, on the console this board already carries. Every field that did not answer
    // is named with its reason, so a missing number and a zero cannot be confused by a reader.
    // One row per cycle. `why=` is the reason byte of every field in table order, one hex digit each,
    // so 0000000000000000 is a cycle in which all sixteen fields answered; the named pairs after it
    // are only the fields that did not. The on/plug/en/sus/cfg/icl/flt/st/chg/full words are the
    // vendor's own status inputs and its answer, printed so a charging-icon judgement needs no second
    // instrument and a "why will it not charge" judgement needs no write.
    void logSample(const Sample &s, bool full) const {
        static const char *const names[kFieldCount] = {"soc", "v", "i", "plug", "on", "sus", "cfg",
                                                       "iclc", "iclm", "icl", "flt", "en", "health",
                                                       "stage", "term", "therm"};
        kprintf("DbyBattery: #%u tier=%d op=%d tx=%u clean=%u to=%u err=%u why=", samples,
              full ? 1 : 0,
              form >= 0 ? static_cast<int>(kOpForms[static_cast<unsigned>(form)].opcode) : -1, s.txns,
              s.clean, s.timeouts, s.errors);
        for (unsigned field = 0; field < kFieldCount; ++field) {
            kprintf("%x", static_cast<unsigned>(s.why[field]) & 0xfu);
        }
        kprintf(" soc=%d mv=%d ma=%d plug=%d on=%d sus=%d en=%d st=%d cold=%d hot=%d chg=%d full=%d"
                " cfg=0x%02x iclc=%d iclm=%d icl=%d flt=%d",
              s.soc, s.mv, s.ma, s.plug, s.online, s.suspend, s.enable, s.stage, s.cold, s.hot,
              chargingOf(s) ? 1 : 0, fullOf(s) ? 1 : 0, s.il, s.iclc, s.iclm, s.icl, s.flt);
        // The input-current half of the row, only when the write tier is on. want= is what this
        // service asked the source for, apsd/aprd are the two APS-D bytes decoded and raw, rt= is
        // USBIN INT_RT_STS in full, and step/good/ph/latch say where the controller is. ceiling/aicl0
        // are the measured limit and the pre-re-run copy of AICL_ICL_STATUS in mA, snk is the DAM field
        // of TYPE_C_SNK_STATUS (-1 unread), reran says the AICL re-run was issued, and ib+/ib- count
        // the sign of IBAT across the cycles, which is the outcome no write of ours produced.
        // w[...] is the
        // request channel's own tally: ops/ok/timeout/error plus the denials, which are the ownership
        // rule refusing us rather than the hardware misbehaving.
        if (iclWrite) {
            kprintf(" want=%d apst=%d aprd=0x%02x rt=0x%02x step=%u good=%u ph=%u latch=%d"
                    " ceiling=%d aicl0=%d snk=%d reran=%d ib+=%u ib-=%u"
                    " w[op=%d ops=%u ok=%u to=%u er=%u deny=%u]",
                  s.want, s.apsd, s.apsr < 0 ? 0xffu : static_cast<unsigned>(s.apsr),
                  s.rtRaw < 0 ? 0u : static_cast<unsigned>(s.rtRaw), iclStep, iclGood, iclPhase,
                  iclLocked ? 1 : 0, iclCeiling, iclAicl0, iclSnk, iclReran ? 1 : 0,
                  ibPos, ibNeg,
                  wForm >= 0 ? static_cast<int>(kWriteForms[static_cast<unsigned>(wForm)].opcode)
                             : -1,
                  s.wOps, s.wOk, s.wTimeouts, s.wErrors, s.wDenied);
        }
        for (unsigned field = 0; field < kFieldCount; ++field) {
            if (s.why[field] == kWhyOk) continue;
            kprintf(" %s=%u", names[field], static_cast<unsigned>(s.why[field]));
        }
        kprintf("\n");
    }

    // ---- the tables: which APID carries which peripheral ------------------------------------------
    //
    // The scan bound is the vendor driver's, not a guess: pmic_arb_read_apid_map_v5 stops when the
    // computed offset leaves the mapped window (spmi-pmic-arb.c:910-912) and core_size is the DT `reg`
    // size (:1200). With a 0x1100-byte core window and the v5 base of 0x900 that is
    // (0x1100-0x900)/4 = 512 entries, which is also PMIC_ARB_MAX_PERIPHS (:92), so both bounds are
    // derived and the smaller of the two is what the loop uses.
    bool census() {
        for (unsigned i = 0; i < kApidTable; ++i) {
            apid[i] = -1;
            writeEe[i] = 0xffu;   // unknown until the ownership table answers for this channel
        }
        volatile uint32_t *core = mapWindow(kCoreBase, kCoreSize, &coreMap);
        if (!core) {
            kprintf("DbyBattery: no core window at 0x%x\n", static_cast<unsigned>(kCoreBase));
            return false;
        }
        // Identity first: a window that answers garbage never gets a second window mapped and never
        // gets a table walked. A zero read (window not answering) and 0xffffffff (dead bus) are both
        // outside the v5 range, which is the point of the test.
        const uint32_t version = rd32(reinterpret_cast<uintptr_t>(core), kRegVersion);
        if (version < kVersionV5Min || version >= kVersionMaxExclusive) {
            kprintf("DbyBattery: arbiter version %08x is not v5, stopping\n", version);
            return false;
        }
        volatile uint32_t *cnfg = mapWindow(kCnfgBase, kCnfgSize, &cnfgMap);
        if (!cnfg) kprintf("DbyBattery: cnfg window unreadable, ownership not reported\n");

        unsigned entries = static_cast<unsigned>((kCoreSize - kApidMapBase) / 4u);
        if (entries > kMaxApids) entries = kMaxApids;
        unsigned usid2 = 0, own = 0, irqOwner = 0, fgWriteEe = 0, fgIrq = 0;
        for (unsigned i = 0; i < entries; ++i) {
            const uint32_t map = rd32(reinterpret_cast<uintptr_t>(core), kApidMapBase + 4u * i);
            if (!map) continue;                                       // spmi-pmic-arb.c:915-916
            const uint32_t ppid = (map >> kPpidShift) & kPpidMask;    // :917
            if ((ppid >> 8) != kPmicUsid) continue;
            ++usid2;
            const unsigned irq = (map & kApidIrqOwnerBit) ? 1u : 0u;  // :46 / :918
            if (irq) ++irqOwner;
            int owner = -1;
            if (cnfg) {
                owner = static_cast<int>(rd32(reinterpret_cast<uintptr_t>(cnfg),
                                             kOwnershipBase + 4u * i) & kWriteEeMask);  // :920-922
            }
            // One channel per peripheral id: this EE's own if there is one, else the first mapping,
            // which is what "First PPID mapping or one for this EE" (:930-932) comes down to when a
            // single EE is asking. The ownership word is why a transaction can come back DENIED: a
            // non-zero value means another EE wrote the table for this channel.
            const unsigned periph = ppid & 0xffu;
            if (periph < kApidTable && (apid[periph] < 0 || owner == static_cast<int>(kOwnEe))) {
                apid[periph] = static_cast<int>(i);
                writeEe[periph] = owner < 0 ? 0xffu : static_cast<unsigned>(owner);
                if (owner == static_cast<int>(kOwnEe)) ++own;
                if (ppid == kPpidFgSoc) { fgWriteEe = owner < 0 ? 0xffu : static_cast<unsigned>(owner);
                                          fgIrq = irq; }
            }
        }
        // usbwe/miscwe are the two write-owner cells this boot consumes: whether the request channel
        // for the USBIN block and the one for the MISC block belong to this EE. Anything other than
        // ee0 there is spmi-pmic-arb.c's -EPERM (:1007-1011) and this file will not fight it.
        kprintf("DbyBattery: arb=%08x slots=%u usid2=%u ee%u-owned=%u irq-owner=%u fg[wee=%u iq=%u] "
              "chgr=%d dcdc=%d usb=%d pdet=%d info=%d usbwe=%u misc=%d miscwe=%u\n",
              version, entries, usid2, kOwnEe, own, irqOwner, fgWriteEe, fgIrq,
              apid[kPpidChgr & 0xffu], apid[kPpidDcdc & 0xffu], apid[kPpidUsb & 0xffu],
              apid[kPpidPdet & 0xffu], apid[kPpidFgInfo & 0xffu],
              static_cast<unsigned>(writeEe[kPpidUsb & 0xffu]), apid[kPpidMisc & 0xffu],
              static_cast<unsigned>(writeEe[kPpidMisc & 0xffu]));
        // This is only the selected numeric USID-2 PPID peripheral -> APID / write-EE map already
        // collected above. It assigns no function to an unrecognized peripheral and does not include
        // duplicate APID entries that the selection rule discarded.
        kprintf("DbyBattery: usid2map=");
        bool firstMap = true;
        for (unsigned periph = 0; periph < kApidTable; ++periph) {
            if (apid[periph] < 0) continue;
            kprintf("%s0x%02x:%d/ee=0x%02x", firstMap ? "" : ",", periph, apid[periph],
                  writeEe[periph]);
            firstMap = false;
        }
        if (firstMap) kprintf("none");
        kprintf("\n");
        if (usid2 == 0) {
            kprintf("DbyBattery: no APID for USID 2: the battery PMIC is invisible to this EE\n");
            return false;
        }
        if (apid[kPpidFgSoc & 0xffu] < 0 && apid[kPpidChgr & 0xffu] < 0) {
            kprintf("DbyBattery: USID 2 is mapped but neither the gauge nor the charger has a channel\n");
            return false;
        }
        obs = mapWindow(kObsBase, kObsSize, &obsMap);
        if (!obs) {
            kprintf("DbyBattery: observer window did not map, no transaction can be issued\n");
            return false;
        }
        // One read-only probe of this unit's PD PHY node (`qcom,usb-pdphy@1700`, peripheral 0x17).
        // It runs once, here, because the observer engine is mapped by now and the sample loop must
        // not grow a transaction per cycle. A byte that does not answer prints -1 and its reason,
        // never 0: an unanswered register is unknown, and this file has no basis to pretend
        // otherwise. The three bytes are the ones whose reads are known harmless; see the note at
        // the constants for why RX_STATUS, the FIFO window and (outside the dby-pd=1 watch) the
        // RX_ACKNOWLEDGE token are excluded. This probe stays three bytes whatever that gate says.
        {
            Sample probe = {};
            static const uint8_t kPdRegs[3] = {kAdPdMsgConfig, kAdPdTxControl, kAdPdEnControl};
            static const char *const kPdNames[3] = {"msgcfg", "txctl", "enctl"};
            kprintf("DbyBattery: pdphy apid=%d", apid[kPpidPdphy & 0xffu]);
            for (unsigned i = 0; i < 3; ++i) {
                uint8_t v = 0;
                const int why = static_cast<int>(readByte(kPpidPdphy, kPdRegs[i], &v, probe));
                if (why == static_cast<int>(kWhyOk)) kprintf(" %s=0x%02x", kPdNames[i], v);
                else kprintf(" %s=-1(why=%d)", kPdNames[i], why);
            }
            kprintf("\n");
        }
        return true;
    }

    static void tickAction(OSObject *owner, IOTimerEventSource *sender) {
        DbyBattery *self = OSDynamicCast(DbyBattery, owner);
        if (!self) return;
        self->sample(true);
        sender->setTimeoutMS(kRefreshMs);
    }

    static void statusTickAction(OSObject *owner, IOTimerEventSource *sender) {
        DbyBattery *self = OSDynamicCast(DbyBattery, owner);
        if (!self) return;
        self->sample(false);
        sender->setTimeoutMS(kStatusMs);
    }

public:
    // The census runs here, on the caller's thread, because it is a table walk with no transaction in
    // it; the first sample, which is the one that publishes, runs on the timer.
    bool startService() {
        loop = IOWorkLoop::workLoop();
        timer = IOTimerEventSource::timerEventSource(this, &DbyBattery::tickAction);
        statusTimer = IOTimerEventSource::timerEventSource(this, &DbyBattery::statusTickAction);
        if (!loop || !timer || !statusTimer ||
            loop->addEventSource(timer) != kIOReturnSuccess ||
            loop->addEventSource(statusTimer) != kIOReturnSuccess) {
            native_battery_stats[0] = -2;
            return false;
        }
        if (!census()) {
            native_battery_stats[0] = -3;
            return false;
        }
        native_battery_stats[0] = 2;   // the census ran: this EE can address the battery PMIC
        // dby-battery=2 is the write tier. The owner's instruction of 2026-11-06 was explicit about
        // its boundary: raising the input current limit through the PMIC's charger configuration is
        // allowed, inventing a mechanism is not - so every register, bit, value, order and rollback
        // state above is quoted from this tablet's own kernel tree, and =1 still means this tier writes
        // nothing and maps no request channel. The one separate exception is the PD PHY gate below
        // (dby-pd, owner authorisation of 2026-11-30), which is not part of that tier and does not widen
        // it: the vendor's open sequence, one Get_Source_Cap, the Request that answers the source's
        // capabilities, and the receiver's answer.
        unsigned tier = 0;
        PE_parse_boot_argn("dby-battery", &tier, sizeof tier);
        iclWrite = tier >= 2;
        kprintf("DbyBattery: tier=%u writes=%d\n", tier, iclWrite ? 1 : 0);
        // dby-pd is a second gate rather than a tier, and the difference is deliberate: it is not a
        // wider licence to write this PMIC, it is the owner-authorised exception for the PD PHY
        // (2026-11-30), and it buys the block's open sequence, one Get_Source_Cap and whatever the
        // source answers. It is parsed here, beside the argument it extends, so a reader sees both
        // decisions on one screen; absent or 0 leaves the 0x1700 window exactly as the probe found it,
        // which is what every boot before that round was.
        unsigned pd = 0;
        PE_parse_boot_argn("dby-pd", &pd, sizeof pd);
        pdListen = pd >= 1;
        kprintf("DbyBattery: pd=%u pdphy_watch=%d\n", pd, pdListen ? 1 : 0);
        // The one-shots run on THIS thread, before the timers are armed, and both halves of that are on
        // purpose. pdphyListen() can sleep up to kPdWatchPolls * kPdWatchMs = 3.2 s,
        // pdphyGetSourceCap() adds up to three 500 ms attempts and the sixty-second tail, and the two
        // timers run on the default IOKit work loop, which every other driver shares - the same loop
        // this file was already fixed once for holding (see kPolls). That is also why the tail cannot be
        // moved onto a timer to hide its cost: sixty seconds of polls on a shared loop is the hold this
        // file has already been fixed for once.
        //
        // The caller is the boot path, not a timer, and the difference is the whole cost: startService()
        // is reached from sheng_battery_probe(), which native_legacy_display_late_probe()
        // (package/LegacyDisplayProbe.cpp:940) calls synchronously, and bsd_init.c:1314-1315 calls that
        // function inside bsd_autoconf(). Nothing below yields to the boot: the ~65 s of 3.2 s listen +
        // <= 1.5 s of attempts + 60 s tail therefore lands inside bsd_autoconf(), before the kernel
        // finishes configuring itself, so boot and userland startup both move about 65 s later - not
        // just this service's first published sample. That is the price of the evidence on a boot whose
        // owner asked for both gates (board.toml passes dby-battery=2 and dby-pd=1), and the tallies of
        // this probe land in `watch`, never in a published sample.
        if (pdListen) {
            Sample watch = {};
            pdphyListen(watch);
            pdphyGetSourceCap(watch);
            // After the frame stages, not before them: the row then describes the port this file has
            // just asked, so a port that changed state under the attempt is visible, and the two PD rows
            // above are read against the state they actually left. One row per boot, read-only.
            pdPortStatus(watch);
        }
        timer->setTimeoutMS(kFirstMs);
        // After the first full cycle, so the first publish is still the one that carries the gauge.
        statusTimer->setTimeoutMS(kFirstMs + kStatusMs);
        return true;
    }
};
OSDefineMetaClassAndStructors(DbyBattery, IOPMPowerSource)

// Called by BatteryProbe.cpp once this file's classes are registered. The object stays attached to the
// platform: release() at the end drops the constructor reference and the platform's attachment keeps
// it alive, which is upstream's sheng_battery_start() (ShengBattery.cpp:227-241) unchanged in shape.
extern "C" void dby_battery_start(void) {
    DbyBattery *battery = OSTypeAlloc(DbyBattery);
    if (!battery || !battery->init() || !battery->attach(IOService::getPlatform())) {
        if (battery) battery->release();
        native_battery_stats[0] = -1;
        return;
    }
    native_battery_stats[0] = 1;       // the class is up and attached
    if (!battery->startService()) {
        battery->detach(IOService::getPlatform());
        battery->release();
        return;                        // startService() recorded which step failed
    }
    // A first sample that finds no number at all leaves the service un-published, by design: stage 2
    // says the census ran, and a later sample can still get to 4.
    battery->release();
}
