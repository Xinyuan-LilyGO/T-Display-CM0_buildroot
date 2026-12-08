# LoRa Radio

基于官方 **RadioLib 8.0.0** 的独立 LR2021 应用，可执行文件为 `app_lora_radio`。
界面完整沿用 `app_lora`：配色、字体、参数下拉框、状态、收发按钮、统计信息及横竖屏布局均保持一致，
仅应用标题改为 `LoRa Radio`。原有 `app_lora` 文件不需要修改。

## 功能

- 频率：433 / 868 / 915 / 923 / 2450 MHz；带宽：62.5 / 125 / 250 / 500 kHz。
- SF5–SF12，编码率 4/5–4/8；默认 915 MHz、500 kHz、SF7、4/7、2 dBm。
- 同步字 `0x12`，8 符号前导码，显式包头，CRC 开启，IQ 不反转，3.0 V TCXO。
- `Send` 立即发送第一包 `qwe789#序号`，每包完成后等待 **1 秒**再发送下一包，再次点击取消。
  间隔不包含数据包的空中时间；等待期间芯片待机，界面仍可操作，也可取消或切换接收。
  `Receive` 持续接收，再次点击取消。
- 点击另一个收发按钮会先结束当前操作。收发时禁用参数修改。
- 显示 TX/RX 计数、最近数据、RSSI、SNR 和错误码。坏包不计入 RX，接收继续；
  硬件错误会关闭设备并禁用收发，修复后点击 `Apply profile` 可重试。
- 无线操作使用 RadioLib 的非阻塞收发接口及 **DIO11 → GPIO25 上升沿中断**。
  主循环通过 Linux GPIO 事件等待收发完成，收到中断后立即处理；发送按上述间隔继续，接收立即重新监听。
  数据包正在收发时，即使没有 GPIO 事件，也每 100 ms 通过 SPI 检查一次芯片状态，
  防止芯片已完成收发但主控未收到通知时永久漏读接收包或拖到发送超时。
  未收发及包间等待时不轮询 SPI。250 ms 定时器保持原有界面刷新节奏。
  初始化、配置、SPI 操作仍同步执行；BUSY 等待和无中断时的发送超时保护均保留。

## 硬件

沿用当前 `app_lora` 的板级配置：

| 信号 | 设备 / 设置 |
| --- | --- |
| SPI | `/dev/spidev0.0`，mode 0，8 bit，1 MHz，内核控制 NSS |
| RESET | `/dev/gpiochip0`，line 7 |
| BUSY | `/dev/gpiochip0`，line 24 |
| 电源使能 | `/dev/gpiochip1`，line 13，高电平有效 |
| Radio IRQ | LR2021 DIO11 → `/dev/gpiochip0`，line 25（BCM GPIO25），上升沿 |
| 射频开关 | DIO7：HF TX；DIO6：HF RX；sub-GHz/standby 均为低 |

Linux HAL 支持 GPIO v2，以及旧版头文件下的 GPIO v1；检查 SPI/GPIO 错误，
初始化失败和退出时注销中断并释放设备。不能与 `app_lora` 或其他占用这些 GPIO/SPI 的程序同时运行。

IRQ 接线依据板级原理图中的 `LORA_IRQ = GPIO25`，与 `LORA_BUSY = GPIO24`、
`LORA_RST = GPIO7` 同属 gpiochip0。其他板卡可通过 `LORA_RADIO_IRQ_CHIP` 和
`LORA_RADIO_IRQ_LINE` 环境变量覆盖。GPIO25 被占用或不支持边沿事件时初始化会报错，
修复后点击 `Apply profile` 可重试，不会静默退回 SPI 定时轮询。

用户确认无线芯片端 IRQ 接 DIO11；早期版本误配置为 DIO9，已在 `begin()` 前改为 DIO11。
GPIO25 是主控端编号，不能随芯片 DIO 编号一起改成 GPIO11。

GPIO 申请成功但未产生事件时，收发期间的状态检查仍可处理芯片的完成/错误标志。
每次配置后首次遇到此情况，会分别为 TX/RX 输出一次
`IRQ=... found by SPI status check without GPIO event`，便于确认中断通知问题。
只有芯片报告 `TX_DONE` 才增加 TX 计数；状态文字 `Sending...` 表示正在发送，
`Next packet in 1 s...` 表示包间等待，发送按钮在整个连续发送期间都可以取消。
此检查不能修复射频配置、天线或芯片本身未完成收发的问题。

RadioLib 的 `setIrqAction()` 回调只记录事件，回调内不执行 SPI 或 LVGL 操作。
GPIO 事件和收发处理在主循环同一线程串行执行。RX_DONE、CRC/包头/长度错误、超时和
硬件错误均映射到 DIO11；取消、切换收发或重新配置时清理旧事件，避免重复计数。

每次启动收发前先设置完整中断掩码。接收采用无超时的单包模式，读取完成后立即重新监听，
避免主循环延迟时后续包覆盖当前包的数据和 RSSI/SNR；读包和重新监听之间存在短暂接收间隔。
取消、超时和坏包处理会清空对应 FIFO。发送取消或超时判定前先停止发送，再读取最终状态，
避免遗漏恰好完成的数据包。IRQ、包长度/信号强度、射频开关和 FIFO 清理失败都会报错。
重新配置会重建 RadioLib 驱动状态，确保重新上电后同一频率也执行前端校准。

RadioLib 的源码、许可证和固定版本信息位于 `third_party/`，构建无需下载依赖，
也不依赖原应用修改过的 `lora_lib`。RadioLib 8 的频率/带宽参数使用整数 Hz，后端负责单位转换。

## 构建与运行

需要支持 C++20 的编译器、CMake、Ninja、Wayland 开发库和项目现有的 LVGL 配置。
Buildroot 交叉编译：

```sh
cd apps/app_lora_radio
bash build-ubuntu.sh /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot
```

构建脚本会像 `app_ble`、`app_meshtastic` 一样，自动将程序、桌面入口、图标和许可证
安装到 `packaging/ipk/app-lora-radio/usr/`。编译完成后直接打包：

```sh
cd packaging/ipk
mkdir -p dist
fakeroot opkg-build app-lora-radio dist
```

生成 `dist/app-lora-radio_1.0.0_arm.ipk`。以下手动构建和运行命令均从应用根目录执行。

已构建 LVGL Linux port 时，也可手动配置：

```sh
cmake -S . -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE=../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake \
  -DLV_PORT_LINUX_BUILD_DIR=/absolute/path/to/lv_port_linux/build
cmake --build build --target app_lora_radio
```

手动交叉编译前先 source SDK 的 `environment-setup`。本机 Linux 构建时省略 toolchain 参数。

```sh
./build/app_lora_radio -b WAYLAND -m
cmake --install build --prefix /usr
```

`-m` 保留系统状态栏。`-w -W 568 -H 1232` / `-w -W 1232 -H 568` 可查看竖屏 / 横屏。
启动器通过独立的 `app-lora-radio.desktop` 发现应用。IPK 打包方法见 `packaging/ipk/README.md`。

## 验证

无需无线硬件即可运行测试（使用真实 RadioLib 驱动及模拟 SPI/GPIO）：

```sh
cmake -S tests -B tests/build -GNinja
cmake --build tests/build
ctest --test-dir tests/build --output-on-failure
```

测试覆盖实际 SPI 配置、频率单位转换、射频开关、连续收发、取消、CRC 丢包、完整 FIFO 读取、
GPIO 中断唤醒、空闲时零 SPI 查询、无 RX_DONE 的包头错误、切换时的旧中断清理、
无中断时的收发完成及坏包恢复、无完成标志时的发送超时、IRQ 申请/读取失败恢复，
以及真实 LVGL 界面横竖屏位置、旋转和按钮行为。
另有重新上电校准、取消后的 FIFO 清理、坏包后恢复、芯片命令拒绝处理、
发送完成与取消/超时同时发生，以及 1 秒包间等待、等待中取消/切换接收/退出等回归用例；当前共 **13 项测试**。
UI 测试同时输出 `portrait.ppm` / `landscape.ppm`。板上射频通信和 Wayland 运行仍需实机验证。

与已能收发的 `app_lora` 对照：旧后端直接轮询芯片状态，不依赖主控 GPIO 中断；
其 LoRa 初始化还加载并执行 `lr20xx_pram.h` 中的芯片 RAM 补丁，启用 IQ 反转、LDO，
使用不同的 TCXO 等待及待机配置。当前应用使用 RadioLib 8 初始化，并未移植该 RAM 补丁。
两边使用同一应用测试可以排除应用混用，但还不能据此确定初始化差异是否影响这批板卡。
现已补上中断遗漏时的状态检查，并按确认的接线将芯片 IRQ 输出从 DIO9 改为 DIO11。
主控 GPIO25、频率、IQ、RadioLib 源码及 Meshtastic 协议保持原有配置。
