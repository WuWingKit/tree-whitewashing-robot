# 树木涂白机器人

侧置环抱式树木涂白机器人项目。STM32F407 负责底盘、上装、三路 ToF 和 USB 相机采集，ESP32-S3 负责 Wi-Fi、车载网页和板间通信。

**当前 main 的 ESP32 源码版本为 `0.7.27-vision-observer`**，适用 V4.2 四层板（`pcb_v2`）。新增棕色色块识别、可见轮廓/外接框、目标中心及画面横向对中判定。此次合入只输出图像与状态，不由识别结果自动控制小车、转向、调距或喷涂；原有手动遥控和喷涂台架接口保留。

支持云端遥控、实时画面及 ESP32 和 STM32 的云端 OTA，并保留车载热点。两只相机经 STM32 USB2 集线器接入，网页可切换一路实时预览，预览默认修正红蓝通道。本次为源码发布，不会自动烧录车上的固件；2026-12-07 车端另有本地联调版，不能仅凭 GitHub main 判断车端已安装的版本。

## 实车联调状态

| 功能 | 现场状态 |
| --- | --- |
| 两路摄像头 | 可用，可逐路切换出图。现有相机在该接法下原生为 160×120 MJPEG。 |
| 棕色色块识别与打框 | 已用样块实拍验证；12张保留在本地的手部负样本回归未检出目标。浅色、过曝和相近色背景仍可能漏检或误检。 |
| 目标横向中心判定 | 已提供像素偏差、中心容差带、新帧确认及不确定性状态；上下出画不作拦截条件。此状态不等于已完成实车自动停车验收。 |
| 水泵、搅拌装置 | 可用，网页可分别开关。 |
| 小车行驶 | 可用，网页遥控底盘。 |
| 舵机、HU108 滑台与喷涂台架 | 实车已升级独立喷涂版并完成现场试用。 |
| 四轮编码器速度闭环 | 已提供测速版和 PID 调试版。实车台架测试使用默认开环版本。 |

现场结果及版本验证见[联调记录](firmware/remote_control/PERIPHERAL_DIAGNOSIS_20261130.md)。

## 从这里开始

|任务|入口|
|---|---|
|云端控制与 ESP32、STM32 固件升级|[云端控制台](https://robot.qianban.cloud/) · [OTA 使用指南](cloud/OTA_GUIDE.md)|
|色块识别、打框与横向中心判定|[视觉观测说明](cloud/README.md#色块识别打框与横向中心观测)|
|喷涂台架与离线执行|[本机台架说明](software/spray_bench/README.md)|
|编码器接线与速度 PID|[MD04 与 V4.2 反馈线](firmware/remote_control/WIRING.md#5-md04-编码器接口与速度闭环)|
|V4.2 接线、烧录与 Hub 相机测试|[当前联调说明](firmware/remote_control/PERIPHERAL_DIAGNOSIS_20261130.md)|
|STM32源码|[main.c](firmware/remote_control/stm32/App/main.c)、[TOF驱动](firmware/remote_control/stm32/App/tof.c)|
|ESP32源码和网页|[RemoteControl](firmware/remote_control/esp32/RemoteControl/)、[ESP-IDF构建入口](firmware/remote_control/esp32/idf/)|
|GPIO唯一配置|[pinmaps.json](firmware/board_profiles/pinmaps.json)、[pcb_v2接线](firmware/board_profiles/WIRING_PCB_V2.md)|
|当前PCB、制板和BOM|[PCB版本导航](hardware/pcb/README.md)|
|SolidWorks、STEP和打印STL|[机械模型导航](hardware/mechanical/README.md)|
|本轮测试记录|[固件测试](firmware/remote_control/TEST_REPORT_20261120.md)、[机器可读结果](firmware/remote_control/validation/20261120/results.json)|
|视觉观测发布验证|[2026-12-07 观测版构建、回归和发布范围检查](firmware/remote_control/validation/20261207/vision_observer.json)|
|变更与设计决策|[CHANGELOG](CHANGELOG.md)、[决策记录](docs/10-decisions.md)|

## 色块识别与画面横向对中

ESP32 的独立视觉任务读取 STM32/SPI 的最新 JPEG，完成棕色区域选择、可见轮廓与外接框绘制，再由原云端页面显示处理后的画面。此路径不需要修改或部署服务器网页。识别不依赖浏览器往返；没有目标或处理失败时保留原始画面。

```mermaid
flowchart LR
  JPEG[STM32/SPI JPEG] --> REGION[棕色主体与可见轮廓]
  REGION --> BOX[外接框与目标中心]
  BOX --> IMAGE[带框画面]
  BOX --> CENTER[横向偏差与对中状态]
  IMAGE --> PAGE[原云端控制台]
  CENTER --> PAGE
```

白色十字是当前可见目标外接框的中心，洋红点是分割掩膜质心；检测到目标时，相机2同时显示画面中间的竖虚线。对中使用左右边界确定的横向中心，与全图宽度的一半比较。默认容差为图宽的±3%（160像素宽时约±4.8像素），连续3张可靠的新帧满足条件才令 `visual_center.centered=true`。重复、过期、不可靠或多目标歧义的图像不会被当成新的对中确认。

上下出画仍可判定横向中心；只有左右一侧出画时，区分“可见部分的估计中心”和“可以确定的横向中心”，给出方向线索但不虚报已经对中。两侧都出画或证据不足时标记未知。绿框表示横向定位可用，洋红框表示横向定位不确定；外轮廓完整性独立标记，不外推被遮挡的完整物体。

当前是按样块标定的 HSV 颜色基线，不是已训练的树干分类模型。强光、浅色纸箱、白平衡变化和肤色/背景相近仍需继续验证。字段坐标、阈值、测试方法及限制见[视觉观测说明](cloud/README.md#色块识别打框与横向中心观测)。

## 已实现的联调功能

- 四驱差速底盘默认开环遥控，保留启用会话、超时停车和 OTA 维护锁。编码器测速与每轮 PID 可选构建。
- 喷涂台架支持长按校准。STM32 保存行程和环臂开合位置，并独立执行单次循环。操控网页通过热点发启动或停止指令。
- 搅拌器CH1=PA4、水泵CH2=PG12，网页独立开关，**高电平通电、低电平关闭**；STM32返回GPIO输出指令状态。CH3/4预留，固定关闭。
- 三只TOF050C/VL6180X分别使用独立软件I²C：PC0/PC1、PD11/PD12、PC4/PC5；错误与过期读数单独标记。
- 两只 `0C45:6367` 相机经 Hub 接 STM32 USB2（PA11/PA12），STM32 经 SPI 将 MJPEG 帧送到 ESP32-S3。
- 云端支持 ESP32 和 STM32 OTA，维护时停车并锁定操控。ESP32 另有车载热点 OTA。STM32 首次安装引导程序及后续升级见 [OTA 使用指南](cloud/OTA_GUIDE.md)。

```mermaid
flowchart LR
  PC[电脑网页] <-->|Wi-Fi| ESP[ESP32-S3]
  CAM1[相机 1] --> HUB[USB Hub]
  CAM2[相机 2] --> HUB
  HUB -->|USB2| STM[STM32F407]
  STM -->|SPI / JPEG| ESP
  ESP <-->|UART / CRC16| STM[STM32F407]
  TOF[三路TOF] --> STM
  STM --> MD04[外置四驱TB6612] --> WHEELS[底盘电机]
  STM -->|PA4 / PG12| POWER[上层电源板信号转接] --> IRF[外置IRF540模块] --> LOAD[搅拌电机 / 水泵]
```

网页热点：`TreeRobotTest`，测试密码`TreeTest2026`。控制页`http://192.168.4.1/`，相机/测距页`/sensors`，升级页`/update`。设备独立OTA密码由本地构建配置生成，不在仓库中。底盘遥控页切换窗口会停止并锁定。台架自动周期按 STM32 的本地状态执行，切换窗口时仍会继续。

## 构建与验证

```powershell
python firmware/board_profiles/generate.py --check
python firmware/remote_control/tools/test_core.py
python firmware/remote_control/tools/test_core.py --suite spray
python firmware/remote_control/tools/test_core.py --suite wheel
python firmware/remote_control/tools/test_core.py --suite brown
python firmware/remote_control/tools/test_core.py --suite visual-center
python firmware/remote_control/tools/test_brown_codec.py
node firmware/remote_control/tests/test_web.mjs
python firmware/remote_control/tools/build_stm32_iap.py
python firmware/remote_control/tools/build_integrated.py --profile pcb_v2 --camera-topology stm32-hub
```

STM32使用本地Keil ARM Compiler 5和ST HAL/CMSIS；USB整合版使用ESP-IDF5.4.2、Arduino3.2.1组件和固定的UVC源码。工具链路径可通过脚本参数指定，第三方SDK需要按[来源记录](firmware/sensor_test/SOURCES.md)准备。首次构建会生成网页头文件、公共代码副本和本地OTA配置。构建不自动烧录。

`test_brown_codec.py` 使用 Windows MSVC、OpenCV 和 NumPy 编译实际C检测器与JPEG编码器并回读图像。实拍夹具留在本地 `output/marker-test/`，不随源码上传；缺少夹具时明确跳过实拍回放，仍执行内置的合成图像/编码测试。公共C测试也可通过 `--cc gcc` 在具有GCC的环境运行。

STM32 OTA 包位于 `firmware/remote_control/stm32/build/pcb_v2_iap/`，ESP32 应用镜像位于 `firmware/remote_control/esp32/build/integrated/pcb_v2/`。预编译固件留在本地交付包，以便保留设备专用配置。

## 目录

```text
cloud/                    云端后端、部署配置示例及 OTA 指南
firmware/                 两端程序、网页、公共协议、测试与构建脚本
hardware/pcb/             当前V4.2原生工程、生产文件、BOM与预览
hardware/mechanical/      当前机械交付的整理副本
docs/                    需求、电气、控制、感知、采购与设计工具说明
software/                本机喷涂台架和上位机规划
reports/                 已公开的阶段汇报索引
```

详细设计：[需求](docs/01-requirements.md) · [机械](docs/02-mechanical.md) · [供电](docs/03-power.md) · [控制网络](docs/04-control-network.md) · [感知](docs/05-perception.md) · [协议规划](docs/06-protocol.md) · [验证](docs/08-validation.md)。历史文档按日期保留；现板实际针序和程序行为以本页所链的联合测试说明与`pcb_v2`为准。

公开内容包括项目源码、自建CAD/打印模型、当前PCB工程与可公开BOM。原始订单、设备凭据、厂商完整资料、安装程序、SDK、构建缓存及旧版大备份留在本地。项目尚未指定开源许可证，第三方资料说明见[THIRD_PARTY](THIRD_PARTY.md)。
