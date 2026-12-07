# VL6180X 初始化序列来源

`tof.c` 的寄存器初始化值及测量顺序参考本地供应商提供的 `Adafruit_VL6180X.zip` 中 `Adafruit_VL6180X.cpp`。底层 I²C 与有超时状态机为本工程重新编写。

保留随附源文件的说明：

```text
@file Adafruit_VL6180X.cpp
@mainpage Adafruit VL6180X ToF sensor driver

@section intro_sec Introduction
This is the documentation for Adafruit's VL6180X driver for the
Arduino platform. It is designed specifically to work with the
Adafruit VL6180X breakout: http://www.adafruit.com/products/3316

These sensors use I2C to communicate, 2 pins (SCL+SDA) are required
to interface with the breakout.

Adafruit invests time and resources providing this open source code,
please support Adafruit and open-source hardware by purchasing
products from Adafruit!

@section author Author
Written by ladyada for Adafruit Industries.

@section license License
BSD license, all text here must be included in any redistribution.
```

## 扩展测距

三路 VL6180X 使用 3× 缩放，每个原始计数对应 3 mm。上报距离保持毫米，20 mm 近端过滤和器件状态码继续生效。初始化按各探头的出厂偏移进行换算，并保留 3× 配置下的跨重启偏移。500 mm 的实物测距能力受目标表面和环境光影响，需实测。

[ST VL6180X API Integration Guide](https://www.st.com/resource/en/product_presentation/vl6180x_api_integrationguide.pdf#page=47)
