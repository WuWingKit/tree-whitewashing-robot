# V4.2 局域网与云端联调

ESP32 和 STM32 使用同一套 `pcb_v2` 固件。两台摄像头通过现有 Hub 接 STM32 USB2。ESP32 上的车载热点保留遥控、传感器页和 ESP32 OTA。云端网页由原服务器提供，ESP32 通过 HTTPS 上传 ToF 与选中的一路相机画面，并接收短租约控制指令。

## 接入 Wi-Fi

ESP32-S3 需要 2.4 GHz 接入点。波特率 115200 的 USB-UART 串口接受以下命令，均以换行结束。

- `scan wifi 你的 Wi-Fi 名称` 让 ESP32 直接扫描该名称。
- 如果设备已存有服务器和设备令牌，发送 `{"ssid":"你的 Wi-Fi 名称","wifi_password":""}` 更新 Wi-Fi。空密码仅用于开放网络。
- 首次配置用 `{"ssid":"你的 Wi-Fi 名称","wifi_password":"","url":"https://robot.qianban.cloud","device_token":"设备令牌"}`，设备令牌沿用服务器的私有配置。

车端开机后自动连接已保存的 Wi-Fi 和 HTTPS 服务器，无需接 USB 授权。网页登录并播放实时画面后，点击「启用操控」。每次重启都从停车状态开始，旧操控会话失效。局域网页与云端共用一套操控，当前操控端停止后才可切换。

V4.2 热点转发版开启 AP+STA。手机连接 TreeRobotTest 后，可通过 192.168.4.1 本地遥控，再经小车已连接的 2.4 GHz Wi-Fi 访问互联网。上游取得 IPv4 地址及 DNS 且与热点网段不重叠时才开启 NAPT。上游掉线时仍可通过热点本地操控。如果手机是在小车接入上游前连上的，可重新连接热点获取上游 DNS。增量构建时，使用新的 `--work` 目录加载 IPv4 转发配置。

### 选择云端或热点直连

- **云端**。在 https://robot.qianban.cloud/ 登录控制台。浏览器运行页面，小车通过 HTTPS 上报状态、ToF 和相机帧并接收指令。
- **热点直连**。连接 TreeRobotTest 后访问 http://192.168.4.1/。应用可以向同一个地址直接读取 /api/status 和 /api/sensors/status，可在 /sensors 选择相机并查看画面。控制和传感器数据走车载局域网，外网断开时仍可使用。
- 两个入口共享控制权。换入口前从原来的操控页停止并锁定。热点的 IPv4 上网转发与机器人数据路径独立。

## 底盘 PWM 上限

云端默认 15%。ESP32 通过 UART 读取 STM32 报告的限幅，两端配套后网页最高允许 60%。此值来自酷点 MD04 随板说明的额定工况建议。PWM 不提供电流或车速反馈。升级后需结合实际电池电压、四轮电流和载重逐档验证。

## 点动及升级

网页升级步骤、文件选择和故障处理见 [V4.2 云端 OTA 使用指南](OTA_GUIDE.md)。

ZP10S 使用现有 J_SERVO 串口。局域网页面支持按住点动。云端页面支持单步和长按，并显示 STM32 的单步指令确认结果。HU108 在两个页面均可长按连续运动。输入驱动器脉冲/圈和丝杆导程后，取 3600 Hz 与 10 mm/s 换算频率的较小值。未填参数使用 200 Hz 校准档。从行程中部测试，并给机械两端保留距离。

「固件升级」可上传 ESP32 应用 BIN 或 STM32 的 stm32_ota.bin。设备在线且底盘、上装均停止后提交。系统锁定操控，目标主控在备用槽内写入并校验，试启动成功后确认，失败后回退。因此两台主控须分开提交升级并等待各自完成。车载热点仍提供 ESP32 的 http://192.168.4.1/update。

STM32 首次用现有 USB 烧录口安装引导程序。运行 python firmware/remote_control/tools/build_stm32_iap.py 生成引导程序和两个应用槽，再运行 python firmware/remote_control/tools/install_stm32_iap.py --port COM15，端口替换为实际 STM32 的 USB-TTL。安装程序先备份，再分别写入并回读 A 槽和启动区。后续走云端并沿用 V4.2 板内的 USART2，无需改线。保留 STM32 的 USB-TTL 或 SWD 用于恢复。

| STM32 Flash | 用途 |
|---|---|
| 0x08000000，扇区 0 | 常驻引导程序 |
| 0x08020000，扇区 5 | 应用 A 和槽尾信息 |
| 0x08040000，扇区 6 | 应用 B 和槽尾信息 |

ESP32 在 HTTPS 下载后核对 SHA-256，STM32 核对备用槽入口及 CRC32。试运行期间保持输出锁定。ESP32 见到预期的槽位与版本序号，再核对停车状态并确认新版本。

部署服务器的管理员也能通过现有 SSH 登录，用以下命令提交镜像。只接受本机 Unix 套接字上 UID 0 的管理员连接。公开 HTTPS 入口仍要求操作员登录。

    curl --fail-with-body --unix-socket /run/tree-robot-cloud/ota.sock \
      -H 'Origin: https://robot.qianban.cloud' -H 'Content-Type: application/octet-stream' \
      --data-binary @app.bin http://localhost/api/v1/operator/ota
    curl --fail-with-body --unix-socket /run/tree-robot-cloud/ota.sock http://localhost/api/v1/operator/ota

本目录的 `robot_server.py` 与 `reports/云端联调设计` 是配套服务器版本。部署时同时更新两处，保留原 HTTPS、登录和设备令牌。运行 `python -m unittest cloud.test_robot_server -v` 验证接口。
