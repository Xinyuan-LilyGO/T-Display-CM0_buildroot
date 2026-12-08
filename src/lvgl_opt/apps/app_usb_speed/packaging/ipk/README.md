# USB Speed IPK

在 Ubuntu/Buildroot SDK 中编译后，从应用目录执行：

```sh
sh packaging/ipk/build-package.sh
# 或指定其他构建目录的可执行文件
sh packaging/ipk/build-package.sh /absolute/path/to/app_usb_speed
```

脚本会更新可执行文件、桌面入口和图标，再生成
`dist/app-usb-speed_1.0.7_arm.ipk`。需要主机已安装 `opkg-build`。
目标机使用 `opkg print-architecture` 确认接受 `arm` 架构；如有需要，修改
`app-usb-speed/CONTROL/control` 的 Architecture。

```sh
opkg install app-usb-speed_1.0.7_arm.ipk
```

重启桌面启动器后显示 **USB Speed / USB 读写测速**。
Wayland、xkbcommon、C/C++ 运行库由现有 Buildroot 系统提供，与其他 LVGL 应用一致。
USB 存储由目标系统自动挂载；应用仅扫描已挂载分区，运行用户需对挂载目录有读写权限。
