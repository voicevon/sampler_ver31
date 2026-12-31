# admin_android（管理与调试手机端）

参考根目录 `water_android_admin/`，在 3.1 架构中的核心定位：

- 默认连接公网 MQTT Broker（`w/{station}/up|down/*`），可选直连局域网 `camera` 调试
- 全功能控制（重启、拍照、参数下发）与 `up/ack` 回执追踪
- 按需开启/停止 `controller` 的 1Hz 热脉冲调试遥测（`up/sensor`）
- 监控 `master_camera` TF 卡剩余空间、各 `slave_camera` 在线状态、待同步队列深度与 `desktop` 在线状态

> 当前为 3.1 目录骨架。待协议评审确认后，从 `../water_android_admin/` 迁入并适配 3.1 契约。
