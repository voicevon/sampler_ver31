# Version 3.1 通信协议规范

> 覆盖两层通信：
> 1. **局域网层（L1/L2）**：`controller` ↔ `master_camera` ↔ `customer_desktop`（HTTP REST + WebSocket，无 `{station}` 前缀，无内置 MQTT Broker）。
> 2. **公网桥接层（L3/L4）**：`master_camera` ↔ 公网 MQTT Broker ↔ 手机端（`w/{station}/up|down/{noun}`；其中 `{station}` 为站点 ID，如 `dongzhan`，`controller` 为现场主控节点）。

---

## 一、局域网层（L1/L2）：UDP 自动发现 + HTTP REST + WebSocket

默认由 **`master_camera`** 作为局域网服务端点（HTTP 端口 `80`，WebSocket 端口 `81`，UDP 发现端口 `18830`）。现场路由器 R1 设为 **AP/桥接模式**（LAN 口接办公室路由器 R2、关 DHCP），与办公室 `customer_desktop` 处于同一二层网段。

> **地址解析优先级**：各端配置项 `master_addr` 默认留空 `""`（启用 UDP `18830` 自动发现，停电换 IP 后数秒自动重连）；若手工填写了 IP 或内网域名，则强制直连该地址（兼容跨三层路由项目）。

> **可选鉴权头**：若 `master_camera` / `controller` / `slave_camera` 的 NVS 中配置了非空 `api_token`，则所有 `/api/v1/*` HTTP 请求与 `/ws/events` 握手均须携带 `X-WST-Token: <token>`（未配置时默认免密放行）。

### 1.0a 局域网自动发现（UDP 端口 `18830`，`desktop` / `slave` / `controller` 通用）

| 方向 | 方式 | Payload | 说明 |
|---|---|---|---|
| 客户端 → `255.255.255.255:18830` | 主动探针 | `{"cmd":"discover","station":"home"}` | `slave` / `controller` 必带自身 `station` 防多套设备串台；`customer_desktop` 可带指定 `station` 或留空 `""` 扫描局域网全部站点。 |
| `master_camera` → 请求源 `IP:Port` | 单播回复 | `{"role":"master","station":"home","cam_id":"cam_main","ip":"192.168.x.x","http":80,"ws":81,"fw":"3.1.0"}` | 仅在请求 `station` 为空或与自身一致时回复。 |
| `master_camera` → `255.255.255.255:18830` | 定时/变 IP 信标 | 同上 | 连上 WiFi、IP 变更及每 `15s` 广播一次，方便 `desktop` / `slave` / `controller` 秒级感知新 IP 并重连。 |

> **断线自愈**：当 `master_camera` 因停电重启由 R2 重新分配新 IP 时，对端一旦检测到 WS 断开或 HTTP 注册/上报失败，清空已缓存 IP 并重发 UDP 探针（或接收信标），数秒内自动切至新 IP。

### 1.0b 节点启动自注册（`controller` / `slave_camera` → `master_camera`）

| 方法 | 路径 | 说明 |
|---|---|---|
| `POST` | `/api/v1/register` | 子节点连上 WiFi 并经 UDP 发现（或手工 `master_addr`）拿到主节点地址后主动报到（并定期保活），payload：`{"role":"controller\|slave","cam_id":"cam_2","ip":"192.168.1.52","port":80,"fw":"3.1.0"}`。`master_camera` 自动更新在线表，无需手配子节点 IP。 |

### 1.1 `controller` → `master_camera`（L1 现场内部接口）

| 方法 | 路径 | 说明 |
|---|---|---|
| `POST` | `/api/v1/controller/status` | `controller` 上报状态快照（或心跳）。`master_camera` 缓存最新状态、推送给 WS 客户端并桥接到公网 `up/status`。 |
| `POST` | `/api/v1/controller/sensor` | *（可选局域网调试）* 仅局域网直连调试时上报 1Hz 热脉冲遥测至 WS；远程公网调试由 `controller` 按需直连 MQTT，不经网关转发。 |
| `POST` | `/api/v1/controller/capture` | `controller` 触发抓拍（携带 `source: "controller"`、`channel: 1..3`、可选 `cmd_id`（兼容 `event_id`）、可选 `cam_id`，缺省或 `"all"` 表示串行拍全部在线镜头）。`master_camera` 入队串行拍照/拉取后落盘 TF 卡。 |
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
| `WS` | `ws://<master_addr>:81` | 实时事件流（最多 2 并发连接）：`status`、`photo_created`、`ack`。 |
| `GET` | `/api/v1/sync/photos?since_id=&limit=50` | 查询尚未被桌面端归档的照片列表（按自增 `photo_id` 或时间戳游标）。 |
| `GET` | `/api/v1/photos?cam_id=&file=` | 下载 TF 卡中的 JPEG 照片（支持 `Range` 断点续传）。 |
| `POST` | `/api/v1/sync/photos/ack` | 桌面端按 `photo_id` 升序下载、校验字节数 `== size` 并 `fsync` 后，确认连续成功的游标 `{"last_photo_id": 123}`；`master_camera` 原子更新索引后**立即删除** TF 卡 `archive/` 中对应文件。 |
| `GET` | `/api/v1/sync/events?since_id=&limit=100` | 增量拉取 TF 卡 `archive/events/events.jsonl` 中缓存的历史状态/采样事件 JSONL（状态变化即记，相同心跳至少间隔 5 分钟归档一次）。 |
| `POST` | `/api/v1/sync/events/ack` | 桌面端落盘确认游标 `{"last_event_id": 123}` 后，`master_camera` 原子清理已确认日志。 |
| `POST` | `/api/v1/cmd` | 桌面端下发控制指令（`target: "controller" \| "camera" \| "all"`）。 |
| `POST` | `/api/v1/config` | 桌面端下发采样参数。 |

### 1.4 照片元数据 JSON 与时间兜底约定

- 仅使用公网 **NTP** 校时；若 NTP 尚未同步，`ts_valid` 置为 `false`、`ts` 置为 `0`，同时提供 `uptime_s`（开机秒数）和单调自增 `photo_id`；文件名为 `{photo_id}_up{uptime_s}.jpg`（NTP 就绪时为 `{photo_id}_{ts}.jpg`）。
- `customer_desktop` 拉取归档时，若 `ts_valid == false`，按桌面端本地时间重命名后永久落盘。

```json
{
  "photo_id": 128,
  "cam_id": "cam_2",
  "filename": "000128_1798705812.jpg",
  "url": "/api/v1/photos?cam_id=cam_2&file=000128_1798705812.jpg",
  "size": 24576,
  "ts": 1798705812,
  "ts_valid": true,
  "uptime_s": 3620,
  "source": "controller",
  "channel": 1
}
```

---

## 二、公网桥接层（L3/L4）：MQTT `w/{station}/up|down/{noun}`

公网端延续现有 **显式上下行四段式**，仅将原 `relay`/`sensor` 的指令目标统一收敛为 `controller`（`{station}` 仍表示站点 ID）。

| 方向 | Topic | QoS | Retain | 生产者 | 消费者 | Payload 说明 |
|---|---|---|---|---|---|---|
| 下行 | `w/{station}/down/cmd` | **1** | 否 | `customer_android`、`admin_android` | `master_camera`（桥接至 `controller` 或自处理，按 `cmd_id` 去重） | `{"cmd_id":"...","target":"controller\|camera\|all","action":"..."}` |
| 下行 | `w/{station}/down/config` | **1** | 否 | `customer_android`、`admin_android` | `master_camera`（透传 `controller` 并回执 `up/ack`） | `{"cmd_id":"...","duration_min":[d1,d2,d3],"pump_sec":[p1,p2,p3]}` |
| 上行 | `w/{station}/up/online` | **1** | **是** | `master_camera`（连接发 `"1"`，LWT 断线自动发 `"0"`） | `customer_android`、`admin_android` | 站点在线状态纯文本 `"1"` / `"0"`，不覆盖 `up/status` |
| 上行 | `w/{station}/up/status` | **1** | **是** | `master_camera`（汇总 `controller` + 自身） | `customer_android`、`admin_android` | 站点全量状态 JSON（含 `controller` 状态、`slaves` 在线标记与 `age_sec`、`tf_free_mb`、`desktop_online`、`pending_sync`） |
| 上行 | `w/{station}/up/photo/{cam_id}` | **0** | **是** | `master_camera` | `customer_android`、`admin_android`（订阅 `up/photo/+`） | 每个 `cam_id` 独立 Retain 最新一张 JPEG 实时预览流（QoS 0 避免大包占满 ESP32-CAM DRAM outbox；完整归档在 TF 卡） |
| 上行 | `w/{station}/up/sensor` | **0** | 否 | `controller`（**仅调试期间按需直连**） | `admin_android` | 热脉冲传感器 1Hz 调试遥测 JSON（`sensor_start` 连接，`sensor_stop`/超时自动断开；平时不连公网 MQTT）。 |
| 上行 | `w/{station}/up/ack` | **1** | 否 | `master_camera`（汇总 `controller` + 自身） | `admin_android`、`customer_android` | 单次终态回执：`{"cmd_id":"...","target":"controller\|camera\|all","status":"ok\|error\|timeout","msg":"..."}` |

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
| `POST /api/v1/controller/status` | `w/{station}/up/status`（QoS 1） | 仅覆盖保留 `realtime/status.json` 最新快照；重连补发并收到 Broker `PUBACK` 后删除 |
| `POST /api/v1/controller/capture` 完成后 | `w/{station}/up/photo/{cam_id}`（QoS 0） | 归档副本写入 `archive/photos/{cam_id}/`（等 `desktop` 顺序下载校验字节数并 `ack` 后删除）；实时快照覆盖 `realtime/photo_{cam_id}.jpg`，重连发布成功后立即删除 |
| MQTT 连接建立 / 异常断线 | `w/{station}/up/online`（QoS 1 + Retain） | 上线发 `"1"`；异常断电/断网由 Broker 触发 LWT 自动发布 `"0"` |
| *（远程调试按需直连）* `controller` → Broker | `w/{station}/up/sensor`（QoS 0） | 实时调试流，不经 `master_camera`、不写 TF 卡；`sensor_stop` 或超时自动断开 |
| `POST /api/v1/controller/ack` | `w/{station}/up/ack`（QoS 1） | 实时直发单次终态回执，不长期堆积 |
| 公网 `down/cmd` | `POST controller /api/v1/cmd` 或本地执行 | 经跨线程队列入主循环、`cmd_id` 去重后执行，并回发单次终态 `up/ack`（`ok\|error\|timeout`） |
| 公网 `down/config` | `POST controller /api/v1/config` | 经跨线程队列转发给 `controller`，按转发结果回发单次终态 `up/ack` |
