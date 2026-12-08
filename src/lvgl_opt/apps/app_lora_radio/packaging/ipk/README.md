# LoRa Radio IPK

沿用 `app_lora`、`app_ble`、`app_meshtastic` 的打包目录结构。
源码中附带 `CONTROL`、桌面入口、图标和 RadioLib 许可证；
`build-ubuntu.sh` 编译成功后，会自动将 ARM 程序及这些资源安装到 `app-lora-radio/usr/`。

在 Ubuntu / Buildroot 开发机上，从项目根目录执行：

```sh
cd apps/app_lora_radio
bash build-ubuntu.sh /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot
cd packaging/ipk
mkdir -p dist
fakeroot opkg-build app-lora-radio dist
```

编译后的目录：

```text
app-lora-radio/
├── CONTROL/
│   ├── control
│   ├── postinst
│   └── postrm
└── usr/
    ├── bin/app_lora_radio
    └── share/
        ├── applications/app-lora-radio.desktop
        ├── icons/hicolor/256x256/apps/app-lora-radio.png
        └── licenses/app-lora-radio/RadioLib.txt
```

程序由目标 SDK 编译后生成，源码目录不附带预编译程序。
需要 `fakeroot` 和 `opkg-build`。包生成在 `dist/app-lora-radio_1.0.0_arm.ipk`，默认架构为 `arm`。
如目标设备使用其他架构名，请按 `opkg print-architecture` 的结果修改
`app-lora-radio/CONTROL/control`。

已经手动编译了程序时，也可以在 `packaging/ipk` 下执行便捷脚本，复制程序和资源后直接打包：

```sh
bash build-package.sh ../../build/app_lora_radio
```

目标机先按项目根目录 `radio_manager/README.md` 单独部署 `radio-manager`、`radio-start`、
systemd 服务及互斥配置，再安装应用。它们不包含在此 IPK 中。

安装到目标机：

```sh
opkg install /path/to/app-lora-radio_1.0.0_arm.ipk
```

应用包的桌面入口通过 `/usr/bin/radio-start -- /usr/bin/app_lora_radio -b WAYLAND -m` 启动，
重新打包或安装也会保留这个受管理的入口，避免绕过 `meshtasticd` 互斥保护。
缺少 `radio-start` 时，遵循 `TryExec` 的启动器可能隐藏图标；管理服务不可用时应用启动会失败。
安装后重新打开启动器即可刷新 `LoRa Radio`。该包与原有 `app-lora` 可以同时安装；
两个应用不能同时占用同一无线模块。
