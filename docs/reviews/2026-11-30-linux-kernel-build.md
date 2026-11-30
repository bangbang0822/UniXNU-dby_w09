# Kernel build on a Linux host: how far WSL gets, 2026-11-30

Written against HEAD `ff6bf80` on branch `codex/rebuild-macos-2026-11-26` in WSL `Ubuntu-24.04` at
`/root/UniXNU`, with this repository's device tree. One measured question: can the WSL host replace
the macOS runner for kernel iterations. Nothing was built from macOS here, no code, `board.toml` or
baseline was touched, and no image came out: compile validation is available, payload output is not.

## What was run

Host: WSL `Ubuntu-24.04`, checkout `/root/UniXNU` at `ff6bf80` (branch
`codex/rebuild-macos-2026-11-26`). Toolchain `/opt/unixnu-linux`, 181 MB, carrying `clang-24`, `ld`,
`migcom`, `iig`, `lzfse` and an `xcrun` shim, i.e. the Linux side of what the archive recipes call.
XNU source `out/feeds/xnu-b7545ced`, 101 MB, 1660 `.c` files, XNU HEAD `d8b8029`.

```
cd /root/UniXNU
./unixnu build kernel -j 8 -D <device tree under the /mnt/c mount>
```

`<device tree under the /mnt/c mount>` is this repository's checkout as WSL sees it: the run read
it directly and left its build products in the checkout, not in the device repository.

## How far it got

1. **The whole patch chain applied.** All 67 patches landed, including the two `qcom-usb-debug`
   patches, `sheng-platform-power`, `zzz-boot-progress` and the audio and torch mount points. No
   patch rejected, no fuzz-and-continue.
2. **Apple inputs verified.** The run printed
   `Restored 0 omitted public headers from Apple; blob hashes verified`.
3. **The bootstrap pass linked.** `tree/build/xnu/ios-obj/` received compile records and
   `find -name '*.o.json' | wc -l` returned **887**.
4. **Archive 01 through 10 built.** Every earlier archive completed without intervention.

The 2026-11-14 record in `porting.toml` `limits` says the final link stops on one undefined symbol,
`_native_aks_device_id`. **That symbol did not block this run** — the bootstrap pass got past the
point where the 2026-11-14 attempt reported it, under this toolchain and this patch series.

## What stopped it and why

The build stopped at archive 11, `build-verified-root-probe.py`:

```
FileNotFoundError: tree/build/verified-root-os/verification.json
```

`verification.json` is a macOS-produced intermediate. It was carried over from a macOS artifact
tree, together with the other carried inputs the record already names:
`verified-root-os-xnu-bundle/libVerifiedRootProbe.a` (73 MB),
`verified-root-systemos/verification.json`, `xnu-prelink/*.macho` and `*.json`, and
`display-analysis/mobile-graphics-legacy-abi.json`.

With all of them in place the run still stopped at the same archive, now one input short:

```
FileNotFoundError: tree/build/verified-root-os/trusted-key.bin
```

`verification.json` names that file by hash:
`trusted_key_sha256: 753e49dc56b54eeaa8d4bae26160a342de9792a63822d5ba85c5c18b7cc0be4c`. A full
filesystem `find` across the WSL checkout, the mounted device tree and the macOS artifact tree
returned neither `trusted-key.bin` nor any `*owner*key*` file. The key is the owner signing key:
the repository forbids it in Git, and it is not part of any build artifact either, so copying more
macOS output cannot supply it. The archive cannot be reproduced without it, and the chain after
archive 11 — including the payload — follows the archive plan.

## What this does and does not buy

Buys, measured:

- The patch series, the XNU bootstrap and archives 01-10 run on the WSL host in tens of seconds to a
  few minutes. A C or C++ change that does not touch the signing chain can be compiled and carried
  through the first ten archives before it ever reaches the macOS runner.
- The `_native_aks_device_id` wall in the 2026-11-14 record does not stand in the way of that
  check, at least on this toolchain and this XNU revision.

Does not buy:

- **No flashable payload.** Archive 11 needs the owner private key, which exists only with the
  owner and never in an artifact. GPU addon and owner trust bundle are in the same class: the
  `porting.toml` `limits` already call the GPU addon the one image input a Linux host cannot
  produce.
- **No image at all, therefore no boot.** Compile validation is all this host proves, nothing of the tablet.

The earlier claim in this session that WSL could produce a payload in about ten minutes is
withdrawn. It was not measured, and the archive-11 key is why it cannot be: the blocker is
missing information, not missing CPU time.

## Reproduction

1. In WSL `Ubuntu-24.04`, at `/root/UniXNU` on `ff6bf80`, confirm the toolchain prefix
   `/opt/unixnu-linux` and the XNU source `out/feeds/xnu-b7545ced` at `d8b8029`.
2. Run `./unixnu build kernel -j 8 -D <device tree under the /mnt/c mount>`.
3. Expect 67 applied patches, `Restored 0 omitted public headers from Apple; blob hashes verified`,
   887 `*.o.json` under `tree/build/xnu/ios-obj/`, and archives 01-10 built.
4. Expect the stop at `build-verified-root-probe.py` with one of the two `FileNotFoundError` lines
   above, depending on whether the macOS carried inputs have been copied in.
5. Do not try to work around the `trusted-key.bin` stop by editing the probe or the archive plan.
   The file is a private key; a build that produces it has been handed the key, not solved the
   problem. Payload and image work stay on the macOS runner.
