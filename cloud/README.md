# V4.2 局域网与云端联调

[当前样车与测试边界](../docs/16-prototype-reproduction.md) · [录像归档和部署](../software/spray_bench/双摄拍摄_0.7.73.md)。录像完成后再上传同编号视频和 JSONL，前摄自动进场仍受源分辨率限制。下方版本记录描述各自发布时的情况。

ESP32 和 STM32 使用同一套 `pcb_v2` 固件。两台摄像头通过现有 Hub 接 STM32 USB2。ESP32 上的车载热点保留遥控、传感器页和 ESP32 OTA。云端网页由原服务器提供，ESP32 通过 HTTPS 上传 ToF 与选中的一路相机画面，并接收短租约控制指令。

## 0.7.52 云端与 0.7.51 实车

[当前交接、使用入口和回退说明](../firmware/remote_control/releases/v0.7.52/README.md)

2026-12-14 服务器已经发布。ESP32 实车仍使用 0.7.51，网页可通过 WSS 连服务器，当前车辆通过 HTTPS 接入。合并版 ESP32 0.7.52 编译通过，尚未 OTA。热点作业相机已支持只读标注。下文中标有历史版本号的章节仅记录当时的行为。

[通信改造、验证数据与回退](../reports/communication/control-link.md) · [原链路时间分析](../reports/communication/README.md)

网页、车端可分别协商 WSS。保留原有 HTTPS 兼容接口，局域网继续直接访问热点。部署时在服务虚拟环境更新 requirements.txt，并将 nginx.conf.example 中的 /api/v1/ws/ 单独代理到原服务。仍使用一个 Gunicorn 工作进程和多线程。禁用新传输时将 ROBOT_WSS 设为 0 并在停车后重启服务。不可将线上调用和本地测试混用。

## 接入 Wi-Fi

ESP32-S3 需要 2.4 GHz 接入点。波特率 115200 的 USB-UART 串口接受以下命令，均以换行结束。

- `scan wifi 你的 Wi-Fi 名称` 让 ESP32 直接扫描该名称。
- 如果设备已存有服务器和设备令牌，发送 `{"ssid":"你的 Wi-Fi 名称","wifi_password":""}` 更新 Wi-Fi。空密码仅用于开放网络。
- 首次配置用 `{"ssid":"你的 Wi-Fi 名称","wifi_password":"","url":"https://robot.qianban.cloud","device_token":"设备令牌"}`，设备令牌沿用服务器的私有配置。

车端开机后自动连接已保存的 Wi-Fi 和 HTTPS 服务器，无需接 USB 授权。网页登录后可直接点击「启用操控」。画面按需播放，视频过期、暂停或切换相机不会单独锁车。无画面时请在能直接观察小车的场地操作。每次重启底盘都从停车状态开始，旧操控会话失效。局域网页与云端共用一套操控，当前操控端停止后才可切换。

### 0.7.56 双板配套行为

- STM32 在已确认固件的冷上电时开启 CH1 搅拌。软复位、看门狗复位和升级试运行时不自动开启。断联、底盘锁定、ESP32 单独重启均保留 STM32 上的搅拌状态。硬件急停和升级停搅拌，解除后需手动重开。断电再通电会重新开启，检修应先断开动力。
- 登录后可在远程操控页独立关、开搅拌。云端请求带车端启动号及 CH1 状态序号，1.5 秒过期。以最新 CH1 输出回报为准，仅说明电平，不代表电机已转动。旧版固件仍使用随遥控停止的控制方式。水泵和底盘的失联保护不变。
- 喷涂台架完整周期支持 200–7200 Hz，按 400 Hz 分段加速。单株自动作业可选 3600、4800、6000、7200 Hz，默认 3600。手动点动及找限位上限仍为 3600 Hz。频率是目标脉冲率，负载下的速度与丢步要实测。首次使用请从低档无水测试，核对上下限和回零。
- 使用 journalctl -u tree-robot-cloud 过滤 control_lock 可查服务端锁定原因、指令与遥测间隔。服务器启用记录前无法完整还原历次事件。视频时效判断仍用于画面显示和依赖视觉的单株作业。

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

## 色块识别、打框与横向中心观测

main 的 `0.7.27-vision-observer` 只包含视觉观测：识别棕色色块、选定主体、绘制可见轮廓和外接框、计算目标中心、判断是否达到画面横向中点。本轮不合入本地自动前后纠偏控制器；`centered` 仅为状态，不向底盘或执行器发送命令。原有两路相机选择、手动遥控、台架与双板OTA接口保持原有语义。

### 数据路径和画面标记

STM32 USB相机 → SPI完整JPEG → ESP32独立视觉任务 → 带标记JPEG缓存 → 原服务器/控制台。视觉任务不等待云端上传完成；原网页直接显示处理后的图片，无需部署服务器前端。JPEG解码/编码或内存异常时保留原图并更新错误计数。当前热点原始相机接口未接入这层叠加。

- 绿色外接框：选定目标的横向定位证据可用；洋红外接框：横向定位不确定。
- 轮廓独立表示当前可见区域的边界证据。全轮廓不完整时可以仍有可用的横向中心，不强求四边全部入镜。
- 白色十字：可见目标外接框中心；洋红点：掩膜质心。它们是不同的量。
- 相机2的竖虚线：画面横向中点；连续满足对中条件时该线变绿。

### 色域与区域选择

参数在 [`brown_profile.h`](../firmware/remote_control/common/brown_profile.h)，标定标识为 `sample-block-20261207-v4`。采用OpenCV格式的保守种子色域 H=13–28、S=20–90、V≥85，最小种子区域占画面3%；以主体平均色相/饱和度的容差恢复相连的较暗部分（V≥50）。两个面积相近的候选会标记歧义，不把所有棕色区域合成一个框。主体内部处理去除细小连接分支，仅恢复原本观察到的像素；只填补小型封闭纹理孔洞，不假设大面积遮挡区域已恢复。

这是样块颜色基线，未训练树干类别模型。浅色或过曝目标可能被过滤，肤色、木材及相近背景仍可能误检。最近一次浅色纸箱漏检的实验调参未合入本版，不能把有限样本通过解释为所有光照下可靠。

### 横向中心判定

对中只对作业相机2计算，方向按原控制台默认旋转180度后的画面报告。计算的是目标外接框横向中心与 `图宽/2` 的差，图像缩放时使用随状态报告的尺寸，不能直接使用浏览器显示尺寸。处理尺寸最大320×240；当前两只相机实测为160×120。

默认中心带为图宽的±3%，连续3张可靠的新帧位于带内才报告 `centered=true`。图像年龄上限350ms，基于ESP32收到完整SPI帧的时间，不是浏览器收到图片的时刻，也不是相机硬件曝光时间戳。重复帧、乱序帧、目标丢失、切换相机或不可靠定位会中断确认。

上下出画不阻止横向定位。左右只有一侧出画且另一侧有边界证据时，完整物体的横向中心未知，但其相对画面中点的方向可以确定：报告 `visible_estimate` 和方向线索，不累计对中完成。两侧都出画或证据不足则报告未知。没有把隐藏物体的完整中心伪装成已观测结果。

| 字段 | 含义 |
| --- | --- |
| `brown_detection.bbox` / `bbox_center` | 未经网页旋转的处理图像坐标；仅对应可见分割区域 |
| `mask_centroid` | 同坐标系的掩膜质心 |
| `horizontal_reliable` / `outline_reliable` | 横向定位与全可见轮廓的独立可靠性 |
| `clipped_horizontal` / `clipped_vertical` | 左右或上下存在出画迹象 |
| `visual_center.horizontal_error_px` | 旋转180度后画面的横向偏差，左负右正；估计模式不代表真实完整中心 |
| `center_kind` | `horizontal_bbox`、`visible_estimate` 或 `unavailable` |
| `true_center_known` | 算法是否能根据左右边界给出横向中心，不代表物体类别或隐藏几何已验证 |
| `direction_only` / `direction_sign` | 只有方向线索时为true；方向按显示画面左负右正，不是电机指令 |
| `fresh` / `sample_age_ms` | 当前观测是否有效及SPI完整帧年龄 |
| `streak` / `centered` | 新帧连续确认数及对中结果 |
| `observation_only` / `motion_enabled` | 本版固定为true / false；识别结果不接管运动 |

### 验证与已知限制

公共测试覆盖色域、红蓝通道修正、选定主体、噪声/歧义、上下及左右出画、中心容差、重复/旧帧、新帧确认、实际JPEG编码与回读。本地保留的12张手部负样本回归未检出目标；方块与手同框的有限实拍可输出主体框。现场仍观察到过曝/浅色漏检，以及一次ESP32 OTA后SPI相机数据未恢复、STM32复位后恢复的情况。不能宣称所有肤色、真实树干、完整覆盖率或自动停车精度已验证。

```powershell
python firmware/remote_control/tools/test_core.py --suite brown
python firmware/remote_control/tools/test_core.py --suite visual-center
python firmware/remote_control/tools/test_brown_codec.py
```

JPEG测试需要Windows MSVC、OpenCV及NumPy。实拍夹具和照片不上传；本地没有 `output/marker-test/` 下的夹具时，实拍用例标记为未提供，不计为通过。设备账号、令牌、Wi-Fi私有配置、OTA密码、带设备配置的BIN和构建目录均留在本地。

## 云端喷涂台架

登录控制台，从侧栏进入「喷涂台架」。服务器部署时将 `software/spray_bench/` 中的 HTML、CSS 和 JavaScript 与 `robot_server.py` 同步，生产环境可通过 `ROBOT_BENCH_WEB_DIR` 指定资源目录。后端使用一个 Gunicorn worker，操作会话及指令保存在内存中。

ESP32 需要支持 `spray_cloud` 的固件，STM32 需要支持独立喷涂台架。运营人员确认底盘动力断开并现场看护后，可标定、确认参考点、运行一次和发送停止。云端长按按有确认的有限步数逐段下发，松开时停止提交新段。热点直连沿用原有长按模式。车端收到单次运行并确认后，由 STM32 独立执行。停机必须等待车端确认，无法联机时在现场停止。台架与远程驾驶及 OTA 互斥。

0.7.28 合并 0.7.27 的车端视觉观测和 3 倍 ToF 配置。仅用作加大量程后的实测基线，裸板编译和量程设定不能代替 PVC 管的距离与重复性验证。


## 备用控制台域名

可在 `ROBOT_OPERATOR_ORIGINS` 中追加空格分隔的可信 HTTPS 网页来源。Nginx 需要为每个域名配置真实 DNS 记录和匹配的 TLS 证书，代理到同一 Gunicorn 服务。ESP32 可继续使用原云端域名，浏览器登录会话在域名间分别建立。部署台架静态文件时需一并安装 `wheel_status.js`，它也用于云端控制台主页面。

V4.2 的 PID 原始计数和故障掩码通过原遥测接口上报。未收到新版 STM32 状态或数据过期时，页面将显示等待反馈。需要重新生成并分别发布与当前版本配套的 ESP32 应用及 STM32 PID 包。
