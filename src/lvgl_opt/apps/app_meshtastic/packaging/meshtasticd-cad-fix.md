# meshtasticd LR2021 CAD 防卡死补丁

适用固件：`v2.8.2.d5f1619`，commit
`d5f16191ca28b01b5024f590f04a67f25d66f1b1`；其 RadioLib 依赖为
`510e00cfb05bbc3c2b7b524262785454944adb6e`。

补丁文件：`meshtasticd-v2.8.2-cad-timeout.patch`。
这是后台服务的源码补丁，需要重新编译 **meshtasticd**；仅重新编译 app_meshtastic 不会应用此修复。

## 处理的问题

现场日志停在 `CAD arm`。同一进程的 fd 4 绑定 gpiochip0 line 25，strace
连续出现该 fd 的 `GPIO_V2_LINE_GET_VALUES_IOCTL ... bits=0` 与 `sched_yield()`。
对应版本 RadioLib 的阻塞式 `scanChannel()` 无限等待 IRQ 变高，导致协作式主循环无法继续处理本地 TCP API。

补丁仅修改：

- `src/mesh/LR20x0Interface.cpp`
- `src/mesh/LR20x0Interface.h`

Portduino 的 CAD 改用同版本 RadioLib 已提供的 `startChannelScan()` /
`getChannelScanResult()`。等待上限取 `max(1000, 2 * slotTimeMsec + 100)` 毫秒；
当前 LongFast 配置为 1 秒，较慢调制参数自动延长。等待时每轮休眠 1 毫秒。
超时或检测错误会延后发送，5 秒内不重新发起 CAD；调用方走原有恢复接收和退避路径。
只有后续检测明确返回信道空闲才允许发送。计时比较使用项目现有 Throttle / UptimeClock。

不修改 protobuf、TCP 协议、GPIO/DIO 映射、区域、频率或功率。
本补丁消除该 IRQ 等待路径的无限循环并增加诊断；**尚未解决或证明 IRQ 缺失的根本原因，也不代表无线收发已经正常。**

## 在 Linux 编译主机应用

将补丁复制到对应版本的 meshtastic 固件源码根目录，然后执行检查：

```sh
patch --batch --forward --dry-run -p1 < meshtasticd-v2.8.2-cad-timeout.patch
```

检查成功后再执行：

```sh
patch --batch --forward -p1 < meshtasticd-v2.8.2-cad-timeout.patch
```

若出现 hunk FAILED 或版本不同，停止应用并核对源码；不要强行跳过失败片段。
接着使用原来编译 meshtasticd 的环境与命令重新构建。
Buildroot 若会重新解包源码，应把此补丁纳入对应包的持久补丁目录；仅修改 output/build 下文件会在清理重建时丢失。

## 安装新服务后的验证

观察启动超过 30 秒后的连接状态和日志：

```sh
journalctl -u meshtasticd -n 80 --no-pager
busybox netstat -ant | grep ':4403'
```

本板用户已确认 IRQ 接 LR2021 **DIO11**，主控端仍为 GPIO25。先将设备配置
`Lora.IRQ_DIO_NUM` 修正为 `11`，再重启服务测试；CAD 超时保护不能修复错误的 DIO 选择。
以下是此前使用 DIO9 时的故障日志示例，不代表本板正确配置：

```text
LR20x0 CAD IRQ timeout after 1000ms: GPIO25 low, DIO9, IRQ=0x...; TX deferred
```

这时应确认 API 是否仍可响应，并保留完整日志中的 IRQ 值。
必须按同版本驱动定义解码位标志，区分 CAD 已完成但 GPIO 未响应、CAD 未完成以及 SPI 读状态错误。
不要仅因 IRQ 非零就判断 CAD 成功，也不要将 IRQ 为零直接解释为硬件损坏。
无线功能还需与另一节点实际验证收发。

## 验证范围

本地已对补丁中实际的 `isChannelActive()` 方法运行假 GPIO/无线芯片与虚拟时钟测试，
使用对应固件的真实 Throttle/UptimeClock 头文件：

- GPIO 持续低电平能在截止时间返回，冷却期间不再次扫描，期满可恢复。
- 芯片内部存在 CAD 标志但 GPIO 未响应时，仍不擅自允许发送，并输出状态诊断。
- 正常信道空闲和检测到 LoRa 的分支保持正确。
- 启动检测失败、读取结果失败、待机失败和错误调制模式均延后发送。
- 等待截止与冷却截止跨越 32 位计时回绕、恰好为零时正常。
- 较慢调制参数允许更长扫描时间。
- 非 Portduino 构建保留原扫描分支。

上述 7 组 Portduino 测试与非 Portduino 检查通过；隔离方法的 ARM 编译通过。
这不是完整服务构建：测试替换了硬件调用，不能覆盖 SPI/GPIO 实际行为、完整服务调度或目标板的链接依赖。
Windows 上官方 Linux 测试入口报告 UNSUPPORTED；完整 meshtasticd 构建、全量测试和板上验证尚未完成。

测试工具位于 app_meshtastic 的 `tests/test_daemon_cad.py` 与
`tests/daemon_cad_fixture.cpp.in`。在有 Zig 的开发机上，针对已打补丁的固件目录运行：

```sh
python3 tests/test_daemon_cad.py /path/to/patched/firmware --zig /path/to/zig
```
