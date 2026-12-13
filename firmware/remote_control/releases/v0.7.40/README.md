# 实车快照 0.7.40-slide-limits

ESP32 与 STM32 于 **2026-12-12** 通过云端 OTA 确认；STM32 为四轮 PID、B 槽、第 8 代。源代码从该次 ESP32 构建副本、嵌入网页和未更改的 STM32 限位源码整理，构建基线为 `a36b7ea2f7c70008f57fe161da3f1f79e2004d8a`。

| 镜像 | 字节数 | SHA-256 |
| --- | ---: | --- |
| ESP32 `esp32_app_v0740.bin` | 1287248 | `e1ead98aad38af25b47a6a503c6c4538f51527ce8a9f11e5f26372d8b8287500` |
| STM32 `stm32_ota_pid.bin` | 80092 | `8e9c2c02c5b95e562c834f82172403ef727ceb3012bb9416b2e0587a859b6dff` |

原始固件保留在维护电脑本地，未公开二进制：ESP32 镜像嵌入安装专用的本地 OTA 认证数据。此目录发布版本和校验摘要，源码不包含该认证文件。重新构建时请使用自己的 `esp32/ota_access.json`；新生成镜像的 SHA-256 不要求与原始镜像相同。

## 功能与验证范围

- 下限位 PB7、上限位 PB4，NC 接 GND；按下或断线阻止朝该端运动，允许反向退出。B 上升，A 下降。
- 独立测试页：`http://192.168.4.1/spray-bench/limits.html`。
- 台架一键标定：3600 Hz 找下端、释放开关、测上端、返回下端；完整行程与夹爪参数保存，工作行程可选 50%／75%／100%。
- ESP32 云端解析支持操作码 20～22，原下限位复位流程和四轮 PID 保留。
- 用户报告手动限位测试通过；一键自动标定未验证。「进入台架」指令确认超时、按钮灰色仍是此快照的已知问题。
- 不含未烧录的 0.7.41 首页相机预览和后续标定会话修复；本次不重新烧录或部署服务器。

## 构建入口

从仓库根目录运行，所需 SDK、编译器及路径参数见各脚本 `--help` 和 [SOURCES.md](../../../sensor_test/SOURCES.md)：

```powershell
python firmware/remote_control/tools/build_integrated.py --profile pcb_v2 --camera-topology stm32-hub
python firmware/remote_control/tools/build_stm32_iap.py --wheel-mode pid
```

ESP32 使用已有 OTA 分区的应用 BIN。STM32 使用双槽 OTA 包，需先有匹配的 IAP 引导程序；不能把双槽包作为普通单槽 HEX 写入。

[完整测试步骤](../../../../software/spray_bench/README.md) · [烧录确认](../../validation/20261212/slide_limits_ota.json) · [源码核对记录](../../validation/20261213/v0740_source_snapshot.json)
