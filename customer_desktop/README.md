# customer_desktop（客户桌面端 / 本地永久数据中心）

参考根目录 `water_desktop_custom/`，在 3.1 架构中的核心定位：

- **本地永久数据归档中心**：保存全部历史照片与日志
- 通过局域网 WebSocket 接收 `master_camera` 实时事件流，通过 HTTP REST 增量拉取 TF 卡缓存的多摄像头照片（含 `cam_id`）与事件（支持断点续传）
- 完整写入本地磁盘并 `fsync` 后发送逐批游标 `ack`，由 `master_camera` 校验后立即删除 TF 卡 `archive/` 中已归档文件
- 提供现场实时监控、历史回看、采样参数与控制指令下发

> 当前为 3.1 目录骨架。待协议评审确认后，从 `../water_desktop_custom/` 迁入并新增 HTTP/WS 同步模块。
