# 电脑无线遥控底盘测试程序

> **当前版本**　[0.7.73 与 ToF 恢复补丁](../../docs/16-prototype-reproduction.md)。前摄 160 × 120 暂不支持可靠自动进场，建议先用[右侧原地试验](../../software/spray_bench/拍摄喷涂_0.7.71.md)验证。当前样管测距窗口为 117–141 mm，中心容差为画宽的 ±5%。以下按版本记录当时的参数和验证状态。

## 历史联调记录

**测距排查：** 已烧录的 0.7.70 源码与双板确认已发布。完整断电后 257 消失，未修改测距驱动；具体内部原因仍待验证，详见[排查记录](releases/v0.7.70/TOF_257_DIAGNOSIS.zh-CN.md)。

**[0.7.70-visual-trim](releases/v0.7.70/README.md)** 回位未对中时自动前后短点动微调，停稳读取新画面，进入 ±3% 后继续原作业。保留原演示设置和联网修复。双板均已通过云端 OTA 确认。

**[0.7.69-ota-recovery](releases/v0.7.69/README.md)** 修复 OTA 任务时序与下载后的停止状态刷新，保留 0.7.68 全部可调演示控制。ESP32 USB 写入并读回校验通过，STM32 云端 OTA 已确认。

**[0.7.68-video-controls](releases/v0.7.68/README.md)** 局域网视频演示新增三段时间/PWM设置、对齐倒车准备及独立开始拍摄按钮，可选择喷涂时开泵。原静止测试和普通模式保留。固件已编译，云端 OTA 尚未全部确认；勿将本次源码发布视为实车更新成功。

**[0.7.67-video-demo](releases/v0.7.67/README.md)** 局域网单株页默认视频演示：保留静止定位和喷涂，开爪后前行 1 秒停车。包含 0.7.66 静止轮速故障复位，原普通模式仍可选择。双板均已通过云端 OTA 确认。

**[0.7.65-tof-return](releases/v0.7.65/README.md)** 工作 ToF 接受 118～138 mm。开爪后先停车回到底部，确认下限再离场。双板均经云端 OTA 确认。

**2026-12-15 · [0.7.61 单株作业预览](releases/v0.7.61/README.md)** 已通过云端 OTA 确认。打开 /single/，选择起点后勾选“显示识别画面”即可静止预览。STM32 保持 A 槽第 11 代。启动前请复核工作行程与目标边界。

**2026-12-15　[0.7.59 双相机画面旋转](releases/v0.7.59/README.md)** 已通过云端 OTA 确认。两路画面相对 0.7.58 转动 180° 后再检测和标注。STM32 保持 A 槽第 11 代，单株作业仍待实车验收。

**待实车验证 · 0.7.58-dual-tree**　[局域网双相机单株流程与验收](../../software/spray_bench/单株自动作业与验收.md)。需要配套 STM32 PID 固件。车载热点进入 `/single/`，先空跑，车尾首次有效命中即停车复核。

**2026-12-14 · ESP32 `0.7.57-front-vision` 已通过云端 OTA 确认运行，STM32 保持 B 槽、第 10 代。** 局域网和云端前相机共用作业相机的棕色目标识别、轮廓、外接框和中心点，前相机不加中线；作业相机保留固定画面中线、±3% 容差及连续两帧的对齐提示。本次未新增运动动作、未部署服务器，前相机实拍效果待操作员检查。[发布说明](releases/v0.7.57/README.md) · [验证记录](validation/20261214/front_vision_v0757.json)

**2026-12-14 已完成 0.7.56 双板 OTA，ESP32 运行 0.7.56-vision-mixer，STM32 为 B 槽第 10 代。** 保留 0.7.55 视觉算法。搅拌冷上电自动开启，锁车不关闭搅拌。[发布说明与两端对照](releases/v0.7.56/README.md)

[0.7.52 云端发布与局域网视觉合并交接](releases/v0.7.52/README.md) · 此为发布时的历史记录，当前实车状态见上方 0.7.61。

**2026-12-14 历史快照：ESP32 `0.7.51-lan-vision-preview`，云端 OTA 已确认。** 局域网作业相机按新棕色样本显示轮廓和外接框中心；横向容差 ±3% 画宽，同一目标连续两帧对齐后中线变绿。仅提示，自动停车暂不开放。最终实车效果待操作员检查；STM32 保持 A 槽、第 9 代，未部署服务器。[操作、构建与验证](releases/v0.7.51/README.md)。

**V4.2（2026-12-01）** 配套 STM32 与 ESP32 新版将底盘 PWM 上限设为 60%。STM32 首次通过 USB 安装常驻引导程序，之后两块主控均可通过云端 OTA。见[云端联调说明](../../cloud/README.md)。下方历史版本记录保留。

**2026-11-30：** 局域网主线 `0.6.4-hub-color-corrected` 用于 V4.2（`pcb_v2`）。两路相机逐路出图，网页固定修正红蓝。现场确认水泵、搅拌装置和底盘行驶可用，舵机和滑台未做实车测试。见[现场联调记录](PERIPHERAL_DIAGNOSIS_20261130.md)。下方保留历史版本。

> **2026-11-30 更新** · V4.2 现板用 `0.6.0-stm32-hub-actuator-test`。两台相机接 STM32 USB2 的 Hub，上装网页保留水泵及搅拌开关，并增加三线 PWM 舵机和 HU108 滑台点动。见 [本版烧录、接线和测试顺序](STM32_HUB_ACTUATOR_TEST.md)。

> **2026-11-20 更新：** 现板 `pcb_v2` 已加入高电平有效的搅拌器/水泵网页开关、STM32 输出报告和 USB 枚举诊断，保留三路 TOF、底盘遥控及 OTA。见 [联合测试与接线说明](BENCH_TEST_20261120.md)。请刷入两端配套版本 `0.4.0-upper-usb-tof`；下方早期版本记录作为历史保留。


**2026-11-10：** 已在原工程上提供[遥控＋OTA＋双摄像头＋三路测距整合版](INTEGRATED.md)，版本 `0.3.1-integrated`。复用原遥控与 OTA 源码，保留原热点和控制接口，新增 `/sensors` 页面。两板固件已编译；整合后的实物相机、测距及 OTA 需接线验证。先前独立传感器版仅保留作诊断对照。

随后已完成[两板刷入、UART通信与整合版真实OTA验证](HARDWARE_TEST_20261110.md)。相机和ToF尚未应答，待外设接线与供电验证。

**2026-11-09更新：** ESP32已加入[网页OTA](OTA.md)，版本`0.2.0-ota`，并通过[实机无线升级与UART验证](HARDWARE_TEST_20261109.md)。STM32 OTA尚未实现。

2026-11-08首版：电脑浏览器 → ESP32-S3热点/HTTP → USART → F407 → 酷点四路TB6612 → 四轮差速底盘。

先看[完整接线表](WIRING.md)，再看[示例资料核对记录](SOURCE_REVIEW.md)。本版针对底盘低速**开环**遥控，不含滑台、喷涂、摄像头、ToF和自动避障；新增ESP32 OTA，见上方说明。编码器不用接到STM32；显示的是PWM指令，不是实测车速。

## 提供的文件

|目录/文件|内容|
|---|---|
|`stm32/App`|F407 HAL主程序、固定引脚与轮向配置|
|`common`|两板共用的12字节CRC帧；可测试的运动/停车逻辑|
|`esp32/RemoteControl`|Arduino S3工程、嵌入式网页源文件|
|`stm32/RemoteControl.uvprojx`|Keil 工程。V4.2 使用 `RemoteControl_PCB_V2`|
|`tools/prepare.py`|准备固定版本的 USB Host 依赖，按需生成 ESP32 网页头文件|
|`tools/build_stm32.py`|使用ARM Compiler 5命令行生成HEX、BIN|
|`tools/build_esp32.py`|使用已安装Arduino CLI在英文路径构建S3|
|`tools/test_core.py`、`tests`|共享C逻辑及浏览器行为测试|

仓库随 Keil 工程提供所需的 ST HAL、设备头文件、启动代码及 Arm CMSIS 内核文件，保留各文件的原始版权和许可证声明。USB Host v3.5.1 由准备脚本从 ST 官方仓库取得并校验 SHA-256。

## 1. 准备工程

在仓库根目录，用Python 3执行：

```powershell
python firmware/remote_control/tools/prepare.py --keil-only
```

离线时可用 `--usb-host-archive` 指定同一版本的官方 ZIP。也可以用 `--materials` 从现有厂商资料重新生成工程：

```powershell
python firmware/remote_control/tools/prepare.py --materials "你的硬件资料目录"
```

构建 ESP32 时，对应构建脚本会生成 `src/rc_protocol.*` 和网页头文件。直接用 Arduino IDE 时，先运行不带 `--keil-only` 的 `prepare.py`。

## 2. STM32编译与烧录

在 Keil µVision 中打开 `stm32/RemoteControl.uvprojx`，选择 `RemoteControl_PCB_V2`，使用 ARM Compiler 5 和 `Keil.STM32F4xx_DFP.2.11.0` 编译。芯片为 STM32F407ZGTx。

Keil的Debug选用ST-Link、Port选SW，按实际连接配置下载后复位运行。本机也可以直接命令行编译：

```powershell
python firmware/remote_control/tools/build_stm32.py --profile pcb_v2 --keil "E:/Keil_v5"
```

输出 `stm32/build/pcb_v2/remote_control.hex` 及 `.bin`，应用地址为 **0x08000000**。使用 ST-Link 下载 HEX 后复位运行。首次可先备份原程序。

PF10板载灯约每500ms切换，PF9表示控制启用；若实物灯极性/板版不同，以网页状态为准。启动不自动转轮。先断开电机电池，确认程序在运行和状态串口接通，再接驱动电源。

## 3. ESP32编译与烧录

为尽量利用本地`esp32s3_wifi.ino`，本轮S3程序使用Arduino框架。后续相机工程仍可使用ESP-IDF，两者是分别编译烧录的工程，本版并未同时集成相机。

Arduino IDE安装Espressif的`esp32`开发板包**2.0.17**，打开`esp32/RemoteControl/RemoteControl.ino`。这是本次实际编译通过的版本；3.x尚未验证。旧GCC对中文工具链路径存在兼容问题，建议把工具链与S3工程放在简短英文路径。

|设置|值|
|---|---|
|Board|ESP32S3 Dev Module|
|Flash Size|16MB（N16）|
|Flash Mode|QIO 80MHz，不能选OPI Flash|
|Partition Scheme|Default 4MB with spiffs；本版仅使用默认布局，其余Flash未分配|
|PSRAM|OPI PSRAM（R8；本版不依赖其容量）|
|USB CDC On Boot|Disabled，日志走板载USB转串口|
|Upload Mode|UART0/硬件USB可选项中使用UART下载方式|
|端口|开发板USB转UART口对应COM|
|串口日志|115200|

`WiFi.h`、`WebServer.h`、`HardwareSerial`随ESP32核心提供，不额外装第三方网页库。上传失败可按住BOOT、按一下RESET、松开BOOT再重试；驱动按实物CH343P/CH340版本安装。不要把原生USB口接Hub后还期待通过同一口串口下载。

交付ZIP中也提供了现成S3合并BIN，可以直接使用厂家Flash Download Tool，**烧录地址0x0**，详见[烧录说明](esp32/FLASHING.md)。有Arduino CLI的电脑可执行：

```powershell
python firmware/remote_control/tools/build_esp32.py --work-dir "C:/espwork/tree_robot_rc"
```

此脚本要求预先安装上述核心和Arduino CLI，不会自动下载整套SDK；需要时用`--arduino-cli`指定可执行文件路径。

## 4. 电脑操作

1. 接好两板UART与共地，USB独立供电。先将四轮悬空。
2. 电脑连接Wi-Fi **TreeRobotTest**，密码 **TreeTest2026**。这是测试热点密码，不是家庭网络凭据；最多允许1个Wi-Fi终端接入。提示“无互联网”属正常，本系统只用局域网。
3. 浏览器打开 **http://192.168.4.1/**。实际IP也会在S3串口日志打印。
4. 确认显示STM32在线，点击“启用遥控”，等待状态为已启用，再按住按钮或按键。

|操作|动作|
|---|---|
|W / ↑|前进|
|S / ↓|后退|
|A / ←|原地左转，左侧反转、右侧前转|
|D / →|原地右转|
|Q / E|向前左弧/右弧转，一侧停止、一侧前转|
|松开运动按键/按钮|立即下发两侧零输出，仍保持启用|
|空格或红色停止按钮|停车并锁定，需重新启用|
|切换窗口、隐藏网页、网络断开|请求停车；会话超时后锁定|

不叠加多个方向键，以最后按下的单个方向为准。滑条10%～30%，默认20%；低占空比可能无法克服静摩擦，不能把百分比当车速。首轮不要加载上装、不要让轮子堵转。

## 5. 失联与异常处理

- 网页约80ms发送一次当前意图，按钮松开会额外请求零输出；请求失败锁定页面。
- S3仅接受当前控制会话和递增网页序号；电脑250ms未续约、STM32状态超时或停车按钮触发时发送STOP并销毁会话。
- S3约50ms向F407续发最新有效意图；**电脑过期后不继续续发旧运动命令**。
- F407仅允许显式ARM后运动；300ms无有效DRIVE则清零并取消启用。过期后新到的DRIVE不能自动恢复运动。
- F407每10ms最多调整10‰输出，反向必须经过零点并停留100ms；零输出和STOP直接清零。硬上限35%，不是电流保护。
- UART有CRC16、固定长度、噪声重同步；溢出或串口错误会停机。独立看门狗约1秒复位，实际时间受LSI误差影响；复位后保持未启用。

上面是软件时间预算，不是已测停车距离；浏览器/网络/驱动/车辆惯性均有影响。测试时保留可触及的断电开关。PE0按钮未接时不具备硬件急停；当前无障碍自动检测。

## 6. 协议和状态

UART 115200 8N1、3.3V TTL：`AA 55 | version=1 | type | seq_u16 | left_i16 | right_i16 | crc_u16`，所有16位数小端。左右以车身前进为正，单位‰，范围-350～350。CRC-16/CCITT-FALSE覆盖前10字节，poly=0x1021，init=0xffff，测试串123456789结果0x29b1。

类型1 DRIVE、2 STOP、3 ARM（左右必须为0）；状态0x80未启用、0x81已启用、0x82停车输入触发。STM32每100ms发状态，含最后接受序号与两侧当前软件输出。该反馈不能确认电机实际在转，应用层HTTP accepted只代表收到并转发请求。

热点和会话用于模型单人测试，不提供互联网远程接入或生产级权限管理。

## 7. 复现与尚未验证

见[测试记录](TEST_REPORT.md)。软件编译和主机逻辑测试不能替代上车验证：真实轮向、GPIO排针、供电、启动电流、RF连接和实际停车效果仍须逐项检查。
