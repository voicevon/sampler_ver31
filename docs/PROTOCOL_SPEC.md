# Version 3.1 通信协议规范

> 覆盖两层通信：
> 1. **局域网层（L1/L2）**：`controller` ↔ `master_camera` ↔ `customer_desktop`（HTTP REST + WebSocket，无 `{station}` 前缀，无内置 MQTT Broker）。
> 2. **公网桥接层（L3/L4）**：`master_camera` ↔ 公网 MQTT Broker ↔ 手机端（`w/{station}/up|down/{noun}`；其中 `{station}` 为站点 ID，如 `dongzhan`，`controller` 为现场主控节点）。

---

## 一、局域网层（L1/L2）：HTTP REST + WebSocket

默认由 **`master_camera`** 作为局域网服务端点（如 `http://wst-cam.local` 或静态 IP，端口 `80`）。

### 1.1 `controller` → `master_camera`（L1 现场内部接口）

| 方法 | 路径 | 说明 |
|---|---|---|
| `POST` | `/api/v1/controller/status` | `controller` 上报状态快照（或心跳）。`master_camera` 缓存最新状态、推送给 WS 客户端并桥接到公网 `up/status`。 |
| `POST` | `/api/v1/controller/sensor` | *（可选局域网调试）* 仅局域网直连调试时上报 1Hz 热脉冲遥测至 WS；远程公网调试由 `controller` 按需直连 MQTT，不经网关转发。 |
| `POST` | `/api/v1/controller/capture` | `controller` 触发抓拍（携带 `source: "controller"`、`channel: 1..3`、`event_id`、可选 `cam_id`，缺省或 `"all"` 表示串行拍全部镜头）。`master_camera` 拍照/拉取后落盘 TF 卡。 |
| `POST` | `/api/v1/controller/ack` | `controller` 返回异步指令回执（对应 `cmd_id`）。 |

### 1.1b `master_camera` ↔ `slave_camera`（多镜头拉取接口）

`slave_camera`（`role=slave`，无 TF 卡）仅暴露以下极简 HTTP 接口：

| 方法 | 路径 | 说明 |
|---|---|---|
| `GET` | `/api/v1/capture` | `master_camera` **串行**调用，`slave_camera` 立即抓拍并流式返回原始 JPEG（`Content-Type: image/jpeg`）。 |
| `GET` | `/api/v1/info` | 返回 `cam_id`、固件版本、RSSI 与拍照就绪状态。 |
| `POST` | `/api/v1/restart` | 远程重启该从摄像头。 |

### 1.2 `master_camera` → `controller`（下行透传）

`controller` 提供轻量 HTTP 接口（默认端口 `80`）：

| 方法 | 路径 | 说明 |
|---|---|---|
| `POST` | `/api/v1/cmd` | 执行控制指令（如重启、切换采样、开启/停止传感器 1Hz 遥测）。 |
| `POST` | `/api/v1/config` | 更新采样参数 `{"duration_min":[...],"pump_sec":[...]}`（落盘 NVS）。 |
| `GET` | `/api/v1/status` | `master_camera` 主动拉取最新状态（启动对齐或超时探活）。 |

### 1.3 `customer_desktop` ↔ `camera`（L2 归档与监控接口）

| 方法 / 协议 | 路径 | 说明 |
|---|---|---|
| `WS` | `/ws/events` | 实时事件流：`status`、`photo_created`、`sensor`、`ack`、`storage_warn`。 |
| `GET` | `/api/v1/sync/photos?since_id=&limit=50` | 查询尚未被桌面端归档的照片列表（按自增 `photo_id` 或时间戳游标）。 |
| `GET` | `/api/v1/photos/{filename}` | 下载 TF 卡中的 JPEG 照片（支持 `Range` 断点续传）。 |
| `POST` | `/api/v1/sync/photos/ack` | 桌面端逐批写入本地磁盘并 `fsync` 后确认（`{"last_photo_id": 123}` 或文件列表）；`master_camera` 校验后**立即删除** TF 卡 `archive/` 中对应文件。 |
| `GET` | `/api/v1/sync/events?since_id=&limit=100` | 增量拉取 TF 卡 `archive/events/` 中缓存的历史状态/采样事件 JSONL。 |
| `POST` | `/api/v1/sync/events/ack` | 桌面端落盘确认游标后，`master_camera` **立即清理**已确认日志。 |
| `POST` | `/api/v1/cmd` | 桌面端下发控制指令（`target: "controller" \| "camera" \| "all"`）。 |
| `POST` | `/api/v1/config` | 桌面端下发采样参数。 |

### 1.4 照片元数据 JSON 示例

```json
{
  "photo_id": 128,
  "cam_id": "cam_2",
  "filename": "20261231_163012_cam_2_ch1.jpg",
  "url": "/api/v1/photos/20261231_163012_cam_2_ch1.jpg",
  "size": 24576,
  "ts": 1798705812,
  "source": "controller",
  "channel": 1,
  "desktop_synced": false,
  "cloud_synced": false
}
```

---

## 二、公网桥接层（L3/L4）：MQTT `w/{station}/up|down/{noun}`

公网端延续现有 **显式上下行四段式**，仅将原 `relay`/`sensor` 的指令目标统一收敛为 `controller`（`{station}` 仍表示站点 ID）。

| 方向 | Topic | Retain | 生产者 | 消费者 | Payload 说明 |
|---|---|---|---|---|---|
| 下行 | `w/{station}/down/cmd` | 否 | `customer_android`、`admin_android` | `master_camera`（桥接至 `controller` 或自处理） | `{"cmd_id":"...","target":"controller\|camera\|all","action":"..."}` |
| 下行 | `w/{station}/down/config` | 否 | `customer_android`、`admin_android` | `master_camera`（透传 `controller`） | `{"duration_min":[d1,d2,d3],"pump_sec":[p1,p2,p3]}` |
| 上行 | `w/{station}/up/status` | **是** | `master_camera`（汇总 `controller` + 自身） | `customer_android`、`admin_android` | 站点全量状态 JSON（含 `controller` 状态、`tf_free_mb`、`desktop_online`、`pending_sync`） |
| 上行 | `w/{station}/up/photo/{cam_id}` | **是** | `master_camera` | `customer_android`、`admin_android`（订阅 `up/photo/+`） | 每个 `cam_id` 独立 Retain 最新一张 JPEG 字节流，互不覆盖。 |
| 上行 | `w/{station}/up/sensor` | 否 | `controller`（**仅调试期间按需直连**） | `admin_android` | 热脉冲传感器 1Hz 调试遥测 JSON（`sensor_start` 连接，`sensor_stop`/超时自动断开；平时不连公网 MQTT）。 |
| 上行 | `w/{station}/up/ack` | 否 | `master_camera`（汇总 `controller` + 自身） | `admin_android`、`customer_android` | `{"cmd_id":"...","target":"controller\|camera","status":"ok\|accept\|error\|timeout","msg":"..."}` |

### 2.1 下行 `target` 与 `action` 约定

| `target` | `action` | 附加字段 | 执行方 |
|---|---|---|---|
| `controller` | `restart` | — | `controller` |
| `controller` | `sensor_start` | `interval`（秒，默认 1）、`timeout_sec`（可选自动断开） | `controller`（临时直连公网 MQTT 发 `up/sensor`） |
| `controller` | `sensor_stop` | — | `controller`（停止上报并断开公网 MQTT） |
| `camera` | `capture` | `cam_id`（可选，缺省/`"all"` 串行拍全部）、`source`（可选）、`channel`（可选） | `master_camera`（及被拉取的 `slave_camera`） |
| `camera` | `restart` | `cam_id`（可选，缺省重启 `master_camera`） | 对应摄像头 |
| `all` | `restart` | — | `master_camera` 先通知 `controller`，再自重启 |

---

## 三、本地 ↔ 公网映射关系

| 本地事件 / 接口 | 公网 MQTT Topic | 断网行为 |
|---|---|---|
| `POST /api/v1/controller/status` | `w/{station}/up/status` | 仅覆盖保留 `realtime/status.json` 最新快照；重连发布成功后立即删除 |
| `POST /api/v1/controller/capture` 完成后 | `w/{station}/up/photo/{cam_id}` | 归档副本写入 `archive/photos/{cam_id}/`（等 `desktop` 取走 `ack` 删除）；实时快照覆盖 `realtime/photo_{cam_id}.jpg`，发布公网成功后立即删除 |
| *（远程调试按需直连）* `controller` → Broker | `w/{station}/up/sensor` | 实时调试流，不经 `master_camera`、不写 TF 卡；`sensor_stop` 或超时自动断开 |
| `POST /api/v1/controller/ack` | `w/{station}/up/ack` | 实时直发（断网仅保留最新事件或随 `status` 状态反映），不长期堆积 |
| 公网 `down/cmd` | `POST controller /api/v1/cmd` 或本地执行 | 收到即执行并回执 `ack` |
| 公网 `down/config` | `POST controller /api/v1/config` | 收到即转发，等待 `controller` NVS 落盘后回执 |
