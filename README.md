# Hx_Eink

**鱼鹰光电 OSPTEK 3.7 寸六色墨水屏驱动的 ESP-IDF 升级版**

面向 **ESP32-C3 SuperMini** 与 **EPD037A02 / JD7601** 配套八针驱动底板。驱动提供上电 BUSY 检测、SPI DMA 分块写屏、整帧刷新和屏幕休眠接口。工程附带一个可直接烧录的网页相框示例。手机连上 ESP32 热点即可选图、预览和换图，无需安装 App 或连接外网。

## 1. 屏幕接线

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

## 2. 六色色条测试

用 **VS Code + ESP-IDF 扩展**打开本仓库，选择 `esp32c3` 目标、**4 MB Flash** 和实际串口。工程使用 **ESP-IDF 6.1.0** 编译验证，固件名为 `Hx_Eink`。

烧录相框示例前，可以先测试屏幕。在你本地的 [main.c](main/main.c) 保留原来的 `#include "mysys.h"`，临时把 `app_main()` 换成下面的内容。

```c
void app_main(void)
{
	EINK_Init();
	EINK_Show_Bars();
	EINK_Deep_Sleep();
}
```

编译并烧录后，屏幕应显示黑、白、黄、红、蓝、绿六色色条，每色占画面的六分之一。完整刷新约需 **30 秒**。若串口提示 BUSY 超时，先检查 3V3、共地、BUSY 接线和排线方向。测试完成后恢复原来的 `app_main()`，重新烧录即可使用相框示例。驱动接口见 [eink.h](components/BSP/EINK/eink.h)。

## 3. 网页相框示例

默认构建 `Power_USB` 单图版。带电池及采样电路的模块板可在 [mysys.h](components/Middleware/SYS/mysys.h) 将 `Eink_Version` 设为 `Power_BAT`，启用本地相册、网页电量、摇一摇换图、定时换图和深睡。

1. 编译并烧录，首次使用要烧录完整工程和分区表。
2. USB 版上电后连接 **`Hx_Eink`** 热点。电池版按主控板的 RST 后，在 90 秒内连接同名热点。热点无密码，手机提示「无互联网连接」时选择保持连接。
3. 打开 [http://192.168.4.1](http://192.168.4.1)，选一张图片。可调整构图、亮度、对比度、饱和度和六色抖动强度，确认预览后再上传。
4. USB 版点「更新墨水屏」。电池版选择「图片 1」「图片 2」等编号，再点「存入相册并更新显示」。等刷屏完成再上传下一张。

首次上电且 Flash 里没有完整图片时显示引导图。电池版最多存 10 张照片，在「相框相册」中可用「《」「》」切换预览，点「更新显示」才刷到屏幕。网页传输测速只测收包速度。热点名称和信道见 [bsp_wifi_ap.h](components/BSP/WIFI/bsp_wifi_ap.h)。

## 电池版摇动、定时换图与蓝灯

- **接线**　C06 振动开关接 GPIO5 和 GND。固件上拉输入，入睡时读取电平并设置相反电平唤醒。已有本地 sdkconfig 的工程请核对 CONFIG_ESP_SLEEP_GPIO_ENABLE_INTERNAL_RESISTORS 已关闭，避免旧配置覆盖 sdkconfig.defaults。
- **换图设置**　在相册下方保存设置。“摇一摇换图”默认开启，“定时换图”默认关闭。两者共用顺序或随机模式。未接 C06 时请关闭摇一摇。
- **深睡时摇动**　检测到连续振动后，设备切换到下一张可用照片并开启热点。刷完无人连接或手机断开后，设备等当前图片处理完成再入睡。短促振动未通过确认时会重新入睡。定时唤醒只刷本地照片。
- **清醒时摇动**　开启摇一摇后，再次摇动会请求入睡。按 RST 或上电后，热点最多等待首次连接 90 秒。等待超时会关闭热点并保持清醒。
- **电量显示**。GPIO0 读取载板分压，按上臂 1000 kΩ、下臂 330 kΩ 换算电压。网页打开或刷新时读取一次最近的采样值。

板载蓝灯使用 **GPIO8**。电池版热点期间的常亮优先于刷屏灯效。

| 状态 | 蓝灯 |
| --- | --- |
| 电池版热点开启，包括等待连接、传图和刷屏 | 100% 常亮 |
| 电池版热点关闭时刷屏，或 USB 版传图和刷屏 | 呼吸，PWM 占空比约 2%–100%，一轮约 0.8 秒 |
| 刷屏成功且热点已关闭、空闲或深睡 | 熄灭 |
| 屏幕检测、图片存储或刷屏故障 | 常亮 |

## 工程结构

```text
Hx_Eink_Public/
├── main/                   初始化与任务创建
├── components/
│   ├── BSP/                屏幕、存储、Wi-Fi、HTTP 和电池采样
│   └── Middleware/         显示任务、电池采集和热点休眠流程
├── web/                    网页、图片处理与上传脚本
├── partitions.csv          Flash 分区表
├── CMakeLists.txt          ESP-IDF 工程入口
└── sdkconfig.defaults     ESP-IDF 默认配置
```

BSP 处理参数校验、设备状态检查和错误。Middleware 和 `main` 负责组织刷新流程和任务。

仓库包含构建所需的网页、固件源码和 `components/BSP/IMAGE/welcome.raw`。`sdkconfig` 和 `build/` 由 ESP-IDF 生成。

## 图片与存储

屏幕标称分辨率为 **480 × 720**，当前按横屏 **720 × 480** 使用。每像素 4 bit，一帧为 **172800 字节（168.75 KiB）**；浏览器完成六色转换和 Floyd–Steinberg 抖动，再通过无损 RLE 或 RAW 上传。

人像照片建议开启“人像降噪”，六色抖动强度先用 100%。降噪会平滑肤色区域的颜色变化，开启抖动后还会逐行交替扩散误差，减少暗部杂色。选择新图片或重置色彩后，人像降噪默认关闭。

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

USB 版的新上传会覆盖单图。电池版用 NVS 记录每个槽位的物理块和版本号，替换时先检查网页提供的版本，再把完整新帧写入备用块并更新目录。屏幕刷完即休眠。主控的休眠时机见上方摇动和热点说明。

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
| `GET /api/album/schedule` | 读取电池版定时和摇动开关、换图间隔及模式 |
| `POST /api/album/schedule?enabled=1&minutes=60&random=0&shakeEnabled=1` | 保存定时开关、总分钟数、换图模式及摇动开关，请求体为空 |
| `POST /api/transfer-test` | 接收并丢弃数据，返回纯接收耗时 |

上传类型为 `application/octet-stream`（RAW）或 `application/x-eink-rle`（无损 RLE）。编码实现见 [web/image.js](web/image.js)，接收实现见 [bsp_http.c](components/BSP/HTTP/bsp_http.c)。

写入相册时用 `X-Album-Revision` 提供当前槽位版本，空槽为 0。版本不匹配时设备返回 409 和 `SLOT_CHANGED`。预览和显示请求也可附带版本确认照片未被替换。

原生色码：黑 `0`、白 `1`、黄 `2`、红 `3`、蓝 `5`、绿 `6`。每字节两个像素，高四位先发送；扫描行宽为 720 像素，按当前驱动方向从右下角向左上角打包。

</details>

## 来源与署名

屏幕驱动参考并适配自 [OSPTEK EPD037A02 示例](https://github.com/osptek/epd-3.7-480x720-spi-jd7601)。原驱动 Copyright © 2026 OSPTEK，采用 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)，适配代码保留 SPDX 署名。
