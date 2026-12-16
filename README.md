# Tree Whitewashing Robot

**ToF diagnosis:** The flashed 0.7.70 code and both OTA confirmations are published. Persistent status 257 cleared after full sensor power-off without firmware changes; root cause remains provisional. See the [diagnosis record](firmware/remote_control/releases/v0.7.70/TOF_257_DIAGNOSIS.zh-CN.md).

**[0.7.70-visual-trim](firmware/remote_control/releases/v0.7.70/README.md)** Demo return now uses automatic forward/reverse visual trim pulses with new post-stop images before resuming coating. Keeps configurable motion settings, original modes and OTA fixes. See release notes for installation status.

**[0.7.69-ota-recovery](firmware/remote_control/releases/v0.7.69/README.md)** Fix OTA offer timing and refresh complete stop reports after blocking operations. ESP32 USB read-back verified; matching STM32 cloud OTA confirmed. Includes all configurable video-demo controls from 0.7.68.

**[0.7.68-video-controls](firmware/remote_control/releases/v0.7.68/README.md)** LAN single-tree video demo now supports configurable reverse/approach/departure time and PWM, separate preparation and filming-start buttons, and optional pump-on during coating. Original stationary and normal modes remain available. See release notes for OTA status.

**[0.7.67-video-demo](firmware/remote_control/releases/v0.7.67/README.md)** LAN single-tree page defaults to a video demo: preserve stationary localization/coating, then drive forward for one second after claw opening. Includes the stationary wheel-fault reset from 0.7.66. Normal mode remains available. Both boards are confirmed via cloud OTA. Physical motion remains to be checked on site.

**[0.7.65-tof-return](firmware/remote_control/releases/v0.7.65/README.md)** Work ToF accepts 118–138 mm. The vehicle stays parked during open-claw descent and confirms the lower limit before departure. See the release record for OTA status and test scope.

[English](README.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md)

[![ESP-IDF 5.4.2](hardware/images/badges/esp-idf.svg)](firmware/remote_control/INTEGRATED.md) [![Arduino-ESP32 3.2.1](hardware/images/badges/arduino-esp32.svg)](firmware/remote_control/INTEGRATED.md) [![Arm Compiler 5](hardware/images/badges/arm-compiler.svg)](firmware/remote_control/README.md) [![STM32F4 DFP 2.11.0](hardware/images/badges/stm32f4-dfp.svg)](firmware/remote_control/stm32/RemoteControl.uvprojx) [![Flask 3.1.2](hardware/images/badges/flask.svg)](cloud/requirements.txt) [![Gunicorn 23.0.0](hardware/images/badges/gunicorn.svg)](cloud/requirements.txt)

A four-wheel robot for applying a white protective coating around tree trunks. A side-mounted spray arm opens around the trunk and travels along a vertical slide. The V4.2 prototype uses an STM32F407 for vehicle control and an ESP32-S3 for Wi-Fi, camera processing, and the operator interface.

## Prototype and CAD

| SolidWorks V21 assembly | Physical V4.2 prototype |
| --- | --- |
| ![V21 isometric CAD view of the robot](hardware/images/vehicle-v21-isometric.png) | ![The built robot with its open spray arm, slide and fluid system](hardware/images/vehicle-v42-prototype.jpg) |

| V21 side view | Spray arm mechanism |
| --- | --- |
| ![V21 side view showing the lower-deck USB hub](hardware/images/vehicle-v21-side.png) | ![CAD detail of the articulated spray arm and gears](hardware/images/gripper.png) |

The V21 side view shows the four-port USB hub installed above the rear wheel. The spray arm image is a separate mechanism detail.

## Camera and ToF coverage

The CAD studies show the 90° front camera, the 70° right-side working camera, and the three ToF sensors. The working ToF moves with the slide. The front and rear auxiliary ToF sensors stay on the chassis and measure toward the working side.

![CAD top view showing the fields of view of the front and working cameras](hardware/images/sensors/camera-fields.en.png)

![CAD rear view showing the working ToF field of view and range bands](hardware/images/sensors/working-tof-range.en.png)

<details>
<summary>PVC alignment and auxiliary ToF geometry</summary>

![CAD detail of the spray ring and the test distance bands for 25 mm and 32 mm PVC tubes](hardware/images/sensors/pvc-alignment.en.png)

![CAD top view showing the front and rear auxiliary ToF beams and the order in which a tube passes them](hardware/images/sensors/auxiliary-tof.en.png)

</details>

The field-of-view dimensions and PVC alignment bands are CAD estimates. The extended 100–500 mm band is a test range. Confirm the usable distance and valid reading rate with the actual targets and lighting.

## Current vehicle status

**2026-12-15 · [0.7.61-single-preview](firmware/remote_control/releases/v0.7.61/README.md)** now runs on the ESP32. The single-tree page shares the LAN camera preview, color correction and target overlay. Camera checks passed on the stationary vehicle, with some stale samples. A complete single-tree run still needs field verification.

**2026-12-15   [0.7.59-camera-180](firmware/remote_control/releases/v0.7.59/README.md)** rotates both camera feeds 180° relative to 0.7.58 before detection and drawing. Cloud OTA confirmed the new ESP32 build. STM32 remains in slot A, generation 11. Live orientation and driving checks are pending.

**2026-12-14 · ESP32 `0.7.57-front-vision` confirmed through cloud OTA; STM32 remains slot B, generation 10.** Front and work cameras share the same wooden-brown target profile, low-light contour detection, bounding box and center marker in both LAN and cloud previews. The front camera has no reference line or alignment decision. The work camera retains the fixed 50% image midpoint, ±3% image-width band and two-frame green indication. No new motion or pump action is added. Live front-camera visual acceptance remains pending with the operator. No server deployment was needed; capture still switches between cameras. [Release notes](firmware/remote_control/releases/v0.7.57/README.md) · [OTA and offline checks](firmware/remote_control/validation/20261214/front_vision_v0757.json)

**2026-12-14 · ESP32 0.7.56-vision-mixer and STM32 slot B, generation 10 confirmed by OTA.** The 0.7.55 shadow detector and fixed image center are preserved. Manual driving works without video. The mixer starts at cold power-on and keeps its state when the driving lease ends. Switch it off separately before servicing. The spray cycle accepts 200–7200 Hz. Moving single-tree trials require the vehicle hotspot. [Deployment and feature matrix](firmware/remote_control/releases/v0.7.56/README.md)

**Cloud release 0.7.52 · 2026-12-14** · [Operator handover (Chinese)](firmware/remote_control/releases/v0.7.52/README.md). The cloud console now supports a WebSocket control channel and HTTPS fallback. The merged image was build-only at the 0.7.52 handover; current vehicle status is given above for 0.7.61. LAN alignment remains advisory only.

**0.7.51 vehicle snapshot: ESP32 `0.7.51-lan-vision-preview`**, confirmed through cloud OTA on **2026-12-14**. STM32 remains in **slot A, generation 9**. The LAN work-camera view detects the replacement wooden-brown sample and shows its visible contour, bounding box and center. The center reference turns green after **2 distinct valid frames** put the target's horizontal bounding-box center within **±3% of image width**. **Indication only: automatic stopping is unavailable**, including requests from old tabs; recognition does not start, steer or spray. Connect to `TreeRobotTest`, reload the [LAN homepage](http://192.168.4.1/) with Ctrl+F5, and select the work camera. Final live-view inspection is pending with the operator. This update did not reflash STM32 or deploy the server. [Release notes](firmware/remote_control/releases/v0.7.51/README.md) · [OTA and code validation](firmware/remote_control/validation/20261214/lan_vision_v0751.json)

**0.7.48 vehicle display snapshot: ESP32 `0.7.48-lan-camera-color`**, confirmed through cloud OTA on **2026-12-14**. STM32 remains in **slot A, generation 9**. Built on `860aa37`, this retains calibration, ToF preview and control recovery, fixes duplicated CORS headers that prevented browser image display, and applies **180° rotation plus red/blue correction** for the current STM32 Hub cameras. **The operator confirmed live video, orientation and displayed colors are normal.** Connect to `TreeRobotTest`, open the [LAN homepage](http://192.168.4.1/), reload old tabs with **Ctrl+F5**, and select front or work camera. Capture remains one camera at a time. This update changed only ESP32 firmware; it did not reflash STM32, deploy the server or retune brown-detection thresholds. [Release notes](firmware/remote_control/releases/v0.7.48/README.md) · [OTA and validation](firmware/remote_control/validation/20261214/lan_camera_v0748.json)

**2026-12-13 LAN preview snapshot: ESP32 `0.7.43-lan-camera-net`**, confirmed through cloud OTA on **2026-12-13**. STM32 remains the four-wheel PID build in **slot B, generation 8**. Built on `09a3abc`, this retains Wi-Fi recovery and adds front/work camera selection to the [hotspot homepage](http://192.168.4.1/). It fixes legitimate AP image requests being rejected as HTTP 403 on dual-stack sockets. Front → work → front testing returned **48 / 47 / 58 distinct frames**, using the **160 × 120 MJPEG flow profile**, one camera at a time. Reload old tabs with **Ctrl+F5**. No STM32 update, server deployment or motion test was performed. [Release notes](firmware/remote_control/releases/v0.7.43/README.md) · [OTA and LAN verification](firmware/remote_control/validation/20261213/lan_camera_v0743.json)

On **2026-12-12**, cloud OTA installed ESP32 **`0.7.40-slide-limits`** and the matching STM32 four-wheel PID firmware in **slot B, generation 8**. That snapshot includes the PB7/PB4 directional limit protection, a separate limit-test page, 3600 Hz full-travel calibration, and 50%/75%/100% working-travel selection while retaining stored claw parameters. The operator reported the manual limit test passed; automatic calibration has **not** been verified on the vehicle. Cloud operations 20–22 are accepted by the ESP32 parser. This repository update does not deploy server files. The 0.7.40 snapshot excludes the later homepage camera preview and bench-session changes. [Version and checksums](firmware/remote_control/releases/v0.7.40/README.md) · [OTA verification](firmware/remote_control/validation/20261212/slide_limits_ota.json) · [Limit-test instructions](software/spray_bench/README.md)

The V4.2 vehicle was updated over the air on **2026-12-08**. The ESP32 reported **`0.7.29-dual-link-pid`**, and the STM32 confirmed the PID build in **slot A, generation 7**. The firmware source revision is [`87f7934`](https://github.com/WuWingKit/tree-whitewashing-robot/commit/87f7934). [OTA and telemetry verification](firmware/remote_control/validation/20261208/dual_link_pid.json)

On **2026-12-10**, the ESP32 image-quality preview **`0.7.38-cloud-image-quality`** was confirmed through cloud OTA. The STM32 remains in **slot A, generation 7**. This update covers image processing and target overlays; it does not establish a new drive, spray-cycle, or stream-stability validation. [Image-quality validation](firmware/remote_control/validation/20261210/image_quality.json)

| System | Verified status |
| --- | --- |
| Drive and wheel-speed PID | Manual driving worked in earlier tests. After the latest update, the STM32 reported closed-loop mode and all four encoder counters reported zero at rest with no fault flags. Wheel direction and PID tuning under load still require a driving test. |
| Cameras and vision | Both cameras can be selected for live preview. The current setup was tested at 160 × 120 MJPEG. Brown-region overlays and horizontal centering provide positioning cues. Visual steering and automatic spraying based on detections remain future work. |
| Three ToF modules | The firmware reports validity and age for each reading. The 3× range configuration is included. The usable range on PVC and tree surfaces still requires field calibration. |
| Spray arm, HU108 slide and pump | Local calibration and a single spray cycle were tried on the vehicle in earlier tests. The STM32 stores calibration and runs the confirmed cycle locally. The operator re-establishes the bottom reference after a power restart or interrupted cycle. |
| Pump and mixer | Both outputs were tested separately from the operator page. |

## Camera image quality preview

`0.7.38-cloud-image-quality` restores brown-target overlays with an edge-preserving spatial denoiser, gentle highlight compression, and JPEG quality 93. Detection runs on the decoded source before display processing, so tone mapping does not change the color measurements. That release covered the earlier pale sample in bright light and shade. Version 0.7.55 adds dim-light support and contour checks to the replacement wooden-brown sample profile; it remains color segmentation, not a trained tree-trunk model.

The green rectangle encloses the detected visible region. A white cross marks its bounding-box center; the magenta dot marks the mask centroid. Camera 2 also shows the image's horizontal midpoint as a dashed line. Confidence and the centering decision remain separate from the green rectangle. Cropped or occluded parts are not reconstructed, and these observations do not start motion or spraying.

Region cleanup removes narrow color attachments. A diffuse region must retain at least 85% of its observed area during refinement. This rejects severe shape changes, including the tested hand-only case. The separate dark-brown-marker experiment is not included.

The firmware requests the camera's high-quality profile and processes up to 320 × 240 pixels. The latest received source frames are still **160 × 120**; enlarging the browser preview adds no source detail. Highlight compression is display processing, not hardware exposure control, and cannot restore clipped detail. Higher source resolution and stream stability remain separate work.

Offline checks: `python firmware/remote_control/tools/test_core.py --suite camera-image` and `python firmware/remote_control/tools/test_brown_codec.py`. Private reference images and device-specific binaries are not committed.

## Operate the prototype

| Connection | Entry point |
| --- | --- |
| Cloud | Sign in to the [cloud console](https://robot.qianban.cloud/) for vehicle control, camera preview, the spray bench, and ESP32 or STM32 OTA. |
| Local Wi-Fi | Join the vehicle hotspot `TreeRobotTest` and open the [local control page](http://192.168.4.1/) or [local spray bench](http://192.168.4.1/spray-bench/). Direct access works without an internet uplink. |

Both interfaces show the actual drive mode, encoder counts per second, and fault flags. The interfaces share control ownership, so stop and lock the active session before switching. Once the STM32 confirms a spray cycle has started, it completes the sequence on the vehicle if the browser disconnects. The cycle opens the arm, lowers the slide to its calibrated bottom position, closes the arm, raises the slide during spraying, stops the pump at the top, opens the arm, and returns to the bottom.

[Spray bench calibration](software/spray_bench/README.md) · [MD04 encoder wiring](firmware/remote_control/WIRING.md#5-md04-编码器接口与速度闭环) · [OTA guide](cloud/OTA_GUIDE.md)

## System architecture

- **STM32F407** controls the four MD04 motor channels, closes the wheel-speed loops using encoder feedback, reads three ToF sensors, and runs the spray sequence.
- **ESP32-S3** bridges Wi-Fi and STM32 over UART. It receives JPEG frames over SPI, draws brown-region overlays, and reports horizontal alignment cues. Camera 2 uses the working-side view.
- **Two USB cameras** connect through a hub to STM32 USB2. The operator interface selects which camera to preview.
- **Upper assembly** includes the geared spray arm, HU108-driven slide, reservoir, pump, and mixer.

[Vision observation and limitations](cloud/README.md#色块识别打框与横向中心观测) · [V4.2 pin map](firmware/board_profiles/WIRING_PCB_V2.md) · [System requirements](docs/01-requirements.md)

## Build and test

Run from the repository root with the documented toolchains. The STM32 IAP builder supports `off`, `feedback`, and `pid` wheel modes. The commands below build the installed PID configuration for both STM32 slots and the matching ESP32 application. They leave device flash untouched.

```powershell
python firmware/board_profiles/generate.py --check
python firmware/remote_control/tools/test_core.py --suite wheel
python firmware/remote_control/tools/test_core.py --suite spray
python -m unittest cloud.test_robot_server
python firmware/remote_control/tools/build_stm32_iap.py --wheel-mode pid
python firmware/remote_control/tools/build_integrated.py --profile pcb_v2 --camera-topology stm32-hub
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
