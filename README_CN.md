<h1 align="center">T-Display-CM0 Buildroot</h1>

<p align="center">
  <img src="image/product_cm0.jpg" alt="LILYGO T-Display-CM0" width="600">
</p>

<p align="center">
  基于 Raspberry Pi CM0 / CM0 Lite 的 Buildroot Linux 系统、LVGL 桌面和应用集合
</p>

[![Hardware](https://img.shields.io/badge/hardware-T--Display--CM0-blue)](https://github.com/Xinyuan-LilyGO/T-Display-CM0)
[![Build system](https://img.shields.io/badge/buildroot-external%20tree-orange)](src/buildroot_opt/br_external_rpi)

<p align="center">
  <strong>简体中文</strong> | <a href="README.md">English</a>
</p>

## 项目简介

[T-Display-CM0_buildroot](https://github.com/Xinyuan-LilyGO/T-Display-CM0_buildroot) 是 [T-Display-CM0](https://github.com/Xinyuan-LilyGO/T-Display-CM0) 的 Buildroot 版本。硬件属于同一产品族，当前仓库主要面向更新后的板卡版本。

项目重点如下

- 使用 Buildroot external tree 编译 CM0-Lite Linux 系统镜像
- 使用 Weston/Wayland 运行 LVGL launcher 和状态栏
- 提供触摸、显示、音频、摄像头、网络、蓝牙、LoRa、电池、RTC 等系统服务
- 提供一组面向开发板的 LVGL 应用和预构建 IPK 软件包
- 支持从源码编译系统、单独编译应用并部署到目标板

本文主要介绍项目编译、镜像部署和应用编译。硬件接口请以当前仓库的原理图和板级配置为准。

## 硬件与功能概览

下表用于说明项目适配的主要硬件。扩展模块需要实际安装，对应功能是否可用取决于板卡版本、设备树配置和系统镜像。

| 功能 | 芯片 / 接口 | 说明 |
| --- | --- | --- |
| AMOLED 显示 | RM69A10，MIPI DSI | 568 × 1232 分辨率，运行 LVGL 桌面 |
| 电容触摸 | Goodix GT9895，I2C | 多点触摸输入 |
| 摄像头 | CSI-2，IMX219 | 通过 Camera 应用预览和拍照 |
| 音频 | ES8388 / ES8389，I2S | 耳机和扩展板扬声器播放，支持录音 |
| LoRa | LR2021，SPI | LoRa 数据发送和接收 |
| 电池 | BQ25890 / BQ25896、BQ27220 | 充电、放电和电池状态监测 |
| IMU | QMI8658C，I2C | 加速度、角速度和温度数据 |
| 键盘 | TCA8418 | 外接矩阵键盘输入 |
| 温湿度 | AHT20，I2C | 外接温湿度模块数据 |
| GNSS | 外接 GNSS 模块 | 定位、经纬度和 UTC 时间 |
| 蜂窝通信 | LTE-M / NB-IoT 外接模块 | SIM 卡和 modem 信息 |
| 网络 | Wi-Fi、Bluetooth、Ethernet、USB | 网络连接、蓝牙和有线网络测试 |

## 目录结构

```text
.
├── datasheet/                         # CM0 / CM0-KIT 规格资料
├── deploy/
│   ├── app-bundle/                    # 预构建 ARM IPK 应用包
│   ├── sdcard.7z                      # 预构建 TF 卡镜像压缩包
│   └── T-Display-CM0_Buildroot...pdf  # 使用说明书
├── image/product_cm0.jpg              # README 图片
├── patches/                           # LVGL / Wayland 的 CM0 适配补丁
├── schematic/                         # T-Display-CM0 原理图
└── src/
    ├── buildroot_opt/
    │   ├── buildroot                  # Buildroot 子模块
    │   └── br_external_rpi             # Buildroot external tree
    └── lvgl_opt/
        ├── apps                       # 各个 LVGL 应用源码
        ├── lv_port_linux              # lv_port_linux 子模块
        └── lvgl_componnets             # launcher、status bar、touch gesture
```

## 编译环境

推荐使用 Ubuntu 或 Debian Linux 主机。安装常用依赖

```sh
sudo apt update
sudo apt install build-essential bc bison flex cpio file rsync unzip wget git \
  libncurses-dev python3 ninja-build cmake pkg-config fakeroot
```

如果要编译 LVGL 应用，还需要 Buildroot 生成的 ARM 交叉编译 SDK。SDK 解压后应包含 `environment-setup` 文件。

## 获取源码和子模块

```sh
git clone --recurse-submodules https://github.com/Xinyuan-LilyGO/T-Display-CM0_buildroot.git
cd T-Display-CM0_buildroot
git submodule update --init --recursive
```

仓库包含两个直接相关的子模块

- `src/buildroot_opt/buildroot`
- `src/lvgl_opt/lv_port_linux`

`lv_port_linux` 还包含 `lvgl` 子模块。使用 `--recurse-submodules` 可以一次初始化完整依赖。

### 应用 LVGL 适配补丁

编译 LVGL launcher 或 LVGL 应用前，先应用仓库中的 CM0 适配补丁。补丁只需在干净的子模块上应用一次

```sh
git -C src/lvgl_opt/lv_port_linux apply \
  ../../../patches/lv_port_linux/0001-t-display-cm0.patch
git -C src/lvgl_opt/lv_port_linux/lvgl apply \
  ../../../../patches/lvgl/0001-cm0-wayland.patch
```

## 编译 Buildroot 系统

### 配置和编译

```sh
cd src/buildroot_opt/buildroot

BR_OUT="$PWD/../br_build_out"
BR_EXT="$PWD/../br_external_rpi"

make O="$BR_OUT" BR2_EXTERNAL="$BR_EXT" raspberrypi_cm0_defconfig
make O="$BR_OUT" BR2_EXTERNAL="$BR_EXT" -j"$(nproc)"
```

配置文件为

```text
src/buildroot_opt/br_external_rpi/configs/raspberrypi_cm0_defconfig
```

板级配置和 rootfs overlay 位于

```text
src/buildroot_opt/br_external_rpi/board/t_display_cm0/
```

### 构建结果

编译完成后，镜像和启动文件位于 `src/buildroot_opt/br_build_out/images/`

```text
sdcard.img       # 完整 TF 卡镜像
rootfs.ext4      # rootfs 分区镜像
zImage           # Linux 内核镜像
bcm2710-rpi-cm0.dtb
```

`post_build.sh` 会安装板级预编译内核模块和固件。`post_image.sh` 会将 boot 文件、rootfs 和 Raspberry Pi 固件组合成 `sdcard.img`。

### 生成应用交叉编译 SDK

```sh
make O="$BR_OUT" BR2_EXTERNAL="$BR_EXT" sdk
```

使用生成的 SDK 压缩包时，先解压，再加载其中的 `environment-setup`。

## 部署系统镜像

### 使用预构建镜像

仓库提供 `deploy/sdcard.7z`。在 Windows 上使用 7-Zip 解压得到 `sdcard.img`，再使用 [Rufus](https://rufus.ie/downloads/) 将镜像写入 TF 卡。

> [!WARNING]
> 刷写镜像会清除目标 TF 卡上的全部数据。请确认 Rufus 选择的是 TF 卡。

刷写完成后不要立即拔卡，将 `deploy/app-bundle/` 整个目录复制到 TF 卡 boot 分区根目录，确保设备启动后可以访问

```text
/mnt/bootfat/app-bundle/
```

将 TF 卡插入开发板，通过任意一个 Type-C 接口提供 5 V 电源，短按开关键开机。

### 串口登录和安装应用

当前 defconfig 中的默认 root 密码为 `123456`。通过串口登录后安装应用包

```sh
cd /mnt/bootfat/app-bundle
opkg install app-*.ipk
sync
reboot
```

安装完成并重启后，应用的 `.desktop` 入口会被 launcher 发现。首次登录后请立即修改默认密码。

### 更新单个应用

将新的 IPK 文件复制到 `/mnt/bootfat/app-bundle/`，然后在目标板执行

```sh
cd /mnt/bootfat/app-bundle
opkg remove app-xxx
opkg install app-xxx_1.0.newX_arm.ipk
sync
```

新增应用可以直接执行 `opkg install app-xxx_1.0.x_arm.ipk`。

## 编译单个应用

### 先编译共享 LVGL Linux port

完成子模块初始化和补丁应用后，加载 Buildroot SDK，再编译共享 LVGL port

```sh
source /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot/environment-setup

cd src/lvgl_opt/lv_port_linux
cmake -S . -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/buildroot_cross_compile_setup.cmake
cmake --build build
```

### 使用 CMake 编译应用

各个应用在自己的目录中使用 CMake 编译。下面以 `app_battery` 为例

```sh
cd src/lvgl_opt/apps/app_battery
source /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot/environment-setup

cmake -S . -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE=../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake \
  -DLV_PORT_LINUX_BUILD_DIR=../../lv_port_linux/build
cmake --build build
```

将 `app_battery` 替换为目标应用目录即可。其他应用使用同样的 CMake 流程。每个应用目录的 README 还包含自身的依赖、运行参数和测试命令。

### 运行和安装应用

交叉编译得到的 ARM 程序应在 CM0 目标板运行。开发调试时可以在目标板的 Wayland 会话中运行，例如

```sh
app_battery -b WAYLAND
```

推荐将应用打包成 IPK，再复制到目标板安装。应用的打包目录和说明位于各自的 `packaging/ipk/`。安装完成后，`.desktop` 文件和图标会放入系统目录，launcher 重启后即可显示入口。

## 常见构建问题

### 子模块目录为空

重新初始化全部子模块

```sh
git submodule update --init --recursive
```

### LVGL 应用找不到 toolchain 文件

确认已经应用 `patches/lv_port_linux/0001-t-display-cm0.patch`，该补丁提供 `cmake/buildroot_cross_compile_setup.cmake`。

### 找不到 Wayland 或 LVGL 头文件

确认已经加载 SDK 的 `environment-setup`，并且先编译过 `src/lvgl_opt/lv_port_linux/build`。同时检查 SDK 是否包含 Wayland、`wayland-cursor` 和 `xkbcommon` 开发文件。

### 内核模块加载失败

镜像中的预编译模块必须与当前镜像的 Linux 内核版本和配置匹配。更换内核或系统镜像后出现 `Invalid module format` 时，应重新构建匹配的模块。

### LoRa 收发失败

LoRa 测试至少需要两块设备、正确的天线和匹配的地区/频率配置。`app_lora_radio` 与 `meshtasticd` 使用同一组 SPI/GPIO 资源，运行时应通过系统的 `radio-manager` 管理射频会话。

## 资料与链接

- [硬件参考项目 T-Display-CM0](https://github.com/Xinyuan-LilyGO/T-Display-CM0)
- [Buildroot 外部树](src/buildroot_opt/br_external_rpi)
- [Buildroot 配置](src/buildroot_opt/br_external_rpi/configs/raspberrypi_cm0_defconfig)
- [lv_port_linux 子模块](src/lvgl_opt/lv_port_linux)
- [CM0 适配补丁](patches)
- [T-Display-CM0 Buildroot 使用说明书](<./deploy/T-Display-CM0_Buildroot(SKU：K280)使用说明书_V2.4.pdf>)
- [CM0 / CM0-KIT 中文规格书](<./datasheet/CM0+cm0-KIT中文规格书.pdf>)
- [T-Display-CM0 原理图](<./schematic/T-DIsplay-CM0-V0.3-20260818.pdf>)
- [预构建应用包](deploy/app-bundle)

## 许可说明

当前仓库根目录没有统一的 `LICENSE` 文件。Buildroot、LVGL、RadioLib、Meshtastic、Linux 内核模块以及其他第三方组件分别遵循其上游许可证和源码中的许可声明。使用或再分发前，请同时检查对应目录中的许可证文件和版权说明。
