# 上位机与操作界面

底盘测试已提供无需安装的浏览器控制页，由S3托管，见[使用步骤](../firmware/remote_control/README.md)和[网页源码](../firmware/remote_control/esp32/RemoteControl/index.html)。

喷涂台架页面运行在操作电脑，通过车载热点与 ESP32 通信。操作员完成标定后，可由 STM32 独立运行单次周期。见[喷涂台架说明](spray_bench/README.md)。

[单株页](spray_bench/single.html)支持右侧作业相机的棕色色块对中和 ToF 复核。前方相机受源分辨率限制，自动进场暂不可用。尚未验证天然树皮识别和涂层覆盖率。参见[复刻与测试边界](../docs/16-prototype-reproduction.md)。
