# DBY-W09 build handoff and artifact register

Date: 2026-11-29  
Device: `dby-w09` / Huawei MatePad 11 / SM8250  
OS profile: `ipados-17.7.11-21H461`  
Branch: `codex/rebuild-snapshot-r2-sync`  
Gitee remote: https://gitee.com/uni-xnu-dby-w09/UniXNU-dby_w09

## Final build evidence

- GitHub package run [46217000438](https://github.com/bangbang0822/UniXNU-dby_w09/actions/runs/46217000438) completed with `success` at commit `d8c58b35375818105522fc9c91a5f87dde6f2132`. The `package` job succeeded; its three post-run steps (`runtime log`, `preserve generated Data seed`, `actions/cache/save`) were skipped because the preserved seed and existing upload path were reused. The run took about 42 minutes.
- The DTB correction is the verified packaging fix: `scripts/check-dby_w09.py` stages the firmware DTB, `board.toml [bootimg] dtb` selects it, and `scripts/package.sh` no longer passes unsupported `release --dtb`. The previous failures are recorded in `docs/reviews/cold-build-failure-log.md` for runs `46174253067` and `46209406773`.
- Local gates at the handoff point: `scripts/check-repository.py` reported 491 checks passed; the board preflight reported 50 memory descriptors, 0 static errors and 0 missing vendor inputs; the core porting checker reported 16 structured areas checked.
- Cache optimization commit `b8c213a` is pushed and its first hosted validation run `46220454601` was cancelled after the successful old build was accepted for development. The optimization is locally checked only (no independent review) and has no hosted cache-hit result yet.

## Artifact register

The source artifact set is GitHub run [46217000438](https://github.com/bangbang0822/UniXNU-dby_w09/actions/runs/46217000438).

| Artifact | GitHub artifact id | Size | Expiry | Desktop handling | Git handling |
| --- | ---: | ---: | --- | --- | --- |
| `images-ipados-17.7.11-21H461` | `15292599571` | 347,497,644 bytes | 2026-11-30 | Downloaded under `images/` | Not committed; generated images are ignored by policy |
| `gpu-addon-ipados-17.7.11-21H461` | `15292704439` | 27,221,948 bytes | 2026-12-06 | Downloaded under `gpu-addon/` | Not committed; binary addon and trust bundle are generated inputs |
| `rebuilt-inputs-ipados-17.7.11-21H461` | `15294095173` | 298,898,585 bytes | 2026-11-30 | Downloaded under `rebuilt-inputs/` | Not committed; generated kernel/prelink and verification inputs are ignored |
| `installation-seed-ipados-17.7.11-21H461` | `15292779259` | 575,875 bytes | 2026-11-30 | Stored separately in the restricted desktop seed directory | Excluded from Git by `AGENTS.md:32` and `.gitignore` |

The public desktop bundle has `ARTIFACT-MANIFEST.sha256`. The separately stored seed has `SEED-MANIFEST.sha256`. The manifests identify files without copying the seed into the repository.

The hosted artifacts expire within about 24 hours (images, rebuilt inputs and seed at `2026-11-30T03:23Z`; the GPU addon at `2026-12-06T03:23Z`), so the local desktop bundle is the durable copy. A local combined archive that also contains the Data seed stays outside Git and must never be uploaded to Gitee, GitHub, chat or shared storage.

## Protected inputs and the explicit exclusion reason

The Data seed is intentionally not committed to Git, even when a user asks for it to be placed in a separate repository directory. `AGENTS.md:32` says that the Data seed and owner private key stay out of Git; `.gitignore` also excludes `*.dbr`, `*.pem` and `*.key`. The seed is the writable Data volume input for one device and may carry device-specific state. A source repository copy would make it part of history, forks and clone caches, and would break the port's recorded separation between reproducible source and private installation input.

The owner private key, Apple restore members, credentials and any token are not in the desktop bundle or the Gitee commit. The Gitee record contains only artifact ids, public run links, sizes, hashes and the reason for exclusion. The local seed directory is separate from the public handoff bundle and is not a Git worktree.

## Problem and solution ledger

The exact first fatal text and run links remain in `docs/reviews/cold-build-failure-log.md`. This table is the consolidated route from the cold tree to the successful package.

| Evidence | Problem | Resolution |
| --- | --- | --- |
| `45796042471` | A fresh tree had no `ShengHidInput` prelinked reference candidate. | Build an intermediate kernel and reuse it as the audited reference candidate. |
| `45822828154` | The pinned core lacked the SystemOS policy signer. | Fetch the fixed signer revision and verify its SHA-256 before the build. |
| `45866226409`, `45871772311` | No preserved Data seed; secondary addon upload errors obscured the primary failure. | Add an explicit first-install path, check the cache before tool installation and preserve a verified seed after later failures. |
| `45881593042` | Anonymous GitHub API access hit HTTP 403 during XNU source preparation. | Pass the workflow read-only GitHub token. |
| `45888888658`, `46095445433` | Apple Clang rejected an optional warning flag under `-Werror`. | Probe the flag with the actual compiler and target before adding it. |
| `46026133847` | VerifiedRoot replay treated absent generated include directories as fatal. | Scope the omission to missing generated directories and let the valid replay continue. |
| `46098728206` | Compile-record replay dropped the `-Xclang` token while retaining its operand. | Preserve non-warning `-Xclang` pairs. |
| `46108523541` | The record gate did not recognize `QcomXnuUsbDebug` in the pinned catalog. | Align the checker with the board core catalog before allocating another runner. |
| `46110169385` | Bootstrap link left board/shared providers undefined. | Compare the archive list with actual component outputs; do not add weak stubs for real providers. |
| `46120602739`, `46125000544` | Qcom USB archive symbols were still absent from the final link after defconfig edits. | Trace the assembled tree, generated config and final `LD_KERNEL_ARCHIVES` instead of changing only defconfigs. |
| `46120599004`, `46129449828` | `ShengAudioReach` and `ShengCs35l43` were unknown to the public-main catalog. | Checkout the exact board core catalog in the record gate. |
| `46131111303`, `46143394163` | Bootstrap archive recipes completed but the shipping kernel link was not run or still lacked providers. | Add the shipping `defconfig`, `tree` and `build kernel` after candidates and archives exist; separate bootstrap and shipping provider rules. |
| `46153746882`, `46154194890` | A reusable record workflow referenced the right pin but checked out public `main` internally. | Replace it with an explicit checkout of the board core and direct checker invocation. |
| `46156006362`, `46156104185` | The new branch had no seed cache; a first bootstrap gate was also self-blocking and too narrow. | Use `init_data=true` only for first install, then move the full owner-chain gate before provider switches. |
| `46156668323` | Camera archive import checks rejected five symbols supplied by sibling archives. | Defer sibling-archive imports in the bootstrap check and keep the shipping link as proof. |
| `46161581196` | The cold Legacy display stub lacked `native_legacy_visible_sum` and five RPMh helpers. | Add the two weak counters and compile real `QcomRpmh.c` with the kernel record for the first pass. |
| `46167693966` | Cold Legacy/GOP/DPU symbols remained undefined in the second bootstrap link. | Extend the existing cold first-pass stub only for the documented cold providers; preserve audited shipping archives. |
| `46174253067` | Boot image assembly had no firmware DTB: `device tree (--dtb) not found: None`. | Stage the firmware DTB in preflight and declare `[bootimg] dtb` in the board. |
| `46209406773` | Passing `--dtb` directly to `unixnu release` failed with `unrecognized arguments`. | Remove the unsupported release option and use the core-supported board `[bootimg] dtb` route. |
| `46217000438` | The corrected package path needed final hosted verification. | Full package passed, including payload, firmware and boot image assembly. |
| `46220454601` | The first cache optimization run duplicated work after the old successful artifact set was accepted. | Cancelled after the old run was verified; future reuse is intended to be covered by the keyed, hash-validated cache workflow in `b8c213a`, whose hosted cache-hit validation is still pending. |

## Change register

The complete change history is preserved in Git. The relevant sequence is:

```text
7cfd4f1 fix(ci): probe Clang warning support in board archives
86cf02a fix(ci): preserve Xclang pairs in accelerator replay
e9a41fc fix(build): keep Qcom USB archive aligned in bootstrap
ff98ad9 fix(build): include Qcom USB archive in final link
342ea87 fix(build): trace final kernel archive list
0727607 fix(build): link shipping kernel after archive build
cd2d818 fix(build): gate provider hooks during bootstrap
4d1f4b4 fix(ci): pin porting record to matching core catalog
3d220f7 fix(ci): check porting record with pinned board core catalog
548b003 fix(build): gate full owner chain during bootstrap
5e1354f fix(build): defer sibling archive imports in camera gate
0bb91d7 fix(build): cover cold first-pass archive symbols
ed21014 fix(display): cover cold archive providers
921be92 fix(packaging): pass firmware dtb to bootimg        # superseded route
eda5cd9 fix(packaging): stage firmware dtb for release      # verified route
d8c58b3 docs(diagnostics): record firmware preflight checks
b8c213a build(ci): cache validated bootstrap artifacts
```

The charging/PD work remains documentation-only. `docs/charging-recommendation-2026-11-28.md` records the safe order: establish the 5 V baseline and read-only Type-C/PD telemetry before any control write; no private-protocol or 27 W claim was implemented.

## Reproduction and acceptance commands

```sh
python3 scripts/check-repository.py
python3 scripts/check-regression.py                 # requires a built payload in out/
python3 <core>/scripts/porting-record.py check --device . --base <base-revision>
gh run view 46217000438 --repo bangbang0822/UniXNU-dby_w09 --json status,conclusion,jobs
```

The accepted build's source is commit `d8c58b3`; the CI cache change is `b8c213a`. The old successful images and inputs are the development handoff for this exact source/core/UEFI/Data seed combination.
