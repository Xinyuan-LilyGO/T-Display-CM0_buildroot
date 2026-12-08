# meshtasticd + RadioLib 8.0.0（CM0 / LR2021，修订 5）

适用于当前 firmware **v2.8.2.d5f1619**，新增编译目标 `buildroot-radiolib8`。
这个目标支持 LR2021 和模拟无线电，不包含 SX126x、SX127x、SX128x、LR11xx 驱动。
原来的 `buildroot` 目标仍使用原先固定的 RadioLib 7.7.1。

版本固定为：

- firmware：`d5f16191ca28b01b5024f590f04a67f25d66f1b1`
- RadioLib 8.0.0：`72be77dafe64ed10d8ade01b59744f684accf21c`
- framework-portduino：`0fdf803bc0b4e5977891a8e07b44b659d9c205b5`
- framework 的 WiFi 子模块：`03e866d9f1fd64b58f46e53fb912ffcd8c35f531`

## 修订 5：退出应用后漏收消息

修复本地 TCP 连接关闭后的三个问题：

- WiFiClient 原来将读取到 EOF 的错误清零，导致已关闭的连接仍被视为在线；现在保留断开状态。该库也承载 `127.0.0.1` TCP，并非只用于 Wi-Fi 联网。
- ServerAPI 在读取时发现断开后，先关闭会话，再决定是否取出待交付消息，避免继续消耗旧连接的接收队列。
- PhoneAPI 关闭时，把已预取但尚未编码的包归还接收队列。队列已满时释放这条较早的预取包并记录警告，保留队列内的新包；不会无限扩容。

这只修复 daemon 到应用的消息交接，不改变无线包、频道、密钥或 RadioLib。
需要重新编译并更新 `meshtasticd`；只更新应用目录不能让设备上已有的 daemon 获得修复。
安装器会在构建前自动修改实际使用的 framework/WiFi 文件，无需手工寻找依赖目录。

这是有容量限制的内存队列，不是可靠消息数据库。daemon 重启、队列溢出、另一个客户端读取，以及消息已经编码/写入 TCP 后应用尚未保存的断开窗口，仍可能丢消息。
不能把设备 ACK 当成应用已保存或用户已读。此次没有增加应用确认协议，也没有实现断电保存 daemon 缓存。

实机复测：保持两端 meshtasticd 运行，A 退出应用，B 连续发两条不同文字；A 重开后核对两条正文与未读数。重复至少三轮，私聊和频道分别验证。

## CM0 板级 IRQ 配置修正

用户已确认 LR2021 的 IRQ 输出接 **DIO11**，主控接收端为 gpiochip0 line 25。
此前使用的 `IRQ_DIO_NUM: 9` 与接线不符。设备上 `/etc/meshtasticd/config.yaml`
原有 `Lora:` 段内改为以下值，保留其他配置，勿新增重复的 `Lora:` 段：

```yaml
  IRQ_DIO_NUM: 11
```

`IRQ` 中的 `pin/gpiochip/line` 仍为 `25/0/25`。本版本已支持从 YAML 读取 DIO 编号，
无需重新编译或重新安装迁移补丁；退出使用无线电的测试应用后重启 meshtasticd 即可应用。
启动日志应显示 `Set irqDioNum 11 from config`。这是接线配置修正；实机 CAD/TX/RX 仍需复测。

## 在原 Ubuntu 编译环境执行

沿用之前成功编译所用的 `.venv` 和 Buildroot SDK 环境，保留原来的 `TARGET_CC`、`TARGET_CXX` 等变量。
把 `meshtasticd-radiolib8-r5.tar.gz` 放到 firmware 根目录。已安装上一包的，也可覆盖解压后执行：

```sh
cd /home/admin/pro/mesh/pro_meshtastic/firmware
tar -xzf meshtasticd-radiolib8-r5.tar.gz
python3 meshtasticd-radiolib8/apply.py --firmware . &&
pio run --environment buildroot-radiolib8 -j "$(nproc)"
```

这是独立的构建目录，第一次不需要清理原来的 `buildroot`。
**本次产物是 `.pio/build/buildroot-radiolib8/meshtasticd`，不要再取 `.pio/build/buildroot/meshtasticd`。**

已经安装修订 2、只遇到 `DMShell.cpp` 中 `RadioLibInterface has not been declared` 报错时，可直接在 firmware 根目录补上头文件，无需重新下载补丁包或清理构建目录：

```sh
grep -q '^#include "RadioLibInterface.h"' src/modules/DMShell.cpp ||
sed -i '/^#include "NodeDB.h"/a #include "RadioLibInterface.h"' src/modules/DMShell.cpp
pio run --environment buildroot-radiolib8 -j "$(nproc)"
```

已经安装修订 3、遇到 `PortduinoGlue.cpp` 中 `ERRNO_OK` / `ERRNO_DISABLED` 未声明时，可直接补上定义它们的头文件后继续编译：

```sh
grep -q '^#include "mesh/MeshTypes.h"' src/platform/portduino/PortduinoGlue.cpp ||
sed -i '/^#include "SPIChip.h"/a #include "mesh/MeshTypes.h"' src/platform/portduino/PortduinoGlue.cpp
pio run --environment buildroot-radiolib8 -j "$(nproc)"
```

保持原来的发布流程，调整输入路径即可；下面的 `STRIP`、`READELF` 使用原 SDK 已设置的值：

```sh
cp .pio/build/buildroot-radiolib8/meshtasticd /tmp/meshtasticd.debug
cp .pio/build/buildroot-radiolib8/meshtasticd /tmp/meshtasticd
"$STRIP" --strip-unneeded /tmp/meshtasticd
"$READELF" -d /tmp/meshtasticd | grep NEEDED
```

保留 `/tmp/meshtasticd.debug`，便于出现崩溃时定位。复制到设备时确保最终 `/usr/bin/meshtasticd` 有执行权限，例如 `chmod 755 /usr/bin/meshtasticd`。
本包不会部署程序、重启服务或修改 `/etc/meshtasticd/config.yaml`、`/var/lib/meshtasticd`。

## 包内修改

- 将 LR2021 初始化、重试和重新配置适配为 8.0.0 接口。
- 仅在 RadioLib 接口边界把 MHz/kHz 转换为 Hz；保持 Meshtastic 配置单位及协议。
- 明确转换 TCXO 电压枚举，保留 GPIO25、射频开关和功率配置；IRQ DIO 读取板级 YAML，本板应配置为 DIO11。
- 保留已有 CAD 超时及失败后暂缓发送的逻辑。8.0.0 自身的阻塞 CAD 仍可能无限等待 IRQ。
- 适配普通 SPI 和 CH341 HAL 返回类型；普通 SPI 会检查传输失败及短传输，并向 RadioLib 返回错误。
- 修订 2 补上 RadioLib 8.0.0 `Module::SPItransferStream()` 忽略 HAL 返回值的问题：传输失败后释放事务及缓冲区、返回错误，不解码状态或覆盖接收数据。这处修改在编译 RadioLib 前自动应用。
- 保留 Portduino GPIO 重复释放修复。首次编译前会自动核对并修复实际使用的 framework-portduino 文件。
- 修订 3 补上 `DMShell.cpp` 对 `RadioLibInterface.h` 的直接引用，修复仅启用 LR2021 时缺少类声明的编译错误。
- 修订 4 补上 `PortduinoGlue.cpp` 对 `mesh/MeshTypes.h` 的直接引用；GPIO 初始化使用的返回码不再依赖被禁用的无线电驱动间接包含。
- 修订 5 修复 WiFiClient 的 TCP EOF 误判、ServerAPI 断开后继续取包和 PhoneAPI 关闭时丢弃预取包，详细行为见上文。

安装器接受原始源码或此前本项目提供的 CAD/GPIO 修复，先检查全部目标文件，再写入。遇到其他修改会停止，不覆盖。
现有文件备份为同目录的 `文件名.before-radiolib8`；重复执行不会重复修改。
连续升级时保留已有备份，必要时以 `文件名.before-radiolib8.<原内容的 SHA256>` 保存本次替换前的版本。
只检查不修改：

```sh
python3 meshtasticd-radiolib8/apply.py --firmware . --check
```

`firmware.patch`、`framework.patch`、`radiolib.patch` 供审查差异；请用 `apply.py` 安装，它还会安装编译所需的依赖检查脚本。

上电时序、Portduino 轮询中断机制保持原样；没有引入 app_lora_radio 的每次 SPI 前 20 微秒等待、BUSY 超过 3 秒锁存错误，或 Enable 断电后重建驱动的恢复流程。RadioLib 8.0.0 的校准和部分发射 BUSY 等待仍存在无软件超时的循环，CAD 超时补丁不覆盖这些路径。

## 已验证及限制

- 使用真实 RadioLib 8.0.0 和 Portduino 头文件，已将 `InterfacesTemplates.cpp`（包含 LR2021 模板实例）、`LR2021Interface.cpp`、`RadioLibInterface.cpp`、`RadioInterface.cpp`、`LinuxHardwareSPI.cpp`、`LinuxGPIOPin.cpp` 编译为 ARM 对象文件。
- RadioLib 7.7.1 下的原有无线电模板实例编译通过。
- 频率/带宽单位、TCXO 选择、初始化参数和错误传播测试通过。
- 使用真实 RadioLib 8 类型及实际 CAD 方法，7 组超时/重试/正常检测测试通过。
- 安装器的版本匹配、备份、重复执行、CRLF、拒绝覆盖未知修改及自动依赖修复测试通过。
- 修订 2：使用完整 RadioLib `Module.cpp` 和 `Hal.cpp` 复现原版 SPI 流式错误被忽略；修复版本在动态/静态缓冲区模式均通过读写失败、事务释放、接收缓冲区不变及成功路径测试。修复后的 `Module.cpp` ARM 编译通过；从上一包升级和 RadioLib 编译前修复回调测试通过。
- PlatformIO 配置解析确认新旧目标分别引用正确的 RadioLib，且新目标继承原 Buildroot 编译参数。
- 修订 3：复现 `DMShell.cpp` 的 4 处未声明错误，补充头文件后该文件 ARM 编译通过；支持从修订 2 和修订 1 → 2 连续升级，检查既有备份保持不变及拒绝冲突备份。
- 修订 4：复现 `PortduinoGlue.cpp` 的 4 处返回码未声明错误，补充头文件后该文件 ARM 编译通过；额外检查 `ConfigCheck.cpp`、`GpsdSerial.cpp`、`LinuxPower.cpp`、`SimRadio.cpp`、`NextHopRouter.cpp`、`ReliableRouter.cpp`、`NodeInfoModule.cpp`、`RoutingModule.cpp`、`MeshBeaconModule.cpp`，均通过 ARM 编译。修订 3 及连续升级安装检查通过。
- 修订 5：使用真实本机 TCP socket、固定版本的队列头文件以及生产方法，复现旧版 EOF 误判、断开后取包、关闭时丢预取包。修复版本通过空闲连接、先读完尾部字节再处理 EOF、断开状态不复活、连续 10 次关闭/重开、每轮两条补收、预取包归还、重复关闭及队列满时释放测试。这是隔离的交接逻辑验证，没有模拟完整无线/加密/配置同步流程。
- 修订 5：`PhoneAPI.cpp`、`MeshService.cpp`、`ServerAPI.cpp`、`WiFiServerAPI.cpp` 和修改后的 `WiFiClient.cpp` 使用真实依赖及 Buildroot SDK 头文件通过 ARM 对象编译。安装器通过原始源码、从修订 4 及连续旧版本升级、备份、重复执行、CRLF 和拒绝覆盖未知修改的检查。

**尚未在 Ubuntu 上完成整个 meshtasticd 的链接，也没有板上实测。** Windows 上原项目的完整测试入口报告 `UNSUPPORTED`。
这是可编译验证的迁移包，不能据此宣称之前的初始化或 CAD 硬件问题已经修复。

设备运行这个版本后，日志应出现 `LR2021 backend: RadioLib 8.0.0 (CM0 migration)`。
再观察 `lr2021 init success`、CAD/TX/RX 及应用持续连接表现，才能判断板上效果。
