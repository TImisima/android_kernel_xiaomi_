# Xiaomi 12X (psyche) · Linux 6.18.32

面向 ColorOS 17 移植的社区内核源码仓库，基于 [Android Common Kernel](https://android.googlesource.com/kernel/common/+/b1e96f99cc54fce82ed2e4f3ddc909e5e25fa5a3)。小米 12X 设备适配与最新 `v1.0.4-6.18.32` 修复均已合入源码。此仓库为纯净 GPL-2.0 内核源码，不含 KernelSU、SUSFS、厂商固件、系统镜像或签名密钥。

## 主要特性与近期更新（`v1.0.4-6.18.32`）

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
* `out/modules/` 包含全部 91 个内核模块。

这些文件不能直接作为 `boot.img` 或 OTA 刷入。实际启动还需要匹配的 ramdisk、模块布局及设备固件。此源码仓库不代表对所有 ROM 的兼容性保证。

## 许可

Linux 内核整体采用 GPL-2.0-only，详见 [COPYING](COPYING) 和 [LICENSES](LICENSES)。各文件保留原作者声明及适用许可。
