# 蓝牙舵机测试项目导入记录

本目录从 [Lisa-TTT/whitening-trees](https://github.com/Lisa-TTT/whitening-trees) 导入，用于 V4.2 总控板与 ZP10S 舵机的 BLE 空载点动测试。

- 来源提交为 `4c1910a5b769ed2888fe463e839211661782bcb7`，提交日期为 2026-11-25。
- 来源固定快照为 https://github.com/Lisa-TTT/whitening-trees/tree/4c1910a5b769ed2888fe463e839211661782bcb7 。
- 主仓库分支为 `bluetooth-test`，创建时基于 `94c90dac036c1abcfa4fdb29a2b201ee026f0a66`。
- 从本目录运行 PlatformIO、Python 和 CMD 入口，操作流程见 [操作手册](docs/操作手册.md)。
- 测试链路为 Windows BLE 点动窗口、ESP32-S3、UART、STM32F407 RAM 程序和 ZP10S 舵机。
- 两份镜像原样保留，SHA-256 与来源仓库记录一致。STM32 RAM 镜像加载地址为 `0x20008000`，ESP32 镜像是供兼容分区使用的应用镜像，装载前按 [构建和装载](docs/构建和装载.md) 核对。

## 导入时的格式修正

来源文件有字面量 `\n` 残留。导入时将末尾残留恢复为真实换行，SHA256SUMS 中两个摘要记录之间的同类分隔也恢复为换行。修正的文件为

- `.gitattributes`
- `.gitignore`
- `README.md`
- `desktop/jog_window.py`
- `docs/接口与验证.md`
- `docs/操作手册.md`
- `docs/构建和装载.md`
- `firmware/common/servo_frames.c`
- `firmware/common/servo_frames.h`
- `firmware/stm32/servo_jog_ram.c`
- `firmware/stm32/servo_jog_ram.ld`
- `images/SHA256SUMS`
- `platformio.ini`
- `requirements.txt`
- `scripts/build_stm32.py`
- `scripts/load_stm32.py`
- `打开按住点动.cmd`


## 本次检查

所有导入 Python 文件通过 AST 语法解析，依赖文件和 PlatformIO 配置完成静态检查，两份二进制镜像完成摘要核对。固件编译、设备烧录和实物动作验证沿用来源记录，本次导入只进行了上述静态检查。

本项目当前提供独立舵机点动功能。摄像头采集、整车运动及蓝牙与图传并行工作需要在整车固件中另行集成。
