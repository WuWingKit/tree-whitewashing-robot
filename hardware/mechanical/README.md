# 当前机械模型

[V25 整车与 V26 加强座资料](https://github.com/WuWingKit/tree-whitewashing-robot/releases/tag/prototype-2026-12-17)在发布附件内，装配前请读[模型差异与核验边界](../../docs/16-prototype-reproduction.md)。以下保留早期零件归档。

整理日期：2026-11-21。模型从本地已交付版本原样复制，未重新修改几何。原有目录、旧版本和验证缓存均保留在本地。

|目录|当前用途|先看|
|---|---|---|
|[chassis_slide](chassis_slide/)|D305四柱底盘与电机朝上的GX28滑台；保留完整交付子目录及装配依赖|[打开与打印说明](chassis_slide/先看这里_打开与打印说明.md)|
|[camera_case_v2](camera_case_v2/)|通用双耳紧凑相机壳，原说明记录可兼容两种相机|[使用与打印说明](camera_case_v2/使用与打印说明.md)|
|[tof_backplate_v2](tof_backplate_v2/)|TOF050C安装背板，支柱5mm|[支柱缩短说明](tof_backplate_v2/V2支柱缩短说明.md)|
|[tb6612_tray_v1](tb6612_tray_v1/)|四驱TB6612绝缘底托，仅底部|[尺寸与打印说明](tb6612_tray_v1/尺寸与安装打印说明.md)|
|[front_mounts_v5](front_mounts_v5/)|相机双耳短叉与TOF双臂短支架，保留原孔径|[打印与安装说明](front_mounts_v5/打印与安装说明_V5.md)|

SW2020的SLDPRT/SLDASM供编辑，STEP供交换，标为“打印”的STL供切片。参考板、标准紧固件和检具不打印。保持装配所在子目录结构，不把单个SLDASM脱离配套零件使用。

相机壳当前版本为40×40×18mm主体、含耳60×40×18mm。原说明明确其侧向净距已由旧版5mm改为1.85mm，并与旧前后壳不混配；请以本目录对应说明为准。支架V5仅发布新设计零件和打印件，验配整车大装配保留本地。

本次只整理文件，不新增打印、装配或强度验证结论。厂商原始图纸/安装包、订单和完整资料库没有随此目录复制。
