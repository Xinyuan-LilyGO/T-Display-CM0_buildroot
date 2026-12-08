# Meshtastic LVGL client

这是一个运行在本工程 Linux + LVGL 环境中的 Meshtastic 客户端。LoRa 射频、频道配置、节点数据库和路由全部由 `meshtasticd` 后台服务负责，应用通过官方 TCP API（默认 `127.0.0.1:4403`）完成连接、节点同步、收发文本消息和状态展示。

## 功能

- 收到群聊文字后，发送者会自动加入私聊 Contacts，即使尚未同步到该节点的 NodeInfo。先以完整节点 ID 显示，之后收到节点名称会更新同一联系人；不会重复添加。进入 `Chat → Direct messages → 对端节点` 即可私聊。
- Chat：消息首页提供 Channels（频道）和 Direct messages（私聊）两个入口，各自汇总未读数。私聊进入 Contacts 联系人列表，包含已发现的其他节点和已有会话，可按名称、短名或节点 ID 搜索，点击直接进入对话；无需先去 Nodes，也无需已有消息。频道按索引排列，有消息的联系人按最近消息排列，显示最新消息、未读数、独立草稿。返回按“会话 → 对应列表 → 消息首页”逐级返回，保留搜索词和滚动位置。对话页显示左右气泡、日期和发送状态；只有会话显示且滚到底部时才清除未读。发送后清空草稿和字数提示，空消息或超过 220 字节时禁用发送。按官方 `MeshPacket.to/channel/from` 归类，转发给其他节点的私聊不进入本机对话。群聊、私聊合计最近 500 条消息自动保存到本地，包含原始时间、发送结果和已读状态，退出再打开或离线启动均可查看。会话先显示最近 40 条，点击 Earlier messages 分批展开；草稿仍仅在本次运行内保留。
- Nodes：读取 `FromRadio.node_info`，提供独立的“节点列表 → 节点详情”导航，刷新图标位于列表标题右侧。详情首页显示身份、最近收到信息的时间，以及并排的电量、RSSI、SNR；Details 和 Position 默认折叠，每次只展开一组，节点数据更新时保留展开状态和滚动位置，打开另一个节点时恢复折叠。返回列表保留搜索词和滚动位置。详情始终按节点 ID 定位，节点排序改变不会串数据；断线提示显示上次接收值，节点消失时提示并清空详情。未知字段显示 Unknown / --，未提供的公钥、固件版本和机型不虚构。其他节点详情底部固定私聊入口，本机详情不提供该按钮。
- Map：地图占据页面主体，缩放按钮和 `All nodes` 悬浮在地图上；地图拖动时控件固定，旋转屏幕保留中心位置。`All nodes` 将有坐标的节点纳入视野，处理跨 ±180° 经线的节点；Z2 仍无法容纳全部节点时显示提示。点击 `Offline maps` 展开下载范围、开始/停止、进度和错误详情；关闭面板后后台下载继续，入口显示进度。点击外部、切换 Tab 或旋转屏幕可收起面板，操作不会缩小地图。
- Settings：按“分类 → 具体设置”分层。Device 设置节点名称、简称和角色；LoRa 设置地区、Modem preset、Hop limit 和发射开关并显示频率；Primary channel 设置名称和密钥；Advanced radio 设置频率槽、偏移、覆盖频率和功率；Connection 提供本机连接状态、错误详情及连接/断开操作。
- 使用 `FromRadio` / `ToRadio` protobuf 的标准 TCP framing，不直接访问 SPI、GPIO 或 LoRa 驱动。
- 导航顺序为 Chat、Nodes、Map、Settings，每个 Tab 使用简洁线条图标和文字，选中时一起变蓝。仍使用原生 lv_tabview，竖屏位于底部，横屏位于左侧；各页内容独立滚动。Settings 的返回导航和 Apply 固定在滚动内容之外，键盘弹出时暂时收起保存区域以留出输入空间。窄屏表单自动改为单列。
- 右上角整合收发箭头、连接图标、设备简称和连接状态，横竖屏共用，不再额外占用设备摘要条。点击箭头或设备区域展开消息统计、设备名称和完整 ID，并可进入 Device / Connection。名称使用设备回读或缓存值，尚未 Apply 的名称不会提前显示为已生效。浮层支持关闭按钮、点击外部、切换 Tab 和旋转屏幕收起，外部点击可同时操作原控件。TX/RX 统计本次应用运行的聊天消息（TX 为 daemon 接受发送，非对方已收），不是全部协议帧或无线数据包；消息计数变化时箭头短暂高亮。
- 聊天列表不因电量或连接状态变化而重建，隐藏列表在返回时刷新；小屏搜索键盘弹出时暂时隐藏节点标题和刷新按钮，为搜索结果留出空间，切换 Tab 或打开搜索结果时收起键盘。
- 应用启动后自动连接同一主机上的 `meshtasticd`；连接失败或 TCP 中断后会在后台继续重试，Settings → Connection 仍可手动断开或立即重连。Connect 仅连接设备，不校验或提交尚未完成的表单修改。
- 外置键盘：通过 Wayland 接收系统已识别的 USB / 蓝牙键盘。支持英文、数字、符号、小键盘、方向键、Home/End、Backspace/Delete、Tab/Shift+Tab 切换焦点、Enter 操作按钮和 Esc 收起键盘/浮层。焦点仅进入当前页面及公共导航，显示蓝色轮廓；联系人和节点卡片可用 Enter 打开。外置输入自动收起屏幕键盘，触摸输入框仍可唤出。聊天 Enter 换行，Tab 到 Send 后 Enter 发送；配置单行框 Enter 结束输入，不会自动 Apply。连续按键排队处理，窗口失焦或键盘拔出会取消按住状态，重新接入可继续使用。

外置键盘依赖系统/Wayland 已识别设备；蓝牙配对不由本应用完成。当前未接入中文输入法候选/组合输入，也未实现系统剪贴板及 Ctrl+C/V 等快捷键。XKB 能直接输出的非 ASCII 字符会按 UTF-8 传入，但能否显示还取决于字体。部署键盘修复时需同步 `src/app_ui.c` 和共享 LVGL 的 `src/drivers/wayland/lv_wayland_keyboard.c`、`lv_wayland_private.h`，再重新构建应用。

已知下载限制：停止下载保留完整瓦片，但当前 curl/wget 请求结束后才退出工作线程；网络请求卡住时，停止下载及退出应用可能需要等待超时。尚未实现立即中止下载子进程。

右上角连接状态区分 `Linking`（建立 TCP）、`Syncing`（TCP 已连通，读取配置）、`Online`（配置完整）和 `Offline`（未连接）。Settings → Connection 保留最近一次连接错误，显示连接与配置同步耗时；同样的诊断写到应用标准错误输出。配置同步 15 秒超时时列出缺失项，不再把原因覆盖成泛化的断开提示。

Settings 启动时恢复上次完整回读的配置，连接成功后加载 daemon 当前值。分类之间返回或切换 Tab 保留本次尚未提交的修改，页脚统一显示 `Unsaved changes`；退出应用不会保存草稿。Apply 一次提交所有分类中有变化的配置组，并保留各组中界面未编辑的字段。回读一致时显示 `Configuration saved and verified`，不一致时显示差异提示并加载设备实际值。无需重启的频道修改发送后约 0.3 秒发起回读。可能重启的修改等待 daemon 重连，连接持续存在时在发送后 8 秒主动回读。45 秒仍未确认时显示未确认状态，自动重连继续运行。上述时间为客户端等待设置，实际耗时取决于 daemon 启动和响应。

meshtasticd 负责配置落盘、射频检查和重启。应用缓存默认位于 `$HOME/.config/meshtastic/app.conf`，可用 `MESHTASTIC_APP_CONFIG` 指定持久可写路径。缓存写入失败会在 Settings 页面提示。`MESHTASTICD_HOST` 和 `MESHTASTICD_PORT` 环境变量优先于缓存。

### 聊天记录保存与离线补收

- 会话右上角菜单提供 `Clear this chat...`，确认框显示频道或联系人 ID，确认后仅清除此会话在打开菜单时已有的本机记录及其未读标记，并写回历史文件。群聊按频道隔离，私聊按对端节点隔离；其他会话、联系人、公钥、设置、地图和输入草稿不变。等待发送、等待公钥及仍有确认期限的消息会保留，弹窗打开后新收到的消息也保留。可离线清理；取消、Esc、切页和旋转会关闭弹窗，切换连接目标后旧确认失效。关闭弹窗前不会把被遮挡的新消息标记为已读。后台尚未交付的消息仍可能在之后补收；此操作不是撤回对端消息或安全擦除磁盘。
- 历史文件在配置文件路径后附加 `.history/` 的目录内，默认 `$HOME/.config/meshtastic/app.conf.history/`；无 HOME 时为 `/var/lib/meshtastic/app.conf.history/`。按 TCP 主机地址和端口分文件，换连接目标不会混入另一台设备的记录。更改 `MESHTASTIC_APP_CONFIG` 时，应一起迁移这个目录。固件需将该路径放在重启后仍保留的可写存储上。
- 清除结果在落盘完成前显示 `Saving changes...`，写入失败显示 `Changes not saved` 并继续重试，只有保存完成才显示 `Chat cleared`。在线聊天页也会显示历史保存失败提示；关闭弹窗不等于忽略错误。弹窗默认键盘焦点位于 Cancel，退出并重新打开应用会重置弹窗状态。
- 每个连接目标最多保存 500 条群聊/私聊消息，满后移除最旧的非等待发送记录。完整单文件最多约 134 KiB。发送结果和本地已读状态也保存；`Peer acknowledged` 仍只代表对端设备确认，不代表对方用户已读。
- 新消息和状态变化在应用内的保存线程中合并写入（合并窗口 250 ms），不在界面或 TCP 接收锁内等待磁盘。文件使用版本标记、长度检查、CRC 校验、临时文件同步和原子替换；Linux 文件权限为 0600，正常退出会等待最后一次保存。突然断电或强制终止仍可能丢失尚未完成写入的最后一批数据。
- 保存失败在顶部显示提示，保留内存记录并每 5 秒重试。损坏文件会保留为 `.damaged-*` 备份并显示提示；无法读取或备份时暂停写入，避免覆盖原记录。
- 应用关闭期间由仍在运行的 meshtasticd 暂存未交付数据。重连后应用自动接收，并按消息 ID、来源、目的地和频道去重；已恢复的历史不会重复显示。应用不将历史消息重新发送，异常退出留下的 Queued 恢复为 delivery unknown。已经从旧版应用内存丢失的记录无法补回。
- 退出后再次打开仍漏收：`packaging/meshtasticd-radiolib8-r5.tar.gz` 修复固定版本 daemon 的 TCP 断开识别和待交付包回收。需要重新编译并更新 meshtasticd，单独更新应用不能修复后台队列。修复通过本机 socket 及 ARM 对象编译检查，尚未在板上验证。daemon 暂存仍受容量、进程重启和客户端交付窗口限制，不保证每条都能补收；已保存的应用历史不受这次断线修复影响。

首次设置地区时，固定版本固件会启用发射，并将自动功率或超出新地区限制的功率归一化（例如 JP 的配置功率上限为 13 dBm，最终射频输出还受硬件限制）。这些已知回读调整单独显示 `Device applied with adjustments`，列出功率和发射开关的请求值与实际值，不冒充完全一致的验证成功。地区、名称、频道等其他差异仍标为不一致，并列出具体字段；频道密钥只提示不同，不显示密钥内容。最近一次保存的差异保留在 Settings 页脚，后续消息状态不会覆盖它；长提示自动换行，可在限定区域内滚动查看，Apply 和 Tab 保持在屏幕内。

Identity 首次同步到设备的出厂默认名称时，按实际节点 ID 后四位预填表单。例如 `!2d1888e7` 对应 Node name `Meshtastic 88e7`、Short name `88e7`；后缀不足四位时保留前导零。只在两项均为空、仍为通用初始值，或两项精确匹配本机 NodeNum/MAC 默认命名时预填；已有自定义名称和 licensed 模式名称保留。预填标记为 `Unsaved changes`，点击 Apply 后才写入设备；未同步到有效节点 ID 时不生成后缀，也不把建议值冒充为设备已保存的名称。

区域使用 Meshtastic 官方枚举（例如 `CN=4`、`US=1`、`EU_868=3`）。公共默认频道密钥为 `AQ==`；自定义频道请在所有节点输入相同的 Base64 密钥。

下拉选项使用至少 44 像素的行距；应用内指针滚动阈值为 12 像素，避免触屏默认 5 像素阈值把点选时的小幅手指偏移误判成拖动。列表关闭弹性滚动及向页面传递滚动。Apply 等待回读时保留提交的选中值，确认完成后再刷新设备实际值。

页面通过 Tab 按钮或明确的页面入口切换。关闭原生 Tabview 实际内容容器的滚动，避免屏幕外控件的焦点恢复带动切页；各页也阻断向外层传递纵向滚动。频道/私聊分类入口明确定位到 Chat，并取消之前的页面滚动动画。整页滑动不再切 Tab，列表滚动和地图拖动/缩放保留。

## 运行前准备

先启动 meshtasticd，并确认配置启用了 TCP API：

```yaml
General:
  APIPort: 4403
```

可用环境变量覆盖默认端点：

```sh
export MESHTASTICD_HOST=127.0.0.1
export MESHTASTICD_PORT=4403
```

### CM0 上电后连接等待

本机 TCP API 不需要 Wi-Fi 联网。若服务使用 `Wants=network-online.target` 和 `After=network-online.target`，系统的 wait-online 服务可能使 meshtasticd 等待联网或联网超时之后才启动。需要结合本次启动时间确认延迟，不能仅凭这两行断定全部原因。

针对本板 `General.MACAddressSource: wlan0`，提供 `packaging/systemd/meshtasticd.service`：只等待 wlan0 设备出现，保留原来的程序参数、工作目录和失败重启配置。网卡无需关联 AP 或取得 IP；wlan0 必须由系统正常识别为设备单元。该模板专用于上述板级配置，其他网卡名称或固定 MAC 配置应相应调整依赖。

设备上原服务与本模板只有上述启动依赖不同时，可执行以下命令。首次执行保存备份，重复执行不会覆盖备份；修改整个服务文件，因为依赖关系不能通过 drop-in 中的空 `After=` 删除。

```sh
test -e /etc/systemd/system/meshtasticd.service.before-local-start || cp -p /etc/systemd/system/meshtasticd.service /etc/systemd/system/meshtasticd.service.before-local-start
sed -i \
  -e 's/^Wants=network-online.target$/Requires=sys-subsystem-net-devices-wlan0.device/' \
  -e 's/^After=network-online.target$/After=network.target sys-subsystem-net-devices-wlan0.device/' \
  /etc/systemd/system/meshtasticd.service
systemctl daemon-reload
systemctl enable meshtasticd
systemctl show meshtasticd -p UnitFileState -p Requires -p After
```

这些命令不会重启当前进程。下次上电后确认服务自动启动，且即使 Wi-Fi 未连接，应用也能连通本机 API。更新 Buildroot 镜像时将同一服务文件放入 rootfs overlay 的 `/etc/systemd/system/`，并保留开机启用设置，避免重新刷机恢复旧依赖。可用以下命令查看本次启动时间及监听端口：

```sh
systemctl show meshtasticd -p ActiveState -p MainPID -p ExecMainStartTimestampMonotonic
busybox netstat -lnt | grep ':4403'
```

`ExecMainStartTimestampMonotonic` 是程序本次启动相对于系统启动的微秒数。若服务较早启动但 ONLINE 仍延迟，继续对照应用显示的 TCP / Sync 耗时和服务日志定位；应用刷新周期为 150 ms，当前两轮后台连接尝试之间约等 3 秒，不能将几分钟延迟都归因于这个间隔。

恢复原依赖：复制 `.before-local-start` 备份覆盖原服务，再执行 `systemctl daemon-reload`。本次仅提供服务配置修正，不修改 Meshtastic 协议或 RadioLib，也不需要重新编译应用或 daemon。

## 离线地图

地图页默认从 `/usr/share/meshtastic/maps` 读取 PNG 瓦片，也可以用环境变量指定其他目录：

```sh
export MESHTASTIC_MAP_DIR=/data/maps/meshtastic
```

应用随包附带简化的 Z2 全球概览：16 张 256×256 PNG，共 91,359 字节（约 89 KiB），安装到 `/usr/share/meshtastic/basemap`。首次打开 Map 即可离线显示，无需下载工具或等待联网；保存的街道级地图缺失时，使用已有低级别底图放大显示，并保留原来位置和缩放级别。底图源为 Natural Earth 1:110m 公有领域数据，包含简化陆地、国家轮廓和大洲标注。来源、版本和校验值见 `assets/world-map/ATTRIBUTION.txt`，可用 `tools/generate_world_map.py` 重新生成；普通编译安装直接使用已生成文件，不需要联网或 Pillow。

地图上下拖动以 Web Mercator 南北边界为限，限制的是整个可见区域，快速拖动和惯性滑动也不会露出越界空白；东西方向支持跨 ±180° 经线循环。旧版保存的越界视图会自动调整到有效范围。竖屏高度超过 Z2 世界底图高度时，等比放大已有瓦片填满视口，不额外下载地图。瓦片网格根据视口大小计算，最多 8×8 张，缩放及横竖屏切换后重新计算边界。

地图页 `Offline maps` 面板中的 `Download range` 提供四个选项（已有用户保留上次选择）：

- `World overview (Z2-5)`：新安装默认选择，可选下载更丰富的全球概览，共 1,360 张瓦片；低级别先完成。不需要街道细节时无需下载 Z10 以上层级。
- `Nearby streets (~10 km)`：下载地图中心附近约 10 公里宽的区域，Z10–Z15；没有节点位置和已保存视图时使用深圳示例区域中心。
- `Area overview (Z10-13)`：下载整个节点区域或深圳示例区域的概览。
- `Area streets (Z10-15)`：下载上述区域的完整街道层级。

深圳示例范围为东经 113.70–114.65、北纬 22.38–22.92，概览 473 张、街道 6490 张；该范围中心附近约 10 公里街道地图为 121 张。其他位置的瓦片数量随边界变化。优先下载低缩放级别和各级别的区域中心；每约 2 秒检查当前画面附近的瓦片，只有实际变化时才刷新，其他地区或层级的下载不会重绘当前地图，隐藏地图也延后刷新。进度显示可用瓦片数、失败数、平均下载速度和预计剩余时间；剩余时间只是基于当前进度的估算。下载文件默认写入 `$HOME/.local/share/meshtastic/maps`，也可以指定可写目录：

```sh
export MESHTASTIC_MAP_DOWNLOAD_DIR=/data/maps/meshtastic
```

瓦片服务默认使用 `https://tile.openstreetmap.de`，可用 `MESHTASTIC_TILE_SERVER` 改成设备所在网络允许的兼容服务。应用优先使用 `curl`，没有时使用 `wget`。部分 BusyBox `wget` 构建会调用外部 `openssl` 完成 HTTPS，出现缺少 `openssl` 的错误时需要加入该程序。带内置 TLS 的 wget 可直接使用，应用由实际下载结果判断是否成功。没有下载工具时，地图仍可读取手动复制的瓦片。
地图总大小取决于所选范围、层级和瓦片内容。下载过程中可以点击同一个按钮停止，已经完成的瓦片会保留，下次点击会继续复用缓存。使用 curl 时最多 4 路、wget 时最多 2 路下载；每批最多 50000 张以限制内存占用。缓存接受完整的 256×256 PNG，包括小于 512 字节的纯色瓦片。请遵守所选地图服务的访问频率和署名要求。

已下载瓦片在停止、退出应用后保留；再次下载会跳过有效缓存。地图中心、缩放级别和下载范围选项保存在下载目录的 `view.conf`，下次启动自动恢复。旧版没有该文件时，会从已有瓦片寻找初始显示位置。显示地图依次查找手动地图目录、下载目录和预装底图，已有下载优先使用。

`Zoom + / −` 在 Z2–Z18 间缩放。缺少目标层级时，裁取并放大最近的已有低层级瓦片；只有预装 Z2 也能放大，不会因为缺少 Z3 就停住。界面显示 `Enlarged Z2 map` 等提示：放大概览不会增加街道细节，下载到当前层级或更清晰的父层级后自动替换。没有任何可用底图时才提示下载。

支持单指拖动和地图区域内的双指捏合。双指操作时先显示目标 Z 值，全部松手后应用缩放，地图中心保持不变；取消、切页或改变窗口大小会取消未完成的缩放。只有两个触点均落在地图绘图区时才接管输入，Settings、其他页面、地图按钮及下载面板仍使用原生单点控件处理。

应用固定关闭 LVGL 的全局 `LV_USE_GESTURE_RECOGNITION`，避免旧版 Wayland 手势路径丢失坐标而导致下拉框无法选择。`src/map_touch.c` 使用独立的 Wayland touch 订阅实现地图捏合，不替换 LVGL 的触摸回调、不修改共享驱动文件。同步 `apps/app_meshtastic` 后重新构建即可；无需同步 `lv_port_linux/lvgl`。地图双指操作仍要求触摸屏和合成器实际提供多点事件，单点屏使用缩放按钮。

拖动结束后按新位置加载周边瓦片，可以持续浏览世界；跨越 ±180° 经线时自动环绕，节点标记也按相同规则定位。显示对象最多为周边 5×5 块瓦片，放大时只生成这些 256×256 小块（像素缓冲上限约 6.25 MiB），不会生成整幅高分辨率世界地图。退出后保留位置和放大级别。

瓦片目录使用常见的 Web Mercator 结构：`{zoom}/{x}/{y}.png`，单张瓦片为 256×256 像素。例如：`/usr/share/meshtastic/maps/12/3432/1680.png`。缺少瓦片时仍显示节点位置和下载提示。

可选下载底图默认使用 OpenStreetMap，预装概览使用 Natural Earth；地图页保留来源署名。下载瓦片和预装底图分开存放，更新应用不会删除下载缓存。

## 构建

在已有 Buildroot SDK 的 Ubuntu 环境中：

```sh
cd apps/app_meshtastic
cmake -S . -B build -GNinja \
  -DCMAKE_TOOLCHAIN_FILE=../../lv_port_linux/cmake/buildroot_cross_compile_setup.cmake \
  -DLV_PORT_LINUX_BUILD_DIR="$PWD/../../lv_port_linux/build"
cmake --build build --target app_meshtastic
```

运行预览：

```sh
./build/app_meshtastic -b WAYLAND -w -W 568 -H 1232
./build/app_meshtastic -b WAYLAND -w -W 1232 -H 568
```

安装入口由 CMake 提供，图标位于 `assets/app-meshtastic-256.png`。目标机需要运行中的 meshtasticd、Wayland、xkbcommon 和 C++ 运行库。

发送状态 `Accepted / delivery unconfirmed` 只表示 meshtasticd 接受请求，不表示对方收到。20 秒未收到本机 QueueStatus 时显示 `No response / delivery unknown`，迟到的结果可以修正该状态；应用不自动重发未知结果的消息，避免重复发送。

文本消息使用系统随机源分配非零 32 位包编号，避免应用重启或两块板同时使用从 1 开始的编号，被固件去重后出现“有 ACK 但没有新正文”。编号不依赖设备时钟。`Peer acknowledged` 仅表示收到对端节点的确认，不代表对方用户已读或对方应用已经显示。路由错误 5 表示重传次数耗尽，界面显示 `Unconfirmed / retry limit reached`，不把它解释成确定未送达。

应用处理 `ROUTING_APP` 回执，按 `Data.request_id` 关联发送记录。本机或目标节点返回 NAK 后显示失败原因；Error 39 显示 `Failed / peer public key missing`，迟到的 QueueStatus 不会覆盖失败。私聊收到目标节点的成功 ACK 才显示 `Peer acknowledged`（不代表已读）；本机回执、中继 ACK、群聊回执不算私聊送达。固件标记为无效或无法验证的 ACK proof 不用于更新状态；普通无 proof 的 ACK 按标准回执处理，不宣称加密身份验证。

群聊请求 `want_ack`，收到 QueueStatus 成功后显示 `Broadcast accepted / waiting for mesh relay`。固定版本固件听到其他节点转发原消息时，由本机生成隐式成功 ACK，其来源和目的节点均为本机，`relay_node` 可携带中继信息；应用按原消息编号接受该回执，显示 `Mesh relay acknowledged`，不把它误当作普通入队通知过滤。20 秒未收到确认则显示 `delivery unknown`，迟到的有效 ACK 可更新该状态。没有确认不等于接收端没有收到；中继确认也不代表全部节点收到或用户已读。

针对当前固定的 `v2.8.2.d5f1619` 固件，Nodes 刷新仍可发送其已支持的 `ToRadio.heartbeat.nonce=1`，请求守护进程广播本机 NodeInfo/公钥并请求回复。自动私聊预检查也复用该入口，与手动刷新共用 60 秒广播限流；多个联系人缺公钥时合并请求。此 nonce 行为是该固件实现的功能，不能视为所有版本通用的广播命令。固件仍执行空口占用和回复限流，因此请求发出不等于交换完成。刷新不修改频道密钥或 PKI 配置。

打开私聊时，已有对端公钥则直接使用；否则先读取 meshtasticd 的节点数据库，确认仍缺少公钥才请求广播交换，并约每 3 秒通过本机 TCP 回读节点资料。只依据守护进程的 `FromRadio.node_info` 确认公钥可用，空口 NodeInfo 仅触发回读；名字未变化但公钥变化也会回读，防止忽略首次公钥同步。对话标题显示 Checking / Getting / Peer key available / Peer key unavailable；“公钥可用”不表示对端在线或双方密钥已完成身份验证。

缺公钥时点击发送，正文先保留在应用内，显示 `Getting peer key / not sent yet`，拿到公钥后只发送一次。最多同时等待 8 个目标，90 秒内未取得公钥或连接断开则标记 `Not sent / retry when ready`；退出重开也不会自动补发这类未发送正文。已经交给 daemon、结果未知或已失败的消息不自动重发。daemon 仍返回公钥错误 39 时自动重新获取资料，错误 35 时自动请求广播本机资料；这类已提交消息须在交换后由用户重新发送。对端的 meshtasticd 可以自动回应请求，但对端离线、限流、身份策略拒绝或射频不通时仍可能获取失败。

普通频道群聊不等待节点公钥，继续使用频道共享密钥；`AQ==` 是公开默认频道密钥的简写标识。本机 licensed 模式沿用 daemon 的非 PKI 行为，不强制公钥预检查。

节点列表使用该固件的 `want_config_id=69421` 单独读取，不重载频道和整套设置。收到新的 `NODEINFO_APP` 名称、Short name 或角色后，会合并短时间内的通知并自动回读节点数据库，最短回读间隔 2 秒；更新同一节点 ID 对应的列表、联系人和聊天头像，不必再次手动刷新。界面采用 meshtasticd 接受并保存的资料，不直接用空口声明覆盖身份；Settings 中未保存的编辑会保留。60 秒广播限流与本机列表回读是两件事。节点读取和配置保存按顺序执行，避免重叠请求。

## 后端回归检查

测试覆盖公开/私聊的 TCP 目标地址、频道隔离、同名节点、私聊回包归类、重复包、发送超时和迟到结果、缓存替换与损坏文件、protobuf 零值、省略字段、非零主频道、未编辑字段保留、保存拒绝、半包粘包和重启后回读。协议字段对照 `meshtastic/firmware` 标签 `v2.8.2.d5f1619`（`d5f16191ca28b01b5024f590f04a67f25d66f1b1`）。在有 C++17 编译器的 Linux 主机运行

```sh
c++ -std=c++17 -Wall -Wextra -pthread tests/backend_regression.cpp -o /tmp/mesh-backend-regression
python3 tests/test_backend_tcp.py /tmp/mesh-backend-regression
python3 tests/test_key_exchange.py /tmp/mesh-backend-regression
```

公钥 TCP 测试覆盖已有公钥直接发送、本机数据库已有公钥但界面尚未获取、延迟自动交换、多个私聊合并请求、超时、断线，以及获取公钥期间群聊不受阻塞。单元回归另外覆盖未经 daemon 确认的空口公钥、无效公钥、期限之后才到达的公钥、licensed 模式和重复提交防护。

聊天记录持久化测试会启动多个独立进程，验证正常退出/异常退出后的恢复、补收去重、群聊与私聊隔离、已读与发送结果、500 条上限、不同连接目标隔离、损坏文件备份和存储失败重试：

```sh
c++ -std=c++17 -Wall -Wextra -pthread tests/history_regression.cpp -o /tmp/mesh-history-regression
python3 tests/test_history.py /tmp/mesh-history-regression
```

界面测试使用真实 LVGL 和模拟后端，覆盖会话隔离、联系人搜索/直接打开、发送后草稿清理、UTF-8 字节限制、滚动未读、隐藏列表延后刷新、节点详情/重排/消失/返回位置、320×480 / 480×320 小屏及横竖屏键盘布局，以及预装底图离线首屏、缺层放大、双指缩放、缩放后单指拖动、日期变更线、下载中刷新和视图恢复。Wayland 专项测试以模拟的合成器事件检查原生点击和地图手势的隔离，覆盖静止触点、大编号触点、捏合、取消、抬指和触点上限。运行时会在构建目录生成 PPM 预览图（使用模拟数据，不代表实机连接验证）：

```sh
cmake -S tests -B build-ui-tests -GNinja
cmake --build build-ui-tests --target chat_ui_test map_touch_test wayland_keyboard_test
ctest --test-dir build-ui-tests --output-on-failure
```

外置键盘回归直接编译实际 Wayland 键盘驱动，模拟合成器/XKB 边界，检查快速输入、按键重叠、Shift 先释放、UTF-8、Shift+Tab、长按、失焦取消和拔插；界面测试通过 LVGL 输入设备验证编辑、按钮操作、屏幕键盘交替使用、四种横竖屏尺寸的焦点范围。测试不代替目标板 USB/蓝牙及中文输入法实测。

地图边界回归使用实际预制底图，覆盖旧的南极视图、南北边界、快速拖动/惯性、程序滚动、五种视口尺寸、缩放、跨经线和重新打开；检查瓦片覆盖整个视口且没有越界占位格，并生成 `map-boundary-portrait.ppm` 和 `map-boundary-landscape.ppm` 预览。

下拉框回归通过 LVGL 单点输入验证 Settings 六个选择框：四种横竖屏尺寸、小幅触点偏移、按住时后台刷新、长列表拖动与末项选择、点击外部收起，以及 Apply 提交值和等待回读期间的显示。

`map_touch_test` 直接编译实际单点触摸驱动和应用地图手势模块，模拟 Wayland 事件，在四种横竖屏尺寸下执行 192 次 Settings 下拉框选择，并检查地图缩放后回到 Settings 的选择、地图下载下拉框、手势取消、切页和额外触点。可通过 `MESHTASTIC_TEST_TOUCH_SOURCE` 编译宏指定旧版 `lv_wayland_touch.c` 做兼容性对照；该源文件引用的私有头文件必须与其配套。测试不替代目标板触屏验证。

页面导航回归覆盖四种横竖屏尺寸、48 次快速 Nodes → Chat → Channels 点击、48 次触点不移动的 Nodes 刷新、设备重新同步与节点列表重建、屏幕外地图控件的焦点恢复、卡片与子控件触点、搜索键盘及滚动边界；同时核对活动 Tab、选中按钮与实际页面位置一致。

点击刷新回归通过真实 LVGL 按下/松开输入，覆盖节点卡片、联系人、频道及地图标记在手指静止期间收到后台更新的情况。列表和地图在按住或滚动时延后重建，松手后处理待更新数据；频道及地图标记绑定固定编号，避免缓存复用或节点重排后点错对象。四种横竖屏尺寸还验证节点详情折叠、私聊、发送、设置分类/返回、顶部浮层入口、连接/断开、Apply 防重复与地图缩放。测试使用模拟后端，不会实际发送消息或修改设备配置。

地图缓存与下载范围保护检查（含全球 Z2–Z5 的 1,360 张覆盖、去重、下载顺序和范围选项保存）：

```sh
c++ -std=c++17 -Wall -Wextra -pthread tests/map_downloader_regression.cpp -o /tmp/mesh-map-regression
/tmp/mesh-map-regression "$PWD/assets/app-meshtastic-256.png" /tmp
```
