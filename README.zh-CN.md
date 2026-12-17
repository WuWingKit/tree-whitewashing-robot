# 树木涂白机器人

[English](README.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md)

[![ESP-IDF 5.4.2](hardware/images/badges/esp-idf.svg)](firmware/remote_control/INTEGRATED.md) [![Arduino-ESP32 3.2.1](hardware/images/badges/arduino-esp32.svg)](firmware/remote_control/INTEGRATED.md) [![Arm Compiler 5](hardware/images/badges/arm-compiler.svg)](firmware/remote_control/README.md) [![STM32F4 DFP 2.11.0](hardware/images/badges/stm32f4-dfp.svg)](firmware/remote_control/stm32/RemoteControl.uvprojx) [![Flask 3.1.2](hardware/images/badges/flask.svg)](cloud/requirements.txt) [![Gunicorn 23.0.0](hardware/images/badges/gunicorn.svg)](cloud/requirements.txt)

用于在树干周围涂覆白色保护层的四轮机器人。侧置环臂可在树干周围开合，并沿竖直滑台升降。V4.2 样车使用 STM32F407 控制整车，由 ESP32-S3 负责 Wi-Fi、相机画面处理和操作界面。

> **复刻前请注意**　前方 90° 摄像头受 160 × 120 源分辨率限制，远处树干在图像中占用的像素太少，**暂时无法用于自动识别进场**。要复刻完整自动作业，需要对整机主控或传感器模块进行二次开发。建议先用右侧 70° 作业相机做原地测试。

[宣传片 · 2 分 07 秒](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/robot-showcase.mp4) · [实车与识别同屏 · 19 秒](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-side-camera.mp4) · [答辩 PPT](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/project-slides.zh-CN.pptx) · [全部资料与校验值](https://github.com/WuWingKit/tree-whitewashing-robot/releases/tag/prototype-2026-12-17)

![棕色 PVC 模拟树干室内实测](hardware/images/trials/cycle.gif)

动图为室内实测，约 2.4 倍速。宣传片中的路旁连续作业为仿真演示，只有室内实测段保留现场原声。

## 样车实测与功能边界

| 模块 | 已完成的工作与限制 |
| --- | --- |
| 底盘 | 四轮差速行驶，编码器反馈参与逐轮 PID 调速。更换电机或载荷后需复核方向、计数和增益。 |
| 定位 | 右侧相机用棕色色块定位，中间 ToF 核对侧距。试验对象是外径 25 mm 的棕色 PVC 管，天然树皮与户外光照仍需验证。 |
| 喷涂 | 停车合爪，上升时开泵，到设定高度关泵，张开环臂并回到底部后才能驶离。视频只展示动作，未测涂层厚度和覆盖率。 |
| 局域网与云端 | 车载热点提供操控、标定和预览。服务器支持远程控制、遥测、OTA 和录像导入。复刻时需自行配置设备和账号。 |
| 前摄进场 | 保留双摄切换源码和录像工具。前摄有画面也不能可靠判断减速与切镜时机，尚未验证无人连续作业。 |

## 一次实测的两个视角

| 前进接近 | 停车对中 | 环臂合拢 |
| --- | --- | --- |
| ![前进接近](hardware/images/trials/approach.jpg) | ![停车对中](hardware/images/trials/align.jpg) | ![环臂合拢](hardware/images/trials/close.jpg) |

| 上升喷涂 | 停泵开爪 | 驶离 |
| --- | --- | --- |
| ![上升喷涂](hardware/images/trials/lift.jpg) | ![停泵开爪](hardware/images/trials/open.jpg) | ![驶离](hardware/images/trials/leave.jpg) |

| 作业相机 · 中心仍有偏差 | 作业相机 · 进入对中区间 |
| --- | --- |
| ![作业相机 · 中心仍有偏差](hardware/images/trials/offset.jpg) | ![作业相机 · 进入对中区间](hardware/images/trials/center.jpg) |

绿框表示识别区域，白色十字表示外接框中心。比较白色十字与竖直参考线，才能判断是否对中。同屏画面由两段素材剪辑对齐，不能用于测量通信延迟。

[实车外拍](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-external.mp4) · [右侧相机识别录屏](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-recognition.mp4) · [实车与识别对照](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-side-camera.mp4)

## 复刻建议从原地空跑开始

1. 接线前断开底盘和上装动力，注意搅拌器上电可能自启。先核对上下限位输入和急停，再给机构供电。原地试验保持底盘动力断开。
2. 连接 `TreeRobotTest`，打开[单株作业](http://192.168.4.1/single/)，只保留一个前台控制页。完成滑台和夹爪标定，先选 50% 行程，关闭水泵。
3. 把管子放在右侧。样车画宽 160 像素时，中心允许落在第 72–88 像素。作业 ToF 需连续两次读到 117–141 mm。换支架、镜头或管径后重新标定。
4. 保持拍摄模式，点 **原地空跑**。未对中就手动调整位置。确认开爪和回底正常后，再有人监护地做清水测试。不要点倒车准备或导航作业。

[台架标定](software/spray_bench/README.md) · [原地试验步骤](software/spray_bench/拍摄喷涂_0.7.71.md) · [双摄开发与录像格式](software/spray_bench/双摄拍摄_0.7.73.md)

## 完整复刻还需要做什么

**改主控。** 先看 USB 实际协商分辨率，再测经过 SPI 后的有效帧率和帧龄。若算力或带宽不足，可加独立视觉处理器，保留 STM32 负责执行和限位。

**改传感器。** 比较镜头视场、更高分辨率相机或独立进场测距方案。按距离、光照统计漏检率、误停次数和停车偏差。放大网页画面不会增加原始像素。

[复刻路线、接口和测试边界](docs/16-prototype-reproduction.md)

## 整车模型与打印件

| 版本 | 下载 | 使用说明 |
| --- | --- | --- |
| V25 | [SolidWorks 2020](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V25-SolidWorks2020.zip) · [STEP + STL](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V25-STEP-STL.zip) | 动画采用的整车总装。请解压完整目录，保留零件引用。 |
| V26 | [完整模型](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V26-gripper-revision.zip) · [打印与装配](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V26-print-guide.zip) | 加强夹爪座并预留 ToF 排针空间。复核两处限位拨片接触和滑块引用警告，尚未做实物负载验证。 |

## 实物与 CAD

| SolidWorks V21 总装 | V4.2 实物样车 |
| --- | --- |
| ![V21 整车等轴测 CAD 渲染](hardware/images/vehicle-v21-isometric.png) | ![实物样车的环臂张开，可见滑台及供液系统](hardware/images/vehicle-v42-prototype.jpg) |

| V21 侧视图 | 喷涂环臂机构 |
| --- | --- |
| ![V21 下层后轮上方的 USB 集线器安装位置](hardware/images/vehicle-v21-side.png) | ![喷涂环臂和齿轮机构的 CAD 细节](hardware/images/gripper.png) |

V21 侧视图显示四口 USB 集线器装在后轮上方。环臂图为单独的机构细节。

<details>
<summary>相机视场与 ToF 几何计算（设计值）</summary>

CAD 图展示了 90° 车头相机、70° 右侧作业相机和三只 ToF 传感器。作业 ToF 随滑台升降。前后两只辅助 ToF 固定在底盘上，均朝作业侧测距。

![整车 CAD 俯视图，标出车头相机和作业相机视场](hardware/images/sensors/camera-fields.zh-CN.png)

![整车 CAD 后视图，标出作业 ToF 的视场和量程区间](hardware/images/sensors/working-tof-range.zh-CN.png)

<details>
<summary>PVC 管对位与前后辅助 ToF 几何</summary>

![环臂 CAD 局部图，标出外径 25 mm 和 32 mm PVC 管的试验对位范围](hardware/images/sensors/pvc-alignment.zh-CN.png)

![整车 CAD 俯视图，标出前后辅助 ToF 的波束以及管子经过的顺序](hardware/images/sensors/auxiliary-tof.zh-CN.png)

</details>

视场尺寸和 PVC 对位区间来自 CAD 计算。100–500 mm 为扩展试测区间，有效距离和有效读数比例需用实际目标在实际光照下验证。

</details>

## 系统架构

- **STM32F407** 控制 MD04 的四路电机，利用编码器反馈做逐轮闭环，读取三只 ToF，并运行喷涂流程。
- **ESP32-S3** 通过 UART 与 STM32 通讯，经 SPI 接收 JPEG，对画面中的棕色区域打标并报告横向对中状态。相机 2 对应作业侧视角。
- **双 USB 相机** 通过集线器接入 STM32 USB2，操作页可选择一路预览。
- **上装机构** 包括齿轮传动环臂、HU108 驱动滑台、储液箱、水泵和搅拌器。

[视觉观测与限制](cloud/README.md#色块识别打框与横向中心观测) · [V4.2 引脚配置](firmware/board_profiles/WIRING_PCB_V2.md) · [系统需求](docs/01-requirements.md)

[车载热点](http://192.168.4.1/)可离线使用。[云端控制台](https://robot.qianban.cloud/)需要授权账号和在线设备。切换入口前先停止并锁定当前会话。任务中保持控制页在前台，失联可能中止任务。

## 源码版本与验证

本次基于 `0.7.73-dual-film`，包含 STM32 三路 ToF 轮询恢复补丁。主机模拟覆盖重启残留读数、探头忙、中断丢失、断线和无回波。本次发布源码、展示与机械资料，未重新烧录或做户外自主作业验收。

在 Windows 仓库根目录执行。先安装下列依赖，ESP32 使用新的空构建目录。最后两条命令只编译，不烧录。

```powershell
python firmware/board_profiles/generate.py --check
python firmware/remote_control/tools/test_core.py --suite wheel
python firmware/remote_control/tools/test_core.py --suite spray
python firmware/remote_control/tools/test_core.py --suite tof
python firmware/remote_control/tools/test_core.py --suite single-tree
python -m unittest cloud.test_robot_server cloud.test_control_socket
python firmware/remote_control/tools/build_stm32_iap.py --wheel-mode pid
python firmware/remote_control/tools/build_integrated.py --profile pcb_v2 --camera-topology stm32-hub --work E:/espwork/clean073
```

STM32 使用 Keil ARM Compiler 5 与 ST HAL/CMSIS。ESP32 使用 ESP-IDF 5.4.2 与 Arduino-ESP32 3.2.1。云端测试依赖见 [cloud/requirements.txt](cloud/requirements.txt)。按[第三方依赖说明](firmware/sensor_test/SOURCES.md)和 [OTA 指南](cloud/OTA_GUIDE.md)准备工具并查找固件输出。设备专用固件和凭据保存在仓库之外。

## 项目文件

| 分类 | 入口 |
| --- | --- |
| 固件与板型配置 | [固件](firmware/README.md) · [GPIO 配置源](firmware/board_profiles/pinmaps.json) |
| PCB 与物料表 | [PCB 发布目录](hardware/pcb/README.md) |
| CAD 与打印件 | [机械文件](hardware/mechanical/README.md) |
| 云端部署与软件 | [云端服务](cloud/README.md) · [软件索引](software/README.md) |
| 设计、历史与第三方材料 | [设计决策](docs/10-decisions.md) · [变更记录](CHANGELOG.md) · [第三方说明](THIRD_PARTY.md) |

项目尚未指定许可证。

[编码器接线](firmware/remote_control/WIRING.md) · [历史版本](firmware/remote_control/releases/) · [SHA-256](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/SHA256SUMS.txt)
