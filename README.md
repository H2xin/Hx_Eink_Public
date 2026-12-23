# Hx_Eink 彩色墨水屏电子相册 / 挂件

## 介绍

Hx_Eink 是一款基于 ESP32-C3 和鱼鹰光电六色墨水屏的 DIY 电子相册。可以摆在桌上当相框，装上磁铁做冰箱贴，也可以做成随身挂件。

手机连上设备热点，打开浏览器就能换图。照片在手机上处理，不用装 App，也不用联网。

[嘉立创开源工程](https://oshwhub.com/hb_xin/project_ozpgzgwc) · [下载制作指南（7z）](https://github.com/H2xin/Hx_Eink_Public/releases/latest/download/Hx_Eink_Guide.7z) · [外壳与面板图纸](3D/README.md)

![Hx_Eink 相框和挂件实拍](https://image.lceda.cn/pullimage/jYRF60pmYrW2PJUr6KvwccPlyzLBItpMCRYDL3Yj.jpeg)

### 主要功能

- **网页调图**　裁剪、旋转、调色，支持六色抖动、人像降噪和原图对照。
- **本地相册**　基础版电池固件可存 10 张照片，支持摇一摇换图、定时轮播和电量显示。
- **多色模式**　3.7 Slim 电池固件可切换六色抖动和多色预览。

## 硬件

### 3.7 英寸基础版

第一次做推荐这款。准备 ESP32-C3 SuperMini（4 MB Flash）、鱼鹰光电 EPD037A02 屏幕、JD7601 配套八针驱动底板、USB 数据线和导线。

- **USB 版**适合桌面展示，上传新图会覆盖上一张。
- **电池版**适合随身使用，摇一摇换图需要接 C06 振动开关。

基础版前后壳已用嘉立创 3D 打印免费打样券打样成功。装入 10 × 5 × 2 mm 磁铁，还能做成冰箱贴或工牌。

### 3.7 Slim 和 1.54 Slim

两款都是一体化设计，适合有贴片焊接经验的玩家。

**考虑到一些潜在风险，Slim 系列暂不开放源码，但会提供完整固件和网页烧录器，方便大家复刻。**\
**有兴趣的朋友也可以借助 AI 工具分析 BIN 文件，了解部分实现逻辑。**

![Slim 系列使用独立的硬件和固件。注意，3.7 Slim 需使用配备 8 MB Flash 的 ESP32-C3。](docs/images/slim-flash.svg)

- **3.7 Slim** 后盖内侧可贴 NFC 卡片。搭配 NFC Tools 和手机自动化，碰一碰就能打开歌单或触发智能家居场景。用作 IC 卡前，请确认读卡设备兼容。
- **1.54 Slim** 挂件可按面板尺寸定制 1 mm 厚的 UV 亚克力面贴。

### 实物展示

| ![竖屏相框实拍](https://image.lceda.cn/pullimage/OgGRY3AWAjkMfLuIQzJzQXtsgbJCzq4JLOYT1u56.jpeg) |   ![电池版内部结构](https://image.lceda.cn/pullimage/hjKHJaHsZ3Wlno8zPunPfBVUCT9QUaYyAgxcTlUF.jpeg)   |
| :-------------------------------------------------------------------------------------------: | :------------------------------------------------------------------------------------------------: |
| ![两款挂件实拍](https://image.lceda.cn/pullimage/boh7hg6GnZy1XT5IC9zg2yDeXSqICEkmjDWhfcO2.jpeg) | ![卡通插画显示效果](https://image.lceda.cn/oshwhub/pullImage/eef17d9561c44d5a90b9fb85deb89369.jpg) |

## 软件

### 网页上位机

基础版 USB 和 3.7 Slim 插上 USB 即可开启热点。基础版电池按一下 RST，在 90 秒内连接。

1. 手机连接 **Hx_Eink** 热点，无需密码。提示无互联网时选「保持连接」。
2. 打开 [http://192.168.4.1](http://192.168.4.1)，选好照片，在「构图」里拖动、缩放或旋转。电脑上可用滚轮缩放。
3. 在「色彩」里调整画面，点「对照」查看原图和六色预览。

![基础版网页上位机，左侧预览，右侧调色和选择相册编号](./docs/images/web.png)

USB 版点「更新墨水屏」。基础版电池先选相册编号，再点「存入相册并更新显示」。等约 **30 秒**，屏幕刷新完成后再传下一张。

### 电池版相册

在「相框相册」里左右翻看照片，点「更新显示」才会刷屏。在相册下方保存换图设置。摇一摇默认开启，定时轮播默认关闭，两者共用顺序或随机模式。

| ![手机端预览与调色](https://image.lceda.cn/oshwhub/pullImage/459de03acf954ee7a014b8db04860e99.jpg) | ![相册预览与换图设置](https://image.lceda.cn/oshwhub/pullImage/2b3302beda1f43b7be635ff2465e455d.jpg) |
| :--------------------------------------------------------------------------------------------------: | :--------------------------------------------------------------------------------------------------: |

### 3.7 Slim 电池版多色模式

- **六色抖动**适合人像、风景和生活照。人像可以先把抖动强度设为 100%，再打开「人像降噪」。
- **多色**适合动漫、插画和海报。画面偏暗时，可以试试「色调优化」和「暗部提亮」。

![3.7 Slim 电池版多色模式与调色设置](./docs/images/multi.png)

多色图片的传输量约为六色的 3 倍。剩余张数显示在模式选项下方。

> 上位机截图来自本地演示，多色设置为局部放大图，连接状态和相册余量为模拟数据。

### 制作指南与固件烧录

在[嘉立创开源工程](https://oshwhub.com/hb_xin/project_ozpgzgwc)中选择对应的 PCB。解压制作指南，用 Chrome 或 Edge 打开 **Hx_Eink_制作指南.html**，即可查看物料清单、装配图并烧录固件。

![制作指南首页](https://image.lceda.cn/pullimage/fHHWzFBYDLbO7bNjS0CeKPje4IbRt8RW9Ua0Slok.png)

![3.7 英寸基础版装配图](https://image.lceda.cn/pullimage/PYRwZN3l2zlqXLdOy0WIpR1l1iFTTdLfOKDwp4jx.png)

![3.7 Slim 装配图](https://image.lceda.cn/pullimage/c0rZhIoTAZEbg21U5lJ0xIYul1cwXlsjmTyoIAra.png)

![1.54 Slim 挂件装配图](https://image.lceda.cn/pullimage/lc7toNclYlSUDfA8XhEs1fWRaasgot4LOORuupiN.png)

![使用 USB 数据线连接开发板](https://image.lceda.cn/oshwhub/pullImage/b6b844582d414c56935b60a1e5d92736.png)

![网页烧录器与固件选择](https://image.lceda.cn/oshwhub/pullImage/5db8913292dd44c7bb48365c16cd097b.png)

### 开发环境

1. 用 VS Code 的 ESP-IDF 扩展打开仓库，选择 `esp32c3`、4 MB Flash 和实际串口。已验证版本为 ESP-IDF 6.1.0，固件名为 `Hx_Eink`。
2. 在 [mysys.h](components/Middleware/SYS/mysys.h) 中设置 `Eink_Version`。USB 版用 `Power_USB`，带电池和采样电路的基础版用 `Power_BAT`。
3. 编译并烧录。首次烧录或从单图版升级到相册版时，一并烧录[分区表](partitions.csv)。
4. 烧录后连接热点即可换图。热点名称和信道见 [bsp_wifi_ap.h](components/BSP/WIFI/bsp_wifi_ap.h)。

## 程序架构

![基础版程序架构：网页上传和本地换图共用刷屏任务](./docs/images/architecture.png)

| 模块         | 主要职责                                 |
| ------------ | ---------------------------------------- |
| 网页上位机   | 裁图、六色预览、编码上传                 |
| Wi-Fi / HTTP | 开启热点，接收图片和控制指令             |
| 图片存储     | USB 版覆盖单图，电池版管理 10 个相册槽位 |
| 电源管理     | 处理摇动唤醒、定时轮播和深睡             |
| 刷屏任务     | 从 Flash 读图，通过 SPI DMA 分块写屏     |

## 文件架构

```text
Hx_Eink_Public/
├── main/
│   └── main.c                    上电初始化、创建任务
├── web/                          浏览器端
│   ├── index.html                页面布局和样式
│   ├── app.js                    选图、上传、相册和轮播设置
│   └── image.js                  六色转换、抖动和帧编码
├── components/
│   ├── BSP/                      硬件驱动和设备服务
│   │   ├── EINK/                 屏幕初始化、SPI 写屏、休眠
│   │   ├── IMAGE/                图片存储、相册和引导图 welcome.raw
│   │   ├── WIFI/                 Wi-Fi 热点
│   │   ├── HTTP/                 网页服务和上传接口
│   │   ├── ADC/                  电压采样和电量换算
│   │   ├── KEY/                  输入检测
│   │   ├── LED/                  蓝灯状态和呼吸效果
│   │   └── NVS/                  非易失存储初始化
│   └── Middleware/               应用任务
│       ├── SYS/mysys.h           USB 版和电池版配置
│       ├── EINK_TASK/            刷屏任务
│       ├── Sensor/               电池采样任务
│       └── Power/                热点管理、定时唤醒和深睡
├── docs/images/                  网页截图和程序架构图
├── partitions.csv                Flash 分区表
├── sdkconfig.defaults            ESP-IDF 默认配置
└── CMakeLists.txt                工程入口
```

BSP 负责参数校验、设备状态检查和错误处理。构建时 ESP-IDF 自动生成 `sdkconfig` 和 `build/`。

## 整机功耗

实测休眠电流约 **157 μA**，开启 Wi-Fi 并换图时约 **90 mA**。

| ![休眠电流](https://image.lceda.cn/pullimage/wQgiOXKE8yk7dvr9wTGEptL1Abm53kWo5QgvR4Rl.jpeg) | ![开启 Wi-Fi 换图时的电流](https://image.lceda.cn/pullimage/4iex107eU0FUqZhEyfBGyhqx0M9Sibozght6DfP8.jpeg) |
| :-----------------------------------------------------------------------------------------------: | :-----------------------------------------------------------------------------------------------: |

## 开发参考

### IO 分配

| ESP32-C3 | 功能                 |
| -------- | -------------------- |
| GPIO0    | 电池电压采样（ADC1） |
| GPIO1    | DC                   |
| GPIO3    | BUSY                 |
| GPIO4    | CLK / SCK            |
| GPIO5    | C06 振动开关         |
| GPIO6    | SDA / MOSI           |
| GPIO7    | CS                   |
| GPIO8    | 板载蓝灯             |
| GPIO10   | RST                  |
| 3V3      | 电源                 |
| GND      | 地                   |

### 分区

4 MB Flash，无 OTA 分区。

| 分区       | 起始地址   |     大小 | 用途                         |
| ---------- | ---------- | -------: | ---------------------------- |
| `nvs`      | `0x9000`   |   24 KiB | 配置存储                     |
| `phy_init` | `0xF000`   |    4 KiB | PHY 初始化数据               |
| `factory`  | `0x10000`  | 1792 KiB | 固件与网页                   |
| `album`    | `0x1D0000` | 1936 KiB | 10 个相册槽与 1 个替换备用块 |
| `image`    | `0x3CE000` |  200 KiB | USB 单图与首次引导           |

升级相册固件时一并烧录分区表，旧照片仍在 `image` 分区。上电时保留当前画面，两个图片区都没有完整照片时才显示引导图。

### 六色色条测试

保留 [main.c](main/main.c) 中的 `#include "mysys.h"`，临时替换 `app_main()`，按上面的开发环境说明编译烧录。

```c
void app_main(void)
{
	EINK_Init();
	EINK_Show_Bars();
	EINK_Deep_Sleep();
}
```

约 30 秒后应出现黑、白、黄、红、蓝、绿六条等宽色带。测完恢复原函数，再烧录相框固件。

### 电池版接线

| 功能     | 接法                                         |
| -------- | -------------------------------------------- |
| 摇一摇   | C06 两端接 GPIO5 和 GND                      |
| 电量采样 | 电池正极 → 1 MΩ → GPIO0 → 330 kΩ → GND |

**没接 C06 时，请在网页里关闭「摇一摇换图」。**

### 唤醒与休眠

| 操作                     | 设备响应                                      |
| ------------------------ | --------------------------------------------- |
| 上电或按 RST             | 开热点，90 秒无人连接则关闭热点，主控保持清醒 |
| 深睡时连续摇动           | 换图并开热点，短促振动未通过确认则继续睡眠    |
| 摇醒后无人连接或手机断开 | 图片处理完成后回到深睡                        |
| 清醒时再次摇动           | 请求进入深睡                                  |
| 定时唤醒                 | 只刷新本地照片，不开热点                      |

### 蓝灯状态（GPIO8）

| 灯效     | 设备状态                                 |
| -------- | ---------------------------------------- |
| 常亮     | 电池版热点开启，优先于刷屏灯效           |
| 呼吸     | USB 版传图或刷屏，或电池版关闭热点后刷屏 |
| 熄灭     | 热点已关且刷屏成功、空闲或深睡           |
| 异常常亮 | 检查屏幕、图片存储和刷屏日志             |

### 图片与存储

| 项目     | 参数                                                    |
| -------- | ------------------------------------------------------- |
| 分辨率   | 480 × 720，横屏按 720 × 480 打包                      |
| 单帧     | 4 bit / 像素，172800 字节（168.75 KiB）                 |
| 色码     | 黑 0、白 1、黄 2、红 3、蓝 5、绿 6                      |
| 扫描     | 每行 720 像素，从右下到左上，每字节两个像素，高四位先发 |
| 六色抖动 | Floyd–Steinberg，逐行交替扩散误差                      |
| 人像降噪 | 平滑肤色、减少暗部杂色。换图或重置色彩后默认关闭        |

### HTTP 接口

| 请求                          | 用途                                     |
| ----------------------------- | ---------------------------------------- |
| `GET /api/status`             | 查询接收、保存和刷新状态                 |
| `GET /api/album`              | 读取相册目录，空槽为 `null`              |
| `GET /api/album/image?slot=1` | 读取指定照片的 RAW 帧                    |
| `POST /api/image`             | 保存并刷新，成功返回 202，设备忙返回 409 |
| `POST /api/image?slot=1`      | 写入相册，槽位 1–10                     |
| `POST /api/image/show?slot=1` | 请求显示指定照片，受理后返回 202         |
| `GET /api/album/schedule`     | 读取换图设置                             |
| `POST /api/album/schedule`    | 保存换图设置                             |
| `POST /api/transfer-test`     | 只测接收耗时，不保存图片                 |

**定时换图示例**　每 60 分钟顺序换图，开启摇一摇。请求体为空。

```http
POST /api/album/schedule?enabled=1&minutes=60&random=0&shakeEnabled=1
```

### 开发参数速查

**上传与相册**

- RAW 用 `application/octet-stream`，无损 RLE 用 `application/x-eink-rle`。见 [网页编码](web/image.js) 和 [固件接收](components/BSP/HTTP/bsp_http.c)。
- 写入时用 `X-Album-Revision` 传目录中的 `revision`，空槽填 0。版本冲突返回 409 和 `SLOT_CHANGED`。预览、显示也可校验版本。
- 带上 `X-Album-Display: 1`，保存后立即安排刷新，返回 202。
- NVS 记录槽位、物理块和版本号。版本校验通过后，先写完整帧到备用块，再更新目录。
- 引导图 `components/BSP/IMAGE/welcome.raw` 与网页打包方向一致。CMake 将其嵌入只读 Flash，驱动分块读取。

**电池与指示灯**

- GPIO5 使用上拉输入，入睡前读取电平，设为相反电平唤醒。已有 `sdkconfig` 时，确认 `CONFIG_ESP_SLEEP_GPIO_ENABLE_INTERNAL_RESISTORS` 已关闭。
- 打开或刷新网页时，`GET /api/status?battery=1` 返回最近的 `battery_percent`，尚未采样时为 `null`。
- 蓝灯常亮时亮度为 100%。呼吸周期约 0.8 秒，PWM 占空比约 2%–100%。

## 常见问题

- **网页打不开**　确认手机仍连着 `Hx_Eink`，地址用 `http://192.168.4.1`。
- **上传慢或超时**　不同手机速度有差异。用同一张图点「传输测速」对比，只测收包速度，不存图、不刷屏。
- **上传后断线**　点「重试连接」查看设备状态，再决定是否重传。
- **刷屏超时**　查看串口 EINK / IMAGE 日志，检查 3V3 供电、共地、BUSY 接线和排线方向。

## 来源与署名

屏幕驱动参考并适配自 [OSPTEK EPD037A02 示例](https://github.com/osptek/epd-3.7-480x720-spi-jd7601)。原驱动 Copyright © 2026 OSPTEK，采用 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)，适配代码保留 SPDX 署名。
