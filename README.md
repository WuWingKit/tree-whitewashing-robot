# 树木涂白机器人

侧置环抱式树木涂白机器人项目。STM32F407 负责底盘、上装、三路 ToF 和 USB 相机采集，ESP32-S3 负责 Wi-Fi、车载网页和板间通信。

**当前局域网版本 `0.6.4-hub-color-corrected`**，适用 V4.2 四层板（`pcb_v2`）。两只相机经 STM32 USB2 集线器接入，网页可切换一路实时预览，预览默认修正红蓝通道。

**传感器控制开发版 `0.7.0-sensor-control-hub`**：新增[电脑传感器工作台与单树作业流程](software/sensor_control/README.md)、三路 ToF 本地联锁和有限步数喷涂升降，基于上述 0.6.4 相机修复。默认观察，实测标定后才允许动作；软件测试与构建不等于实车闭环验收。下表仍记录已验证的局域网基线功能。

## 实车联调状态

| 功能 | 现场状态 |
| --- | --- |
| 两路摄像头 | 可用，可逐路切换出图。现有相机在该接法下原生为 160×120 MJPEG。 |
| 水泵、搅拌装置 | 可用，网页可分别开关。 |
| 小车行驶 | 可用，网页遥控底盘。 |
| 舵机、HU108 滑台 | 有点动测试入口，未做实车测试。 |

现场结果及版本验证见[联调记录](firmware/remote_control/PERIPHERAL_DIAGNOSIS_20261130.md)。

## 从这里开始

|任务|入口|
|---|---|
|V4.2 接线、烧录与 Hub 相机测试|[当前联调说明](firmware/remote_control/PERIPHERAL_DIAGNOSIS_20261130.md)|
|STM32源码|[main.c](firmware/remote_control/stm32/App/main.c)、[TOF驱动](firmware/remote_control/stm32/App/tof.c)|
|ESP32源码和网页|[RemoteControl](firmware/remote_control/esp32/RemoteControl/)、[ESP-IDF构建入口](firmware/remote_control/esp32/idf/)|
|GPIO唯一配置|[pinmaps.json](firmware/board_profiles/pinmaps.json)、[pcb_v2接线](firmware/board_profiles/WIRING_PCB_V2.md)|
|当前PCB、制板和BOM|[PCB版本导航](hardware/pcb/README.md)|
|SolidWorks、STEP和打印STL|[机械模型导航](hardware/mechanical/README.md)|
|本轮测试记录|[固件测试](firmware/remote_control/TEST_REPORT_20261120.md)、[机器可读结果](firmware/remote_control/validation/20261120/results.json)|
|变更与设计决策|[CHANGELOG](CHANGELOG.md)、[决策记录](docs/10-decisions.md)|

## 已实现的联调功能

- 四驱差速底盘网页开环遥控，保留启用会话、停止、超时停车和OTA维护锁。
- 搅拌器CH1=PA4、水泵CH2=PG12，网页独立开关，**高电平通电、低电平关闭**；STM32返回GPIO输出指令状态。CH3/4预留，固定关闭。
- 三只TOF050C/VL6180X分别使用独立软件I²C：PC0/PC1、PD11/PD12、PC4/PC5；错误与过期读数单独标记。
- 两只 `0C45:6367` 相机经 Hub 接 STM32 USB2（PA11/PA12），STM32 经 SPI 将 MJPEG 帧送到 ESP32-S3。
- ESP32网页OTA保留，维护时关闭底盘、上装和相机。0.7.0 新增可标定的单树状态机、视觉对中及联锁接口；实车闭环尚待标定验收。STM32 OTA、连续多树自主导航和完整自动回零尚未实现。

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

网页热点：`TreeRobotTest`，测试密码`TreeTest2026`。控制页`http://192.168.4.1/`，相机/测距页`/sensors`，升级页`/update`。设备独立OTA密码由本地构建配置生成，不在仓库中。切换窗口会使控制页停止并锁定。

## 构建与验证

```powershell
python firmware/board_profiles/generate.py --check
python firmware/remote_control/tools/test_core.py
node firmware/remote_control/tests/test_web.mjs
python firmware/remote_control/tools/build_stm32.py --profile pcb_v2
python firmware/remote_control/tools/build_integrated.py --profile pcb_v2
```

STM32使用本地Keil ARM Compiler 5和ST HAL/CMSIS；USB整合版使用ESP-IDF5.4.2、Arduino3.2.1组件和固定的UVC源码。工具链路径可通过脚本参数指定，第三方SDK需要按[来源记录](firmware/sensor_test/SOURCES.md)准备。首次构建会生成网页头文件、公共代码副本和本地OTA配置。构建不自动烧录。

编译后STM32文件位于`firmware/remote_control/stm32/build/pcb_v2/`，ESP32文件位于`firmware/remote_control/esp32/build/integrated/pcb_v2/`，烧录地址见联合测试说明。预编译固件含设备本地OTA配置，保留在本地交付包，本次不上传公开仓库。

## 目录

```text
firmware/                 两端程序、网页、公共协议、测试与构建脚本
hardware/pcb/             当前V4.2原生工程、生产文件、BOM与预览
hardware/mechanical/      当前机械交付的整理副本
docs/                    需求、电气、控制、感知、采购与设计工具说明
software/sensor_control/ 电脑视觉、标定工作台、单树状态机、离线回放与测试
reports/                 已公开的阶段汇报索引
```

详细设计：[需求](docs/01-requirements.md) · [机械](docs/02-mechanical.md) · [供电](docs/03-power.md) · [控制网络](docs/04-control-network.md) · [感知](docs/05-perception.md) · [协议规划](docs/06-protocol.md) · [验证](docs/08-validation.md)。历史文档按日期保留；现板实际针序和程序行为以本页所链的联合测试说明与`pcb_v2`为准。

公开内容包括项目源码、自建CAD/打印模型、当前PCB工程与可公开BOM。原始订单、设备凭据、厂商完整资料、安装程序、SDK、构建缓存及旧版大备份留在本地。项目尚未指定开源许可证，第三方资料说明见[THIRD_PARTY](THIRD_PARTY.md)。
