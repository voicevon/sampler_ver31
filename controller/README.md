# controller（现场主控节点 / `wst_controller`）

合并原 `water_relay` 与 `water_sensor_thermal`（参考根目录 `water_station/` 及 PCB 工程 `wst_controller`），负责：

- 继电器 / 采样泵控制与状态机
- 3 通道热脉冲传感采集（日常低频；收到 `sensor_start` 时**临时按需直连**公网 MQTT 推 1Hz `up/sensor`，`sensor_stop`/超时自动断开）
- NVS 参数存储（`duration_min`、`pump_sec` 等）
- 通过局域网 HTTP 与 `master_camera` 通信（状态上报、触发抓拍、接收下行指令与配置）
- `master_camera` 短暂离线时本地环形队列缓存关键事件

> 当前为 3.1 目录骨架。待协议评审确认后，从 `../water_station/` 迁入并适配局域网 HTTP 协议。
