# Xiaomi 12X (psyche) · Linux 6.18.32

面向 ColorOS 17 移植的社区内核源码快照，基于 [Android Common Kernel](https://android.googlesource.com/kernel/common/+/b1e96f99cc54fce82ed2e4f3ddc909e5e25fa5a3)。设备适配已经合入源码。此版本不含 KernelSU、SUSFS、厂商固件、系统镜像或签名密钥。

## 编译

在 Ubuntu 24.04 的 Linux 文件系统中使用 LLVM 18，预留足够的磁盘空间。源码目录需可写，路径请避免空格。

```sh
sudo apt install build-essential clang llvm lld flex bison libssl-dev libelf-dev bc python3 device-tree-compiler dwarves cpio kmod rsync zstd lz4
JOBS=8 ./build-psyche.sh
```

脚本从 `psyche/defconfig` 生成配置，将设备树嵌入内核，再编译 `psyche/external/` 下的九组外部驱动。配置中启用了 `CONFIG_NETFILTER_XT_TARGET_CT`。

* `out/Image` 为 ARM64 内核。
* `out/sm8250-xiaomi-psyche-6.18.dtb` 为处理后的设备树。
* `out/modules/` 包含内核模块。

这些文件不能直接作为 boot.img 或 OTA 刷入。实际启动还需要匹配的 ramdisk、模块布局及设备固件。此源码快照不代表对所有 ROM 的兼容性保证。

## 许可

Linux 内核整体采用 GPL-2.0-only，详见 [COPYING](COPYING) 和 [LICENSES](LICENSES)。各文件保留原作者声明及适用许可。
