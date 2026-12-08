# RTC 实时时钟

基于项目现有 LVGL / Wayland 后端的 Linux RTC 应用。

- 每秒读取硬件 RTC，显示 UTC 时间、日期、星期和设备状态。
- 同时显示系统 UTC、本地时间及 `RTC - system` 秒级时差。
- 通过触摸 `+` / `-` 编辑年月日时分秒，长按可连续调整；自动处理闰年和每月天数。
- 支持手动写入 RTC、系统时间同步到 RTC、RTC 同步到系统时间。
- 所有写入操作需要在应用内点击 `Apply`；启动、刷新、旋转和编辑不会修改时钟。
- 设备不可用时显示 `--` 和实际错误，每秒重试；不会使用模拟时间冒充 RTC。

## 显示与旋转

默认最大化到 Weston 分配的可用区域，保留系统状态栏。应用使用
`settings.maximize = true`、`settings.fullscreen = false`，桌面入口也带有 `-m`。
配合本项目 `lvgl_componnets/status_bar` 的 Weston panel 使用，不硬编码状态栏高度。

竖屏上下排列；宽度至少 560 像素的横屏左右分栏，各栏可以独立滚动。
更窄的窗口使用单列布局。界面监听屏幕尺寸变化，旋转或状态栏导致可用区域变化时
重新布局，保留编辑值和操作提示。沿用项目现有英文字体和界面风格。

## 编译

在 Linux 主机加载 Buildroot SDK 的 `environment-setup`，先配置并编译项目的
`lv_port_linux`，使其生成 LVGL 配置和 Wayland 协议文件。然后在本目录执行：

```sh
cmake -S . -B build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake"
cmake --build build -j
```

如果公共 LVGL 使用了其他构建目录，例如 `build_raspi`，配置时另加：

```sh
-DLV_PORT_LINUX_BUILD_DIR="$PWD/../../lv_port_linux/build_raspi"
```

依赖与其他应用一致：LVGL、Wayland client/cursor、xkbcommon，以及 Linux RTC 驱动。

## 运行

```sh
# 默认占满可用区域，保留状态栏
./build/app_rtc -b WAYLAND

# 指定其他 RTC 设备
RTC_DEVICE=/dev/rtc1 ./build/app_rtc -b WAYLAND -m

# 开发窗口，检查横竖屏
./build/app_rtc -b WAYLAND -w -W 568 -H 1232
./build/app_rtc -b WAYLAND -w -W 1232 -H 568
./build/app_rtc -b WAYLAND -w -W 568 -H 1232 -R 90
```

RTC 默认设备为 `/dev/rtc0`，通过 `RTC_RD_TIME` / `RTC_SET_TIME` 访问。
RTC 存储、编辑和同步均使用 **UTC**；本地时间仅用于显示，时区来自设备的系统配置。
如果原来的硬件时钟存储本地时间，需要先统一为 UTC 再使用双向同步。

读写 RTC 需要设备节点访问权限；设置 RTC 或系统时间通常还需要 root 或
`CAP_SYS_TIME`。权限不足或驱动拒绝写入时，界面显示错误。
系统时间使用 `clock_settime(CLOCK_REALTIME)` 更新，网络校时服务可能随后再次校正它。
日期编辑支持 1970–9999，实际可写范围由硬件驱动决定；超出平台 `time_t` 范围的日期
不会被截断后写入系统时钟。RTC 与系统读取不是原子操作，时差仅供秒级观察。

## 安装

在目标设备上将构建结果和入口安装到标准目录：

```sh
install -Dm755 build/app_rtc /usr/bin/app_rtc
install -Dm644 app-rtc.desktop /usr/share/applications/app-rtc.desktop
install -Dm644 assets/app-rtc.svg /usr/share/icons/hicolor/scalable/apps/app-rtc.svg
install -Dm644 assets/app-rtc-256.png /usr/share/icons/hicolor/256x256/apps/app-rtc.png
```

也支持 `cmake --install build --prefix /usr` 和 `DESTDIR` 暂存安装。
重启 launcher 后可看到 RTC 图标。

## IPK 打包

已按 `app_gnss` 的结构提供 `packaging/ipk/app-rtc`，包含 `CONTROL`、桌面入口、
256×256 PNG 图标和预留的 `usr/bin` 目录。交叉编译后复制 `app_rtc` 可执行文件，
再使用 `opkg-build` 打包，步骤见 [IPK 打包说明](packaging/ipk/README.md)。

## 自动检查

测试与目标 SDK 独立，在主机上构建即可，不需要真实 RTC 或 Wayland：

```sh
cmake -S tests -B build-tests -G Ninja
cmake --build build-tests -j
ctest --test-dir build-tests --output-on-failure
```

包含日期合法性、闰年、2038 边界、UTC 转换，以及真实 LVGL 控件的尺寸变化、旋转、
编辑保留、确认/取消、错误提示、设备恢复和清理检查。UI 测试使用模拟设备，
不修改主机或硬件时钟，并在测试工作目录输出横屏、竖屏、小窗口的 PPM 截图。
仅测试日期逻辑时，配置时添加 `-DRTC_TEST_UI=OFF`。

真实硬件的读写、Wayland 最大化和状态栏效果仍需在目标板确认。
