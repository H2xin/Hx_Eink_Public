# Hx_Eink

基于 **ESP32-C3 SuperMini** 和 **3.7 英寸六色墨水屏**的无线电子相框。连接设备热点后，在浏览器里选图、调整和预览，确认后上传并刷新屏幕。网页由 ESP32 提供，无需安装 App，也无需外网。

**项目开发中：** Wi-Fi 网页传图和屏幕刷新已跑通；BLE 传图、电池采样和低功耗功能尚未实现，当前不包含 OTA。

## 已有功能

- 点击原图旁的“调整构图”后，可移动、缩放和旋转图片，支持手机双指操作。
- 亮度、对比度、饱和度调整，以及可调强度的六色抖动预览。
- 首次上电显示欢迎引导图；已有完整图片时上电保留原画面。
- 图片无损传输，保存到 Flash 后刷新。
- 上传进度、刷屏状态、错误提示和独立传输测速。

## 快速上手

开发环境：**VS Code + ESP-IDF 扩展，ESP-IDF 6.1.0，目标 `esp32c3`，Flash 4MB。**

1. 克隆仓库，在 VS Code 中打开工程文件夹；本地目录及 CMake 工程名为 `Hx_Eink`。
2. 按下方接线表连接主控和屏幕驱动底板。
3. 在 ESP-IDF 扩展中选择 SDK 环境、目标芯片和实际串口，编译并烧录。首次使用需烧录完整工程，包括分区表。
4. 手机或电脑连接热点 **`Hx_Eink`**，无需密码。提示“无互联网连接”时选择保持连接。
5. 浏览器打开 **[http://192.168.4.1](http://192.168.4.1)**，选择图片并调整预览。
6. 点击“确认上传并刷新”，等待屏幕刷新完成后再上传下一张。

屏幕刷新约需 **30 秒**，上传耗时另计。选图和调整预览不会自动刷屏。“传输测速”只测收包速度，不保存图片、不刷新屏幕。

热点名称和信道可在 [bsp_wifi_ap.h](components/BSP/WIFI/bsp_wifi_ap.h) 中修改。换电脑时，重新选择 SDK 和串口，检查 `.vscode/` 中的本机工具路径，并重新生成 `build/`。

## 硬件接线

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

GPIO0 预留电池电压采样；GPIO8 用于板载 LED。更换接线时同步修改代码。

## 工程结构

```text
Hx_Eink/
├── main/                   初始化与任务创建
├── components/
│   ├── BSP/                屏幕、存储、Wi-Fi、HTTP 等底层模块
│   └── Middleware/         显示任务与主程序汇总头文件
├── web/                    网页、图片处理与上传脚本
├── image/                  本地欢迎图及原生六色预览（不提交 Git）
├── partitions.csv          Flash 分区表
├── sdkconfig.defaults      ESP-IDF 默认配置
└── AGENTS.md               编码与分层约定
```

参数校验、设备状态检查和错误处理统一在 BSP；Middleware 和 `main` 负责组织业务。详细规则见 [AGENTS.md](AGENTS.md)。

`image/`、`tools/`、`tool/` 和所有 `.py` 文件仅在本地保留，不提交 Git。正常构建所需的网页、固件源码和 `components/BSP/IMAGE/welcome.raw` 已包含在仓库中。`sdkconfig` 和 `build/` 由开发环境生成。

## 图片与存储

屏幕标称分辨率为 **480 × 720**，当前按横屏 **720 × 480** 使用。每像素 4 bit，一帧为 **172800 字节（168.75 KiB）**；浏览器完成六色转换和 Floyd–Steinberg 抖动，再通过无损 RLE 或 RAW 上传。

4MB Flash 使用自定义分区表，不预留 OTA：

| 分区 | 起始地址 | 大小 | 用途 |
| --- | --- | --- | --- |
| `nvs` | `0x9000` | 24 KiB | 配置存储 |
| `phy_init` | `0xF000` | 4 KiB | PHY 初始化数据 |
| `factory` | `0x10000` | 3832 KiB | 固件与网页 |
| `image` | `0x3CE000` | 200 KiB | 单张图片及保存标记 |

当图片分区没有完整图片标记时，显示任务将固件内置引导图写入图片分区并刷新，刷新成功后才写保存标记；失败时下次上电重试。已有完整图片时不自动刷新，引导图可被网页上传覆盖。仅重新烧录应用通常会保留旧图片，因此测试首次引导前需要擦除图片分区或整片擦除（会丢失已存图片）。

引导图由本地 `image/welcome.png` 缩放至 720 × 480，将文字和背景量化为实色，原生色卡直接使用对应墨色，色卡和灰阶条去除描边，粉色和肤色使用非周期分散点阵，其余混合色和灰阶采用有序抖动，再按与 `web/image.js` 相同的扫描方向打包为 `welcome.raw`，通过 CMake 嵌入只读 Flash；不申请整帧 RAM。当前电脑使用 ESP-IDF 5.5.5 编译验证。

新上传会覆盖已存图片，整帧保存成功后才开始刷新。刷新完成后仅屏幕进入休眠，ESP32 仍保持热点和网页服务，当前不是低功耗运行模式。

## 使用提示

- **网页打不开：** 确认仍连接 `Hx_Eink`，使用 `http://192.168.4.1`。
- **上传慢或超时：** 用同一张图点击“传输测速”，对比不同手机；当前已观察到客户端间的速度差异，仍在优化。
- **上传后连接中断：** 点击“重试连接”查询设备状态，再决定是否重传。
- **刷屏超时：** 查看串口中的 EINK / IMAGE 日志，检查供电、共地、BUSY 接线和接口方向。

<details>
<summary>二次开发：HTTP 接口与帧格式</summary>

| 接口 | 功能 |
| --- | --- |
| `GET /api/status` | 查询接收、保存和刷新状态 |
| `POST /api/image` | 接收图片，保存成功返回 202 并触发刷新；设备忙时返回 409 |
| `POST /api/transfer-test` | 接收并丢弃数据，返回纯接收耗时 |

上传类型为 `application/octet-stream`（RAW）或 `application/x-eink-rle`（无损 RLE）。编码实现见 [web/image.js](web/image.js)，接收实现见 [bsp_http.c](components/BSP/HTTP/bsp_http.c)。

原生色码：黑 `0`、白 `1`、黄 `2`、红 `3`、蓝 `5`、绿 `6`。每字节两个像素，高四位先发送；扫描行宽为 720 像素，按当前驱动方向从右下角向左上角打包。

</details>

## 来源与署名

屏幕驱动参考并适配自 [OSPTEK EPD037A02 示例](https://github.com/osptek/epd-3.7-480x720-spi-jd7601)。原驱动 Copyright © 2026 OSPTEK，采用 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)，适配代码保留 SPDX 署名。
