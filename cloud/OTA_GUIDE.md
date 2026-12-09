# V4.2 云端 OTA 使用指南

适用 V4.2 主控板（`pcb_v2`）、ESP32-S3 和 STM32F407。当前样车已完成两块主控的云端 OTA 验证，STM32 已安装常驻引导程序，日常更新可以直接通过网页完成。

## 一、选对固件文件

从 GitHub 获取源码后，在本地构建，或使用团队提供的同版本产物。云端网页每次上传一个 BIN，服务器根据文件内容识别目标。

| 要更新的主控 | 上传到云端的文件 | 仓库内的构建输出路径 |
| --- | --- | --- |
| ESP32-S3 | `app.bin` | `firmware/remote_control/esp32/build/integrated/pcb_v2/app.bin` |
| STM32F407 | `stm32_ota.bin` | `firmware/remote_control/stm32/build/pcb_v2_iap/stm32_ota.bin` |

STM32 OTA 包内包含分别链接到 A、B 槽的应用，由 ESP32 选择空闲槽。`remote_control.hex`、`remote_control.bin`、`bootloader.bin`、分区表和 USB 合并镜像都应留给对应的有线烧录流程。`ota.json` 是车载热点升级用的配套清单，云端网页只选 BIN。

## 二、在网页升级

1. 停稳小车，在「远程操控」点击「停止并锁定」。退出车载热点的操控会话。断开车轮、舵机、滑台、水泵和搅拌器的动力，保留 ESP32 和 STM32 的稳定供电，并确认小车仍联网。
2. 登录[云端控制台](https://robot.qianban.cloud/)，打开左侧「固件升级」。记下页面上的 ESP32 版本及 STM32 槽位、版本序号。升级不要求播放相机。
3. 选择对应 BIN，点击「上传并开始升级」。两块板都换版时分别提交。若新 STM32 包需要配套的 ESP32 转发程序，先升级 ESP32，确认上线后再提交 STM32 包。
4. 等页面依次显示提交、写入、重启，直到出现「升级成功」。期间保持车端供电和网络，避免重复提交。
5. **ESP32** 用页面显示的新版本号确认。**STM32** 用槽位从 A 切到 B 或从 B 切到 A、版本序号递增，以及 STM32 已重新上线确认。台架检查结束后，再恢复动力并手动启用操控。

## 三、如果升级按钮为灰色或任务失败

| 页面现象 | 检查方法 |
| --- | --- |
| 上传按钮灰色 | 查看两块主控是否在线、有无急停，确认云端和热点都已停止操控，前一个升级任务已结束。车端曾手动关闭云端授权时，先恢复授权。 |
| 提示 STM32 OTA 引导程序没有就绪 | 查看「固件升级」里 STM32 是否显示槽位和版本序号。两块板均在线时仍没有显示，检查 ESP32 是否带 STM32 转发功能，以及目标 STM32 是否已安装引导程序。 |
| 提示文件不兼容 | 对照第一节重新选文件。核对 ESP32 的 `pcb_v2` 和 `stm32-hub` 构建配置，或重新生成 STM32 的双槽 OTA 包。 |
| 失败或超时 | 记下报错、当前版本或槽位。待主控重新上线后查看实际运行版本和状态，再决定是否重试。同一台车一次只提交一个升级任务。 |
| 主控始终没有重新上线 | 先检查供电和网络。ESP32 还能进入车载热点时，可在 `http://192.168.4.1/update` 用 ESP32 的 `app.bin` 与配套 `ota.json` 恢复，账号和密码见本地 `firmware/remote_control/esp32/ota_access.json`。需要有线恢复时，ESP32 用 USB-UART，STM32 用 USB-TTL 或 SWD。 |

升级使用备用槽和试启动确认。写入未完成时保留当前应用，试启动失败可回退。恢复后以页面回报的在线状态和版本为准。

## 四、从源码构建及新板首次安装

在仓库根目录运行以下命令。ESP32 使用 ESP-IDF 5.4.2、Arduino-ESP32 3.2.1 组件和固定版本的 UVC 源码。STM32 使用 Keil ARM Compiler 5。构建脚本可通过 `--help` 查看工具链路径参数。依赖版本见[构建资料](../firmware/sensor_test/SOURCES.md)和[仓库构建说明](../README.zh-CN.md#构建与验证)。

```powershell
python firmware/remote_control/tools/prepare.py --keil-only
python firmware/remote_control/tools/build_integrated.py --profile pcb_v2 --camera-topology stm32-hub
python firmware/remote_control/tools/build_stm32_iap.py
```

新换的 STM32 需要先用 USB-TTL 安装一次常驻引导程序和初始 A 槽应用。准备好 `pyserial` 和 `stm32loader==1.0.0`，保持车轮和上装动力断开，将下方端口换成 STM32 的实际烧录串口。安装脚本会备份并回读校验。已具备 OTA 的样车直接按第二节升级即可。

```powershell
python firmware/remote_control/tools/install_stm32_iap.py --port COM15
```

新 ESP32 首次需用 USB 安装兼容的启动程序和 OTA 分区表，并配置 Wi-Fi 和服务器连接。服务器管理员也可通过 SSH 提交固件，见[云端联调及部署说明](README.md)。
