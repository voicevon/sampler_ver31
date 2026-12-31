# customer_android（客户手机端）

参考根目录 `water_android_custom/`，在 3.1 架构中的核心定位：

- 连接公网 MQTT Broker（`w/{station}/up|down/*`）
- 远程查看站点实时状态（`up/status`）、多摄像头最新照片（订阅 `w/{station}/up/photo/+`，按 `cam_id` 展示）
- 下发采样参数（`down/config`）与控制指令（`down/cmd`，`target` 为 `controller | camera | all`，拍照可指定 `cam_id` 或 `"all"`）

> 当前为 3.1 目录骨架。待协议评审确认后，从 `../water_android_custom/` 迁入并适配 3.1 契约。
