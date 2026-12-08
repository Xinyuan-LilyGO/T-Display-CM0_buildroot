# Weston idle 通知插件

本 Buildroot 包只编译、安装 /usr/lib/weston/idle-power.so，匹配 libweston-15。
不包含后台程序、脚本或 systemd 服务，也不直接执行省电操作。
独立服务位于仓库根目录 idle-power-service，需另行编译安装。

插件监听 Weston idle/wake，向 /run/weston-idle-power/control.sock
非阻塞发送 idle/active，每秒重发最新状态。服务不在线不会阻塞 Weston。
当前独立服务的 socket 权限要求 Weston 以 root 运行。

## 编译

在 Ubuntu 的 Buildroot 源码目录，使用现有图形固件输出目录
（下例 br_build_out 按实际修改），通过 menuconfig 启用本包：

```sh
make O=../br_build_out BR2_EXTERNAL=../br_external menuconfig
make O=../br_build_out BR2_EXTERNAL=../br_external weston-idle-power-dirclean
make O=../br_build_out BR2_EXTERNAL=../br_external
```

保留现有 Weston 配置，不要重置为基础 defconfig。
weston.ini 的 [core] modules 保留原有模块并追加 idle-power.so，例如：

```ini
[core]
idle-time=30
modules=rotate-control.so,idle-power.so
```

如果旧版整套包已经编译安装过，dirclean 不会删除 target 中遗留的后台程序、
脚本和服务；旧输出生成的镜像可能仍包含它们。需要纯净分离的镜像时，
使用现有完整配置在新的输出目录重新构建。此处不自动删除旧输出中的文件。

模块需在匹配的 Linux SDK 中编译，并在目标板验证 idle/wake 通知。
