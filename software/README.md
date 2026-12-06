# 上位机与操作界面

底盘测试已提供无需安装的浏览器控制页，由S3托管，见[使用步骤](../firmware/remote_control/README.md)和[网页源码](../firmware/remote_control/esp32/RemoteControl/index.html)。

喷涂台架页面运行在操作电脑，通过车载热点与 ESP32 通信。操作员完成标定后，可由 STM32 独立运行单次周期。见[喷涂台架说明](spray_bench/README.md)。

尚无完整视觉上位机、树干识别或覆盖率算法交付。几何假设与测距边界见[感知设计](../docs/05-perception.md)。
