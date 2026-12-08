# BLE

Linux/LVGL 蓝牙低功耗外设应用。手机作为中心设备连接本机，通过 Nordic UART
Service（NUS）双向传输数据。代码和构建入口都在 `apps/app_ble`。

## 功能

- Start/Stop 启停 BLE 服务与广播，设备名为 `cm0Lite-BLE`。
- 手机写入 RX 特征，应用实时显示收到的数据。
- 手机订阅 TX 通知后，应用可发送文本或十六进制数据；可追加 LF/CRLF。
- 单次输入最多 512 字节，发送按 20 字节通知分片，每片间隔约 20 ms，兼容默认
  ATT MTU。手机收到的是字节流，消息边界需要双方自行约定，例如使用 LF。
- 文本/十六进制显示、累计 TX/RX 字节数、清空记录。文本显示对 NUL、非 ASCII
  字节和控制字符进行转义，保留二进制内容；UTF-8 文本按原始字节传输。
- 保留最近 32 条记录；后台队列最多 64 条，溢出时丢弃最旧记录并显示计数。
  字节统计不受清空记录影响。
- 横屏左右分栏，竖屏上下排列，小窗口可以滚动；旋转保留输入和记录。
- 默认最大化到 Wayland 可用区域，保留系统状态栏。没有遮挡状态栏的真正全屏选项。
- 触摸键盘和外接键盘输入，关闭按钮与 SIGINT/SIGTERM 退出清理。

“Phone subscribed”表示至少有一个手机启用了 TX 通知。仅建立 BLE 连接而未订阅时，
仍可写入 RX，界面显示“Waiting for phone Notify”。BLE 启动后可点击 Send；
未订阅时会提示在手机上为 `6E400003...` 开启 Notify，不提交数据，保留输入内容。
按钮下方的操作提示在横竖屏均可见。停止订阅或断开时，尚未发送的片段会取消。
TX 记录表示通知已提交给 BlueZ，BLE 通知本身没有应用层送达确认。
多台手机同时订阅时，BlueZ 会向所有订阅者分发通知，本应用不提供按手机单独发送。

## 手机联调

1. 在本机打开 BLE 应用，点击 **Start**。
2. 手机上打开 nRF Connect（Android/iOS），扫描并连接 **cm0Lite-BLE**。
   使用 BLE 扫描工具，不是在系统的经典蓝牙配对列表中搜索。
3. 找到以下服务和特征：

| 用途 | UUID | 操作 |
| --- | --- | --- |
| NUS 服务 | `6e400001-b5a3-f393-e0a9-e50e24dcca9e` | 发现服务 |
| RX，手机 → 本机 | `6e400002-b5a3-f393-e0a9-e50e24dcca9e` | Write / Write without response |
| TX，本机 → 手机 | `6e400003-b5a3-f393-e0a9-e50e24dcca9e` | Notify / Read |

4. 开启 TX 的通知。应用显示 **Phone subscribed** 后，输入内容并点击 **Send**。
   请按 UUID `6e400003-b5a3-f393-e0a9-e50e24dcca9e` 查找 Notify；不同手机工具可能
   用手机视角将该特征标为 RX。手机向设备写入数据、完成配对均不等于开启通知。
5. 手机向 RX 写入 `48 65 6C 6C 6F 00 FF`，应用应显示 7 字节 RX 记录。
6. 本机切换 Hex 输入，发送 `00 01 FE FF`，手机应收到完全相同的 4 字节。
7. 发送超过 20 字节的内容，检查手机按顺序收到多个通知。RX 支持单次最多 512
   字节，但手机应按协商后的 MTU 分片，应用不支持 Prepare/Reliable Write。
8. 旋转屏幕、断开手机、重新连接和订阅，确认布局、状态及再次收发正常。

TX 的 Read 返回最近一个发送片段。应用不会自动配对，也未要求加密；这是供附近
手机直接连接的调试数据通道。

## 目标系统

需要支持 LE 外设/广播的蓝牙控制器，以及运行中的系统 D-Bus 和 BlueZ
`bluetoothd`。BlueZ 需提供 `GattManager1` 和 `LEAdvertisingManager1`。
本项目的 Buildroot/BlueZ 5.86 目标可使用这些接口；无需 Python 蓝牙库或
`bluetoothctl` 子进程。

默认使用第一个同时支持 GATT 与广播的控制器，可以指定：

```sh
BLUETOOTH_INTERFACE=hci0 ./build/app_ble -b WAYLAND -m
```

应用通过 libdbus-1 访问系统总线，运行用户须有访问 BlueZ、开启控制器及注册
GATT 服务/广播的权限。应用使用 D-Bus 自动分配的唯一连接名称注册，无需配置
`com.lilygo.BLE` 名称的所有权权限。
适配器被 rfkill 屏蔽时，应先解除屏蔽。Start 会开启控制器电源；Stop 和退出只
移除本应用注册的服务/广播，不关闭共享蓝牙控制器，也不停止 bluetoothd。
服务重启、适配器拔出/关闭或注册超时会显示错误，恢复后点击 Start 重试。
每个启动阶段设有 6 秒响应期限，停止操作可以取消进行中的启动。

如果旧版显示 `AccessDenied ... not allowed to own the service "com.lilygo.BLE"`，
重新编译并安装 1.0.1 或更新版本。1.0.1 已移除多余的名称申请，无需为这个错误
修改设备的系统 D-Bus 策略。更新后关闭旧应用，再重新打开并点击 Start。

## 构建

推荐在 Ubuntu 上使用已有 Buildroot SDK：

```sh
cd apps/app_ble
bash build-ubuntu.sh /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot
```

SDK 需要 `dbus-1`、`wayland-client`、`wayland-cursor` 和 `xkbcommon` 开发文件。
脚本复用现有 LVGL 生成配置和协议文件，不删除共享构建目录。修改 LVGL 配置后
可设置 `FORCE_REBUILD_LV_PORT=1`，使用其他 LVGL 构建目录时设置
`LV_PORT_LINUX_BUILD_DIR`。应用构建目录可用 `APP_BLE_BUILD_DIR` 指定。

已经加载 SDK 并构建 LVGL 时，也可以直接使用：

```sh
cmake -S . -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE=../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake \
  -DLV_PORT_LINUX_BUILD_DIR="$PWD/../../lv_port_linux/build"
cmake --build build --target app_ble
./build/app_ble -b WAYLAND -m
```

窗口化预览：

```sh
./build/app_ble -b WAYLAND -w -W 568 -H 1232
./build/app_ble -b WAYLAND -w -W 1232 -H 568
./build/app_ble -b WAYLAND -w -W 568 -H 1232 -R 90
```

生产环境使用默认模式或 `-m`，由 Wayland 合成器分配扣除状态栏后的可用区域。
应用不会硬编码系统状态栏高度。
安装和打包见 [packaging/ipk/README.md](packaging/ipk/README.md)。

## 无硬件测试

在带 C/C++ 编译器、CMake、`libdbus-1-dev` 和 `dbus-run-session` 的 Linux 主机运行：

```sh
cmake -S tests -B tests/build
cmake --build tests/build
ctest --test-dir tests/build --output-on-failure
```

测试覆盖数据转换与长度边界、真实 D-Bus 消息编解码、GATT 读写权限/偏移/
订阅状态、二进制收发、横竖屏及旋转后的内容保持、触摸键盘与按钮交互。
后台测试在独立临时 D-Bus 上模拟 BlueZ，显式禁止拥有 `com.lilygo.BLE`，确认
应用仍可完成注册和收发；同时验证注册期间的服务查询、512 字节
通知分片、接收队列溢出、注册失败、启动取消和蓝牙服务退出时的清理，不接触
主机真实蓝牙服务。
UI 使用模拟后端，无需显示服务器或蓝牙硬件，会在测试构建目录生成 PPM 预览。
实际无线连接与手机通知收发需按上面的步骤在目标设备上验收。
