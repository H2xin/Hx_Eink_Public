# eink_Project：工程说明

更新日期：2026-11-08。主控为 ESP32-C3 SuperMini，屏幕为 OSPTEK EPD037A02 / JD7601，使用配套八针驱动底板。

上电显示一次 720×480 横屏龟仙屋图片，刷新结束后屏幕休眠并保留画面。GPIO8 板载 LED 每秒切换一次，LED 任务继续运行。当前没有 Wi-Fi、BLE、ADC 采样或运行时 JPEG 解码。

## 1. 目录与职责

```text
eink_Project/
├── README.md                       工程、接线、图片资源与迁移说明
├── AGENTS.md                       编码、分层与简化规则
├── CMakeLists.txt                  ESP-IDF 工程入口
├── sdkconfig.defaults              可随 Git 携带的默认配置
├── main/
│   └── main.c                      硬件初始化、创建任务、LED 任务
├── components/
│   ├── BSP/
│   │   ├── EINK/                   JD7601 驱动、参数校验及底层错误处理
│   │   ├── LED/                    板载 LED 驱动
│   │   └── NVS/                    NVS 初始化及错误处理
│   └── Middleware/
│       ├── SYS/mysys.h             主程序的汇总头文件
│       └── EINK_TASK/
│           ├── eink_task.c         墨水屏任务入口
│           └── eink_task.h
├── image/                          本地原图、预览、RAW 帧和转换记录，不纳入 Git
├── tools/                          本地图片生成与帧格式测试工具，不纳入 Git
└── .vscode/                        本机编辑器与 ESP-IDF 扩展配置
```

文档集中在工程根目录；`BSP/EINK/` 和 `Middleware/EINK_TASK/` 不放 Markdown 文档。

依赖方向为 `main → Middleware → BSP → ESP-IDF`。固件运行时的参数校验、设备状态检查、SDK 返回值处理和错误日志都由 BSP 负责；Middleware 和 `main` 直接组织业务，不重复校验。详细编码规则见 [AGENTS.md](AGENTS.md)。

### 启动与任务

1. `app_main()` 调用 `LED_Init()`、`EINK_Init()`。
2. 在 `main` 创建 `LED_Task`：栈 2048 字节、优先级 1，每秒切换 LED。
3. 在 `main` 创建 `EINK_Task`：栈 4096 字节、优先级 2；任务入口位于 `eink_task.c`。
4. `EINK_Task` 将固件中的 RAW 图片交给 BSP，同步等待刷新结束，再让屏幕休眠并删除自身。

`EINK_Deep_Sleep()` 只让屏幕休眠，不让 ESP32 休眠。当前只有 `EINK_Task` 使用屏幕及 DMA 缓冲；其他任务需要显示时，应先明确调用关系再调整同步方式。

`nvs_init()` 保留在 `BSP/NVS/bsp_nvs.c`，当前启动流程未调用。`mysys.h` 汇总主程序所需接口，`main.c` 只包含它。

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
| `EINK_Init()` | 创建显示任务前初始化一次 SPI、引脚及控制器 |
| `EINK_Fill(color)` | 显示一种原生颜色 |
| `EINK_Show_Bars()` | 沿帧扫描方向显示六色色条 |
| `EINK_Show_Image(image, length)` | 显示完整的 172800 字节 RAW 帧 |
| `EINK_Deep_Sleep()` | 让屏幕休眠并保留画面 |

BSP 图像入口只检查一次指针和帧长度，内部直接使用已确定的参数。初始化失败、通信失败或屏幕休眠后停止后续操作，需要复位开发板重新运行；重复调用 `EINK_Init()` 不是当前的唤醒方式。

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

## 4. image 图片资源

资源目录为工程根目录的 [image/](image/)，保存显示内容。该目录已加入 `.gitignore`，本地文件继续用于编译，不随 Git 提交。

| 文件 | 用途 | 固件构建用途 |
| --- | --- | --- |
| `kame_house_source.jpg` | 下载保存的完整源图片 | 否 |
| `kame_house_crop.png` | 等比例适配到 720×480 的 RGB 图像 | 否 |
| `kame_house_landscape.png` | 龟仙屋六色抖动预览 | 否 |
| `kame_house_landscape.raw` | 当前上电显示的原生色码帧 | 登记嵌入，当前引用并保留 |
| `color_test_landscape.png` | 六色色阶图预览 | 否 |
| `color_test_landscape.raw` | 可切换显示的六色色阶帧 | 登记嵌入，当前未引用 |
| `color_test_panel_reconstruction.png` | 按实物扫描映射重建的色阶图 | 否 |
| 两份 `*_landscape.json` | 来源、尺寸、色码、扫描格式及 SHA-256 | 否 |

两份 RAW 都在 Middleware 组件的 `EMBED_FILES` 中登记，并参与构建；链接器按实际引用保留内容。当前固件只保留龟仙屋帧，切换任务引用后才保留色阶帧。正常编译需要保留这两份构建输入，不需要 Pillow、NumPy 或联网下载；要更换图片时，再使用原图和生成脚本。

色阶图包括六个原生色块、色轮、抖动对比、混色块、黑白 16 级灰阶和 TL/TR/BL/BR 角标。预览 RGB 是近似墨色，没有经过实物色彩标定。

龟仙屋原图来源：[LikeAPic / Kame House on Island from Dragon Ball](https://likeapic.com/en/wallpaper/kame-house-on-island-from-dragon-ball-4359/3440x1440/)，源文件为该作品的 1536×1024 版本。来源链接和哈希保留在 `kame_house_landscape.json`；图片来源与驱动代码许可分别记录。

### 更换图片或切换色阶图

- 更换龟仙屋：替换 `image/kame_house_source.jpg`，执行本地 `tools/generate_kame_house_image.py` 后重新编译。
- 生成色阶图：执行 `tools/generate_eink_color_test.py`。
- 切换色阶图：在 `eink_task.c` 中，将 `eink_kame_house_start/end` 两个引用改为 `eink_color_chart_start/end`，重新编译。
- 新增文件名：同时更新 Middleware 的 `EMBED_FILES` 和 `eink_task.c` 中的嵌入符号。

图片在电脑端量化、抖动和打包，固件直接发送 RAW。一个任务只显示一次，再休眠；不要连续调用两套含休眠操作的显示流程。

如需生成资源，在 VS Code 普通终端准备单独的 Python 3.12 环境：

```powershell
py -3.12 -m venv .venv
.\.venv\Scripts\python.exe -m pip install "Pillow>=10.1" numpy
.\.venv\Scripts\python.exe tools/generate_kame_house_image.py
.\.venv\Scripts\python.exe tools/generate_eink_color_test.py
.\.venv\Scripts\python.exe tools/test_eink_frame.py
```

离线测试检查固定像素偏移、扫描行宽、色码、帧长度、DMA 分块边界和磁盘预览一致性。这属于电脑端资源检查，不向 Middleware 添加运行时校验。脚本按自身位置查找项目；字体按本机可用的 Consolas、DejaVu Sans Mono 或 Pillow 默认字体选择，重新生成的字形可能略有区别。

## 5. 编译与换电脑

当前工程使用 ESP-IDF 6.1.0 / `v6.1`，目标为 `esp32c3`。新增模块或更改依赖后，同步修改所属组件的 `CMakeLists.txt`。

在 VS Code 中打开工程根目录，通过 ESP-IDF 扩展选择 SDK 环境、确认目标，然后编译。需要下载到实物时，再选择实际串口并烧录；编译成功不等同于屏幕功能已验证。

| 默认配置 | 值 |
| --- | --- |
| Flash 模式 / 采样 | QIO / STR |
| Flash 频率 / 容量 | 80MHz / 4MB |
| CPU 频率 | 160MHz |
| FreeRTOS tick | 1000Hz，即 1ms/tick |
| 分区 | Single factory app，无 OTA，默认应用分区 1MB |

`sdkconfig.defaults` 是首次生成配置时的默认值，不覆盖已有 `sdkconfig`。配置调整后通过扩展保存默认配置，或使用 `idf.py save-defconfig` 更新它。Flash 总容量 4MB 不表示应用分区也是 4MB；增加图片导致应用超出分区时再调整。

QIO 已启用但配置中的 `CONFIG_ESPTOOLPY_FLASHMODE` 显示 `dio`，是当前 SDK 的启动兼容配置；bootloader 初始化后启用 Quad 模式。实际容量和 QIO 工作情况以实物启动日志为准。

### 迁移时保留与重新配置

复制源码、所有 `CMakeLists.txt`、`sdkconfig.defaults`、`AGENTS.md` 和本文。`image/`、`tools/`、`tool/` 及所有 `.py` 文件已被 Git 忽略，需要在换电脑时单独复制；`build/`、Python 缓存、虚拟环境和旧日志在新电脑重新生成。

仅克隆 Git 仓库不会得到图片和脚本。首次编译前，至少补齐 `image/color_test_landscape.raw` 和 `image/kame_house_landscape.raw`；要重新生成图片，再单独携带原图和本地工具。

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
| RAW 或嵌入符号找不到 | 是否单独复制了 `image/`，CMake 和 C 文件中的名称是否一致 |
| 图片工具缺少 PIL / NumPy | 使用安装了这些依赖的图片处理 Python 环境 |
| 编辑器找不到头文件但能编译 | 确认编译数据库属于当前工作区，再重新加载语言服务 |
| 串口被占用 | 退出监视器，重新选择实物串口 |
| BUSY 超时 | 按日志阶段检查 3.3V、共地、GPIO3、接口方向和 BUSY 极性 |
| 重复、条纹或方向错误 | 核对 720 像素行宽、360 字节跨度及打包方向 |
| 休眠后不能再次写屏 | 复位开发板重新执行当前一次性任务 |

驱动参考工作区 `参考资料/屏幕/EPD037A02/epd-3.7-480x720-spi-jd7601-main/versions/EPD037A02/examples/esp32s3-epd-3.7-480x720-spi-jd7601-bringup/main/screen_driver/` 中的 OSPTEK 示例，保留原有复位、初始化、像素编码及刷新时序。

厂商仓库：[OSPTEK EPD037A02](https://github.com/osptek/epd-3.7-480x720-spi-jd7601)。原驱动 Copyright © 2026 OSPTEK，许可为 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)，适配代码保留 SPDX 署名。
