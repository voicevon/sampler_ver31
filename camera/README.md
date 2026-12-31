# camera（单工程双角色：master 网关 / slave 纯拍照）

基于 ESP32-CAM（参考根目录 `water_camera/`），**统一一套固件工程**，通过 NVS 配置 `role=master|slave` 与 `cam_id`（如 `cam_main`、`cam_2`）切换角色：

## `role = master`（`master_camera`，带 TF 卡）
- 自身抓拍 + **串行**调用在线 `slave_camera` 的 `GET /api/v1/capture` 流式拉取 JPEG（4 槽环形抓拍队列、自动跳过 180s 超时离线从机，避免并发拥塞与阻塞）
- TF 卡分两类管理：`realtime/`（仅存最后一个有效快照，状态等 `PUBACK` 后删、照片发布后即删）与 `archive/`（`photos_index.jsonl` + `events/events.jsonl` 采用 `.tmp/.bak` 原子重写与开机恢复；状态事件变化即记或 5 分钟限频；满盘 `< 10%` 或 `< 50MB` 时批量 FIFO 淘汰老照片并在必要时截断最旧事件并上报 `tf_warn`）
- 局域网服务端点（HTTP REST `:80` + WebSocket `:81`，并发 ≤ 2 + UDP `:18830` 自动发现回复与定时信标）：对接 `controller`、`slave_camera` 与 `customer_desktop`
- **现场日常唯一公网 MQTT 网关**：双向桥接 `w/{station}/up|down/*`（控制/状态/回执 QoS 1 + `cmd_id` 去重 + `w/{station}/up/online` LWT 遗嘱；照片按 `w/{station}/up/photo/{cam_id}` 独立 QoS 0 Retain；`up/sensor` 调试流由 `controller` 按需直连不经本网关）

## `role = slave`（`slave_camera`，无 TF 卡）
- 启动后默认通过 UDP `:18830` 按 `station` 自动发现 `master_camera`（手工配置 `master_addr` 可覆盖）并定期自注册保活，断线/换 IP 自动重探；仅负责图像抓拍与极简 HTTP 服务（`GET /api/v1/capture`、`GET /api/v1/info`、`POST /api/v1/restart`）
- 不挂载 TF 卡、不运行 WebSocket / 公网 MQTT

## 构建
```powershell
cd camera
pio run -e esp32cam
```
