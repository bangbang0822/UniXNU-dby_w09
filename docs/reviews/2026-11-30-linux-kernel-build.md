# Kernel build on a Linux host: how far WSL gets, 2026-11-30

Written against HEAD `ff6bf80` on branch `codex/rebuild-macos-2026-11-26` in WSL `Ubuntu-24.04` at
`/root/UniXNU`, with this repository's device tree. One measured question: can the WSL host replace
the macOS runner for kernel iterations. Nothing was built from macOS here, no code, `board.toml` or
baseline was touched, and no image came out: compile validation is available, payload output is not.

## Correction, 2026-12-01

The conclusion below - that the owner signing key is missing and this host can therefore never
produce a payload - is wrong. The paragraphs that state it are kept as written, with a correction
after each; the measurements of the run itself stand.

`trusted-key.bin` is not a private key. It is the RSA-3072 **public** verification anchor
(`VROOTKEY` + the modulus + `0x010001`), its sha256
`753e49dc56b54eeaa8d4bae26160a342de9792a63822d5ba85c5c18b7cc0be4c` is the value
`verification.json` names, and a 395-byte copy was extracted in place from the already-present
`libVerifiedRootProbe.a` at offset 47,523,744 (the offset table is in the desktop note
`dby-w09-本地WSL构建说明.md`). Against that anchor `openssl dgst -sha256 -verify` answered
`Verified OK` for both manifests, and `openssl rsa -pubin -inform DER -noout -text` reads
`Public-Key: (3072 bit)` with exponent 65537. CI carries no key either: it generates a fresh pair every
round with `openssl genrsa` and `openssl rsa -pubout` (`.github/workflows/package.yml:240-241` in this
tree; the desktop note cites `:227-228` against an older revision), and the comment above that step
says the key is "generated in the ignored build tree and never uploaded or committed" (`:226-228`).

With the anchor restored, this host produced payloads that boot on the tablet: `790e1fec…` booted, and
`2a8176b8…` ran the Type-C port probe (`kernel_sha256 a69f8a67…`). The measured cost is 3 min 42 s for
the pure kernel round and 4-6 minutes for `build kernel payload` with the archives warm; the three
environment adaptations and the reason the result is a diagnostic payload rather than a byte-equivalent
CI artifact are in `porting.toml` `packaging`. The withdrawal of the ten-minute claim at the end of
this document is therefore also withdrawn - see the note there.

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

> **Correction, 2026-12-01.** The file is a public anchor, not the owner's private key, and the
> archive was reproduced once that 395-byte anchor was restored from `libVerifiedRootProbe.a`:
> archive 11 built, the chain after it ran, and the payload came out. What this paragraph gets right,
> and is kept, is the failure this run actually hit: with the macOS carried inputs and no anchor,
> archive 11 stops with `FileNotFoundError: .../trusted-key.bin`. Step 5 of `Reproduction` is the
> instruction that encoded the wrong reading and is corrected there.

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

> **Correction, 2026-12-01.** Both bullets are wrong as stated. A flashable payload was produced on
> this host and it booted (`790e1fec…`, then `2a8176b8…` for the Type-C probe). The GPU addon and the
> owner trust bundle are still inputs this host does not build; the owner *private* key is not needed
> and was never the blocker.

The earlier claim in this session that WSL could produce a payload in about ten minutes is
withdrawn. It was not measured, and the archive-11 key is why it cannot be: the blocker is
missing information, not missing CPU time.

> **Correction, 2026-12-01.** The withdrawal is itself withdrawn. The ten-minute figure was
> optimistic, not impossible: the measured pure kernel round is 3 min 42 s and the full
> `build kernel payload` is 4-6 minutes with warm archives. The blocker was not missing information
> of the kind named here - the verification anchor was inside `libVerifiedRootProbe.a` all along -
> and the required environment adaptations are recorded in `porting.toml` `packaging`.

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

> **Correction, 2026-12-01.** Step 5 is wrong and would block the working route. The file is a public
> key, not a private one: recover the 395-byte anchor from the archived `libVerifiedRootProbe.a`,
> write it to `build/verified-root-os/trusted-key.bin` and
> `build/verified-root-systemos/trusted-key.bin`, and archive 11 builds. Do not add an owner private
> key; nothing in this route needs one. Payload and image work are not confined to the macOS runner,
> though a payload built here is a diagnostic artifact, not a byte-equivalent CI image.
