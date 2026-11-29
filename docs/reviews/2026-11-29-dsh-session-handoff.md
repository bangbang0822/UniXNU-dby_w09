# DSH 会话交接：设备刷写与 UEFI 构建（2026-11-29）

- 交接对象：接手本仓库的 Codex 主 Agent / owner
- 交接来源：DSH 主 Agent 会话（2026-11-29 11:50–13:20 Asia/Shanghai）
- 仓库：`C:\Users\BangBang\Documents\CodexZone`，分支 `codex/rebuild-snapshot-r2-sync`
- 写本文时的仓库 HEAD：`3f459d6`（本文提交后 HEAD 会前进一个提交）
- 设备：Huawei MatePad 11 DBY-W09，fastboot 序列号 `W3VBB22117206180`

## 0. 交接范围

本次会话只做了两件事：**审核并推送 Codex 的构建交接提交**，以及**尝试把新构建装到设备上**。第二件事没有完成：UEFI 启动镜像已成功构建并写入 `boot`，但 ABL 不接受它，设备被恢复为 stock HarmonyOS。本文记录所有已证实的事实、产物哈希、构建环境改动和剩余问题，避免接手方重复试错。

## 1. 状态快照

| 项目 | 状态 |
| --- | --- |
| 仓库工作树 | 干净（本文提交前） |
| Gitee `origin` | `3f459d693ac8fb11983a314881a21cfdd6dfcbdc`（已同步到 `3f459d6`） |
| GitHub `github` | `b8c213a1ee6f441610a2d2fb073bd37759797d46`（落后 2 个提交：`faa8daf`、`3f459d6`） |
| 设备当前系统 | **stock HarmonyOS 正常启动**（刷回 stock boot 后验证） |
| `boot` 分区 | stock `boot.img`（100,663,296 B，sha256 `82371265…92bfd`） |
| `preload` 分区 | 本次 UniXNU `payload.img`（218,103,808 B，sha256 `6b0cc6ca…a3a770ef`），**未恢复 stock** |
| `userdata` | 未触碰 |
| vbmeta | **不确定**：一次 `--disable-verification flash vbmeta` 调用被中断，是否已写入未核实 |

## 2. 本会话完成的事

### 2.1 审核并修正 Codex 的交接提交

对 `faa8daf docs(repo): record build artifact handoff` 做了逐条核对，确认：

- run `46217000438`：`success`，sha `d8c58b3`，`02:41:52Z → 03:23:55Z`（42m03s）。
- 4 个 artifact 的 id、大小、过期时间与文档一致；`46220454601` 确为 `cancelled`。
- `AGENTS.md:32` 确实规定 Data seed 与私钥出 Git；桌面公开包无 `.pem/.key`。
- 文档引用的 18 个提交全部存在；桌面 ZIP sha256 `1a9bffa7…` 与记录一致。

提交 `3f459d6 docs: correct handoff evidence wording` 修正了 3 处措辞并补了 2 条事实：

1. “Every package step passed” → job success，但 `runtime log`、`preserve generated Data seed`、`actions/cache/save` 三步是 skipped。
2. “code-reviewed” → 实际只有本地自检，无独立审核。
3. “future use is covered by b8c213a” → 改为“intended；hosted cache-hit 仍未验证”。
4. 补充：镜像/输入/seed 三个 artifact 在 `2026-11-30T03:23Z` 过期（约 24 小时），桌面包才是持久副本；含 seed 的桌面 ZIP 不得上传。
5. 补充：桌面 ZIP 已包含 seed，仅本地保存。

推送结果：Gitee `d8c58b3 → 3f459d6`，pre-push 491 项检查与 commit subject 检查通过；`git ls-remote origin` 已核对。

### 2.2 设备刷写过程（全部为实测）

工具：`C:\Users\BangBang\Downloads\AndroidPlatformTools\platform-tools\fastboot.exe`（`fastboot version 37.0.3`），`adb.exe` 同目录。

设备变量（`fastboot getvar all`）：

- `product: kona`，`serialno: 99e0d34e`，`variant: SM8 UFS`
- `unlocked: yes`；`fastboot oem device-info` 报 `Device unlocked: true`、`Device critical unlocked: true`、`Verity mode: true`
- `partition-size:boot = 0x6000000`（96 MiB）
- `partition-size:preload = 0x57800000`（1.37 GiB）
- `partition-size:userdata = 0x1AAA000000`

已执行的写入：

1. `fastboot flash preload payload.img`：`Sending` / `Writing` 均 OKAY。
   - 文件：`C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438\images\ipados-17.7.11-21H461\dby_w09\payload\payload.img`
   - 大小 218,103,808 B，sha256 `6b0cc6ca17ffd19150c7a4999b0daad5fe42801f6d08a1068359e081a3a770ef`
2. `fastboot flash boot Mu-dby_w09.img`（自建 UEFI 镜像）：`Sending 'boot' (8208 KB)` / `Writing 'boot'` 均 OKAY。
3. `fastboot reboot`：OKAY，但设备随后**回到 fastboot**，未出现 UniXNU 控制台。
4. 恢复验证：`fastboot flash boot` 刷入 HarmonyOS 固件包中的 stock `boot.img` 后，设备正常启动 HarmonyOS。
   - stock 文件：`C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438\stock-boot\boot.img`
   - 大小 100,663,296 B，sha256 `8237126501863914ee394b8cd8d59cdced189fe914f426f1ceb3e53037092bfd`
   - 结论：**fastboot 刷写链正常，问题在自建 UEFI 镜像或 ABL 的校验/加载策略**。

另外两个失败证据：

- `fastboot boot boot.img`（UniXNU package 的 219 MB 组合镜像）→ `FAILED (remote: 'Failed to load/authenticate boot image: Load Error')`。
  - 该镜像 219,680,768 B，`ANDROID!` v2，ramdisk 段就是 218,103,808 B 的 payload；core 的 `bootimg.py:4` 写明它只用于 `fastboot boot`。
  - `boot` 分区只有 96 MiB，装不下，**绝不能** `fastboot flash boot` 这个文件。
- `fastboot boot Mu-dby_w09.img`（自建 8.4 MB）→ 同样 `Load Error`。这只能说明该 ABL 可能不支持内存启动，不能单独证明镜像无效。

### 2.3 在 WSL 构建 UEFI 启动镜像

用到的源码：`C:\Users\BangBang\Documents\uefi-sheng`，实际 remote 是 `https://github.com/WQSQW/uefi-dby_w09.git`，HEAD `423e222`，与 board 的 UEFI pin 一致。

WSL 环境：Ubuntu-24.04，`/root/uefi-dby_w09`（4.9 GB 完整副本，含 `.git` 与子模块），venv `/root/uefi-venv`。

构建命令（最终成功的一次）：

```sh
source /root/uefi-venv/bin/activate
cd /root/uefi-dby_w09
python3 build_uefi.py -d dby_w09 -r DEBUG -c
```

产物：`/root/uefi-dby_w09/Mu-dby_w09.img`，8,404,992 B，sha256 `019f02d5484ec9b7aa5333c8e59fd4aaf15d622d84d9f8015abba2c76c615586`，已复制到：

`C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438\uefi\Mu-dby_w09.img`

构建过程中修掉的问题（均为环境/上游兼容问题，不是本项目代码）：

1. **rsync 排除 `.git`** 导致 EDK2 `Invalid Git Repository at Common/Mu`。改为完整复制（含 `.git`）。
2. **缺 Mono**：`mu_nasm` NuGet 依赖需要 Mono。安装 `mono-complete` 与 `ca-certificates-mono`。
3. **setup/update 被跳过**：`prepare_uefi_environment` 在 `Build/` 已存在且未带 `-u` 时跳过；用 `-u` 强制 `--setup --update`，依赖变为 `Updated/Verified 3 dependencies`。
4. **`DebugMacroCheck` 插件 TypeError**：新版 edk2-pytool 下 `GetContainingPackage` 返回 None，`DISABLE_DEBUG_MACRO_CHECK=1` 未生效。只在 WSL 副本里给该插件加了 `if package is None: return 0` 保护（未改 Windows 仓库）。
5. **RELEASE 链接失败**：`Sec` 模块 `undefined symbol: BaseDebugLibSerialPortConstructor`（RELEASE 下库实例未链入）。改用上游 CI 使用的 `-r DEBUG`（`build_active_devices.sh` 用 DEBUG）后构建成功。

### 2.4 镜像结构核对（已证实）

对 `Mu-dby_w09.img` 的 header 解析：

- magic `ANDROID!`，`header_version = 2`，`page_size = 4096`，`header_size = 1660`
- `kernel_size = 8,388,800`（`BootShim.bin` 192 B + `SILICIUM_UEFI.fd` 8,388,608 B）
- `ramdisk_size = 5`（`Resources/ramdisk` 占位）
- `dtb_size = 359`，`dtb_addr = 0x1f00000`
- `kernel_addr = 0x8000`，`tags_addr = 0x1e00000`
- FD 头在偏移 40 处有 `_FVH`；`BootShim.bin` 含 arm64 Image magic `ARMd` 与 `image_size = 0x8000c0`

BOOT DTB 内容（`dtc -I dtb -O dts Resources/DTBs/dby_w09.dtb`）：

```
/ {
  model = "Huawei MatePad 11 (DBY)";
  compatible = "huawei,dby", "qcom,kona";
  rootparam { phandle = <0x01>; };
  chosen { bootargs = [00]; };
  __symbols__ { rootparam = "/rootparam"; };
};
```

即 `rootparam` 与 `__symbols__` 存在，满足 config 注释里“dtbo overlay 的 `__fixups__` 指向 rootparam”的前提。

## 3. 当前设备状态（接手前必须核实）

- 设备现在正常启动 **HarmonyOS**（USB 枚举 `VID_12D1&PID_107D`）。
- `boot` = stock HarmonyOS 镜像（已刷回）；`preload` = 本次 UniXNU payload（**未刷回 stock**）。
- `vbmeta` 状态未知：会话末尾一次 `fastboot --disable-verification --disable-verity flash vbmeta vbmeta.img` 命令被中断，是否已经执行无法从主机侧确认。设备仍能启动 stock 系统，说明至少未破坏引导；但若该命令已执行，`vbmeta` 标志可能已被改动。
- 如果 owner 要求恢复完全 stock：需要从 `C:\Users\BangBang\Downloads\DBY_W09_HarmonyOS_2.0_By_MuxMu(1).zip` 提取 `preload.img`（若有）与 `vbmeta.img` 并回刷；本会话只提取了 `boot.img`、`vbmeta.img`、`dtbo.img` 到 `stock-boot` 目录。

## 4. 未解决阻塞：ABL 不接受自建 UEFI 镜像

已知事实：

- 同样的刷写路径，stock `boot.img` 能启动；自建 8.4 MB `Mu-dby_w09.img` 刷入后设备直接回 fastboot，屏幕只有 `FASTBOOT` 字样，无错误行。
- `fastboot boot` 对该 ABL 报 `Load Error`（对 219 MB 与 8.4 MB 都一样），因此该测试不能作为镜像有效性的判据。
- 镜像结构、DTB、FD、shim 头均已核对正常。

待验证的假设（按优先级）：

1. **AVB/verity 校验**：设备 `Verity mode: true`，未签名 boot 可能被 ABL 拒绝。下一步：确认 vbmeta 是否已被 `--disable-verification` 改写；若未写，完整执行
   `fastboot --disable-verification --disable-verity flash vbmeta stock-boot\vbmeta.img`，再刷 `uefi\Mu-dby_w09.img`，重启观察。失败则刷回 stock vbmeta + stock boot。
2. **ABL 只接受 RELEASE 尺寸/布局**：本次为 DEBUG 构建（FD 恰好 8 MiB）。可尝试修复 RELEASE 链接（`Sec` 的 `BaseDebugLibSerialPort`）后再构建，或用 owner 手上历史验证过的 9,142,272 B 镜像对照。
3. **ABL 需要镜像填满 `boot` 分区或带 AVB footer**：stock `boot.img` 恰好 100,663,296 B（整分区）。可在 `Mu-dby_w09.img` 后补零到 96 MiB 再刷，作为对照实验（不改变 header）。
4. **EDL 路径**：`C:\Users\BangBang\Downloads\MatePad11Toolkit_v3.3.4` 与 `dbyw09_harmonyos2` 目录下有疑似 EDL 工具，未验证；EDL 可用于恢复，但解决不了 ABL 校验问题。

建议接手顺序：先确认 vbmeta 状态 → 做假设 1 的实验 → 若仍失败，做假设 3（补零到整分区）→ 再考虑 RELEASE 构建。每一步只改一个变量，失败即恢复 stock。

## 5. 环境与工具清单

| 项 | 路径/说明 |
| --- | --- |
| 仓库 | `C:\Users\BangBang\Documents\CodexZone` |
| Windows git | `C:\Tools\PortableGit\cmd\git.exe`（2.56.1，已写用户 PATH；DSH 宿主进程环境块可能仍旧，命令内需前置 PATH） |
| GitHub CLI | `C:\Program Files\GitHub CLI\gh.exe`（2.106.0，已登录 `bangbang0822`） |
| fastboot/adb | `C:\Users\BangBang\Downloads\AndroidPlatformTools\platform-tools\`（fastboot 37.0.3） |
| UEFI 源码（Windows） | `C:\Users\BangBang\Documents\uefi-sheng` = `WQSQW/uefi-dby_w09@423e222` |
| UEFI 源码（WSL） | `/root/uefi-dby_w09`（完整副本，含 `.git`） |
| UEFI venv | `/root/uefi-venv`（`pip-requirements.txt` 已装） |
| 本地补丁 | `/root/uefi-dby_w09/Mu_Basecore/BaseTools/Plugin/DebugMacroCheck/BuildPlugin/DebugMacroCheckBuildPlugin.py` 的 None 保护 |
| 设备 | fastboot 序列号 `W3VBB22117206180`，`product: kona` |
| 桌面归档 | `C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438` |
| 桌面 ZIP | `C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438-with-data-seed.zip`（680,322,189 B，sha256 `1a9bffa7d1ad2f679b68f0bccb15d365dadcfdf7b522ca3cfb148e41f8332372`） |
| HarmonyOS stock 包 | `C:\Users\BangBang\Downloads\DBY_W09_HarmonyOS_2.0_By_MuxMu(1).zip`（5.47 GB） |

WSL 构建前安装的系统包：`acpica-tools`、`python3-pip`、`python3-venv`、`uuid-dev`、`mono-complete`、`ca-certificates-mono`。

## 6. 产物与哈希（本会话新增/核对）

| 产物 | 大小 | sha256 |
| --- | ---: | --- |
| `uefi\Mu-dby_w09.img` | 8,404,992 | `019f02d5484ec9b7aa5333c8e59fd4aaf15d622d84d9f8015abba2c76c615586` |
| `images\...\payload\payload.img` | 218,103,808 | `6b0cc6ca17ffd19150c7a4999b0daad5fe42801f6d08a1068359e081a3a770ef` |
| `images\...\boot\boot.img`（仅 `fastboot boot`） | 219,680,768 | `fec2cbd51747b26e929dce1e65c1b3771b70378e0ccdd4a09c7b7bd5865c7458` |
| `stock-boot\boot.img` | 100,663,296 | `8237126501863914ee394b8cd8d59cdced189fe914f426f1ceb3e53037092bfd` |
| `stock-boot\vbmeta.img` | 1,048,576 | 未计算 |
| `stock-boot\dtbo.img` | 25,165,824 | 未计算 |
| seed `data.dbr` | 1,073,280 | `3071d9c3f411136ca7788ccb5562f0cb04054da88953d7e6f7732cf54e339317` |

## 7. 仓库与远端

- 本会话改动的文件（已推送 Gitee `3f459d6`）：
  - `docs/reviews/2026-11-29-build-artifact-handoff.md`（Codex 创建，我修正措辞并补 2 条）
  - `porting.toml`（Codex 的 +1 finding，未再改）
- 两个远端：
  - Gitee `origin`：`3f459d6`（已同步）
  - GitHub `github`：`b8c213a`（落后 `faa8daf`、`3f459d6`；需要时推送）
- **凭据提醒**：owner 在本会话聊天中贴出过 Gitee PAT（已用于一次推送）。该令牌应视为已泄露，建议立即撤销并换新；不要把新令牌再贴到聊天，用本地凭据管理器或仓库外的临时文件。

## 8. 复现命令

```powershell
# 设备状态
& 'C:\Users\BangBang\Downloads\AndroidPlatformTools\platform-tools\fastboot.exe' devices
& 'C:\Users\BangBang\Downloads\AndroidPlatformTools\platform-tools\fastboot.exe' getvar all
& 'C:\Users\BangBang\Downloads\AndroidPlatformTools\platform-tools\fastboot.exe' oem device-info

# 当前恢复路径：stock boot
& 'C:\Users\BangBang\Downloads\AndroidPlatformTools\platform-tools\fastboot.exe' flash boot 'C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438\stock-boot\boot.img'
& 'C:\Users\BangBang\Downloads\AndroidPlatformTools\platform-tools\fastboot.exe' reboot

# 自建 UEFI 镜像（当前会被 ABL 拒绝，见第 4 节）
& 'C:\Users\BangBang\Downloads\AndroidPlatformTools\platform-tools\fastboot.exe' flash boot 'C:\Users\BangBang\Desktop\UniXNU-dby_w09-build-handoff-46217000438\uefi\Mu-dby_w09.img'
```

WSL 重建：

```sh
wsl -e bash -lc "source /root/uefi-venv/bin/activate && cd /root/uefi-dby_w09 && python3 build_uefi.py -d dby_w09 -r DEBUG -c"
```

## 9. 禁止事项

- 不要把 219 MB 的 `boot.img` 刷进 96 MiB 的 `boot` 分区；它只用于 `fastboot boot`，且本机 ABL 对该格式报 `Load Error`。
- 不要碰 `userdata`（那是平板自己的 iPadOS 根卷）；不要刷 `userdata.img`。
- 不要在未确认 vbmeta 状态时连续刷多个分区；每次只改一个变量，失败先恢复 stock boot。
- 不要再使用聊天里出现过的 Gitee/GitHub 令牌；令牌不进仓库、不进聊天、不写进文档。
- 不要把“设备仍在 fastboot”解释成构建失败；构建产物已被刷写链验证为可写入，问题在 ABL 加载/校验。
- 不要声称任何东西“已通过”，除非对应 run id 或设备实测能指出来。

## 10. 给 Codex 的下一步建议（按优先级）

1. **确认 vbmeta 状态**：如果 `--disable-verification` 已执行过，先评估是否需要恢复 stock vbmeta；如果没执行，按第 4 节假设 1 做一次受控实验。
2. **假设 1 实验**：disable verification + 刷 `Mu-dby_w09.img`，观察 30–60 秒；失败立即刷回 `stock-boot\boot.img`。
3. **假设 3 实验**：把 `Mu-dby_w09.img` 补零到 100,663,296 B 再刷（header 不变），验证 ABL 是否要求整分区镜像。
4. 若以上都失败，回到 RELEASE 构建或寻找 owner 手上历史 9,142,272 B 的已验证镜像做对照。
5. 设备恢复干净后，再继续构建侧的 shipping/package 验收；不要把设备实验和构建修复混在同一轮。
