#include "mqtt_bridge.h"
#include "config.h"
#include "nvs_config.h"
#include "tf_storage.h"
#include <WiFi.h>

MqttBridge mqttBridge;

static char s_broker_host[128] = {0};
static char s_client_id[48]    = {0};
static char s_mqtt_user[64]    = {0};
static char s_mqtt_pass[64]    = {0};
static char s_topic_cmd[96]    = {0};
static char s_topic_cfg[96]    = {0};
static char s_topic_status[96] = {0};
static char s_topic_ack[96]    = {0};
static char s_topic_online[96] = {0};

void MqttBridge::_eventHandler(void* args, esp_event_base_t base,
                               int32_t event_id, void* event_data) {
    (void)base;
    MqttBridge* self = static_cast<MqttBridge*>(args);
    esp_mqtt_event_handle_t event = static_cast<esp_mqtt_event_handle_t>(event_data);
    if (!self || !event) return;

    switch (static_cast<esp_mqtt_event_id_t>(event_id)) {
        case MQTT_EVENT_CONNECTED: {
            self->_connected.store(true);
            self->_just_connected.store(true);
            Serial.println("[MQTT] Connected to public broker!");
            esp_mqtt_client_subscribe(event->client, s_topic_cmd, 1);
            esp_mqtt_client_subscribe(event->client, s_topic_cfg, 1);
            esp_mqtt_client_publish(event->client, s_topic_online, "1", 1, 1, 1);
            Serial.printf("[MQTT] Subscribed (QoS1): %s & %s | Online=1\n",
                          s_topic_cmd, s_topic_cfg);
            break;
        }
        case MQTT_EVENT_DISCONNECTED:
            self->_connected.store(false);
            Serial.println("[MQTT] Disconnected.");
            break;
        case MQTT_EVENT_PUBLISHED: {
            int pending = self->_pending_status_msg_id.load();
            if (pending > 0 && event->msg_id == pending) {
                self->_pending_status_msg_id.compare_exchange_strong(pending, -1);
                self->_clear_rt_status.store(true);
            }
            break;
        }
        case MQTT_EVENT_DATA:
            if (event->total_data_len != event->data_len) {
                if (event->current_data_offset == 0) {
                    Serial.printf("[MQTT] WARN: Oversized downlink payload (%d bytes), dropped.\n",
                                  event->total_data_len);
                }
                break;
            }
            if (self->_cb && event->topic && event->topic_len > 0 &&
                event->current_data_offset == 0) {
                char topic_buf[128];
                size_t tlen = static_cast<size_t>(event->topic_len);
                if (tlen >= sizeof(topic_buf)) tlen = sizeof(topic_buf) - 1;
                memcpy(topic_buf, event->topic, tlen);
                topic_buf[tlen] = '\0';
                self->_cb(topic_buf, reinterpret_cast<const uint8_t*>(event->data),
                          static_cast<size_t>(event->data_len));
            }
            break;
        default:
            break;
    }
}

void MqttBridge::init() {
    snprintf(s_broker_host, sizeof(s_broker_host), "%s", get_mqtt_broker().c_str());
    snprintf(s_mqtt_user, sizeof(s_mqtt_user), "%s", get_mqtt_user().c_str());
    snprintf(s_mqtt_pass, sizeof(s_mqtt_pass), "%s", get_mqtt_pass().c_str());

    String st = get_station_name();
    snprintf(s_topic_cmd,    sizeof(s_topic_cmd),    "w/%s/down/cmd",    st.c_str());
    snprintf(s_topic_cfg,    sizeof(s_topic_cfg),    "w/%s/down/config", st.c_str());
    snprintf(s_topic_status, sizeof(s_topic_status), "w/%s/up/status",   st.c_str());
    snprintf(s_topic_ack,    sizeof(s_topic_ack),    "w/%s/up/ack",      st.c_str());
    snprintf(s_topic_online, sizeof(s_topic_online), "w/%s/up/online",   st.c_str());

    uint64_t mac = ESP.getEfuseMac();
    snprintf(s_client_id, sizeof(s_client_id), "wst_mcam_%02X%02X%02X%02X%02X%02X",
             (unsigned)((mac >> 0) & 0xFF), (unsigned)((mac >> 8) & 0xFF),
             (unsigned)((mac >> 16) & 0xFF), (unsigned)((mac >> 24) & 0xFF),
             (unsigned)((mac >> 32) & 0xFF), (unsigned)((mac >> 40) & 0xFF));

    esp_mqtt_client_config_t cfg = {};
    cfg.host                 = s_broker_host;
    cfg.port                 = static_cast<uint32_t>(get_mqtt_port());
    cfg.transport            = MQTT_TRANSPORT_OVER_TCP;
    cfg.client_id            = s_client_id;
    if (s_mqtt_user[0] != '\0') {
        cfg.username = s_mqtt_user;
        cfg.password = s_mqtt_pass;
    }
    cfg.lwt_topic            = s_topic_online;
    cfg.lwt_msg              = "0";
    cfg.lwt_msg_len          = 1;
    cfg.lwt_qos              = 1;
    cfg.lwt_retain           = 1;
    cfg.keepalive            = 15;
    cfg.reconnect_timeout_ms = MQTT_RECONNECT_INTERVAL_MS;
    cfg.network_timeout_ms   = 10000;
    cfg.task_stack           = 4096;
    cfg.buffer_size          = 1024;
    cfg.out_buffer_size      = 2048;

    _client = esp_mqtt_client_init(&cfg);
    if (!_client) {
        Serial.println("[MQTT] esp_mqtt_client_init FAILED!");
        return;
    }
    esp_mqtt_client_register_event(_client, MQTT_EVENT_ANY, _eventHandler, this);

    if (WiFi.status() == WL_CONNECTED && esp_mqtt_client_start(_client) == ESP_OK) {
        _started = true;
    }
}

void MqttBridge::loop() {
    if (WiFi.status() == WL_CONNECTED && _client && !_started) {
        if (esp_mqtt_client_start(_client) == ESP_OK) {
            _started = true;
        }
    }
    // 在主任务中清理已收到 PUBACK 的 /realtime/status.json，严禁跨线程访问 SD_MMC
    if (_clear_rt_status.exchange(false)) {
        tfStorage.clearRealtimeStatus();
    }
    if (_just_connected.exchange(false)) {
        drainRealtimeCache();
    }
}

bool MqttBridge::publishStatus(const String& json) {
    if (_client && _connected.load()) {
        int rc = esp_mqtt_client_publish(_client, s_topic_status, json.c_str(),
                                         static_cast<int>(json.length()), 1, 1);
        if (rc > 0) {
            _pending_status_msg_id.store(rc);
            return true;
        }
    }
    // 断网或入队失败时覆盖保存最后一个有效快照到 TF 卡 /realtime/status.json
    _pending_status_msg_id.store(-1);
    tfStorage.saveRealtimeStatus(json);
    return false;
}

bool MqttBridge::publishPhoto(const String& cam_id, const uint8_t* data, size_t len) {
    if (!data || len == 0) return false;
    if (_client && _connected.load()) {
        // 预览照片保持 QoS 0，避免 30~40KB JPEG 进入 esp-mqtt DRAM outbox 引发 OOM
        String topic = "w/" + get_station_name() + "/up/photo/" + cam_id;
        int rc = esp_mqtt_client_publish(_client, topic.c_str(),
                                         reinterpret_cast<const char*>(data),
                                         static_cast<int>(len), 0, 1);
        if (rc >= 0) {
            tfStorage.clearRealtimePhoto(cam_id);
            Serial.printf("[MQTT] Published %s (%.1f KB)\n", topic.c_str(), len / 1024.0f);
            return true;
        }
    }
    // 断网时仅覆盖保留最后一个快照到 /realtime/photo_<cam_id>.jpg
    tfStorage.saveRealtimePhoto(cam_id, data, len);
    return false;
}

bool MqttBridge::publishAck(const String& json) {
    if (!_client || !_connected.load()) return false;
    return esp_mqtt_client_publish(_client, s_topic_ack, json.c_str(),
                                   static_cast<int>(json.length()), 1, 0) >= 0;
}

void MqttBridge::drainRealtimeCache() {
    if (!_connected.load() || !tfStorage.isMounted()) return;

    if (tfStorage.hasRealtimeStatus()) {
        String st = tfStorage.readRealtimeStatus();
        if (st.length() > 0 && publishStatus(st)) {
            Serial.println("[MQTT] Queued realtime status snapshot (QoS1, awaiting PUBACK).");
        }
    }

    auto cams = tfStorage.listRealtimePhotoCamIds();
    for (const auto& cid : cams) {
        uint8_t* buf = nullptr;
        size_t len = 0;
        if (tfStorage.readRealtimePhoto(cid, &buf, &len)) {
            if (publishPhoto(cid, buf, len)) {
                Serial.printf("[MQTT] Drained realtime photo '%s' & cleared.\n", cid.c_str());
            }
            free(buf);
        }
    }
}
