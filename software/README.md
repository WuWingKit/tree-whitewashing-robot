# 上位机与操作界面

底盘测试已提供无需安装的浏览器控制页，由S3托管，见[使用步骤](../firmware/remote_control/README.md)和[网页源码](../firmware/remote_control/esp32/RemoteControl/index.html)。

新增 [sensor_control](sensor_control/README.md)：电脑端双相机角色切换、受控场景 HSV/轮廓树干候选、可见白色比例、标定配置、三路 ToF 状态、单树作业状态机和合成回放。配套固件 0.7.0 加入 STM32 本地测距联锁与有限步数喷涂。默认只观察；真实树干数据、端点及运动响应需要实测。几何假设与测距边界见[感知设计](../docs/05-perception.md)。
