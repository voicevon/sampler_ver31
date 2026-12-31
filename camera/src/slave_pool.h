#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>
#include "config.h"

struct RegisteredNode {
    bool          valid = false;
    String        cam_id;
    String        ip;
    uint16_t      port = 80;
    String        fw;
    unsigned long last_seen_ms = 0;

    bool isOnline(unsigned long now) const {
        return valid && ((now - last_seen_ms) < SLAVE_OFFLINE_MS);
    }
};

class SlavePool {
public:
    SlavePool() = default;

    // 注册 controller 或 slave_camera（POST /api/v1/register 调用）
    bool registerNode(const String& role, const String& cam_id,
                      const String& ip, uint16_t port, const String& fw);

    // 刷新 controller 活跃时间戳（收到 status/capture/ack 时调用）
    void touchController();

    bool hasController() const { return _controller.valid; }
    const RegisteredNode& getController() const { return _controller; }

    // 列出在线 slave 的 cam_id（自动跳过超时离线节点）
    std::vector<String> listSlaveCamIds() const;
    bool hasSlave(const String& cam_id) const;
    bool isSlaveOnline(const String& cam_id) const;

    // 串行调用单台 slave_camera 的 GET /api/v1/capture 并写入 PSRAM/Heap 缓冲
    // 调用方负责 free(*out_buf)
    bool serialCaptureSlave(const String& cam_id, uint8_t** out_buf, size_t* out_len);

    // 转发下行指令/配置到已注册的 controller
    bool forwardToController(const String& path, const String& json_body,
                             int& out_http_code, String& out_resp);

    // 远程重启指定 slave_camera
    bool restartSlave(const String& cam_id);

    // 序列化在线 slave 摘要，供 up/status 使用
    void serializeSlavesJson(JsonArray arr) const;

private:
    RegisteredNode _controller;
    RegisteredNode _slaves[6]; // MAX_SLAVE_CAMERAS
};

extern SlavePool slavePool;
