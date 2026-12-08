# meshtasticd 初始化失败后的 GPIO 清理修复

适用：固件 `v2.8.2.d5f1619` 所用的 framework-portduino
`0fdf803bc0b4e5977891a8e07b44b659d9c205b5`。

这是 Portduino 依赖中的修复，仍需重新编译并安装 meshtasticd；不需要重编译 app_meshtastic。
保留已有的 `meshtasticd-v2.8.2-cad-timeout.patch`。两个补丁修改不同文件，可以同时使用。

## 解决范围

`cores/portduino/linux/gpio/LinuxGPIOPin.cpp` 中，两个 `getLine()` 重载的 libgpiod v2
分支已经关闭 `chip`，对象却保留着该指针，析构时再次关闭。补丁将所有权保留到析构，
让原有析构函数按顺序释放 GPIO 请求和芯片句柄，各一次。libgpiod v1 分支不变。

这是已确认的源码缺陷，可能解释初始化失败后退出时发生的 `11/SEGV`。
尚未用目标板调用栈证明该现场一定由此缺陷触发。
修复后，如果射频初始化本身仍返回 `-707`，服务仍会报错退出，systemd 仍可能重试；
此补丁不修复 SPI 初始化失败、CAD 中断缺失或其他潜在崩溃。

## 使用

把同目录的 `apply-portduino-gpio-fix.py` 复制到 Ubuntu 上的固件源码根目录。
在原来已经激活的编译环境中执行：

```sh
cd ~/pro/mesh/pro_meshtastic/firmware
python3 apply-portduino-gpio-fix.py &&
pio run --environment buildroot -t clean &&
pio run --environment buildroot -j "$(nproc)"
```

脚本自动查找默认 PlatformIO 包目录，以及 `PLATFORMIO_CORE_DIR` /
`PLATFORMIO_PACKAGES_DIR` 指定的目录。若找到多个包、未找到包，或在 platformio.ini
中单独设置了自定义包目录，请指定实际参与构建的 framework-portduino：

```sh
python3 apply-portduino-gpio-fix.py --framework /实际路径/framework-portduino
```

脚本会先核对完整源文件，再备份并修改两个位置。源文件不匹配时停止，不强行修改；
已应用时显示 `Already patched`，不会重复修改。`--check` 只检查，不写文件。
原文件保存在旁边的 `LinuxGPIOPin.cpp.before-gpio-lifetime-fix`。
`portduino-gpio-lifetime.patch` 提供等价的标准补丁，供审查或纳入构建系统。

新的可执行文件仍是 `.pio/build/buildroot/meshtasticd`，沿用原来的 strip、复制和安装流程，
安装时确保 `/usr/bin/meshtasticd` 有执行权限。清理重编译可以避免链接旧的框架目标文件。
PlatformIO 重新下载/更换依赖包后，应重新执行脚本检查；脚本本身不会自动下载或升级依赖。

## 本地验证边界

测试使用这份框架源码中的实际 `getLine()`、构造和析构函数，替换 libgpiod 与设备访问：
分别覆盖通过名称和编号申请 GPIO、libgpiod v1/v2 分支，以及释放顺序。
原版 v2 会重复关闭 chip；修复后每个对象只关闭一次，v1 行为保持不变。
另外检查应用脚本的备份、重复执行、版本不匹配保护和与标准补丁的一致性。

这是软件资源生命周期测试，不是完整 meshtasticd 编译，也不是板上 SPI/无线验证。
