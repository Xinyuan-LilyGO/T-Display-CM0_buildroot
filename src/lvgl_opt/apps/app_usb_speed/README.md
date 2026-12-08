# USB 读写测速

适用于本项目 Linux / LVGL / Wayland 桌面的 USB 存储测速应用，支持 U 盘和 USB 移动硬盘。
测量已挂载文件系统的顺序写入和读取速度，单位为 MiB/s（1 MiB = 1,048,576 字节）。
不用于 USB 串口、USB 网络或 gadget 链路测速。

## 使用

1. 接入 USB 存储设备，等待系统自动挂载。
2. 打开 **USB Speed**，系统已挂载的 USB 分区会自动出现，选择要测试的分区。
3. 选择测试文件大小：64 / 256 / 512 / 1024 MiB，默认 64 MiB。
4. 点击 **Start test**，检查可用空间后依次完成写入、刷盘、读取。
5. 可用 **Stop** 取消。当前内核读写或刷盘操作返回后停止，界面仍可操作。

挂载由系统负责，应用仅扫描系统已挂载的 USB 分区，没有挂载/卸载按钮或挂载命令调用。
空闲时每 2 秒自动扫描已挂载设备，更新设备列表、可用空间和连接模式；也可点击 **Refresh devices** 立即刷新。
设备或测试大小下拉菜单展开时暂缓自动扫描，测速过程中暂停扫描，结束后立即刷新。
自动刷新保留仍在挂载的当前选择和测速结果；所选设备拔出或重新挂载后清除旧结果。
如果没有可用挂载，开始按钮禁用，并提示等待系统挂载后自动出现。
可用空间不足 1 GiB 时以完整 MiB 向下取整显示；空间不足时明确提示可用及所需空间。
例如 64 MiB 测试需要至少 80 MiB 空闲（包含 16 MiB 预留），释放空间后会自动更新。
普通用户只要对挂载目录具有读写权限即可测速；应用不需要挂载权限，也不依赖 `mount` 工具。

支持横竖屏和窗口缩放；小窗口可以纵向滚动。测速时锁定设备和测试大小，避免结果对应错误设备。
未完成的速度带 `*`，只有刷盘成功后写入结果才视为完成。

## USB 连接模式

设备信息区显示当前所选已挂载 U 盘的协商速率，读取这项信息不要求 root，也不依赖 `lsusb`。
从块设备的 `/sys/dev/block/<主设备号>:<次设备号>` 解析真实路径，向上找到最近的 USB 设备
（`uevent` 包含 `DEVTYPE=usb_device`），读取该节点的 `speed` 文件；FUSE 挂载先解析其 `/dev/...` 块设备来源。
例如 USB 设备节点为 `1-1.2` 时，手动查看可使用：

```sh
cat /sys/bus/usb/devices/1-1.2/speed
```

`speed` 的单位为 Mbps：`1.5` 为 Low-Speed，`12` 为 Full-Speed，`480` 为 USB 2.0 High-Speed，
`5000` 为 SuperSpeed，`10000` / `20000` 为 SuperSpeedPlus。低于 480 Mbps 时提示检查连接。
如果设备信息缺失、拔出或格式异常，则显示 `USB link speed unavailable`，不使用上游集线器或根集线器的速率代替。
此信息随设备列表刷新，表示当前连接速率，不代表设备最高能力，也不代表实际文件读写速度（MiB/s）。

## 测量方式与文件安全

- 从 `/proc/self/mountinfo` 和 `/sys/dev/block` 识别系统已挂载的 USB 存储；过滤系统根目录及同一文件系统的重复挂载。
  可识别使用 `/dev/...` 块设备来源的 FUSE/ntfs-3g 挂载。
- 应用仅在所选挂载目录内创建临时文件，不修改系统挂载状态、不格式化或直接写入块设备，不覆盖用户文件。
- 开始前重新检查挂载身份、只读状态和可用空间；必须保留至少 16 MiB 空闲。
- 在所选分区创建专用临时文件（排他创建、不跟随符号链接），打开后立即删除目录项。
  Linux 在关闭文件描述符时回收空间，因此取消、错误和进程退出均无需保留测速文件。
- 采用 1 MiB 块、4 KiB 对齐、`O_DIRECT` 读写。写入测速包含最后一次 `fsync` 的时间。
  文件系统不支持直接 I/O 时明确报错，不回退到可能夸大的系统缓存速度。
- 使用预先生成的 1 MiB 非零伪随机数据块循环写入，避免测到随机数生成速度。
  启用压缩/去重的文件系统可能改变结果。设备自身缓存、USB 协议开销、文件系统、CPU 和并发负载也会影响结果。
- 只测吞吐量，不是全盘坏块检测或数据完整性校验。
- 后台线程执行读写，UI 线程每 100 ms 获取一次状态。拔出、空间不足、权限和 I/O 错误会显示在界面。

## 编译

需要 CMake 3.13 或更新版本。先加载现有 Buildroot SDK 的 `environment-setup`，并按项目方式配置/编译 `lv_port_linux`。
然后在本目录运行：

```sh
cmake -S . -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake"
cmake --build build
sh packaging/ipk/build-package.sh
```

将生成的 IPK 复制到树莓派并安装。交叉编译的 ARM 程序应在目标板运行，不能在 x86 编译主机直接启动。
如果 `lv_port_linux` 使用其他构建目录，配置应用时增加
`-DLV_PORT_LINUX_BUILD_DIR=/absolute/path/to/lv_port_linux/build`。

默认最大化到桌面工作区，保留系统状态栏。在目标板桌面会话中运行或预览：

```sh
app_usb_speed -b WAYLAND
app_usb_speed -b WAYLAND -w -W 568 -H 1232
app_usb_speed -b WAYLAND -w -W 1232 -H 568
```

也可用 `DESTDIR="$PWD/staging" cmake --install build --prefix /usr` 暂存安装文件，
再部署到目标板；不要将交叉编译产物直接安装到编译主机的 `/usr`。
详见 [IPK 打包说明](packaging/ipk/README.md)。

## 测试

```sh
cmake -S tests -B build-tests -GNinja
cmake --build build-tests
ctest --test-dir build-tests --output-on-failure
```

挂载解析和 LVGL 界面测试不需要 USB 硬件，包含无已挂载设备、系统挂载后刷新、多 U 盘选择、测速取消及错误提示。
USB 连接模式测试使用模拟 sysfs 文件，覆盖多设备、集线器层级、速率解析、异常/缺失属性及界面提示。
Linux 上还会构建模拟设备/挂载表测试，检查只扫描已有挂载、挂载替换/消失、重复挂载、只读状态、FUSE 和隐藏挂载；
这些测试不执行系统挂载。另外构建真实文件 I/O 测试，检查直接读写、取消、错误路径及临时文件清理
（使用测试创建的临时目录，跳过生产环境 USB 身份检测）。目标板的实际 USB 吞吐量需要接入设备实测。
