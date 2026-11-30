# V4.2 STM32 USB2 双相机与上装测试

烧录配套的 `pcb_v2` STM32 和 ESP32-S3 固件。ESP32 网页显示 `0.6.0-stm32-hub-actuator-test`。两台相机接同一个 Hub，网页每次采集一路。STM32 枚举选中的下游相机并经原有 SPI 发送 JPEG。三路 ToF 和控制指令继续使用原 UART。

## 接线和第一次测试

1. Hub 上行接 **STM32 USB2**，数据 **PA11=D−、PA12=D+**、VBUS 5 V。两台 UVC 相机插在 Hub 的下游 1、2 号口。SPI 保持 [V4.2 接线表](../../docs/14-v42-harness-checklist.md) 的 SCK、MOSI、MISO、CS、READY 和共地。
2. 连接小车原热点，打开 `http://192.168.4.1/sensors`。检查 SPI 在线和 Hub 已识别，分别点端口 1 和端口 2 的“采集此路”。确认帧数递增，再分别遮挡镜头确认对应画面。网页按 Hub 端口编号，需要时换插口核对外壳标识。以相机支持 Full Speed MJPEG 为前提。
3. `http://192.168.4.1/` 启用遥控后，可分别开启和关闭搅拌电机 CH1（PA4）和水泵 CH2（PG12）。界面回报是 STM32 输出指令。按空格、点停止或失联会关掉两路，重新启用需要手动打开。
4. 保持底盘停稳、两路负载关闭。舵机接 `J_SERVO`，Pin 1=PB6 信号、Pin 2=5 V、Pin 3=GND。先脱开舵臂负载，勾选三线 PWM，从 1500 µs 开始。测试范围 1400–1600 µs，20 ms 一帧，每次输出 0.6 秒。参考用户提供的 KPZ32 `例程08————PWM舵机控制.zip` 内 `z_timer.c`、`z_setup.c`。夹爪端点需要通过实装确定。
5. 滑台换到行程中间，先隔离滑台动力。主控板 `J_STEP_PUL / J_STEP_DIR / J_STEP_ENA` 三组 `+` 接 HU108 对应 `+`。三组 `−` 各自接驱动器对应 `−`。主控为共阳，板上 NPN 分别受 PC6、PC7、PG6 控制。下限 `J_LIMIT_LOW` 是 PB7–GND，上限 `J_LIMIT_HIGH` 是 PB4–GND。
6. 两只限位先释放，点“检查限位”，在 30 秒内依次按住上、下开关至少半秒再释放。页面会显示各自的 GPIO 电平，固件要求两个输入都改变并回到各自起始电平后才开放点动。重新启用遥控后要重做检查。通过后接回滑台动力，从中间位置以少量脉冲核对 A/B 方向。每次 1–200 个脉冲，200 Hz。任一限位触发会停止出脉冲。PG6/ENA 保持本车原来空闲状态，因此停脉冲时驱动器可能继续带电。脉冲数是指令，位移取决于 HU108 实际细分、丝杆导程和机构回差。

## 烧录与复现

克隆后执行 `python firmware/remote_control/tools/prepare.py --keil-only`，再用 µVision 打开 `stm32/RemoteControl.uvprojx`，选择 `RemoteControl_PCB_V2`。使用 ARM Compiler 5 和 `Keil.STM32F4xx_DFP.2.11.0`。

|模块|文件或地址|
|---|---|
|STM32 / ST-Link|`stm32/build/pcb_v2/remote_control.hex`，HEX 自带地址。若用 BIN，起始地址 `0x08000000`|
|ESP32 / USB-UART 完整烧录|`esp32/build/integrated/pcb_v2/` 内 `bootloader.bin@0x0`、`partitions.bin@0x8000`、`reset_otadata.bin@0xe000`、`app.bin@0x10000`|
|ESP32 / 兼容分区 OTA|同目录 `app.bin` 和 `ota.json`，通过原网页 `/update`|

```powershell
python firmware/remote_control/tools/build_stm32.py --profile pcb_v2
python firmware/remote_control/tools/build_integrated.py --profile pcb_v2 --camera-topology stm32-hub
python firmware/remote_control/tools/test_core.py
python firmware/remote_control/tools/test_core.py --suite camera
node firmware/remote_control/tests/test_web.mjs
```

本版使用项目已有 STM32Cube Host 作根设备枚举，增加单层 Hub 端口控制和选中相机的子设备枚举。既有 USB2 直连单相机链路仍可用于对照。Hub、两只相机出图、舵机实际角度和 HU108 实际行程均需上车复测。本次构建没有连接并烧录车辆。

资料来源包括 [ST USB Host 库手册](https://www.st.com/resource/en/user_manual/um1720-stm32cube-usb-host-library-stmicroelectronics.pdf) 和 [STM32F407 引脚表](https://www.st.com/resource/en/datasheet/stm32f407zg.pdf)。
