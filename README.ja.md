# 樹木白塗りロボット

[English](README.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md)

[![ESP-IDF 5.4.2](hardware/images/badges/esp-idf.svg)](firmware/remote_control/INTEGRATED.md) [![Arduino-ESP32 3.2.1](hardware/images/badges/arduino-esp32.svg)](firmware/remote_control/INTEGRATED.md) [![Arm Compiler 5](hardware/images/badges/arm-compiler.svg)](firmware/remote_control/README.md) [![STM32F4 DFP 2.11.0](hardware/images/badges/stm32f4-dfp.svg)](firmware/remote_control/stm32/RemoteControl.uvprojx) [![Flask 3.1.2](hardware/images/badges/flask.svg)](cloud/requirements.txt) [![Gunicorn 23.0.0](hardware/images/badges/gunicorn.svg)](cloud/requirements.txt)

樹幹の周囲に白色の保護塗料を塗布する四輪ロボットです。車体の側面には、樹幹を囲むように開閉する噴霧アームと、そのアームを昇降させる垂直スライドがあります。V4.2 試作機では STM32F407 が車体を制御し、ESP32-S3 が Wi-Fi、カメラ画像の処理、操作画面を担当します。

> **再現する前に**　前方 90° カメラは入力が 160 × 120 画素で、離れた幹を安定して追跡できません。現状では自動接近の判断には使えません。全工程を再現するには主制御系またはセンサーモジュールの追加開発が必要です。まず右側 70° カメラで停車試験を行ってください。

[紹介映像 · 2 分 07 秒](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/robot-showcase.mp4) · [実機と認識画面 · 19 秒](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-side-camera.mp4) · [発表資料（中国語）](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/project-slides.zh-CN.pptx) · [全資料とチェックサム](https://github.com/WuWingKit/tree-whitewashing-robot/releases/tag/prototype-2026-12-17)

![茶色の塩ビ管を使った室内試験](hardware/images/trials/cycle.gif)

上の動画は室内試験の約 2.4 倍速です。紹介映像の街路樹への連続作業はシミュレーションです。室内試験の場面のみ現場音を収録しています。

## 実機で確認した範囲

| 機能 | 確認内容と制約 |
| --- | --- |
| 走行 | 四輪差動駆動と各輪のエンコーダー PID 制御。モーターや荷重を変えたら回転方向、カウント、ゲインを再確認します。 |
| 位置合わせ | 右側カメラが茶色領域を検出し、中央の ToF が側方距離を測ります。外径 25 mm の茶色い塩ビ管で試験しました。実際の樹皮と屋外光は未検証です。 |
| 噴霧 | 停車してアームを閉じ、上昇中だけ送液します。設定高さでポンプを止めてアームを開き、下限に戻ってから発進します。膜厚と被覆率は未測定です。 |
| 通信 | 車載 Wi-Fi で操作、校正、プレビューができます。サーバーは遠隔操作、状態監視、OTA、録画の取り込みに対応します。認証情報は別途設定します。 |
| 前方カメラ | 切り替え処理と録画ツールは開発用に残しています。プレビューが表示されても減速とカメラ切り替えを確実に判断できず、無人連続運転は未検証です。 |

## 同じ試験を二つの視点から見る

| 接近 | 停車して位置合わせ | アームを閉じる |
| --- | --- | --- |
| ![接近](hardware/images/trials/approach.jpg) | ![停車して位置合わせ](hardware/images/trials/align.jpg) | ![アームを閉じる](hardware/images/trials/close.jpg) |

| 上昇・噴霧 | 送液停止・開放 | 発進 |
| --- | --- | --- |
| ![上昇・噴霧](hardware/images/trials/lift.jpg) | ![送液停止・開放](hardware/images/trials/open.jpg) | ![発進](hardware/images/trials/leave.jpg) |

| 右側カメラ・調整前 | 右側カメラ・中央範囲内 |
| --- | --- |
| ![右側カメラ・調整前](hardware/images/trials/offset.jpg) | ![右側カメラ・中央範囲内](hardware/images/trials/center.jpg) |

緑の枠は検出領域、白い十字は外接矩形の中心です。縦の基準線とのずれで位置を確認します。映像は編集時に合わせたため、通信遅延の測定には使えません。

[実機の映像](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-external.mp4) · [右側カメラの録画](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-recognition.mp4) · [比較映像](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/bench-side-camera.mp4)

## 最初は停車したまま動作確認

1. 配線時は車輪と作業機の動力を切ります。通電時に攪拌機が始動する場合があります。上下限入力と非常停止を確認し、車輪の動力は切ったままにします。
2. `TreeRobotTest` に接続して[単木作業](http://192.168.4.1/single/)を一つのタブで前面に開きます。スライドとアームを校正し、ストロークを 50% に設定してポンプを切ります。
3. 右側に管を置きます。試作機では幅 160 画素のうち中心が 72～88 画素、作業用 ToF の新しい測定値が連続 2 回とも 117～141 mm であることを確認します。取付位置や管径が変わると再校正が必要です。
4. 撮影モードで **原地空跑**（停車・無送液）を選びます。位置は手動で合わせます。開放と下限復帰を確認してから、監視下で清水試験を行います。後退やナビ走行は選びません。

[校正](software/spray_bench/README.md) · [停車試験](software/spray_bench/拍摄喷涂_0.7.71.md) · [二眼カメラ開発と録画形式](software/spray_bench/双摄拍摄_0.7.73.md)

## 全工程の再現に必要な追加開発

**制御側。** USB で決まる解像度、SPI 転送後の有効フレームレートと画像の経過時間を測ります。処理が追いつかない場合は画像処理基板を追加し、駆動とリミット監視は STM32 に残します。

**センサー側。** 画角の違うレンズ、高解像度カメラ、接近用の独立センサーを比較します。距離と照明ごとに見逃し率、誤停止回数、停止誤差を記録します。ブラウザーで拡大しても元画像の情報量は増えません。

[再現手順と検証範囲（中国語）](docs/16-prototype-reproduction.md)

## 機体モデルと印刷用データ

| 版 | ファイル | 確認範囲 |
| --- | --- | --- |
| V25 | [SolidWorks 2020](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V25-SolidWorks2020.zip) · [STEP + STL](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V25-STEP-STL.zip) | 映像に使用した機体です。フォルダー全体を展開してください。 |
| V26 | [組立モデル](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V26-gripper-revision.zip) · [印刷と組立](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/V26-print-guide.zip) | アーム基部と ToF 配線スペースを改良。上下スイッチの接触とスライダー参照警告は要確認。実負荷試験は未実施です。 |

## 試作機と CAD

| SolidWorks V21 アセンブリ | V4.2 実機 |
| --- | --- |
| ![V21 ロボット全体の等角 CAD ビュー](hardware/images/vehicle-v21-isometric.png) | ![噴霧アームを開いた試作機、昇降スライドと送液系統](hardware/images/vehicle-v42-prototype.jpg) |

| V21 側面図 | 噴霧アームの機構 |
| --- | --- |
| ![V21 の後輪上方に取り付けた USB ハブ](hardware/images/vehicle-v21-side.png) | ![噴霧アームと歯車の CAD 詳細](hardware/images/gripper.png) |

V21 側面図では、4 ポート USB ハブが後輪の上方に取り付けられています。アームの図は機構単体の詳細です。

<details>
<summary>カメラ画角と ToF の幾何計算（設計値）</summary>

CAD 図は、90° の前方カメラ、70° の右側作業用カメラ、3 台の ToF センサーの配置を示します。作業用 ToF はスライドに合わせて昇降します。前後の補助 ToF は車体に固定され、どちらも作業側を測距します。

![前方カメラと作業用カメラの視野を示す車両の CAD 平面図](hardware/images/sensors/camera-fields.ja.png)

![作業用 ToF の視野と測距範囲を示す車両の CAD 背面図](hardware/images/sensors/working-tof-range.ja.png)

<details>
<summary>PVC 管の位置合わせと前後補助 ToF の配置</summary>

![噴霧リングの CAD 詳細と、外径 25 mm および 32 mm の PVC 管に対する試験用の位置合わせ範囲](hardware/images/sensors/pvc-alignment.ja.png)

![前後の補助 ToF の視野と管の通過順を示す車両の CAD 平面図](hardware/images/sensors/auxiliary-tof.ja.png)

</details>

視野の寸法と PVC 管の位置合わせ範囲は CAD に基づく推定値です。100–500 mm は拡張試験範囲です。実際の対象物と照明条件で、有効な測距距離と測定成功率を確認します。

</details>

## システム構成

- **STM32F407** は MD04 の 4 チャンネルを駆動し、エンコーダーで各車輪の速度を閉ループ制御します。3 台の ToF センサーを読み取り、噴霧サイクルを実行します。
- **ESP32-S3** は Wi-Fi と STM32 の UART 通信を中継します。SPI 経由で JPEG を受信し、茶色領域にマークを描画して横方向の位置情報を報告します。カメラ 2 は作業側を撮影します。
- **USB カメラ 2 台** はハブ経由で STM32 USB2 に接続され、操作画面からプレビューするカメラを選択できます。
- **作業機構** は歯車駆動のアーム、HU108 駆動のスライド、タンク、ポンプ、撹拌機で構成されます。

[画像認識の観測仕様と制約](cloud/README.md#色块识别打框与横向中心观测) · [V4.2 ピン配置](firmware/board_profiles/WIRING_PCB_V2.md) · [システム要件](docs/01-requirements.md)

[車載 Wi-Fi](http://192.168.4.1/) はオフラインで使えます。[クラウド](https://robot.qianban.cloud/)には認証と機体の接続が必要です。切り替え前に停止して操作をロックしてください。操作画面を前面に保ちます。切断で作業が中止される場合があります。

## ソースと検証

`0.7.73-dual-film` を基に STM32 の ToF 復旧処理を追加しています。ホスト試験では再起動時の古い値、ビジー、割り込み欠落、断線、反射なしを確認しました。今回はソース、映像、機械資料の公開で、再書き込みと屋外自動運転の実証は行っていません。

Windows のリポジトリ直下で、下記の依存関係を導入して実行します。ESP32 は新しい空の作業先を指定します。最後の二つはビルドのみです。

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

STM32 は Keil ARM Compiler 5 と ST HAL/CMSIS、ESP32 は ESP-IDF 5.4.2 と Arduino-ESP32 3.2.1 を使用します。クラウドのテスト依存関係は [cloud/requirements.txt](cloud/requirements.txt) にあります。[サードパーティー依存関係](firmware/sensor_test/SOURCES.md)と [OTA ガイド](cloud/OTA_GUIDE.md)に従ってツールを用意し、ビルド出力を確認してください。機器固有のバイナリーと認証情報はリポジトリの外で管理します。

## プロジェクトファイル

| 分類 | 参照先 |
| --- | --- |
| ファームウェアと基板設定 | [ファームウェア](firmware/README.md) · [GPIO 設定データ](firmware/board_profiles/pinmaps.json) |
| PCB と部品表 | [PCB リリース](hardware/pcb/README.md) |
| CAD と 3D プリント部品 | [機械設計ファイル](hardware/mechanical/README.md) |
| クラウドとソフトウェア | [クラウドサービス](cloud/README.md) · [ソフトウェア一覧](software/README.md) |
| 設計、履歴、サードパーティー資料 | [設計の判断記録](docs/10-decisions.md) · [変更履歴](CHANGELOG.md) · [サードパーティー資料](THIRD_PARTY.md) |

プロジェクトのライセンスは未定です。

[エンコーダ配線](firmware/remote_control/WIRING.md) · [過去の版](firmware/remote_control/releases/) · [SHA-256](https://github.com/WuWingKit/tree-whitewashing-robot/releases/download/prototype-2026-12-17/SHA256SUMS.txt)
