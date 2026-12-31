# 水质自动采样系统 Version 3.1

> 极简节点、四级渐进自治（L1 → L4）、TF 卡离线暂存、`camera` 唯一公网网关架构。

## 核心演进

- **合并现场节点**：移除独立的 `relay` 与 `sensor` 节点，统一收敛为 **`controller`**（采样控制 + 热脉冲传感，与 PCB 工程名 `wst_controller` 一致；`station` 仅用于表示站点 ID，如 `w/{station}/...`）。
- **主从多摄像头**：同一套 `camera` 固件通过 NVS `role=master|slave` 与 `cam_id` 切换。`master_camera` 配 TF 卡并充当唯一公网网关，触发拍照时**串行**从各 `slave_camera` 拉取 JPEG 落盘，避免并发拥塞。
- **放弃 ESP32 内置 MQTT Broker**：现场局域网改用轻量的 **HTTP REST + WebSocket**（内存占用低、支持 TF 卡照片断点拉取与补传）。
- **明确数据归属与暂存**：**`customer_desktop`** 为本地永久数据中心；其离线或公网断开时，照片与事件日志暂存于 **`camera`** 的 TF 卡中，恢复后自动补传。
- **四级渐进可用**：
  1. **L1（现场自治）**：`controller` + `camera` 局域网直连，无外网/无 PC 亦可独立采集、拍照与落盘。
  2. **L2（本地工作站）**：`customer_desktop` 接入，增量拉取并永久归档 TF 卡照片与日志，实时监控控制。
  3. **L3（公网桥接）**：`camera` 作为现场唯一公网 MQTT 网关，双向桥接 `w/{station}/up|down/*`。
  4. **L4（远程移动端）**：`customer_android` / `admin_android` 经公网 MQTT 交互，下行指令由 `camera` 可靠转发给 `controller` 并回执。

## 目录结构

```text
version_3.1/
├── README.md                  # 总览（本文件）
├── docs/
│   ├── ARCHITECTURE.md        # 3.1 总体架构、四级演进与故障恢复设计
│   └── PROTOCOL_SPEC.md       # 局域网 HTTP/WS 契约与公网 MQTT 桥接规范
├── controller/                # 现场主控节点（原 water_station：合入 relay + sensor，对应 wst_controller）
├── camera/                    # 视觉与网关节点（单工程双角色：master 带 TF 卡做网关，slave 仅拍照）
├── customer_desktop/          # 客户桌面端（本地永久数据归档中心 + 监控台）
├── customer_android/          # 客户手机端（远程看控）
└── admin_android/             # 管理调试端（远程/现场调试、参数与 1Hz 传感监控）
```

## 与现有目录的关系

- 本阶段仅在 `version_3.1/` 下建立**架构规范与节点骨架**，**未移动或破坏**根目录下的现有工程（`water_station`、`water_camera`、`water_desktop_custom`、`water_android_custom`、`water_android_admin`）。
- 契约确认后，按节点逐步将代码迁移/重构进对应子目录；辅助工具（`water_sensor_logger`、`water_mqtt_monitor`）与结构/商务目录（`water_enclosure`、`water_market`）继续保留在根目录。

## 核心文档

- [ARCHITECTURE.md](./docs/ARCHITECTURE.md)
- [PROTOCOL_SPEC.md](./docs/PROTOCOL_SPEC.md)
