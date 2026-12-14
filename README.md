# Xiaomi 12X (psyche) · Linux 6.18.32

面向 ColorOS 17 移植的社区内核源码仓库，基于 [Android Common Kernel](https://android.googlesource.com/kernel/common/+/b1e96f99cc54fce82ed2e4f3ddc909e5e25fa5a3)。小米 12X 设备适配、`v1.0.4-6.18.32` 正式版及 `main` 分支最新开发进展均已合入源码。此仓库为纯净 GPL-2.0 内核源码，不含 KernelSU、SUSFS、厂商固件、系统镜像或签名密钥。

## 最新开发进展（`main` / `v1.0.5-dev`）

- **双向高清通话（Q6Voice & MHI-Sat）**：新增 `mhi_sat.ko`（GLINK ADSP 卫星代理）与 `snd-q6voice.ko`（Q6Voice MVM/CVS/CVP + Voice-MHI 邮箱与 `psyche-audio.dtsi` 语音 DAI），修复 `Q6AFE TX_CODEC_DMA_TX_3` 单声道掩码及 LPASS 硬件投票释放（恢复通话后 ADSP 休眠）。
- **蓝牙与多媒体**：动态接入 PM8150 `LDO16`（`vddasd`）用于 QCA6390 蓝牙 2.4 GHz 天线开关供电；修复 Venus VoIP IDR 周期、v6 竖屏 `scratch1/outsize` 及 DRC `OUTPUT2` 缓冲区重算；补齐 Type-C sink DR 兼容与 SMB5 `input_suspend` / 过压窗口。
- **待机与 `s2idle` 省电（持续攻关中）**：启用双 PCIe（QCA6390 / SDX55M）ASPM/PCI-PM L1.1/L1.2、优化 `ath11k` 空闲 `mon_reap_timer` 退避、实现 Wi-Fi PCIe0 L2 挂起与原厂式 `pcie_0_gdsc` 保留态塌陷、实现 SDX55M D0+M3 与 ADSP `pcie_drv` RPMSG 移交、清理 DISPCC/CAMCC/GCC 冗余启动时钟引用并将 CPU→DDR 互联投票标为 `ACTIVE_ONLY`。注：`main` 当前暂含待机深睡硬件排查用诊断代码，将在正式发版前清理剥离。

## 已发布特性（`v1.0.4-6.18.32`）

- **显示与首屏**：支持 ABL 首屏连续接管（保留活态 DSI0 PHY/PLL、Trion PLL 与 MDP 时钟），启用 SM8250 DPU DSPP 色彩管理链路（色彩模式、色温调节、环境色自适应）。
- **快充与温控**：支持小米 PD 3.0 67W PPS 握手、双 LN8000 电荷泵均衡快充与壳温上报。
- **无线网络**：修复 QCA6390 `ath11k` 空载速率回落（HE radiotap 解析与 Native-WiFi 噪声帧过滤）及多处随机断流问题（OOM 补队列重试、高 MCS、PCIe L0s ASPM、唤醒保活）。
- **震动触感**：修复 `aw8697_haptic` 寄存器偏移、过流保护、启动校准与波形播放。
- **网络共享与安全**：启用 `CONFIG_NETFILTER_XT_TARGET_CT` 热点转发支持及 `CONFIG_BPF_UNPRIV_DEFAULT_OFF=y`。

## 编译

在 Ubuntu 24.04 / 26.04 的 Linux 文件系统中使用 LLVM 18，预留足够的磁盘空间。源码目录需可写，路径请避免空格。

```sh
sudo apt install build-essential clang llvm lld flex bison libssl-dev libelf-dev bc python3 device-tree-compiler dwarves cpio kmod rsync zstd lz4
JOBS=8 ./build-psyche.sh
```

脚本从 `psyche/defconfig` 生成配置，将设备树嵌入内核，再编译 `psyche/external/` 下的九组外部驱动：

* `out/Image` 为 ARM64 内核。
* `out/sm8250-xiaomi-psyche-6.18.dtb` 为处理后的设备树。
* `out/modules/` 包含全部 93 个内核模块。

这些文件不能直接作为 `boot.img` 或 OTA 刷入。实际启动还需要匹配的 ramdisk、模块布局及设备固件。此源码仓库不代表对所有 ROM 的兼容性保证。

## 许可

Linux 内核整体采用 GPL-2.0-only，详见 [COPYING](COPYING) 和 [LICENSES](LICENSES)。各文件保留原作者声明及适用许可。
