#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <atomic>
#include <new>
#include <time.h>

#include "config.h"
#include "nvs_config.h"
#include "camera_handler.h"
#include "tf_storage.h"
#include "slave_pool.h"
#include "mqtt_bridge.h"
#include "lan_server.h"
#include "lan_discovery.h"

// ============================================================
//  全局运行时状态
// ============================================================
static bool          s_is_master             = true;
static bool          s_use_flash_next        = false;
static unsigned long s_last_bright_eval_ms   = 0;
static unsigned long s_last_wifi_retry_ms    = 0;
static uint8_t       s_wifi_fail_count       = 0;
static unsigned long s_last_slave_reg_ms     = 0;
static bool          s_slave_registered_once = false;
static std::atomic<bool> s_pending_restart{false};
static unsigned long s_restart_at_ms         = 0;

// MQTT 下行跨线程安全队列（esp-mqtt 任务 -> loop 主任务）
struct MqttDownMsg {
    bool   is_config = false;
    String body;
};
static QueueHandle_t s_mqtt_down_queue = nullptr;

// QoS 1 重传 cmd_id 去重环形表
static constexpr size_t SEEN_CMD_CAP = 8;
static String s_seen_cmds[SEEN_CMD_CAP];
static size_t s_seen_cmd_idx = 0;

// 异步拍照任务环形队列（由 MQTT 或 HTTP 触发，主循环串行执行，防止并发拥塞与任务覆盖）
struct PendingCaptureJob {
    String cam_id  = "all";
    String source  = "manual";
    int    channel = 0;
    String cmd_id  = "";
};
static PendingCaptureJob s_cap_queue[CAPTURE_QUEUE_SIZE];
static uint8_t s_cap_head  = 0;
static uint8_t s_cap_tail  = 0;
static uint8_t s_cap_count = 0;

static String        s_last_controller_status  = "{}";
static String        s_last_archived_status    = "";
static unsigned long s_last_event_archive_ms   = 0;
static bool          s_has_archived_status     = false;

static void emit_ack(const String& cmd_id, const String& target,
                     const String& status, const String& msg) {
    if (cmd_id.length() == 0) return;
    StaticJsonDocument<256> ack;
    ack["cmd_id"] = cmd_id;
    ack["target"] = target;
    ack["status"] = status;
    ack["msg"]    = msg;
    String out;
    serializeJson(ack, out);
    mqttBridge.publishAck(out);
    lanServer.broadcastWsEvent("ack", out);
}

static bool is_duplicate_cmd(const String& cmd_id) {
    if (cmd_id.length() == 0) return false;
    for (size_t i = 0; i < SEEN_CMD_CAP; i++) {
        if (s_seen_cmds[i] == cmd_id) return true;
    }
    s_seen_cmds[s_seen_cmd_idx] = cmd_id;
    s_seen_cmd_idx = (s_seen_cmd_idx + 1) % SEEN_CMD_CAP;
    return false;
}

static String extract_cmd_id_fallback(const String& body) {
    int key = body.indexOf("\"cmd_id\"");
    if (key < 0) return "";
    int colon = body.indexOf(':', key + 8);
    if (colon < 0) return "";
    int q1 = body.indexOf('"', colon + 1);
    if (q1 < 0) return "";
    int q2 = body.indexOf('"', q1 + 1);
    if (q2 <= q1 || (q2 - q1) > 64) return "";
    return body.substring(q1 + 1, q2);
}

static bool enqueue_capture_job(const String& cam_id, const String& source,
                                int channel, const String& cmd_id) {
    if (s_cap_count >= CAPTURE_QUEUE_SIZE) {
        Serial.println("[Capture] Queue full, rejecting capture job.");
        emit_ack(cmd_id, "camera", "error", "capture_busy");
        return false;
    }
    PendingCaptureJob& slot = s_cap_queue[s_cap_tail];
    slot.cam_id  = cam_id;
    slot.source  = source;
    slot.channel = channel;
    slot.cmd_id  = cmd_id;
    s_cap_tail = (s_cap_tail + 1) % CAPTURE_QUEUE_SIZE;
    s_cap_count++;
    return true;
}

static bool dequeue_capture_job(PendingCaptureJob& out) {
    if (s_cap_count == 0) return false;
    out = s_cap_queue[s_cap_head];
    s_cap_queue[s_cap_head] = PendingCaptureJob{};
    s_cap_head = (s_cap_head + 1) % CAPTURE_QUEUE_SIZE;
    s_cap_count--;
    return true;
}

// ============================================================
//  辅助：WiFi AP_STA 初始化与退避重连
// ============================================================
static void wifi_init_ap_sta() {
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(AP_SSID, AP_PASSWORD);
    WiFi.setAutoReconnect(false);
    WiFi.begin(get_sta_ssid().c_str(), get_sta_password().c_str());

    Serial.printf("[WiFi] SoftAP \"%s\" @ %s | Connecting STA \"%s\"...\n",
                  AP_SSID, WiFi.softAPIP().toString().c_str(), get_sta_ssid().c_str());

    for (int i = 0; i < 16 && WiFi.status() != WL_CONNECTED; i++) {
        delay(500);
    }
    if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("[WiFi] STA connected: %s (RSSI=%d)\n",
                      WiFi.localIP().toString().c_str(), WiFi.RSSI());
    } else {
        Serial.println("[WiFi] STA connect pending, will retry in background.");
    }
}

static void wifi_maintain_loop(unsigned long now) {
    if (WiFi.getMode() == WIFI_STA) {
        WiFi.mode(WIFI_AP_STA);
        WiFi.softAP(AP_SSID, AP_PASSWORD);
    }

    if (WiFi.status() != WL_CONNECTED) {
        uint8_t shift = s_wifi_fail_count < WIFI_RECONNECT_BACKOFF_MAX_SHIFT
                            ? s_wifi_fail_count : WIFI_RECONNECT_BACKOFF_MAX_SHIFT;
        unsigned long interval = WIFI_RECONNECT_BASE_MS << shift;
        if (now - s_last_wifi_retry_ms >= interval) {
            s_last_wifi_retry_ms = now;
            s_wifi_fail_count++;
            Serial.printf("[WiFi] Reconnecting STA (fail=%u, next=%lus)...\n",
                          s_wifi_fail_count, interval / 1000UL);
            WiFi.begin(get_sta_ssid().c_str(), get_sta_password().c_str());
        }
    } else {
        s_last_wifi_retry_ms = now;
        s_wifi_fail_count    = 0;
    }
}

static void status_led_loop(unsigned long now) {
    unsigned long period = 0;
    if (WiFi.status() == WL_CONNECTED) {
        period = (s_is_master && mqttBridge.isConnected()) ? 1000UL : 2000UL;
    }
    if (period == 0) {
        digitalWrite(STATUS_LED_GPIO_NUM, STATUS_LED_OFF);
    } else {
        digitalWrite(STATUS_LED_GPIO_NUM, ((now % period) < (period / 2)) ? STATUS_LED_ON : STATUS_LED_OFF);
    }
}

// ============================================================
//  业务：状态聚合与拍照落盘/分发（仅 master）
// ============================================================
static String build_station_status_json() {
    DynamicJsonDocument doc(s_last_controller_status.length() + 1024);
    doc["fw"]                = FW_VERSION;
    doc["station"]           = get_station_name();
    doc["cam_id"]            = get_cam_id();
    doc["ip"]                = WiFi.localIP().toString();
    doc["tf_mounted"]        = tfStorage.isMounted();
    doc["tf_free_mb"]        = tfStorage.getFreeMB();
    doc["tf_warn"]           = tfStorage.isLowSpaceWarn();
    doc["pending_sync"]      = tfStorage.getPendingPhotoCount();
    doc["desktop_online"]    = (lanServer.getWsClientCount() > 0);
    doc["controller_online"] = slavePool.hasController();

    JsonArray slaves = doc.createNestedArray("slaves");
    slavePool.serializeSlavesJson(slaves);

    doc["controller"] = serialized(s_last_controller_status);

    String out;
    serializeJson(doc, out);
    return out;
}

static void handle_captured_jpeg(const String& cam_id, const uint8_t* data, size_t len,
                                 const String& source, int channel) {
    // 1. 归档副本写入 TF 卡 /archive/photos/{cam_id}/（待 desktop 拉取 ack 后删）
    PhotoMeta meta;
    if (tfStorage.saveArchivePhoto(cam_id, data, len, source, channel, meta)) {
        String mjson;
        meta.toJson(mjson);
        lanServer.broadcastWsEvent("photo_created", mjson);
    }

    // 2. 实时通道发布到公网 MQTT（断网则覆盖 /realtime/photo_{cam_id}.jpg，成功即删）
    mqttBridge.publishPhoto(cam_id, data, len);
}

static void execute_master_capture_job(const PendingCaptureJob& job) {
    String self_id = get_cam_id();
    bool take_all  = (job.cam_id.length() == 0 || job.cam_id.equalsIgnoreCase("all"));
    int ok_count   = 0;
    int fail_count = 0;
    String detail;

    // Step 1: 如命中自身，先拍 master_camera
    if (take_all || job.cam_id == self_id) {
        camera_fb_t* fb = camera.captureWithFlash(s_use_flash_next);
        if (fb) {
            handle_captured_jpeg(self_id, fb->buf, fb->len, job.source, job.channel);
            camera.release(fb);
            ok_count++;
        } else {
            fail_count++;
            detail = "self_capture_failed";
        }
    }

    // Step 2: 串行拉取命中的在线 slave_camera（避免多台并发 POST 拥塞内存/WiFi）
    if (take_all) {
        auto slaves = slavePool.listSlaveCamIds();
        for (const auto& cid : slaves) {
            uint8_t* buf = nullptr;
            size_t len = 0;
            if (slavePool.serialCaptureSlave(cid, &buf, &len)) {
                handle_captured_jpeg(cid, buf, len, job.source, job.channel);
                free(buf);
                ok_count++;
            } else {
                fail_count++;
            }
        }
    } else if (job.cam_id != self_id) {
        if (!slavePool.hasSlave(job.cam_id)) {
            fail_count++;
            detail = "unknown_cam_id";
        } else if (!slavePool.isSlaveOnline(job.cam_id)) {
            fail_count++;
            detail = "slave_offline";
        } else {
            uint8_t* buf = nullptr;
            size_t len = 0;
            if (slavePool.serialCaptureSlave(job.cam_id, &buf, &len)) {
                handle_captured_jpeg(job.cam_id, buf, len, job.source, job.channel);
                free(buf);
                ok_count++;
            } else {
                fail_count++;
                detail = "slave_capture_failed";
            }
        }
    }

    String msg = "ok=" + String(ok_count) + ",fail=" + String(fail_count);
    if (detail.length() > 0) msg += "," + detail;
    emit_ack(job.cmd_id, "camera", (fail_count == 0 && ok_count > 0) ? "ok" : "error", msg);
}

// ============================================================
//  下行指令与配置统一路由（仅在主 loop 任务执行，来自公网 MQTT 或局域网 desktop）
// ============================================================
static void dispatch_command(const String& json_body, const String& origin) {
    size_t cap = json_body.length() * 2 + 256;
    if (cap > 2048) cap = 2048;
    DynamicJsonDocument doc(cap);
    DeserializationError err = deserializeJson(doc, json_body);
    if (err != DeserializationError::Ok) {
        Serial.printf("[Cmd] JSON parse error: %s\n", err.c_str());
        emit_ack(extract_cmd_id_fallback(json_body), "camera", "error",
                 String("bad_json:") + err.c_str());
        return;
    }

    String target = doc["target"] | "";
    String action = doc["action"] | "";
    String cmd_id = doc["cmd_id"] | "";
    String cam_id = doc["cam_id"] | "all";

    if (is_duplicate_cmd(cmd_id)) {
        Serial.printf("[Cmd] Duplicate cmd_id=%s ignored.\n", cmd_id.c_str());
        emit_ack(cmd_id, target.length() > 0 ? target : "camera", "ok", "duplicate");
        return;
    }

    if (target == "camera") {
        if (action == "capture") {
            enqueue_capture_job(cam_id, origin, doc["channel"] | 0, cmd_id);
        } else if (action == "restart") {
            if (cam_id.length() == 0 || cam_id == get_cam_id() || cam_id == "all") {
                emit_ack(cmd_id, "camera", "ok", "restarting");
                s_pending_restart.store(true);
                s_restart_at_ms = millis() + 800;
            } else {
                bool ok = slavePool.restartSlave(cam_id);
                emit_ack(cmd_id, "camera", ok ? "ok" : "error",
                         ok ? "slave_restarting" : "slave_offline_or_failed");
            }
        } else {
            emit_ack(cmd_id, "camera", "error", "unknown_action");
        }
        return;
    }

    if (target == "controller" || target == "all") {
        int code = 0;
        String resp;
        bool ok = slavePool.forwardToController("/api/v1/cmd", json_body, code, resp);
        if (!ok) {
            String st = (code <= 0 && resp != "controller_offline") ? "timeout" : "error";
            emit_ack(cmd_id, target, st, resp);
        } else if (target == "all" && action == "restart") {
            emit_ack(cmd_id, "all", "ok", "restarting");
            s_pending_restart.store(true);
            s_restart_at_ms = millis() + 1200;
        } else if (code != 202) {
            // 202 表示 controller 异步执行并将通过 /api/v1/controller/ack 回执；其余 2xx 视为同步完成
            emit_ack(cmd_id, "controller", "ok", resp.length() <= 64 && resp.length() > 0 ? resp : "ok");
        }
        return;
    }

    emit_ack(cmd_id, target.length() > 0 ? target : "camera", "error", "unknown_target");
}

static void dispatch_config(const String& json_body, const String& origin) {
    (void)origin;
    String cmd_id = extract_cmd_id_fallback(json_body);
    if (is_duplicate_cmd(cmd_id)) {
        emit_ack(cmd_id, "controller", "ok", "duplicate");
        return;
    }
    int code = 0;
    String resp;
    bool ok = slavePool.forwardToController("/api/v1/config", json_body, code, resp);
    if (!ok) {
        String st = (code <= 0 && resp != "controller_offline") ? "timeout" : "error";
        emit_ack(cmd_id, "controller", st, resp);
    } else if (code != 202) {
        emit_ack(cmd_id, "controller", "ok", "config_saved");
    }
}

// 运行在 esp-mqtt 后台任务：严禁直接操作 HTTP/SD_MMC/非原子共享状态，仅入队交由 loop() 处理
static void on_mqtt_down(const char* topic, const uint8_t* payload, size_t len) {
    if (!s_mqtt_down_queue || !topic || !payload) return;
    bool is_cfg = (strstr(topic, "/down/config") != nullptr);
    bool is_cmd = (!is_cfg && strstr(topic, "/down/cmd") != nullptr);
    if (!is_cfg && !is_cmd) return;

    MqttDownMsg* msg = new (std::nothrow) MqttDownMsg();
    if (!msg) {
        Serial.println("[MQTT] OOM allocating downlink message.");
        return;
    }
    msg->is_config = is_cfg;
    if (!msg->body.reserve(len + 1)) {
        delete msg;
        return;
    }
    msg->body.concat(reinterpret_cast<const char*>(payload), len);

    if (xQueueSend(s_mqtt_down_queue, &msg, 0) != pdTRUE) {
        delete msg;
        Serial.println("[MQTT] Downlink queue full, message dropped.");
    }
}

// ============================================================
//  Slave 定期向 master 自注册（优先手工 master_addr，留空则用 UDP 自动发现）
// ============================================================
static void slave_register_loop(unsigned long now) {
    if (WiFi.status() != WL_CONNECTED) return;

    // 发现新 master 或 master IP 变更时，立即触发一次注册
    bool master_changed = lanDiscovery.consumeMasterChanged();
    if (!master_changed && s_slave_registered_once &&
        (now - s_last_slave_reg_ms < SLAVE_REGISTER_INTERVAL_MS)) {
        return;
    }

    String master;
    if (!lanDiscovery.getMasterEndpoint(master)) {
        return; // 等待 UDP 自动发现 master
    }
    s_last_slave_reg_ms = now;

    String url = "http://" + master + "/api/v1/register";
    WiFiClient client;
    HTTPClient http;
    http.setConnectTimeout(SLAVE_CONNECT_TIMEOUT_MS);
    http.setTimeout(4000);
    if (!http.begin(client, url)) return;
    http.addHeader("Content-Type", "application/json");
    String tok = get_api_token();
    if (tok.length() > 0) http.addHeader("X-WST-Token", tok);

    StaticJsonDocument<192> doc;
    doc["role"]   = "slave";
    doc["cam_id"] = get_cam_id();
    doc["ip"]     = WiFi.localIP().toString();
    doc["port"]   = HTTP_SERVER_PORT;
    doc["fw"]     = FW_VERSION;
    String body;
    serializeJson(doc, body);

    int code = http.POST(body);
    http.end();
    if (code >= 200 && code < 300) {
        s_slave_registered_once = true;
        Serial.printf("[Slave] Registered '%s' to master %s\n",
                      get_cam_id().c_str(), master.c_str());
    } else {
        Serial.printf("[Slave] Register to %s failed (HTTP %d), will retry.\n",
                      master.c_str(), code);
        // 自动发现模式下若注册失败（如 master 重启换了 IP），清空旧 IP 立即重探
        lanDiscovery.invalidateMaster();
        s_slave_registered_once = false;
    }
}

// ============================================================
//  Arduino 入口
// ============================================================
void setup() {
    Serial.begin(115200);
    delay(400);
    Serial.printf("\n=== WST Camera V%s ===\n", FW_VERSION);

    pinMode(STATUS_LED_GPIO_NUM, OUTPUT);
    digitalWrite(STATUS_LED_GPIO_NUM, STATUS_LED_ON);
    delay(600);
    digitalWrite(STATUS_LED_GPIO_NUM, STATUS_LED_OFF);

    pinMode(FLASH_GPIO_NUM, OUTPUT);
    digitalWrite(FLASH_GPIO_NUM, LOW);

    // 硬件复位摄像头电源
    pinMode(PWDN_GPIO_NUM, OUTPUT);
    digitalWrite(PWDN_GPIO_NUM, HIGH);
    delay(300);
    digitalWrite(PWDN_GPIO_NUM, LOW);
    delay(300);

    nvs_config_init();
    s_is_master = is_master_role();

    if (!camera.init()) {
        Serial.println("[System] Camera init failed, restarting in 3s...");
        delay(3000);
        ESP.restart();
    }

    if (s_is_master) {
        // 必须在 WiFi/HTTP 之前以 1-bit 模式挂载 TF 卡，确保 GPIO4 闪光灯不受干扰
        tfStorage.init();
        if (tfStorage.isMounted()) {
            // 与 TF 卡已有最大序号对齐，防止重刷 NVS 后与存量照片/事件撞号
            nvs_sync_photo_seq(tfStorage.getMaxPhotoId());
            nvs_sync_event_seq(tfStorage.getMaxEventId());
        }
    }

    wifi_init_ap_sta();

    LanCallbacks cbs = {};
    cbs.onLocalCapture = [](uint8_t** out_buf, size_t* out_len) -> bool {
        camera_fb_t* fb = camera.captureWithFlash(s_use_flash_next);
        if (!fb) return false;
        uint8_t* copy = static_cast<uint8_t*>(psramFound() ? ps_malloc(fb->len) : malloc(fb->len));
        if (!copy) {
            camera.release(fb);
            return false;
        }
        memcpy(copy, fb->buf, fb->len);
        *out_buf = copy;
        *out_len = fb->len;
        camera.release(fb);
        return true;
    };
    cbs.onRequestCaptureJob = [](const String& cam_id, const String& source, int ch, const String& cmd_id) {
        enqueue_capture_job(cam_id, source, ch, cmd_id);
    };
    cbs.onCommand  = dispatch_command;
    cbs.onConfig   = dispatch_config;
    cbs.onControllerStatus = [](const String& body) {
        s_last_controller_status = body;
        unsigned long now = millis();
        // 仅在状态内容变化或距上次归档 >= 5 分钟时写入 TF 事件日志，避免心跳刷爆 TF 与 NVS
        if (!s_has_archived_status || body != s_last_archived_status ||
            (now - s_last_event_archive_ms >= EVENT_STATUS_MIN_INTERVAL_MS)) {
            uint32_t eid = 0;
            if (tfStorage.appendArchiveEvent("controller_status", body, eid)) {
                s_last_archived_status  = body;
                s_last_event_archive_ms = now;
                s_has_archived_status   = true;
            }
        }
        String full_status = build_station_status_json();
        lanServer.broadcastWsEvent("status", full_status);
        mqttBridge.publishStatus(full_status);
    };
    cbs.onControllerAck = [](const String& body) {
        lanServer.broadcastWsEvent("ack", body);
        mqttBridge.publishAck(body);
    };
    cbs.onRequestRestart = []() {
        s_pending_restart.store(true);
        s_restart_at_ms = millis() + 800;
    };

    lanServer.init(s_is_master, cbs);
    lanDiscovery.init(s_is_master);

    if (s_is_master) {
        s_mqtt_down_queue = xQueueCreate(8, sizeof(MqttDownMsg*));
        mqttBridge.setCallback(on_mqtt_down);
        mqttBridge.init();
        configTime(8 * 3600, 0, "ntp.aliyun.com", "cn.pool.ntp.org", "pool.ntp.org");
    }

    s_last_bright_eval_ms = millis();
}

void loop() {
    unsigned long now = millis();

    if (s_pending_restart.load() && now >= s_restart_at_ms) {
        ESP.restart();
    }

    wifi_maintain_loop(now);
    status_led_loop(now);
    lanServer.loop();
    lanDiscovery.loop(now);

    if (s_is_master) {
        mqttBridge.loop();

        // 在主任务统一消费来自 esp-mqtt 后台任务的下行指令/配置
        if (s_mqtt_down_queue) {
            MqttDownMsg* msg = nullptr;
            if (xQueueReceive(s_mqtt_down_queue, &msg, 0) == pdTRUE && msg) {
                if (msg->is_config) {
                    dispatch_config(msg->body, "mqtt");
                } else {
                    dispatch_command(msg->body, "mqtt");
                }
                delete msg;
            }
        }

        PendingCaptureJob job;
        if (dequeue_capture_job(job)) {
            execute_master_capture_job(job);
        }
    } else {
        slave_register_loop(now);
    }

    // 后台空闲环境亮度评估（每 60s 决定下次拍照是否开启闪光灯）
    if (s_cap_count == 0 && (now - s_last_bright_eval_ms >= BRIGHTNESS_EVAL_INTERVAL_MS)) {
        digitalWrite(FLASH_GPIO_NUM, LOW);
        camera_fb_t* fb = camera.capture();
        if (fb) {
            int yavg = camera.get_yavg();
            if (yavg >= 0) {
                s_use_flash_next = (yavg < get_brightness_thresh());
            }
            camera.release(fb);
        }
        s_last_bright_eval_ms = millis();
    }
}
