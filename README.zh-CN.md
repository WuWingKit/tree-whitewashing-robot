# 树木涂白机器人

**测距排查：** 已烧录的 0.7.70 源码与双板确认已发布。完整断电后 257 消失，未修改测距驱动；具体内部原因仍待验证，详见[排查记录](firmware/remote_control/releases/v0.7.70/TOF_257_DIAGNOSIS.zh-CN.md)。

**[0.7.70-visual-trim](firmware/remote_control/releases/v0.7.70/README.md)** 回位未对中时自动前后短点动微调，停稳读取新画面，进入 ±3% 后继续原作业。保留原演示设置和联网修复。双板均已通过云端 OTA 确认。

**[0.7.69-ota-recovery](firmware/remote_control/releases/v0.7.69/README.md)** 修复 OTA 任务时序与下载后的停止状态刷新，保留 0.7.68 全部可调演示控制。ESP32 USB 写入并读回校验通过，STM32 云端 OTA 已确认。

**[0.7.68-video-controls](firmware/remote_control/releases/v0.7.68/README.md)** 局域网视频演示新增三段时间/PWM设置、对齐倒车准备及独立开始拍摄按钮，可选择喷涂时开泵。原静止测试和普通模式保留。固件已编译，云端 OTA 尚未全部确认；勿将本次源码发布视为实车更新成功。

**[0.7.67-video-demo](firmware/remote_control/releases/v0.7.67/README.md)** 局域网单株页默认视频演示：保留静止定位和喷涂，开爪后前行 1 秒停车。包含 0.7.66 静止轮速故障复位，原普通模式仍可选择。双板均已通过云端 OTA 确认。

**[0.7.65-tof-return](firmware/remote_control/releases/v0.7.65/README.md)** 工作 ToF 接受 118～138 mm。开爪后先停车回到底部，确认下限再离场。双板均经云端 OTA 确认。

[English](README.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md)

[![ESP-IDF 5.4.2](hardware/images/badges/esp-idf.svg)](firmware/remote_control/INTEGRATED.md) [![Arduino-ESP32 3.2.1](hardware/images/badges/arduino-esp32.svg)](firmware/remote_control/INTEGRATED.md) [![Arm Compiler 5](hardware/images/badges/arm-compiler.svg)](firmware/remote_control/README.md) [![STM32F4 DFP 2.11.0](hardware/images/badges/stm32f4-dfp.svg)](firmware/remote_control/stm32/RemoteControl.uvprojx) [![Flask 3.1.2](hardware/images/badges/flask.svg)](cloud/requirements.txt) [![Gunicorn 23.0.0](hardware/images/badges/gunicorn.svg)](cloud/requirements.txt)

用于在树干周围涂覆白色保护层的四轮机器人。侧置环臂可在树干周围开合，并沿竖直滑台升降。V4.2 样车使用 STM32F407 控制整车，由 ESP32-S3 负责 Wi-Fi、相机画面处理和操作界面。

## 实物与 CAD

| SolidWorks V21 总装 | V4.2 实物样车 |
| --- | --- |
| ![V21 整车等轴测 CAD 渲染](hardware/images/vehicle-v21-isometric.png) | ![实物样车的环臂张开，可见滑台及供液系统](hardware/images/vehicle-v42-prototype.jpg) |

| V21 侧视图 | 喷涂环臂机构 |
| --- | --- |
| ![V21 下层后轮上方的 USB 集线器安装位置](hardware/images/vehicle-v21-side.png) | ![喷涂环臂和齿轮机构的 CAD 细节](hardware/images/gripper.png) |

V21 侧视图显示四口 USB 集线器装在后轮上方。环臂图为单独的机构细节。

## 相机视场与 ToF 测距

CAD 图展示了 90° 车头相机、70° 右侧作业相机和三只 ToF 传感器。作业 ToF 随滑台升降。前后两只辅助 ToF 固定在底盘上，均朝作业侧测距。

![整车 CAD 俯视图，标出车头相机和作业相机视场](hardware/images/sensors/camera-fields.zh-CN.png)

![整车 CAD 后视图，标出作业 ToF 的视场和量程区间](hardware/images/sensors/working-tof-range.zh-CN.png)

<details>
<summary>PVC 管对位与前后辅助 ToF 几何</summary>

![环臂 CAD 局部图，标出外径 25 mm 和 32 mm PVC 管的试验对位范围](hardware/images/sensors/pvc-alignment.zh-CN.png)

![整车 CAD 俯视图，标出前后辅助 ToF 的波束以及管子经过的顺序](hardware/images/sensors/auxiliary-tof.zh-CN.png)

</details>

视场尺寸和 PVC 对位区间来自 CAD 计算。100–500 mm 为扩展试测区间，有效距离和有效读数比例需用实际目标在实际光照下验证。

## 当前实车状态

**2026-12-15 · [0.7.61 单株作业预览](firmware/remote_control/releases/v0.7.61/README.md)** 已通过云端 OTA 确认。单株页复用局域网首页的相机预览、色彩校正、棕色打框和中线提示。静止实测仍有部分识别帧过期，整车单株作业待验证。

**2026-12-15　[0.7.59-camera-180](firmware/remote_control/releases/v0.7.59/README.md)** 已通过云端 OTA 确认启动。局域网和云端的前相机、作业相机画面相对 0.7.58 旋转 180°，识别与打框使用旋转后的图像。STM32 保持 A 槽第 11 代。实际方向及行驶效果待现场确认。

**2026-12-14 · ESP32 `0.7.57-front-vision` 云端 OTA 已确认，STM32 保持 B 槽、第 10 代。** 局域网和云端预览的前相机、作业相机共用同一棕色目标色域、暗部轮廓识别、绿框和中心标记。前相机不加中线、不判定对齐；作业相机保留画宽 50% 处固定中线、±3% 容差及连续两帧对齐变绿提示。本次未新增运动或开泵动作。两端前相机实拍效果待操作员检查；无需部署服务器，采集仍为两路切换。[发布说明](firmware/remote_control/releases/v0.7.57/README.md) · [OTA 与离线验证](firmware/remote_control/validation/20261214/front_vision_v0757.json)

**2026-12-14 双板 OTA 已确认，ESP32 运行 0.7.56-vision-mixer，STM32 为 B 槽第 10 代。** 保留 0.7.55 暗部色块识别与固定中线。手动操控可以不开视频。搅拌在冷上电时开启，锁车后保持原状态，检修前单独关闭并断开动力。完整喷涂周期可设 200–7200 Hz，带行驶的单株联调请使用车载热点。[发布与两端功能对照](firmware/remote_control/releases/v0.7.56/README.md)

**云端 0.7.52 已发布 · 2026-12-14** · [交接与使用说明](firmware/remote_control/releases/v0.7.52/README.md)。云端控制台支持 WebSocket 控制通道和 HTTPS 兼容模式。0.7.52 发布时合并固件仅完成编译，当前实车更新见上方 0.7.61。局域网居中识别只做提示。

**0.7.51 实车快照：ESP32 `0.7.51-lan-vision-preview`**（2026-12-14 云端 OTA 已确认），STM32 保持 **A 槽、第 9 代**。局域网作业相机按新木棕色色块识别并显示可见轮廓、外接框与中心十字；同一目标连续 **2 个有效新帧**进入画面横向中心 **±3% 画宽**容差带后，中线变绿。**仅显示对齐提示，自动停车暂不开放**，旧页面也无法启用；不自动起步、转向或开泵。连接 `TreeRobotTest`，打开 [局域网首页](http://192.168.4.1/)，按 Ctrl＋F5 后选择作业相机。最终实车画面由操作员检查，尚未记录效果确认；本次没有重刷 STM32 或部署服务器。[版本说明](firmware/remote_control/releases/v0.7.51/README.md) · [烧录与代码验证](firmware/remote_control/validation/20261214/lan_vision_v0751.json)

**0.7.48 实车显示快照：ESP32 `0.7.48-lan-camera-color`**（2026-12-14 云端 OTA 已确认），STM32 保持 **A 槽、第 9 代**。基于 `860aa37` 保留标定、ToF 预览和控制恢复更新，修复局域网取图响应重复跨域头导致浏览器一直等待画面的问题，并为当前 STM32 Hub 相机补齐 **180° 旋转和红蓝通道校正**。**用户已确认实时画面、方向和颜色正常**。连接 `TreeRobotTest` 后打开 [局域网首页](http://192.168.4.1/)，旧页面按 **Ctrl＋F5** 刷新，再选择前相机或作业相机；两路仍为切换采集。本次仅升级 ESP32，未重新烧录 STM32 或部署服务器；显示校正没有修改棕色检测阈值。[版本说明](firmware/remote_control/releases/v0.7.48/README.md) · [烧录与验证记录](firmware/remote_control/validation/20261214/lan_camera_v0748.json)

**2026-12-13 局域网预览快照：ESP32 `0.7.43-lan-camera-net`**（2026-12-13 云端 OTA 确认），STM32 保持四轮 PID、B 槽、第 8 代。基于 `09a3abc` 保留 Wi-Fi 断线恢复，在 [小车热点首页](http://192.168.4.1/)加入「前相机／作业相机／停止预览」。修复双栈套接字把合法热点取图误判为 HTTP 403、页面一直等待新画面的问题。实测前相机 → 作业相机 → 前相机分别取得 **48／47／58 个新帧**，本次流畅档为 **160 × 120 MJPEG**；每次采集一路。刷新旧页面请按 **Ctrl＋F5**。本次没有修改 STM32、部署服务器或执行运动测试。[版本说明](firmware/remote_control/releases/v0.7.43/README.md) · [烧录与局域网验证](firmware/remote_control/validation/20261213/lan_camera_v0743.json)

**2026-12-12 滑台限位快照：ESP32 `0.7.40-slide-limits`，STM32 四轮 PID，B 槽、第 8 代**（2026-12-12 云端 OTA 成功）。本次同步包含 PB7/PB4 上下限位方向保护、独立限位测试页、3600 Hz 一键全行程标定和 50%／75%／100% 工作行程选择，保留已保存的夹爪参数；ESP32 云端解析已支持操作码 20～22。**用户已确认手动限位测试通过，一键自动标定尚未完成实车验证**。仓库更新不等于服务器部署；该 0.7.40 快照不包含后续首页相机预览及标定会话修改。[版本与固件摘要](firmware/remote_control/releases/v0.7.40/README.md) · [烧录记录](firmware/remote_control/validation/20261212/slide_limits_ota.json) · [限位测试步骤](software/spray_bench/README.md)

V4.2 样车已在 **2026-12-08** 完成双板 OTA。ESP32 回报 **`0.7.29-dual-link-pid`**，STM32 确认在 **A 槽、序号 7** 运行 PID 版。固件源码对应 [`87f7934`](https://github.com/WuWingKit/tree-whitewashing-robot/commit/87f7934)。 [OTA 与遥测验证记录](firmware/remote_control/validation/20261208/dual_link_pid.json)

**2026-12-10**，ESP32 画质预览版 **`0.7.38-cloud-image-quality`** 已经云端 OTA 确认，STM32 仍为 **A 槽、序号 7**。本次更新覆盖图像处理和目标标记，不代表重新完成了行驶、喷涂循环或传输稳定性验证。[画质验证记录](firmware/remote_control/validation/20261210/image_quality.json)

| 系统 | 已验证状态 |
| --- | --- |
| 行驶与四轮速度 PID | 先前联调已验证手动行驶。最新升级后，STM32 回报闭环模式，四轮静止计数均为 0，无故障报码。轮向核对和带载 PID 调参仍需试车。 |
| 相机与视觉 | 两路相机均可选择并实时预览，当前接法实测为 160 × 120 MJPEG。棕色色块标记及横向对中提供定位线索。视觉转向和按识别结果自动喷涂仍待开发。 |
| 三路 ToF | 固件报告各路读数的有效性和数据年龄，已合入 3 倍量程配置。PVC 和树皮表面的有效量程仍需现场标定。 |
| 环臂、HU108 滑台和水泵 | 先前已在实车试用本地标定和单次喷涂循环。STM32 保存标定并在车上运行已确认启动的循环。上电或流程中断后，由操作员重新确认最低点。 |
| 水泵和搅拌 | 两路输出已通过操作页分别测试。 |

## 相机画质预览

`0.7.38-cloud-image-quality` 恢复棕色目标打框，加入保边空间降噪、柔和高亮压缩和 JPEG 质量 93。识别先使用原始解码颜色，再处理显示画面，避免高亮压缩改变识别色值。当时色域覆盖旧样本方块受光发浅和阴影发灰两种状态。0.7.55 已在新木棕色色块基线上补充低亮度分支和轮廓约束，仍属于样本颜色分割，并非训练好的树干模型。

绿色外接框表示检测到的可见区域，白色十字表示外接框中心，紫色点表示掩膜质心。作业相机额外显示画面横向中点虚线。识别置信度、是否对中与绿框颜色分别处理；遮挡或出画的部分不会补画。这些观测不会自动启动小车或喷涂。

区域清理会切断细窄的颜色连接。原本不规则的区域在细化后必须保留至少 85% 的观测面积，避免把手掌裁成规则区域后认成目标。本次不包含另行尝试的深棕色标记规则。

固件优先请求相机高清档，显示处理最高支持 320 × 240；最新实际接收的源帧仍为 **160 × 120**，网页放大不代表增加真实细节。高亮压缩属于显示处理，不会更改传感器曝光，也不能恢复已经过曝丢失的内容。更高源分辨率和传输稳定性另行处理。

离线检查：`python firmware/remote_control/tools/test_core.py --suite camera-image`、`python firmware/remote_control/tools/test_brown_codec.py`。私人标定图和带设备配置的固件包不提交仓库。

## 操作样车

| 连接方式 | 入口 |
| --- | --- |
| 云端 | 登录[云端控制台](https://robot.qianban.cloud/)，使用底盘操控、相机预览、喷涂台架以及 ESP32 或 STM32 OTA。 |
| 局域网 | 连接车载热点 `TreeRobotTest`，打开[局域网操控页](http://192.168.4.1/)或[局域网喷涂台架](http://192.168.4.1/spray-bench/)。热点直连可脱离互联网使用。 |

两边都显示实际控制模式、每秒编码器计数和故障标志。切换入口前先停止并锁定当前会话。STM32 确认启动后，即使浏览器断开，当前循环也在车端执行。流程依次张开环臂、降到最低点、合臂、上升喷涂、到顶停泵、张臂并回到底部。

[喷涂台架标定](software/spray_bench/README.md) · [MD04 编码器接线](firmware/remote_control/WIRING.md#5-md04-编码器接口与速度闭环) · [OTA 指南](cloud/OTA_GUIDE.md)

## 系统架构

- **STM32F407** 控制 MD04 的四路电机，利用编码器反馈做逐轮闭环，读取三只 ToF，并运行喷涂流程。
- **ESP32-S3** 通过 UART 与 STM32 通讯，经 SPI 接收 JPEG，对画面中的棕色区域打标并报告横向对中状态。相机 2 对应作业侧视角。
- **双 USB 相机** 通过集线器接入 STM32 USB2，操作页可选择一路预览。
- **上装机构** 包括齿轮传动环臂、HU108 驱动滑台、储液箱、水泵和搅拌器。

[视觉观测与限制](cloud/README.md#色块识别打框与横向中心观测) · [V4.2 引脚配置](firmware/board_profiles/WIRING_PCB_V2.md) · [系统需求](docs/01-requirements.md)

## 构建与验证

在仓库根目录使用配套工具链执行。STM32 IAP 构建支持 `off`、`feedback` 和 `pid` 三种轮速模式。以下命令构建当前实车使用的 STM32 PID 双槽程序与配套的 ESP32 应用，构建过程不会烧录设备。

```powershell
python firmware/board_profiles/generate.py --check
python firmware/remote_control/tools/test_core.py --suite wheel
python firmware/remote_control/tools/test_core.py --suite spray
python -m unittest cloud.test_robot_server
python firmware/remote_control/tools/build_stm32_iap.py --wheel-mode pid
python firmware/remote_control/tools/build_integrated.py --profile pcb_v2 --camera-topology stm32-hub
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
