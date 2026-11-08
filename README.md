# eink_Project：工程说明

更新日期：2026-11-08。主控为 ESP32-C3 SuperMini，屏幕为 OSPTEK EPD037A02 / JD7601，使用配套八针驱动底板。

上电保留屏幕当前画面，显示任务等待新图片。手机或电脑连接 Wi-Fi AP 后，在设备网页选择图片、预览六色效果，点击确认后上传到 `image` 分区；整帧保存成功后刷新屏幕，完成后屏幕休眠，等待下一次上传。GPIO8 板载 LED 每秒切换一次。BLE 和 ADC 采样尚未接入。

## 1. 目录与职责

```text
eink_Project/
├── README.md                       工程、接线、图片资源与迁移说明
├── AGENTS.md                       编码、分层与简化规则
├── CMakeLists.txt                  ESP-IDF 工程入口
├── sdkconfig.defaults              可随 Git 携带的默认配置
├── partitions.csv                 自定义分区表，图片区 200KiB
├── main/
│   └── main.c                      硬件初始化、创建任务、LED 任务
├── components/
│   ├── BSP/
│   │   ├── EINK/                   JD7601 驱动、参数校验及底层错误处理
│   │   ├── LED/                    板载 LED 驱动
│   │   ├── NVS/                    NVS 初始化及错误处理
│   │   ├── WIFI/                   AP 热点、DHCP 与连接事件日志
│   │   ├── HTTP/                   网页、上传与状态接口
│   │   └── IMAGE/                  图片分区存储、状态及显示通知
│   └── Middleware/
│       ├── SYS/mysys.h             主程序的汇总头文件
│       └── EINK_TASK/
│           ├── eink_task.c         墨水屏任务入口
│           └── eink_task.h
├── image/                          本地原图、预览、RAW 帧和转换记录，不纳入 Git
├── tools/                          本地图片生成与帧格式测试工具，不纳入 Git
├── web/                            网页、浏览器六色转换与上传脚本
└── .vscode/                        本机编辑器与 ESP-IDF 扩展配置
```

文档集中在工程根目录；`BSP/EINK/` 和 `Middleware/EINK_TASK/` 不放 Markdown 文档。

依赖方向为 `main → Middleware → BSP → ESP-IDF`。固件运行时的参数校验、设备状态检查、SDK 返回值处理和错误日志都由 BSP 负责；Middleware 和 `main` 直接组织业务，不重复校验。详细编码规则见 [AGENTS.md](AGENTS.md)。

### 启动与任务

1. `app_main()` 初始化 NVS、LED、屏幕 SPI 和图片分区；此时不复位屏幕控制器、不执行刷屏。
2. 在 `main` 创建 `LED_Task`：栈 2048 字节、优先级 1，每秒切换 LED。
3. 在 `main` 创建 `EINK_Task`：栈 4096 字节、优先级 2，将句柄保存到 `image_task_handle`，任务阻塞等待保存完成通知。
4. 启动 Wi-Fi AP，在热点启动事件中启动 HTTP 服务。
5. 网页确认上传后，HTTP 按块写入 `image` 分区；整帧写完才提交保存标记并通知显示任务。
6. `EINK_Task` 调用 BSP 完成控制器唤醒、写屏、刷新和屏幕休眠，随后继续等待。

`EINK_Deep_Sleep()` 只让屏幕休眠，ESP32 保持热点和 HTTP 服务。SPI 总线只初始化一次，下次收到图片时复位控制器再刷新。HTTP 上传和显示通过状态串行使用同一分区：接收、等待显示或刷新期间返回 409 拒绝新上传。

`nvs_init()` 位于 `BSP/NVS/bsp_nvs.c`，启动 Wi-Fi 前调用一次。`mysys.h` 汇总主程序所需接口，`main.c` 只包含它。

### Wi-Fi AP 热点

AP 模块位于 `components/BSP/WIFI/`，参考本机 `参考源码/4_Program/v5.5.6/23_WIFI_AP` 的初始化顺序，适配 ESP32-C3 与 ESP-IDF 6.1。

| 参数 | 当前设置 |
| --- | --- |
| 模式 | `WIFI_MODE_AP`，由 ESP32 发出热点 |
| 热点名称 | `EINK-AP` |
| 连接密码 | `qwer123456` |
| 无线信道 | 1，2.4GHz |
| 认证方式 | WPA2-PSK |
| 最大接入数量 | 2 台设备 |
| 设备 IP / 子网 | `192.168.4.1/24`，沿用 SDK 默认 AP 接口 |
| 地址分配 | AP 默认 DHCP 服务自动分配客户端地址 |

参数集中在 [bsp_wifi_ap.h](components/BSP/WIFI/bsp_wifi_ap.h)。初始化入口为 `WIFI_AP_Init()`，启动时调用一次；初始化错误由 BSP 记录并停止后续 AP 初始化。AP 启动事件调用 `HTTP_Server_Init()`，随后可访问设备网页；连接回调不调用显示接口。

编译并完整烧录后，在手机或电脑中搜索 `EINK-AP`，输入密码连接。客户端 IP 使用自动获取，串口日志可查看热点启动、设备接入和断开状态。手机提示“无互联网连接”时选择保持连接，以便访问本地设备。

### 网页选图、预览与上传

HTTP 模块位于 `components/BSP/HTTP/`，网页和脚本在 `web/`，通过 BSP 的 `EMBED_TXTFILES` 编入应用分区；网页不依赖外网资源。图像缩放、构图、RGB 六色匹配和 Floyd–Steinberg 抖动在手机或电脑浏览器执行，设备不解码 JPEG。

1. 编译并完整烧录当前工程，手机或电脑连接 `EINK-AP`，密码 `qwer123456`。
2. 浏览器打开 `http://192.168.4.1`，选择本地图片。
3. 选择完整显示或填满裁剪，在原图上单指移动、双指缩放和旋转；电脑支持拖动和滚轮缩放，也可使用滑条。缩放支持 25%～400%，旋转支持 0.1° 调节和左右 90° 快捷按钮。“重置调整”恢复居中、100% 和 0°，保留当前构图模式和色彩选项。双指操作以手指中点为中心，松开一指后可以继续单指移动。
4. 亮度支持 -100%～100%，对比度和饱和度支持 0%～200%；“重置色彩”恢复 0%、100%、100%，同时将抖动强度恢复为 100%。色彩调整在浏览器内对照片像素执行，画布留白保持白色。选择新图片时恢复位置、缩放、旋转和色彩默认值。
5. 六色转换使用 RGB 最近色匹配和完整的 Floyd–Steinberg 误差扩散，照片默认 100% 抖动保留渐变层次。抖动可开关，强度支持 0%～100%；手动调低会减少颗粒，同时使色块更明显。预览墨色仍是近似值，传输压缩只作用于预览完成后的原生帧，不改变颜色、像素或分辨率。
6. 点击“确认上传并刷新”，浏览器将原生帧无损 RLE 压缩；压缩不能减小时直接发送 RAW。设备还原后的内容始终是 172800 字节原生帧，与预览逐像素一致。选择图片和调整预览都不会自动上传。
7. 页面独立显示空闲、传输中、保存中、等待刷图、刷图中、已完成及错误状态。传输时显示字节数和百分比，保存中、等待刷图和刷图中使用持续滚动的条纹进度条；完成或报错后隐藏进度条。后台每秒查询状态时保持“重试连接”按钮外观稳定，点击后仍由查询入口阻止重复请求。屏幕刷新约需几十秒，完成后可继续上传。

错误详情包含失败阶段、错误码和处理建议，不会被图片调整提示覆盖。状态查询超过 8 秒显示“状态查询超时”；上传请求超过 60 秒区分“图片传输超时”和“图片保存响应超时”。连接中断或浏览器超时后，页面提示查询设备结果，不将其直接视为设备已停止刷图。点击“重试连接”重新查询真实状态，成功后更新状态并清除旧错误。

HTTP 服务的单次接收等待设为 15 秒，允许手机发送过程中短暂停顿；这是一次 socket 读取的等待上限，不是整张图片的上传总时限。超时或连接中断时，BSP 输出接口路径、已接收/应接收的传输字节数、本次与累计接收等待，以及 SDK 返回值，区分请求体尚未开始和接收中途停止。SDK 日志中的 errno 11 对应接收等待超时，104 表示连接被对端重置；延长等待不会提升吞吐速度，无法恢复已重置的连接。HTTP 服务在等待请求体期间仍占用服务任务，其他页面的状态查询可能需要等待。

进度按本次实际传输字节计算。保存成功后显示传输大小、浏览器测得的上传与保存总耗时，以及设备的擦除、接收、写入耗时；这些耗时不包含屏幕刷新。接收数据累计满 16KiB 后才写 Flash，最后写不足一块的数据，避免每个 TCP 小分片都单独写入。

成功日志将网络数据标为“传输接收 N 字节”，原生帧保存量由 IMAGE 日志单独记录为 172800 字节；接收测速只显示实际传输量，不表示已还原或保存图片。

接收参数采用 `CONFIG_LWIP_TCP_WND_DEFAULT=23040`（16 个 1440 字节 MSS）和 `CONFIG_LWIP_TCP_RECVMBOX_SIZE=18`，同时写入当前配置和 `sdkconfig.defaults`。按 SDK 的窗口/MSS+2 规则配套接收邮箱，扩大上传过程中可缓存的数据量；参数配置参考 [乐鑫 Wi-Fi 接收性能说明](https://docs.espressif.com/projects/esp-idf/en/v6.1-rc1/esp32c3/api-guides/wifi-driver/wifi-performance-and-power-save.html)。TCP 发送窗口和 Wi-Fi 射频参数沿用现有配置。

本工程不使用 `ESP_HTTP_SERVER_EVENT`，通过 `CONFIG_HTTPD_ENABLE_EVENTS=n` 关闭每次收包向全局事件队列的额外投递；网页状态仍由 BSP 的图片状态接口提供。上传结果增加收包次数、最长单次接收等待、等待至少 50ms 的慢收包次数，并显示按实际传输字节和累计接收耗时计算的 KiB/s。仅有一个 Wi-Fi 接入设备时返回 RSSI；多设备或查询失败时为 null，网页不显示信号数值。接收耗时包含 `httpd_req_recv()` 内等待和处理，单凭该耗时不能区分无线链路、TCP 发送节奏和 SDK 内部开销，需结合新增数据与同图复测确认。

`CONFIG_LWIP_TCP_TMR_INTERVAL=50` 将 TCP 定时处理周期设为 50ms；本地 SDK 的 `tcp_fasttmr()` 会处理待发送的延迟 ACK，因此该设置用于减少小批量上传时可能遇到的 ACK 等待。初始重传超时 `CONFIG_LWIP_TCP_RTO_TIME` 仍为 1500ms。周期缩短会增加活跃连接期间的定时处理频率，实际是否解决当前手机上的慢收包需复测，不能仅凭最长 1.49 秒等待判断已经发生重传。

### 同图接收测速

选择图片并完成预览后，可先点击“传输测速”，再点击“确认上传并刷新”。两个按钮使用完全相同的原生像素和无损编码数据；测速接口只接收并丢弃请求体，不解码、不擦写图片分区，也不通知显示任务，返回的擦除、写入耗时均为 0。网页显示 TCP 周期，便于确认当前固件已使用 50ms 设置。设备接收图片或刷图时不可发起测速。

若仅接收测速很快、正常上传仍慢，进一步检查解码和分块写 Flash 对接收节奏的影响；若两者都慢，优先检查浏览器、TCP 和无线链路。可以在同一手机的不同浏览器上发送同一张图进行对比。此步骤不调整图像颜色、抖动强度或分辨率。

`POST /api/image` 的 `Content-Type` 为 `application/octet-stream` 时接收完整 RAW，为 `application/x-eink-rle` 时接收压缩帧。RLE 控制字最高位为 0 时，后面跟低七位加 1 个字面量字节；最高位为 1 时，将后面一个字节重复低七位加 3 次。BSP 在接收入口检查解码长度和原生色码；控制字、字面量和重复值允许跨 TCP 接收边界。只在整帧还原并保存成功后提交标记、通知显示任务。

驱动每个 BUSY 等待阶段最多 60 秒；发生超时时保留 `ESP_ERR_TIMEOUT`，通过 `error_stage=refresh` 上报为“屏幕刷图超时”。Flash 保存、接收和初始化失败也上报对应阶段，详细底层错误仍由 BSP 记录。

| 接口 | 功能 |
| --- | --- |
| `GET /` | 返回网页 |
| `GET /app.js`、`GET /image.js` | 返回界面逻辑及图像处理脚本 |
| `GET /api/status` | 返回 idle / receiving / queued / refreshing / done / error、接收字节数、保存标记、error 错误码及 error_stage 失败阶段 |
| `POST /api/image` | 接收 RAW 或无损 RLE，成功保存后返回 202、接收保存耗时并触发显示 |
| `POST /api/transfer-test` | 接收并丢弃最多 172800 字节，返回 200 和纯接收耗时，不保存或刷图 |

BSP HTTP 入口校验整帧长度，BSP IMAGE 接收入口逐块检查原生色码。错误长度、非法色码、接收中断或 Flash 写入失败都不会通知显示任务。设备忙时上传返回 409；部分接收失败时关闭连接，丢弃未完成的请求数据。

### image 分区数据布局

图片分区为 200KiB：前 4KiB 扇区用于保存标记，RAW 从分区内偏移 `0x1000` 开始，占 172800 字节。整帧写入成功后，最后提交 8 字节图片头（magic 和长度）；断电或接收中断留下的未完整图片没有有效保存标记。

这是单张图片存储：确认新上传会覆盖原保存数据，失败时可重新上传，屏幕继续保留原有画面。上电只读取保存标记，不自动显示已保存的图片。

HTTP 使用静态 16KiB 输出缓冲和 8KiB 压缩输入缓冲；显示任务将 Flash 图片映射为只读地址，再由驱动按 4096 字节复制到 DMA 缓冲。映射在同步写屏结束后释放，C3 RAM 中不分配整帧缓存。

## 2. 硬件接线

IO 以 2026-11-02 的主控原理图为准，原图见 [主控 IO 映射](../../硬件设计/原理图/主控IO映射_2026-11-02.png)。

### 屏幕底板 CN1

下表是配套八针驱动底板 CN1 的针号，按实物丝印确认接口方向。

| CN1 针号 | 信号 | ESP32-C3 | 代码宏与作用 |
| --- | --- | --- | --- |
| 1 | BUSY | GPIO3 | `EINK_BUSY_GPIO`，输入，低电平忙、高电平空闲 |
| 2 | CS | GPIO7 | `EINK_CS_GPIO`，SPI 片选，低电平有效 |
| 3 | DC | GPIO1 | `EINK_DC_GPIO`，0 为命令、1 为数据 |
| 4 | RST | GPIO10 | `EINK_RST_GPIO`，低电平复位 |
| 5 | SDA / MOSI | GPIO6 | `EINK_SDA_GPIO`，SPI 数据输出 |
| 6 | CLK / SCK | GPIO4 | `EINK_CLK_GPIO`，SPI 时钟 |
| 7 | 3V3 | 3V3 | 屏幕底板使用 3.3V |
| 8 | GND | GND | 与主控共地 |

GPIO 宏集中在 [eink.h](components/BSP/EINK/eink.h)。更改实物接线时，同步修改宏并重新编译。

- 屏幕的 SDA 是 SPI MOSI，无需 MISO。裸屏 32 针 FPC 要连接配套底板，不能直接按八针接口接 GPIO。
- 软件采用四线 SPI，配套底板的 `BS0` 已下拉为低电平。
- BUSY 极性按配套示例采用“0 忙、1 空闲”；资料描述存在矛盾，更换底板或屏幕后应结合实物确认。
- 自制底板的升压、电源外围和 FPC 接口以 EPD037A02 配套原理图为准。

### 主控 U1 与预留引脚

U1 是 SuperMini 模块针号，与 CN1 针号不同。

| U1 针号 | GPIO / 电源 | 原理图网络 | 当前用途 |
| --- | --- | --- | --- |
| 1 | GPIO5 | 未外接 | 预留 |
| 2 | GPIO6 | eink_SDA | 屏幕 MOSI |
| 3 | GPIO7 | eink_CS | 屏幕片选 |
| 4 | GPIO8 | 未外接 | SuperMini 板载 LED，低电平点亮 |
| 5 | GPIO9 | 未外接 | 保留开发板启动/下载功能 |
| 6 | GPIO10 | eink_RST | 屏幕复位 |
| 7 | GPIO20 | 未外接 | 预留 |
| 8 | GPIO21 | 未外接 | 预留 |
| 9 | GPIO0 | ADC_BAT | 仅预留电池采样，尚未启用 ADC |
| 10 | GPIO1 | eink_DC | 屏幕命令/数据选择 |
| 11 | GPIO2 | 未外接 | 预留 |
| 12 | GPIO3 | eink_BUSY | 屏幕忙闲输入 |
| 13 | GPIO4 | eink_CLK | 屏幕时钟 |
| 14 | 3V3 | 3.3V | 3.3V 电源网 |
| 15 | GND | GND | 共地 |
| 16 | 模块 5V 引脚 | V_IN | 供电方式按完整电源原理图确认 |

旧飞线样机的 DC=GPIO0、RST=GPIO1 已不适用；烧录这份配置前应同步改线。旧接线的点屏成功记录不代表这份新接线已经上板验证。后续实现 ADC 前再核对分压阻值、输入范围和完整电源电路。

板载 LED 接口为 `LED_Init()` 与 `LED_State(true/false)`，定义见 [led.h](components/BSP/LED/led.h)。GPIO8 不应同时分配给其他外设。

## 3. BSP 显示接口与帧格式

| 接口 | 用途 |
| --- | --- |
| `EINK_Init()` | 启动时初始化一次 SPI 和引脚，保留当前画面 |
| `EINK_Fill(color)` | 显示一种原生颜色 |
| `EINK_Show_Bars()` | 沿帧扫描方向显示六色色条 |
| `EINK_Show_Image(image, length)` | 自动唤醒并显示 172800 字节 RAW，返回是否刷新成功 |
| `EINK_Deep_Sleep()` | 让屏幕休眠并保留画面 |

驱动入口保留指针和帧长度检查，接收的像素色码由 BSP IMAGE 检查。控制器初始化推迟到写屏时，休眠或通信失败后的下一次写屏会重新复位控制器；SPI 初始化失败时不操作屏幕。

| 参数 | 当前值 |
| --- | --- |
| 厂商标称分辨率 | 480×720 |
| 本工程横屏尺寸 | 720×480 |
| SPI | `SPI2_HOST`，mode 0，2MHz |
| 像素格式 | 每像素 4 bit，每字节存两个像素，高四位先发送 |
| 扫描行跨度 | 720 像素，即 360 字节 |
| 整帧大小 | 480 行，共 172800 字节 |
| DMA 缓冲 | 4096 字节，不在 C3 RAM 中分配整帧 |
| BUSY 轮询 / 超时 | 每 10ms 检查一次，每个等待阶段最多 60 秒 |

原生色码：黑 `0x0`、白 `0x1`、黄 `0x2`、红 `0x3`、蓝 `0x5`、绿 `0x6`。

以接口和底板 UP 标记朝上作为横屏观看方向，传输从右下角开始，从右向左、从下向上展开。生成器将逻辑图像旋转 180° 后，保持每行 720 像素打包。误用 480 像素扫描行宽会导致条纹和重复画面。

图片和纯色色块共用 DMA 分块发送函数。每块复制到 DMA 内存后同步发送，返回前不覆盖缓冲，也不改写调用者图像。刷新命令顺序沿用厂商示例：`0x10` 写入 → `0x04` 高压上电 → `0x12` 刷新 → `0x02` 高压断电；休眠使用 `0x07 / 0xA5`。

此前一次色块测试中，传输约 0.69 秒、刷新流程约 28.93 秒，总计约 29.62 秒。刷新耗时会受图片和温度影响；Flash 的 80MHz 与屏幕 SPI 的 2MHz 是独立配置。

## 4. 本地 image 文件夹与图片工具

工程根目录 [image/](image/) 保存本地原图、六色预览、RAW 测试帧和来源记录，已被 `.gitignore` 忽略。当前固件改为显示网页上传的数据，不再嵌入这些固定图片，正常编译不依赖 `image/`、Python 或图片处理库。

- `kame_house_source.jpg`、`kame_house_crop.png`：源图片及构图参考。
- `kame_house_landscape.png/.raw/.json`：六色预览、原生帧和来源/哈希记录。
- `color_test_landscape.png/.raw/.json`、`color_test_panel_reconstruction.png`：色阶图及扫描映射测试夹具。
- `tools/generate_kame_house_image.py`、`tools/generate_eink_color_test.py`：本地图片转换脚本。
- `tools/test_eink_frame.py`：固定字节偏移和已保存资源的一致性检查。

这些 Python 工具仅作本地开发检查，与网页操作和固件运行无关。需要运行时，在单独 Python 环境中安装 Pillow、NumPy；网页已包含独立的浏览器转换实现。

六色预览使用近似 RGB 墨色，没有经过实物色彩标定。龟仙屋原图来源：[LikeAPic / Kame House on Island from Dragon Ball](https://likeapic.com/en/wallpaper/kame-house-on-island-from-dragon-ball-4359/3440x1440/)，来源与 SHA-256 保留在本地 JSON 中，图片来源与驱动代码许可分别记录。

## 5. 编译与换电脑

当前工程使用 ESP-IDF 6.1.0 / `v6.1`，目标为 `esp32c3`。新增模块或更改依赖后，同步修改所属组件的 `CMakeLists.txt`。

在 VS Code 中打开工程根目录，通过 ESP-IDF 扩展选择 SDK 环境、确认目标，然后编译。需要下载到实物时，再选择实际串口并烧录；编译成功不等同于屏幕功能已验证。

| 默认配置 | 值 |
| --- | --- |
| Flash 模式 / 采样 | QIO / STR |
| Flash 频率 / 容量 | 80MHz / 4MB |
| CPU 频率 | 160MHz |
| FreeRTOS tick | 1000Hz，即 1ms/tick |
| 分区 | 自定义 `partitions.csv`，无 OTA，应用 3832KiB、图片区 200KiB |

`sdkconfig.defaults` 是首次生成配置时的默认值，不覆盖已有 `sdkconfig`。配置调整后通过扩展保存默认配置，或使用 `idf.py save-defconfig` 更新它。当前应用分区为 3832KiB，`image` 原始数据分区为 200KiB，结束地址为 `0x400000`。

QIO 已启用但配置中的 `CONFIG_ESPTOOLPY_FLASHMODE` 显示 `dio`，是当前 SDK 的启动兼容配置；bootloader 初始化后启用 Quad 模式。实际容量和 QIO 工作情况以实物启动日志为准。

### 迁移时保留与重新配置

复制源码、所有 `CMakeLists.txt`、`partitions.csv`、`sdkconfig.defaults`、`AGENTS.md` 和本文。`image/`、`tools/`、`tool/` 及所有 `.py` 文件已被 Git 忽略，需要在换电脑时单独复制；`build/`、Python 缓存、虚拟环境和旧日志在新电脑重新生成。

仅克隆 Git 仓库不会得到本地图片和 Python 工具，但已包含正常编译所需的 `web/` 及固件源码。只有要继续使用本地图片测试夹具时，才需单独复制 `image/` 和 `tools/`。

`sdkconfig`、`sdkconfig.old` 和 `build/` 被 Git 忽略；通过 Git 迁移时依靠 `sdkconfig.defaults` 生成配置。直接复制文件夹可以带上现有 `sdkconfig`。

| 本机配置 | 换电脑后处理 |
| --- | --- |
| `.vscode/settings.json` 的 `idf.currentSetup` | 通过 ESP-IDF 扩展重新选择 SDK，优先沿用 6.1.0 |
| `idf.portWin`、`idf.port` | 原设置为 COM3、COM6，按实际设备重选，避免旧值冲突 |
| `OPENOCD_USB_ADAPTER_LOCATION` | 原 USB 拓扑为 `1-8.2`，不指定调试器时可移除 |
| `clangd.path` | 改为新电脑的 clangd 路径，或使用微软 C/C++ 扩展 |
| `idf.openOcdConfigs` | 内置 JTAG 使用 `board/esp32c3-builtin.cfg` |
| `build/compile_commands.json` | 在新位置重新编译生成，不复制旧构建缓存 |

`.vscode/c_cpp_properties.json` 的 `gcc-x86` 是编辑器配置，固件目标以 ESP-IDF 的 `esp32c3` 为准。`.devcontainer/` 是可选容器模板，当前 `latest` 镜像未固定 SDK 版本；普通 Windows 开发无需 Docker。

可选地在 ESP-IDF 扩展打开的终端使用：

```powershell
idf.py build
# 只有首次建立目标或确实更换芯片时才使用 set-target，它会重新生成配置。
# 需要烧录时，将 COMx 换成实际串口。
idf.py -p COMx flash
idf.py -p COMx monitor
```

监视器用完后按 `Ctrl+]` 退出，释放串口。源码及构建不依赖项目外的“参考资料”目录，单独复制工程即可编译。

## 6. 常见问题与资料

| 现象 | 优先检查 |
| --- | --- |
| SDK、编译器或 clangd 找不到 | 本机工具路径与扩展环境是否仍沿用原电脑设置 |
| CMake 缓存目录不匹配 | 在新位置重新生成 `build/` |
| 提示找不到 ccache | 补齐 SDK 工具；暂不使用时执行 `idf.py -D CCACHE_ENABLE=0 build` |
| 网页或脚本嵌入符号找不到 | `web/` 是否完整，BSP 的 `EMBED_TXTFILES` 是否正确 |
| 图片工具缺少 PIL / NumPy | 使用安装了这些依赖的图片处理 Python 环境 |
| 编辑器找不到头文件但能编译 | 确认编译数据库属于当前工作区，再重新加载语言服务 |
| 串口被占用 | 退出监视器，重新选择实物串口 |
| BUSY 超时 | 按日志阶段检查 3.3V、共地、GPIO3、接口方向和 BUSY 极性 |
| 重复、条纹或方向错误 | 核对 720 像素行宽、360 字节跨度及打包方向 |
| 上传后刷新失败 | 查看 EINK / IMAGE 日志中的 SPI、BUSY 和 Flash 失败阶段 |

驱动参考工作区 `参考资料/屏幕/EPD037A02/epd-3.7-480x720-spi-jd7601-main/versions/EPD037A02/examples/esp32s3-epd-3.7-480x720-spi-jd7601-bringup/main/screen_driver/` 中的 OSPTEK 示例，保留原有复位、初始化、像素编码及刷新时序。

厂商仓库：[OSPTEK EPD037A02](https://github.com/osptek/epd-3.7-480x720-spi-jd7601)。原驱动 Copyright © 2026 OSPTEK，许可为 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)，适配代码保留 SPDX 署名。
