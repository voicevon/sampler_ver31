#pragma once

#include <Arduino.h>
#include <mqtt_client.h>
#include <atomic>

typedef void (*MqttDownCallback)(const char* topic, const uint8_t* payload, size_t len);

class MqttBridge {
public:
    MqttBridge() = default;

    void init();
    void loop();
    bool isConnected() const { return _connected.load(); }
    void setCallback(MqttDownCallback cb) { _cb = cb; }

    // 发布公网 MQTT；状态/回执用 QoS 1，照片保持 QoS 0
    bool publishStatus(const String& json);
    bool publishPhoto(const String& cam_id, const uint8_t* data, size_t len);
    bool publishAck(const String& json);

    // 公网重连后，刷出 /realtime/ 中残留的最后一个有效快照并删除
    void drainRealtimeCache();

private:
    esp_mqtt_client_handle_t _client = nullptr;
    std::atomic<bool> _connected{false};
    std::atomic<bool> _just_connected{false};
    std::atomic<int>  _pending_status_msg_id{-1};
    std::atomic<bool> _clear_rt_status{false};
    bool _started = false;
    MqttDownCallback _cb = nullptr;

    static void _eventHandler(void* args, esp_event_base_t base,
                              int32_t event_id, void* event_data);
};

extern MqttBridge mqttBridge;
