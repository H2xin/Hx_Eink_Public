# Hx_Eink

**3.7 寸成品模块版**

基于 **ESP32-C3 SuperMini** 和 **OSPTEK EPD037A02 六色墨水屏及配套驱动底板**的无线电子相框。连接设备热点后，在浏览器里选图、调整和预览，确认后上传并刷新屏幕。网页由 ESP32 提供，无需安装 App，也无需外网。

默认构建 `Power_USB` 单图版。带电池及采样电路的模块板可在 [mysys.h](components/Middleware/SYS/mysys.h) 将 `Eink_Version` 切换为 `Power_BAT`，启用本地相册和网页电量。定时轮播和 ESP32 深睡尚未接入。

## 已有功能

- 点击原图旁的“调整构图”后，可移动、缩放和旋转图片，支持手机双指操作。
- 亮度、对比度、饱和度调整，以及可调强度的六色抖动预览。
- 首次上电显示欢迎引导图；已有完整图片时上电保留原画面。
- 图片无损传输，保存到 Flash 后刷新。电池版可保存 10 张照片。
- 电池版在页尾的相框相册中选择照片，或点预览两侧的「《」「》」切换，点「更新显示」才刷到屏幕。
- 上传进度、刷屏状态、错误提示和独立传输测速。

## 快速上手

使用 **VS Code + ESP-IDF 扩展**，选择 `esp32c3` 目标和 **4 MB Flash**。本次相册更新使用 **ESP-IDF 6.1.0** 编译验证。

1. 克隆仓库后，在 VS Code 中打开 `Hx_Eink_Public` 文件夹。CMake 工程名和固件文件名使用 `Hx_Eink`。
2. 按下方接线表连接主控和屏幕驱动底板。
3. 在 ESP-IDF 扩展中选择 SDK 环境、目标芯片和实际串口，编译并烧录。首次使用需烧录完整工程，包括分区表。
4. 手机或电脑连接热点 **`Hx_Eink`**，无需密码。提示“无互联网连接”时选择保持连接。
5. 浏览器打开 **[http://192.168.4.1](http://192.168.4.1)**，选择图片并调整预览。
6. USB 版点「更新墨水屏」。电池版选择「图片 1」「图片 2」等编号，再点「存入相册并更新显示」。等待刷屏完成后再上传下一张。

屏幕刷新约需 **30 秒**，上传耗时另计。选图和调整预览不会自动刷屏。“传输测速”只测收包速度，不保存图片、不刷新屏幕。

电池版打开或刷新网页时，在顶栏显示最近一次电量采样。页面打开后，传图和刷屏期间保持这次读数。

热点名称和信道可在 [bsp_wifi_ap.h](components/BSP/WIFI/bsp_wifi_ap.h) 中修改。换电脑时，在 ESP-IDF 扩展里选择本机 SDK 和实际串口，再编译工程。

## 物料与接线

- ESP32-C3 SuperMini，4 MB Flash。
- OSPTEK EPD037A02 屏幕及配套八针驱动底板。
- USB 数据线和连接主控与屏幕驱动底板的导线。

屏幕使用 **OSPTEK EPD037A02 / JD7601 配套八针驱动底板**。下表为底板 CN1 接口，连接时按实物丝印确认方向。

| CN1 针号 | 信号 | ESP32-C3 SuperMini |
| --- | --- | --- |
| 1 | BUSY | GPIO3 |
| 2 | CS | GPIO7 |
| 3 | DC | GPIO1 |
| 4 | RST | GPIO10 |
| 5 | SDA / MOSI | GPIO6 |
| 6 | CLK / SCK | GPIO4 |
| 7 | 3V3 | 3V3 |
| 8 | GND | GND |

SDA 为 SPI 数据线，无需 MISO；BUSY 采用低电平忙。裸屏 FPC 需接配套驱动底板。GPIO 定义见 [eink.h](components/BSP/EINK/eink.h)。

GPIO8 用于板载蓝灯。开机后，固件复位屏幕并检查 BUSY 是否在 1.5 秒内进入空闲。检测期间保留已有画面。

电池版用 GPIO0 读取载板上的电池分压。现有采样逻辑按上臂 1000 kΩ、下臂 330 kΩ 还原电压，使用实际配有该采样电路的载板。

蓝灯从接收图片开始持续呼吸，覆盖保存和刷屏阶段，待机和刷屏成功时熄灭。开机屏幕检测、图片存储或刷屏失败时常亮；传输中断可在网页查看并重试。

## 工程结构

```text
Hx_Eink_Public/
├── main/                   初始化与任务创建
├── components/
│   ├── BSP/                屏幕、存储、Wi-Fi、HTTP 和电池采样
│   └── Middleware/         显示任务、电池采集任务与主程序汇总头文件
├── web/                    网页、图片处理与上传脚本
├── partitions.csv          Flash 分区表
├── CMakeLists.txt          ESP-IDF 工程入口
└── sdkconfig.defaults     ESP-IDF 默认配置
```

BSP 处理参数校验、设备状态检查和错误。Middleware 和 `main` 负责组织刷新流程和任务。

仓库包含构建所需的网页、固件源码和 `components/BSP/IMAGE/welcome.raw`。`sdkconfig` 和 `build/` 由 ESP-IDF 生成。

## 图片与存储

屏幕标称分辨率为 **480 × 720**，当前按横屏 **720 × 480** 使用。每像素 4 bit，一帧为 **172800 字节（168.75 KiB）**；浏览器完成六色转换和 Floyd–Steinberg 抖动，再通过无损 RLE 或 RAW 上传。

4MB Flash 使用自定义分区表，不预留 OTA：

| 分区 | 起始地址 | 大小 | 用途 |
| --- | --- | --- | --- |
| `nvs` | `0x9000` | 24 KiB | 配置存储 |
| `phy_init` | `0xF000` | 4 KiB | PHY 初始化数据 |
| `factory` | `0x10000` | 1792 KiB | 固件与网页 |
| `album` | `0x1D0000` | 1936 KiB | 10 个相册槽与 1 个替换备用块 |
| `image` | `0x3CE000` | 200 KiB | USB 单图与首次引导 |

升级到相册固件时一并烧录新分区表。旧版的单张照片仍保留在原来的 `image` 地址。相册和单图分区均无完整照片时，设备显示固件内置的引导图。已有完整照片时，上电保留墨水屏当前画面。

欢迎图以 720 × 480 的原生帧存为 `welcome.raw`，扫描方向与 `web/image.js` 的打包逻辑一致。CMake 将它嵌入只读 Flash，驱动分块读取。

USB 版的新上传会覆盖单图。电池版用 NVS 记录每个槽位的物理块和版本号，替换时先检查网页提供的版本，再把完整新帧写入备用块并更新目录。刷屏结束后屏幕休眠，ESP32 继续维持热点和网页服务。

## 使用提示

- **网页打不开：** 确认仍连接 `Hx_Eink`，使用 `http://192.168.4.1`。
- **上传慢或超时：** 用同一张图点击“传输测速”，对比不同手机；当前已观察到客户端间的速度差异，仍在优化。
- **上传后连接中断：** 点击“重试连接”查询设备状态，再决定是否重传。
- **刷屏超时：** 查看串口中的 EINK / IMAGE 日志，检查供电、共地、BUSY 接线和接口方向。

<details>
<summary>二次开发：HTTP 接口与帧格式</summary>

| 接口 | 功能 |
| --- | --- |
| `GET /api/status` | 查询接收、保存和刷新状态。电池版可带 `?battery=1` 读取 `battery_percent`，未取得采样时为 `null` |
| `GET /api/album` | 电池版读取相册目录。已存照片带 `revision`，空槽为 `null` |
| `GET /api/album/image?slot=1` | 电池版回传指定槽位的原生 RAW 帧 |
| `POST /api/image` | 接收图片，保存成功返回 202 并触发刷新；设备忙时返回 409 |
| `POST /api/image?slot=1` | 电池版保存到指定槽位（1–10）。带 `X-Album-Display: 1` 时保存后预约刷屏并返回 202 |
| `POST /api/image/show?slot=1` | 电池版预约刷新指定槽位，接受请求后返回 202 |
| `POST /api/transfer-test` | 接收并丢弃数据，返回纯接收耗时 |

上传类型为 `application/octet-stream`（RAW）或 `application/x-eink-rle`（无损 RLE）。编码实现见 [web/image.js](web/image.js)，接收实现见 [bsp_http.c](components/BSP/HTTP/bsp_http.c)。

写入相册时用 `X-Album-Revision` 提供当前槽位版本，空槽为 0。版本不匹配时设备返回 409 和 `SLOT_CHANGED`。预览和显示请求也可附带版本确认照片未被替换。

原生色码：黑 `0`、白 `1`、黄 `2`、红 `3`、蓝 `5`、绿 `6`。每字节两个像素，高四位先发送；扫描行宽为 720 像素，按当前驱动方向从右下角向左上角打包。

</details>

## 来源与署名

屏幕驱动参考并适配自 [OSPTEK EPD037A02 示例](https://github.com/osptek/epd-3.7-480x720-spi-jd7601)。原驱动 Copyright © 2026 OSPTEK，采用 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)，适配代码保留 SPDX 署名。
