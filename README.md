# Tree Whitewashing Robot

[English](README.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md)

[![ESP-IDF 5.4.2](hardware/images/badges/esp-idf.svg)](firmware/remote_control/INTEGRATED.md) [![Arduino-ESP32 3.2.1](hardware/images/badges/arduino-esp32.svg)](firmware/remote_control/INTEGRATED.md) [![Arm Compiler 5](hardware/images/badges/arm-compiler.svg)](firmware/remote_control/README.md) [![STM32F4 DFP 2.11.0](hardware/images/badges/stm32f4-dfp.svg)](firmware/remote_control/stm32/RemoteControl.uvprojx) [![Flask 3.1.2](hardware/images/badges/flask.svg)](cloud/requirements.txt) [![Gunicorn 23.0.0](hardware/images/badges/gunicorn.svg)](cloud/requirements.txt)

A four-wheel robot for applying a white protective coating around tree trunks. A side-mounted spray arm opens around the trunk and travels along a vertical slide. The V4.2 prototype uses an STM32F407 for vehicle control and an ESP32-S3 for Wi-Fi, camera processing, and the operator interface.

> **Before rebuilding** · The 90° front camera is currently unusable for autonomous approach. At 160 × 120, a distant trunk is too small to track reliably. Replicating the full workflow requires further development of the main controller or sensing module. Start with the 70° right-side camera and a stationary target.

[Project film · 2:07](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/robot-showcase.mp4) · [Robot and camera · 19 s](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-side-camera.mp4) · [Presentation (Chinese)](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/project-slides.zh-CN.pptx) · [All downloads](https://github.com/WuWingKit/tree-whitewashing-robot/releases/tag/prototype-2026-12-17)

![Indoor trial with an upright brown PVC pipe](hardware/images/trials/cycle.gif)

Indoor prototype trial at 2.4× speed. The roadside sequence in the film is a simulation. Only the indoor trial has location sound.

## What the prototype demonstrated

| Subsystem | Evidence and limits |
| --- | --- |
| Drive | Four-wheel differential drive and encoder PID. Check wheel polarity, counts and gains again under load. |
| Positioning | The right camera locates a brown patch. The working ToF checks lateral distance. The test target is a 25 mm brown PVC tube. Natural bark and outdoor lighting still need testing. |
| Spray cycle | With the chassis stopped, the arm closes, the slide rises with the pump on, then the pump stops. The arm opens and the slide returns to its lower limit before departure. The footage does not measure coating thickness or coverage. |
| LAN and cloud | Local control, calibration and preview use the vehicle hotspot. The server supports remote control, telemetry, OTA and recording import. Operators must configure their own credentials. |
| Front camera | The dual-camera code and recording tools remain available for development. Preview alone cannot establish a reliable slowdown or camera handoff. Unattended operation has not been validated. |

## One trial, two views

| Approach | Stop beside the target | Close the arm |
| --- | --- | --- |
| ![Approach](hardware/images/trials/approach.jpg) | ![Stop beside the target](hardware/images/trials/align.jpg) | ![Close the arm](hardware/images/trials/close.jpg) |

| Lift and spray | Stop the pump and open | Departure |
| --- | --- | --- |
| ![Lift and spray](hardware/images/trials/lift.jpg) | ![Stop the pump and open](hardware/images/trials/open.jpg) | ![Departure](hardware/images/trials/leave.jpg) |

| Right camera · before alignment | Right camera · centered |
| --- | --- |
| ![Right camera · before alignment](hardware/images/trials/offset.jpg) | ![Right camera · centered](hardware/images/trials/center.jpg) |

The green outline shows the detected region. Compare the white cross with the vertical reference. The inset recording was aligned in editing. It does not provide a common hardware timestamp.

[External view](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-external.mp4) · [Right camera capture](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-recognition.mp4) · [Edited comparison](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-side-camera.mp4)

## Reproduce the stationary test first

1. Isolate drive and attachment power before wiring. The mixer may start on power-up. Verify both limit inputs and the emergency stop before powering actuators. Keep drive power disconnected for this test.
2. Join `TreeRobotTest` and open [Single tree](http://192.168.4.1/single/). Keep one tab in the foreground. Calibrate the slide and claw. Select 50% travel and leave the pump off.
3. Place the tube on the right. At 160 pixels wide, the sample center window is 72–88 px. The working ToF must report two fresh readings of 117–141 mm. Recalibrate after changing geometry.
4. In filming mode, use **原地空跑** (stationary dry run). Reposition manually if needed. Verify opening and bottom return before a supervised water test. Avoid the reverse and navigation buttons.

[Calibration](software/spray_bench/README.md) · [Stationary test](software/spray_bench/拍摄喷涂_0.7.71.md) · [Dual-camera development notes](software/spray_bench/双摄拍摄_0.7.73.md)

## What needs further development

**Controller path.** Measure the resolution negotiated on USB, frame age and valid frame rate after SPI transport. If the controller cannot process the required frames in time, add an onboard vision processor. Keep motor control and interlocks on the STM32.

**Sensor path.** Test a different lens, camera module or independent approach sensor. Benchmark missed detections, false stops and stopping error at several distances in sun and shade. Upscaling the browser image cannot restore missing detail.

[Reproduction guide and test scope (Chinese)](docs/16-prototype-reproduction.md)

## Mechanical downloads

| Revision | Files | Scope |
| --- | --- | --- |
| V25 | [SolidWorks 2020](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V25-SolidWorks2020.zip) · [STEP + STL](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V25-STEP-STL.zip) | Assembly used for the animation. Extract the entire folder before opening it. |
| V26 | [Assembly](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V26-gripper-revision.zip) · [Print guide](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V26-print-guide.zip) | Revised gripper mount and ToF clearance. Inspect the two switch contacts and carriage reference warning. Load testing is pending. |

## Prototype and CAD

| SolidWorks V21 assembly | Physical V4.2 prototype |
| --- | --- |
| ![V21 isometric CAD view of the robot](hardware/images/vehicle-v21-isometric.png) | ![The built robot with its open spray arm, slide and fluid system](hardware/images/vehicle-v42-prototype.jpg) |

| V21 side view | Spray arm mechanism |
| --- | --- |
| ![V21 side view showing the lower-deck USB hub](hardware/images/vehicle-v21-side.png) | ![CAD detail of the articulated spray arm and gears](hardware/images/gripper.png) |

The V21 side view shows the four-port USB hub installed above the rear wheel. The spray arm image is a separate mechanism detail.

<details>
<summary>Camera and ToF geometry (CAD estimates)</summary>

The CAD studies show the 90° front camera, the 70° right-side working camera, and the three ToF sensors. The working ToF moves with the slide. The front and rear auxiliary ToF sensors stay on the chassis and measure toward the working side.

![CAD top view showing the fields of view of the front and working cameras](hardware/images/sensors/camera-fields.en.png)

![CAD rear view showing the working ToF field of view and range bands](hardware/images/sensors/working-tof-range.en.png)

<details>
<summary>PVC alignment and auxiliary ToF geometry</summary>

![CAD detail of the spray ring and the test distance bands for 25 mm and 32 mm PVC tubes](hardware/images/sensors/pvc-alignment.en.png)

![CAD top view showing the front and rear auxiliary ToF beams and the order in which a tube passes them](hardware/images/sensors/auxiliary-tof.en.png)

</details>

The field-of-view dimensions and PVC alignment bands are CAD estimates. The extended 100–500 mm band is a test range. Confirm the usable distance and valid reading rate with the actual targets and lighting.

</details>

## System architecture

- **STM32F407** controls the four MD04 motor channels, closes the wheel-speed loops using encoder feedback, reads three ToF sensors, and runs the spray sequence.
- **ESP32-S3** bridges Wi-Fi and STM32 over UART. It receives JPEG frames over SPI, draws brown-region overlays, and reports horizontal alignment cues. Camera 2 uses the working-side view.
- **Two USB cameras** connect through a hub to STM32 USB2. The operator interface selects which camera to preview.
- **Upper assembly** includes the geared spray arm, HU108-driven slide, reservoir, pump, and mixer.

[Vision observation and limitations](cloud/README.md#色块识别打框与横向中心观测) · [V4.2 pin map](firmware/board_profiles/WIRING_PCB_V2.md) · [System requirements](docs/01-requirements.md)

The [hotspot](http://192.168.4.1/) works without Internet access. The [cloud console](https://robot.qianban.cloud/) needs an authorized account and an online vehicle. Stop and lock the current session before changing control paths. Keep the control tab active. A lost link can abort a mission.

## Source snapshot and verification

This snapshot pairs the `0.7.73-dual-film` baseline with an STM32 ToF recovery patch. Host tests cover a pending reading after restart, a busy probe, a missing interrupt, disconnection and no echo. The release contains source, media and mechanical files. It does not certify a flashed build or autonomous field operation.

Run in the repository root on Windows. Install the dependencies below first. Use a new, empty build directory for the ESP32. The final two commands build firmware without flashing it.

```powershell
python firmware/board_profiles/generate.py --check
python firmware/remote_control/tools/test_core.py --suite wheel
python firmware/remote_control/tools/test_core.py --suite spray
python firmware/remote_control/tools/test_core.py --suite tof
python firmware/remote_control/tools/test_core.py --suite single-tree
python -m unittest cloud.test_robot_server cloud.test_control_socket
python firmware/remote_control/tools/build_stm32_iap.py --wheel-mode pid
python firmware/remote_control/tools/build_integrated.py --profile pcb_v2 --camera-topology stm32-hub --work E:/espwork/clean073
```

The STM32 build uses Keil ARM Compiler 5 and ST HAL/CMSIS. The ESP32 build uses ESP-IDF 5.4.2 and Arduino-ESP32 3.2.1. Install the cloud test dependencies from [cloud/requirements.txt](cloud/requirements.txt). Use the [third-party source notes](firmware/sensor_test/SOURCES.md) and the [OTA guide](cloud/OTA_GUIDE.md) to prepare the dependencies and locate the binaries. Device-specific binaries and credentials stay outside the repository.

## Project files

| Area | Reference |
| --- | --- |
| Firmware and board profiles | [Firmware](firmware/README.md) · [GPIO source of truth](firmware/board_profiles/pinmaps.json) |
| PCBs and bills of materials | [PCB releases](hardware/pcb/README.md) |
| CAD and printable parts | [Mechanical files](hardware/mechanical/README.md) |
| Cloud deployment and software | [Cloud service](cloud/README.md) · [Software index](software/README.md) |
| Design, history, and third-party material | [Design decisions](docs/10-decisions.md) · [Changelog](CHANGELOG.md) · [Third-party notes](THIRD_PARTY.md) |

A project license has yet to be selected.

[Encoder wiring](firmware/remote_control/WIRING.md) · [Previous releases](firmware/remote_control/releases/) · [SHA-256](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/SHA256SUMS.txt)
