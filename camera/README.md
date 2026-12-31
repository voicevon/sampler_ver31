# camera（单工程双角色：master 网关 / slave 纯拍照）

基于 ESP32-CAM（参考根目录 `water_camera/`），**统一一套固件工程**，通过 NVS 配置 `role=master|slave` 与 `cam_id`（如 `cam_main`、`cam_2`）切换角色：

## `role = master`（`master_camera`，带 TF 卡）
- 自身抓拍 + **串行**调用各 `slave_camera` 的 `GET /api/v1/capture` 流式拉取 JPEG，避免多台 slave 并发拥塞
- TF 卡分两类管理：`realtime/`（仅存最后一个有效快照，成功发公网 MQTT 后即删）与 `archive/`（全量保留所有历史照片与事件 JSONL，待 `desktop` 拉取校验 `ack` 后即删；空间 `< 10%` 或 `< 50MB` 时 FIFO 覆盖并上报 `tf_warn`）
- 局域网服务端点（HTTP REST + WebSocket）：对接 `controller` 与 `customer_desktop`
- **现场日常唯一公网 MQTT 网关**：双向桥接 `w/{station}/up|down/*`（照片按 `w/{station}/up/photo/{cam_id}` 独立 Retain；`up/sensor` 调试流由 `controller` 按需直连不经本网关）

## `role = slave`（`slave_camera`，无 TF 卡）
- 仅负责图像抓拍与极简 HTTP 服务（`GET /api/v1/capture`、`GET /api/v1/info`、`POST /api/v1/restart`）
- 不挂载 TF 卡、不运行 WebSocket / 公网 MQTT

> 当前为 3.1 目录骨架。待协议评审确认后，从 `../water_camera/` 迁入并实现双角色、串行拉取、TF 卡队列与 MQTT 桥接。
