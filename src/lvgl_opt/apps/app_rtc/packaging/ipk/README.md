# RTC IPK 打包目录

目录结构与 `app_gnss/packaging/ipk` 一致：

```text
app-rtc/
├── CONTROL/
│   ├── control
│   ├── postinst
│   └── postrm
└── usr/
    ├── bin/                     # 放入交叉编译后的 app_rtc
    └── share/
        ├── applications/app-rtc.desktop
        └── icons/hicolor/256x256/apps/app-rtc.png
```

已提供包信息、安装/卸载脚本、桌面入口和 256×256 PNG 图标。
`usr/bin` 预留为空，交叉编译后再放入目标板可执行文件。

在 Ubuntu 上完成交叉编译后，从 `apps/app_rtc` 进入本目录：

```sh
cd packaging/ipk
install -Dm0755 ../../build/app_rtc app-rtc/usr/bin/app_rtc
chmod 0755 app-rtc/CONTROL/postinst app-rtc/CONTROL/postrm
```

`app-rtc/CONTROL/control` 中的 `Architecture` 默认为 `arm`。
打包前根据目标设备 `opkg print-architecture` 的输出调整它。

使用主机已安装的 `opkg-build` 生成 IPK：

```sh
mkdir -p dist
fakeroot opkg-build app-rtc dist
```

将生成的 IPK 复制到目标板后安装：

```sh
opkg install app-rtc_1.0.0_arm.ipk
```

如果修改过版本或架构，使用实际生成的文件名。
桌面入口使用 `app_rtc -b WAYLAND -m`，最大化到可用区域并保留系统状态栏。
安装脚本更新桌面及图标缓存；重启 LVGL launcher 后刷新应用列表。
