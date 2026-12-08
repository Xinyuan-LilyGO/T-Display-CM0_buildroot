# BLE IPK 打包目录

与 `app_gnss/packaging/ipk` 使用相同的目录结构和 `opkg-build` 打包方式：

```text
app-ble/
├── CONTROL/
│   ├── control
│   ├── postinst
│   └── postrm
└── usr/
    ├── bin/
    │   └── app_ble                 # 编译后放入 ARM 可执行文件
    └── share/
        ├── applications/
        │   └── app-ble.desktop
        └── icons/hicolor/256x256/apps/
            └── app-ble.png
```

包信息、安装/卸载脚本、启动器入口和 PNG 图标已经准备好。
`usr/bin` 用于放置编译产物；源码目录不附带预编译的 ARM 可执行文件。

## 放入可执行文件

在 Ubuntu 完成交叉编译后，进入 `apps/app_ble/packaging/ipk` 执行：

```sh
install -D -m 0755 ../../build/app_ble app-ble/usr/bin/app_ble
chmod 0755 app-ble/CONTROL/postinst app-ble/CONTROL/postrm
```

也可以在本目录执行构建脚本，自动编译并更新打包目录中的可执行文件、启动器入口和图标：

```sh
bash ../../build-ubuntu.sh /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot
```

## 生成 IPK

`CONTROL/control` 默认设置 `Architecture: arm`。确认目标机的
`opkg print-architecture` 接受该值，必要时修改，再在本目录执行：

```sh
mkdir -p dist
fakeroot opkg-build app-ble dist
```

默认生成 `dist/app-ble_1.0.2_arm.ipk`。复制到目标机后安装：

```sh
opkg install /path/to/app-ble_1.0.2_arm.ipk
```

安装后重新打开启动器即可看到 BLE 图标。入口使用
`/usr/bin/app_ble -b WAYLAND -m`，默认最大化到可用屏幕区域并保留系统状态栏；
点击 Start 后广播名称为 `cm0Lite-BLE`。

1.0.2 在手机未订阅通知时允许点击 Send 查看操作提示，并在横竖屏显示订阅指引。
实际发送仍需手机对 `6E400003...` 开启 Notify；未订阅不会提交数据。
1.0.1 修复了申请 `com.lilygo.BLE` 名称被系统 D-Bus 拒绝导致的启动失败。
从旧版本升级时，请先退出正在运行的 BLE 应用，再安装新包并重新打开。

目标 Buildroot 固件应提供 BlueZ、D-Bus、libdbus-1 和 Wayland 运行库。
这些依赖由基础固件提供，与其他应用一致，不假设它们在 opkg 中的包名。
