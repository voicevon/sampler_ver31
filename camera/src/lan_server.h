#pragma once

#include <Arduino.h>

// 业务回调：由 main.cpp 注入，解耦 HTTP/WS 协议层与主循环状态机
struct LanCallbacks {
    // 同步抓取本机一帧 JPEG（供 GET /api/v1/capture 返回给 master_camera）
    bool (*onLocalCapture)(uint8_t** out_buf, size_t* out_len);
    // 异步请求拍照任务（cam_id 为空或 "all" 表示串行拍全部）
    void (*onRequestCaptureJob)(const String& cam_id, const String& source, int channel, const String& cmd_id);
    // 处理统一控制指令 JSON
    void (*onCommand)(const String& json_body, const String& origin);
    // 处理采样配置 JSON
    void (*onConfig)(const String& json_body, const String& origin);
    // controller 上报状态快照 JSON
    void (*onControllerStatus)(const String& json_body);
    // controller 上报指令回执 JSON
    void (*onControllerAck)(const String& json_body);
    // 请求设备延迟重启
    void (*onRequestRestart)();
};

class LanServer {
public:
    LanServer() = default;

    void init(bool is_master, const LanCallbacks& cbs);
    void loop();

    // 向已连接的 WebSocket 客户端广播事件（仅 master 有效）
    void broadcastWsEvent(const String& type, const String& data_json);
    uint8_t getWsClientCount() const;

private:
    bool _is_master = false;
    LanCallbacks _cbs = {};
};

extern LanServer lanServer;
