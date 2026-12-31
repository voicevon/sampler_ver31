# Version 3.1 总体架构设计

## 1. 设计目标

1. **大幅减少节点数量**：现场仅保留 `controller` 与 `camera` 两类物理节点，移除独立的 `relay` 与 `sensor`（`station` 仅作为站点 ID 使用，避免重名混淆）。
2. **避免在 ESP32 上硬跑 MQTT Broker**：局域网采用轻量的 **HTTP REST + WebSocket**，规避 ESP32-CAM 内存/并发瓶颈。
3. **TF 卡作为离线缓冲区，`customer_desktop` 作为本地永久仓库**：任何一方离线都不丢照片与关键事件。
4. **四级渐进解耦（L1 → L4）**：上层离线绝不影响下层运行，`customer_desktop` 关机绝不影响手机远程看控。

---

## 2. 系统拓扑图

```mermaid
flowchart LR
    subgraph Field["主工作区现场 (R1: AP/桥接模式，LAN口连办公室，关DHCP)"]
        Controller["controller<br/>(继电器/采样 + 热脉冲传感)"]
        MasterCam["master_camera (TF卡)<br/>HTTP/WS 服务 + UDP:18830 发现 + 唯一公网网关"]
        SlaveCam["slave_camera(s) (无TF卡)<br/>仅拍照，UDP 自动发现并注册"]
        Controller <-->|"HTTP REST / JSON<br/>(状态、拍照触发、下行转发)"| MasterCam
        MasterCam <-->|"串行 GET /api/v1/capture<br/>流式拉取 JPEG"| SlaveCam
    end

    subgraph Local["远端办公室 (R2: 广域网路由器 + 统一 DHCP)"]
        Desktop["customer_desktop<br/>(永久数据中心，UDP:18830 自动发现)"]
        MasterCam <-->|"同网段二层互通<br/>UDP 发现 + HTTP 补传 + WS 实时推流"| Desktop
    end

    subgraph Cloud["公网层 (L3)"]
        Broker["公网 MQTT Broker<br/>w/{station}/up|down/*"]
        MasterCam <-->|"MQTT 双向桥接<br/>+ 断网队列补传"| Broker
        Controller -.->|"仅调试时按需直连<br/>up/sensor (1Hz)"| Broker
    end

    subgraph Mobile["移动客户端 (L4)"]
        CustApp["customer_android"]
        AdminApp["admin_android"]
        Broker <--> CustApp
        Broker <--> AdminApp
    end
```

---

## 3. 五大核心节点职责边界

| 节点 | 运行环境 | 核心职责 | 持久化存储 |
|---|---|---|---|
| `controller` | ESP32（见 `water_station` PCB v3.1 / `wst_controller`） | 采样泵/继电器控制、3 通道热脉冲传感采集、状态上报、接收控制/配置指令、本地短时事件缓冲；启动后向 `master_addr` 自注册；**仅在远程调试时按需用自身 NVS 凭据直连公网 MQTT 推送 `up/sensor`** | NVS（配置、独立 Broker 调试凭据、`master_addr`）+ 环形内存/小缓冲 |
| `camera` (`role=master`) | **AI-Thinker ESP32-CAM** + TF 卡（强制 **SD_MMC 1-bit 模式**，释放 GPIO4 给闪光灯） | 自身抓拍、**串行**拉取 `slave_camera` JPEG、TF 卡 `realtime/` 与 `archive/` 管理、局域网 HTTP REST + WebSocket（并发 ≤ 2）、**现场日常唯一公网 MQTT 网关** | **TF 卡**（`realtime/` 单快照 + `archive/` 历史照片与事件 JSONL） |
| `camera` (`role=slave`) | **AI-Thinker ESP32-CAM**（无 TF 卡） | 启动后向 `master_addr` 自注册，仅负责图像抓拍并响应 `GET /api/v1/capture`；与 `master` 共用同一套固件，经 NVS `role` / `cam_id` 区分 | NVS（WiFi、`cam_id`、`role`、`master_addr`） |
| `customer_desktop` | Windows 桌面端 | **本地永久数据归档中心**（纯内网 HTTP + WS 直连单台 `master_camera`，**无 MQTT 依赖**）、历史照片与日志检索、离线无 NTP 照片按本地时间重命名归档、实时监控与控制下发 | 本地磁盘（SQLite/CSV + 照片目录） |
| `customer_android` | Android | 远程查看站点状态、最新照片与历史记录、下发控制指令与采样参数 | 轻量本地缓存 |
| `admin_android` | Android | 管理/调试端：重启、指令回执、按需开启/订阅 1Hz 热脉冲调试遥测 | 轻量本地缓存 |

---

## 4. 四级渐进运行模式（L1 → L4）

### L1：仅 `controller` + `master_camera`（及可选 `slave_camera`）在线（最小现场自治）
- `controller` 按配置周期执行采集与采样，发生拍照事件（或周期触发）时通过局域网 HTTP 调用 `master_camera` 抓拍。
- `master_camera` 先拍自身（或按 `cam_id` 指定），若需拍多个镜头，则**串行**请求各 `slave_camera` 的 `GET /api/v1/capture` 流式接收 JPEG，避免多台 slave 同时上传导致内存/WiFi 拥塞。
- `controller` 定期向 `master_camera` 推送最新状态快照与关键事件。
- `master_camera` 将所有镜头的 JPEG 照片及事件记录写入 TF 卡，标记同步状态（`desktop_synced=false`、`cloud_synced=false`）。

### L2：`customer_desktop` 加入（本地永久归档，零配置自动发现）
- 现场路由器 R1 设为 **AP/桥接模式**（网线接 LAN 口、关 DHCP），与办公室路由器 R2 及 `customer_desktop` 处于同一二层网段，无需改动客户 R2 后台，也不怕 DHCP 分配任意网段或停电重启后换 IP。
- `customer_desktop`（以及 `slave_camera`、`controller`）默认通过 **UDP 端口 `18830`** 自动发现同 `station` 的 `master_camera`（亦保留手工配置 `master_addr` 兼容跨三层路由项目），**彻底移除 MQTT 依赖**：
  - 建立 **WebSocket**（`master` 限制并发 ≤ 2）获取实时状态与拍照事件通知；
  - 通过 **HTTP REST** 增量拉取未归档的 JPEG 照片与历史日志（若 `ts_valid=false` 则按桌面端本地时间重命名），完整写入本地磁盘并 `fsync` 后向 `master_camera` 确认游标（`ack`），触发 `master_camera` 立即删除 TF 卡 `archive/` 对应文件。
- 现场操作员可直接通过 `customer_desktop` 下发控制与参数，由 `master_camera` 透传给 `controller`。

### L3：公网 MQTT Server 加入（远程桥接）
- `master_camera` 作为现场唯一公网 MQTT 网关，维持与公网 Broker 的连接（附带 `w/{station}/up/online` 遗嘱）：
  - **上行**：将本地状态、单次终态回执（QoS 1）与最新预览照片（QoS 0 Retain）桥接到 `w/{station}/up/*`；
  - **下行**：QoS 1 订阅 `w/{station}/down/cmd` 与 `w/{station}/down/config`，经跨线程队列入主循环并按 `cmd_id` 去重后，转发给 `controller` 或由自身执行；
  - **断网恢复**：公网断开期间，`realtime/` 仅覆盖保留最新状态与每个 `cam_id` 的最新一张照片快照（不建历史 spool 队列）；重连后补发最新快照，状态待 `PUBACK` 确认后删除，历史全量数据仍由 `archive/` 交付 `customer_desktop`。

### L4：手机端加入（`customer_android` / `admin_android`）
- 手机端只与公网 MQTT Broker 交互（`admin_android` 可选支持局域网直连 `camera` 调试）。
- **下行闭环**：手机发布 `w/{station}/down/cmd` → `camera` 接收 → 局域网转 `controller` → `controller` 执行并同步返回结果 → `camera` 回发 `w/{station}/up/ack`。

---

## 5. 异常与容错策略

| 异常场景 | 系统行为 |
|---|---|
| `customer_desktop` 关机/离线 | `controller` 与 `camera` 正常运行；全部历史照片与事件留在 `archive/`；公网 L3/L4 不受影响；`desktop` 恢复后逐批拉取、校验并 `ack` 删除。 |
| 公网断开（L3/L4 不可用） | L1/L2 完全正常；`realtime/` 仅覆盖保留**最后一个有效快照**（不堆积历史）；公网恢复后发完即删。 |
| 某台 `slave_camera` 离线/超时 | `master_camera` 跳过该镜头并在事件/`up/ack` 中记录错误原因，不阻塞其余镜头拍照与落盘。 |
| `camera` (`master`) 短暂重启/离线 | `controller` 独立执行本地采样逻辑与事件缓存（环形队列），`master_camera` 恢复后重新同步最新状态与未发送事件。 |
| TF 卡空间将满（`< 10%` 或 `< 50MB`） | 按 **FIFO 环形覆盖最旧的 `archive/` 文件**（确保最新照片/日志可正常落盘），同时在 `up/status` 中置位 `tf_warn` 告警提醒用户开启 `desktop` 取走数据。 |
| 下行指令超时/失败 | `camera` 向公网 `w/{station}/up/ack` 返回 `status: "error"` / `"timeout"` 与原因，客户端不无限等待。 |

---

## 6. TF 卡目录结构与清理规则（`master_camera`）

数据严格分为两类，职责与生命周期完全隔离：

```text
/tf/
├── realtime/                      # ① 实时类（发给 Public MQTT Server）
│   ├── status.json                # 仅保留最后一个有效快照；收到 PUBACK 后即删除
│   └── photo_{cam_id}.jpg         # 每个 cam_id 仅保留最新一张快照；发布成功后即删除
└── archive/                       # ② 归档类（给 customer_desktop 永久保存）
    ├── photos_index.jsonl         # 照片元数据索引（.tmp/.bak 原子重写与开机恢复）
    ├── photos/
    │   └── {cam_id}/
    │       └── {photo_id}_{ts}.jpg
    └── events/
        └── events.jsonl           # 单文件事件日志（状态变化即记，相同心跳 ≥5 分钟限频；.tmp/.bak 原子重写）
```

1. **实时类（`realtime/`）—— 单快照、发完即删**
   - 仅用于桥接 Public MQTT Server；断网期间新快照直接覆盖旧快照，**不排队、不留历史**。
   - 状态快照（QoS 1）在收到 Broker `PUBACK` 后由主循环删除；照片快照（QoS 0）发布成功后即删。
2. **归档类（`archive/`）—— 未取走全保留、取走校验即删**
   - `customer_desktop` 未开机/未取走前，所有历史照片与限频事件日志全部保留。
   - `customer_desktop` 按 `photo_id` 升序逐批拉取、校验字节数 `== size` 并 `fsync` 后发送连续游标 `ack`（`last_photo_id` / `last_event_id`），`master_camera` 原子更新索引后再删除对应文件。
3. **满盘兜底（批量 FIFO + 事件截断 + 告警）**
   - 剩余空间 `< 10%` 或 `< 50MB` 时（空间查询结果缓存 30s 避免频繁扫 FAT），先按批次（每次 16 张、单次原子重写索引）FIFO 删除最旧的 `archive/photos/` 文件；若无照片可删仍空间不足，则截断最旧一半 `events.jsonl`，并通过 `up/status` 推送 `tf_warn` 告警。

---

## 7. 关键设计取舍记录

- **为何不做 ESP32 MQTT Broker？**
  本地永久存储已在 `customer_desktop`，ESP32 只需承担短时缓存和节点转发。HTTP REST + WebSocket 比内置 MQTT Broker 更省 RAM/Flash，也天然适合 TF 卡大文件（JPEG）拉取与断点续传。
- **为何由 `camera` 而非 `desktop` 做公网网关？**
  避免要求 `customer_desktop` 24 小时开机；且 `camera` 自带 TF 卡，天然适合承担离线缓存队列与照片上传。
- **为何 `up/sensor` 采用“平时关闭、调试按需直连”？**
  平时保持 `master_camera` 为唯一公网网关与唯一控制入口（避免双主）；仅在 `admin_android` 下发 `sensor_start` 时，由 `controller` 使用其 NVS 中独立保存的 MQTT 凭据临时直连公网 MQTT 推 1Hz 热脉冲遥测，`sensor_stop` 或超时即断开。这样既不拖累 `master_camera` 拍照/TF 卡带宽，又不消耗日常长连接开销。
- **为何将现场路由器 R1 设为 AP/桥接模式，并采用 UDP `18830` 自动发现而非 mDNS？**
  现场（WiFi）与办公室（有线 + 广域网路由器 R2）通过 R1 AP/桥接模式合并为同一二层网段，既消除两级 NAT 阻隔，又无需改动客户现有 R2 的网段/DHCP 配置。在此基础上，用 ~35 行内置 `WiFiUDP` 广播发现（端口 `18830`，按 `station` 匹配）替代 `ESPmDNS`，避免 ESP32 重连 WiFi 后 mDNS 失灵及 Windows 多网卡/Bonjour 兼容问题；同时保留手工 `master_addr` 覆盖项，兼顾跨三层路由或无办公室路由器（R1 独立路由）的特殊项目。
- **为何 `master_camera` 强制使用 SD_MMC 1-bit 模式？**
  AI-Thinker ESP32-CAM 的 GPIO4 同时连接闪光灯与 SD_MMC 4-bit 的 DATA1；采用 1-bit 模式可释放 GPIO4，防止读写 TF 卡时闪光灯闪烁。
- **时间同步与安全边界如何取舍？**
  仅用公网 NTP 校时，无外网时文件名以自增 `photo_id` + `uptime` 秒数兜底，由 `customer_desktop` 拉取后按本地时间重命名；局域网 HTTP 默认免密，预留可选 `X-WST-Token` 请求头按需开启校验。
