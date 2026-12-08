# Meshtastic IPK

在 Ubuntu/Buildroot SDK 环境编译并准备打包目录：

```sh
cd apps/app_meshtastic
bash build-ubuntu.sh /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot
cd packaging/ipk
mkdir -p dist
fakeroot opkg-build app-meshtastic dist
```

生成 `dist/app-meshtastic_0.1.0_arm.ipk`。目标机安装：

```sh
opkg install /path/to/app-meshtastic_0.1.0_arm.ipk
```

重新打开启动器，点击 Meshtastic。入口默认最大化到保留系统状态栏的区域。
源码树附带控制文件、启动入口、图标和约 89 KiB 的 Z2 全球概览底图；构建脚本通过 CMake 将底图安装到
`app-meshtastic/usr/share/meshtastic/basemap`，首次打开地图不需要网络。ARM 二进制由构建脚本安装到
`app-meshtastic/usr/bin/app_meshtastic`，未附带未经目标 SDK 构建的预编译包。

沿用本工程其他应用的 `Architecture: arm`。目标固件需提供 Wayland、xkbcommon、
C++ 标准库以及运行中的 meshtasticd TCP API。地图页的 Wi-Fi 下载功能还需要
目标固件提供 `curl` 或 `wget`；没有它们时仍可手动放置离线地图瓦片。应用不直接访问 SPI/GPIO。
卸载不修改 meshtasticd 的节点身份和频道配置。
