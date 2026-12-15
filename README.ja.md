# 樹木白塗りロボット

[English](README.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md)

[![ESP-IDF 5.4.2](hardware/images/badges/esp-idf.svg)](firmware/remote_control/INTEGRATED.md) [![Arduino-ESP32 3.2.1](hardware/images/badges/arduino-esp32.svg)](firmware/remote_control/INTEGRATED.md) [![Arm Compiler 5](hardware/images/badges/arm-compiler.svg)](firmware/remote_control/README.md) [![STM32F4 DFP 2.11.0](hardware/images/badges/stm32f4-dfp.svg)](firmware/remote_control/stm32/RemoteControl.uvprojx) [![Flask 3.1.2](hardware/images/badges/flask.svg)](cloud/requirements.txt) [![Gunicorn 23.0.0](hardware/images/badges/gunicorn.svg)](cloud/requirements.txt)

樹幹の周囲に白色の保護塗料を塗布する四輪ロボットです。車体の側面には、樹幹を囲むように開閉する噴霧アームと、そのアームを昇降させる垂直スライドがあります。V4.2 試作機では STM32F407 が車体を制御し、ESP32-S3 が Wi-Fi、カメラ画像の処理、操作画面を担当します。

## 試作機と CAD

| SolidWorks V21 アセンブリ | V4.2 実機 |
| --- | --- |
| ![V21 ロボット全体の等角 CAD ビュー](hardware/images/vehicle-v21-isometric.png) | ![噴霧アームを開いた試作機、昇降スライドと送液系統](hardware/images/vehicle-v42-prototype.jpg) |

| V21 側面図 | 噴霧アームの機構 |
| --- | --- |
| ![V21 の後輪上方に取り付けた USB ハブ](hardware/images/vehicle-v21-side.png) | ![噴霧アームと歯車の CAD 詳細](hardware/images/gripper.png) |

V21 側面図では、4 ポート USB ハブが後輪の上方に取り付けられています。アームの図は機構単体の詳細です。

## カメラの視野と ToF の測距範囲

CAD 図は、90° の前方カメラ、70° の右側作業用カメラ、3 台の ToF センサーの配置を示します。作業用 ToF はスライドに合わせて昇降します。前後の補助 ToF は車体に固定され、どちらも作業側を測距します。

![前方カメラと作業用カメラの視野を示す車両の CAD 平面図](hardware/images/sensors/camera-fields.ja.png)

![作業用 ToF の視野と測距範囲を示す車両の CAD 背面図](hardware/images/sensors/working-tof-range.ja.png)

<details>
<summary>PVC 管の位置合わせと前後補助 ToF の配置</summary>

![噴霧リングの CAD 詳細と、外径 25 mm および 32 mm の PVC 管に対する試験用の位置合わせ範囲](hardware/images/sensors/pvc-alignment.ja.png)

![前後の補助 ToF の視野と管の通過順を示す車両の CAD 平面図](hardware/images/sensors/auxiliary-tof.ja.png)

</details>

視野の寸法と PVC 管の位置合わせ範囲は CAD に基づく推定値です。100–500 mm は拡張試験範囲です。実際の対象物と照明条件で、有効な測距距離と測定成功率を確認します。

## 実機の状態

**2026-12-15 · [0.7.61 単木作業プレビュー](firmware/remote_control/releases/v0.7.61/README.md)** をクラウド OTA で適用しました。単木作業画面は LAN ホームと同じ色補正、茶色の検出枠、中心線を表示します。停車時の試験で一部の検出結果が有効時間を超えました。実車での一連の動作は未確認です。

**2026-12-15　[0.7.59-camera-180](firmware/remote_control/releases/v0.7.59/README.md)** では、前方と作業用の両カメラの映像を検出前に 0.7.58 から 180° 回転します。クラウド OTA で起動を確認しました。STM32 はスロット A、世代 11 です。実機での映像と走行確認は未実施です。

**2026-12-14 · ESP32 `0.7.57-front-vision` のクラウド OTA 確認済み。STM32 はスロット B・世代 10 のままです。** LAN とクラウドの前方・作業用カメラが同じ茶色対象の色域、暗部輪郭検出、外接枠と中心マーカーを使用します。前方カメラには基準線や位置合わせ判定を追加しません。作業用カメラは画面幅 50% の固定中心線、±3% の許容範囲、連続 2 フレームで緑になる表示を維持します。新たな走行・ポンプ動作は追加していません。前方映像の実機確認は操作者待ちです。サーバーのデプロイは不要で、撮像は引き続きカメラ切替方式です。[リリース](firmware/remote_control/releases/v0.7.57/README.md) · [検証記録](firmware/remote_control/validation/20261214/front_vision_v0757.json)

**2026-12-14 · ESP32 0.7.56-vision-mixer、STM32 スロット B・世代 10 の OTA 確認済み。** 0.7.55 の暗部検出と固定中心線を維持しました。手動操作には映像が不要です。撹拌機は電源投入時に始動し、走行制御の終了後も状態を維持します。整備前に個別停止し動力を遮断してください。塗布サイクルは 200–7200 Hz に対応し、走行を含む単木試験には車載ホットスポットを使用します。[リリースと機能比較](firmware/remote_control/releases/v0.7.56/README.md)

**クラウド版 0.7.52 公開 · 2026-12-14** · [引き継ぎと操作手順（中国語）](firmware/remote_control/releases/v0.7.52/README.md)。WebSocket 制御と HTTPS 互換モードに対応しました。統合版 ESP32 はビルド済みで、当時は実機への書き込み前でした。当時の実機は ESP32 0.7.51、STM32 スロット A・世代 9 です。LAN の位置合わせ表示は案内のみで、自動停止は行いません。

V4.2 試作機は **2026-12-08** に 2 枚の制御基板を OTA で更新しました。ESP32 は **`0.7.29-dual-link-pid`**、STM32 は **スロット A、世代 7** の PID 版で起動を確認しています。ファームウェアのソースは [`87f7934`](https://github.com/WuWingKit/tree-whitewashing-robot/commit/87f7934) です。 [OTA とテレメトリの検証記録](firmware/remote_control/validation/20261208/dual_link_pid.json)

**2026-12-10** に ESP32 の画質プレビュー版 **`0.7.38-cloud-image-quality`** のクラウド OTA を確認しました。STM32 は **スロット A、世代 7** のままです。今回の更新は画像処理と対象表示であり、走行・噴霧サイクル・伝送安定性の再検証ではありません。[画質検証記録](firmware/remote_control/validation/20261210/image_quality.json)

| システム | 確認済みの状態 |
| --- | --- |
| 走行と四輪速度 PID | 手動走行は以前の試験で動作を確認しました。今回の更新後、STM32 は閉ループモードを報告し、停止時の四輪カウントはすべて 0 で故障フラグもありませんでした。車輪の方向確認と負荷をかけた PID 調整は今後の走行試験で行います。 |
| カメラと画像認識 | 2 台のカメラを切り替えてライブ表示できます。現在の配線では 160 × 120 の MJPEG を確認しました。茶色領域の枠と横方向の中心判定は位置合わせの目安です。画像認識に基づく操舵や自動噴霧は今後の開発項目です。 |
| ToF センサー 3 系統 | 各測定値の有効性と経過時間を報告します。3 倍レンジ設定を組み込んでおり、PVC や樹皮での有効測距範囲は現地で要校正です。 |
| アーム、HU108 スライド、ポンプ | 以前の実機試験でローカル校正と単発の噴霧サイクルを試しました。STM32 は校正値を保存し、開始確認済みのサイクルを車上で実行します。電源再投入後や途中停止後は、作業者が下端基準を再確認します。 |
| ポンプと撹拌機 | 操作画面から 2 系統の出力を個別に試験しました。 |

## カメラ画質プレビュー

`0.7.38-cloud-image-quality` は茶色の対象枠を復元し、エッジを保つ空間ノイズ低減、穏やかなハイライト圧縮、JPEG 品質 93 を使用します。検出は表示処理前の復号画像で行います。現在のサンプルの明部と陰影に合わせた色域であり、学習済みの樹幹モデルではありません。

緑の矩形は検出された可視領域、白い十字は矩形の中心、紫の点はマスク重心です。作業用カメラには画像の横方向中央を示す破線も表示します。信頼度と中央判定は枠の色とは別に扱い、隠れた部分を補完しません。検出結果だけで走行や噴霧を開始することはありません。

細い色の連結を除去し、拡散した領域の細化では観測面積の 85% 以上を保持する必要があります。大きな形状変化を棄却し、検証した手のみの画像も除外します。別途試した濃い茶色マーカーの規則は含めません。

高画質プロファイルを要求し、表示処理は最大 320 × 240 に対応します。直近で受信した元画像は **160 × 120** のままです。プレビュー拡大で元画像の細部は増えません。ハイライト圧縮はセンサー露光の制御ではなく、白飛びした細部を復元できません。元画像の高解像度化と伝送安定性は別途扱います。

オフライン検証は `python firmware/remote_control/tools/test_core.py --suite camera-image` と `python firmware/remote_control/tools/test_brown_codec.py` で実行します。個人の校正画像と機器固有の設定を含むバイナリはコミットしません。

## 試作機の操作

| 接続方法 | 操作画面 |
| --- | --- |
| クラウド | [クラウドコンソール](https://robot.qianban.cloud/)にログインすると、車体操作、カメラプレビュー、噴霧試験、ESP32 または STM32 の OTA が利用できます。 |
| ローカル Wi-Fi | ホットスポット `TreeRobotTest` に接続し、[ローカル操作画面](http://192.168.4.1/)または[ローカル噴霧試験](http://192.168.4.1/spray-bench/)を開きます。インターネット接続がなくても直接操作できます。 |

両画面には実際の走行制御モード、毎秒のエンコーダーカウント、故障フラグが表示されます。接続を切り替える前には、操作中のセッションを停止してロックしてください。STM32 が開始を確認したサイクルは、ブラウザーとの通信が切れても車上で実行されます。アームを開く、スライドを下端へ移動する、アームを閉じる、噴霧しながら上昇する、上端でポンプを停止する、アームを開く、下端へ戻る、の順で動作します。

[噴霧試験の校正](software/spray_bench/README.md) · [MD04 エンコーダー配線](firmware/remote_control/WIRING.md#5-md04-编码器接口与速度闭环) · [OTA ガイド](cloud/OTA_GUIDE.md)

## システム構成

- **STM32F407** は MD04 の 4 チャンネルを駆動し、エンコーダーで各車輪の速度を閉ループ制御します。3 台の ToF センサーを読み取り、噴霧サイクルを実行します。
- **ESP32-S3** は Wi-Fi と STM32 の UART 通信を中継します。SPI 経由で JPEG を受信し、茶色領域にマークを描画して横方向の位置情報を報告します。カメラ 2 は作業側を撮影します。
- **USB カメラ 2 台** はハブ経由で STM32 USB2 に接続され、操作画面からプレビューするカメラを選択できます。
- **作業機構** は歯車駆動のアーム、HU108 駆動のスライド、タンク、ポンプ、撹拌機で構成されます。

[画像認識の観測仕様と制約](cloud/README.md#色块识别打框与横向中心观测) · [V4.2 ピン配置](firmware/board_profiles/WIRING_PCB_V2.md) · [システム要件](docs/01-requirements.md)

## ビルドと検証

リポジトリのルートで、所定のツールチェーンを使って実行します。STM32 IAP の車輪制御モードは `off`、`feedback`、`pid` から選択できます。以下は実機で使用した STM32 PID 版の 2 スロットと、対応する ESP32 アプリをビルドする手順です。ビルド時に実機へ書き込むことはありません。

```powershell
python firmware/board_profiles/generate.py --check
python firmware/remote_control/tools/test_core.py --suite wheel
python firmware/remote_control/tools/test_core.py --suite spray
python -m unittest cloud.test_robot_server
python firmware/remote_control/tools/build_stm32_iap.py --wheel-mode pid
python firmware/remote_control/tools/build_integrated.py --profile pcb_v2 --camera-topology stm32-hub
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
