#include "lan_server.h"
#include "config.h"
#include "nvs_config.h"
#include "index_html.h"
#include "tf_storage.h"
#include "slave_pool.h"
#include "mqtt_bridge.h"
#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <ArduinoJson.h>
#include <SD_MMC.h>

LanServer lanServer;

static WebServer        s_http(HTTP_SERVER_PORT);
static WebSocketsServer s_ws(WS_SERVER_PORT);
static bool             s_ws_started = false;
static bool             s_is_master  = false;
static LanCallbacks     s_cbs        = {};

// ============================================================
//  可选 X-WST-Token 鉴权检查
// ============================================================
static bool check_api_token() {
    String expected = get_api_token();
    if (expected.length() == 0) return true; // 留空表示局域网免密
    if (!s_http.hasHeader("X-WST-Token") || s_http.header("X-WST-Token") != expected) {
        s_http.send(401, "application/json", "{\"error\":\"unauthorized\"}");
        return false;
    }
    return true;
}

// ============================================================
//  WebSocket 事件处理（限制最大并发 <= MAX_WS_CLIENTS）
// ============================================================
static void ws_event_handler(uint8_t num, WStype_t type, uint8_t* payload, size_t length) {
    (void)payload;
    (void)length;
    if (type == WStype_CONNECTED) {
        if (s_ws.connectedClients() > MAX_WS_CLIENTS) {
            Serial.printf("[WS] Rejecting client #%u (max %d reached)\n", num, MAX_WS_CLIENTS);
            s_ws.disconnect(num);
            return;
        }
        Serial.printf("[WS] Client #%u connected (total=%u)\n", num, s_ws.connectedClients());
    } else if (type == WStype_DISCONNECTED) {
        Serial.printf("[WS] Client #%u disconnected\n", num);
    }
}

// ============================================================
//  公共 Web 配置页接口
// ============================================================
static void handle_web_status() {
    StaticJsonDocument<384> doc;
    bool wifi_ok = (WiFi.status() == WL_CONNECTED);
    doc["fw"]             = FW_VERSION;
    doc["role"]           = get_device_role();
    doc["cam_id"]         = get_cam_id();
    doc["station"]        = get_station_name();
    doc["wifi_connected"] = wifi_ok;
    doc["ip"]             = wifi_ok ? WiFi.localIP().toString() : "";
    doc["rssi"]           = wifi_ok ? WiFi.RSSI() : 0;
    doc["mqtt_connected"] = s_is_master ? mqttBridge.isConnected() : false;
    doc["tf_mounted"]     = s_is_master ? tfStorage.isMounted() : false;
    doc["tf_free_mb"]     = s_is_master ? tfStorage.getFreeMB() : 0;
    doc["tf_warn"]        = s_is_master ? tfStorage.isLowSpaceWarn() : false;
    doc["ws_clients"]     = s_ws_started ? s_ws.connectedClients() : 0;
    String out;
    serializeJson(doc, out);
    s_http.send(200, "application/json", out);
}

static void handle_get_sysconfig() {
    StaticJsonDocument<512> doc;
    doc["role"]        = get_device_role();
    doc["cam_id"]      = get_cam_id();
    doc["station"]     = get_station_name();
    doc["master_addr"] = get_master_addr();
    doc["api_token"]   = get_api_token();
    doc["ssid"]        = get_sta_ssid();
    doc["pass"]        = get_sta_password();
    doc["broker"]      = get_mqtt_broker();
    doc["port"]        = get_mqtt_port();
    doc["muser"]       = get_mqtt_user();
    doc["mpass"]       = get_mqtt_pass();
    String out;
    serializeJson(doc, out);
    s_http.send(200, "application/json", out);
}

static void handle_post_sysconfig() {
    bool wifi_changed = false;
    if (s_http.hasArg("role"))        nvs_set_device_role(s_http.arg("role"));
    if (s_http.hasArg("cam_id"))      nvs_set_cam_id(s_http.arg("cam_id"));
    if (s_http.hasArg("station"))     nvs_set_station_name(s_http.arg("station"));
    if (s_http.hasArg("master_addr")) nvs_set_master_addr(s_http.arg("master_addr"));
    if (s_http.hasArg("api_token"))   nvs_set_api_token(s_http.arg("api_token"));
    if (s_http.hasArg("ssid"))        wifi_changed |= nvs_set_sta_ssid(s_http.arg("ssid"));
    if (s_http.hasArg("pass"))        wifi_changed |= nvs_set_sta_password(s_http.arg("pass"));
    if (s_http.hasArg("broker"))      nvs_set_mqtt_broker(s_http.arg("broker"));
    if (s_http.hasArg("port"))        nvs_set_mqtt_port(s_http.arg("port").toInt());
    if (s_http.hasArg("muser"))       nvs_set_mqtt_user(s_http.arg("muser"));
    if (s_http.hasArg("mpass"))       nvs_set_mqtt_pass(s_http.arg("mpass"));

    if (wifi_changed) {
        WiFi.begin(get_sta_ssid().c_str(), get_sta_password().c_str());
    }
    s_http.send(200, "text/plain", "OK");
}

static void handle_get_warmup() {
    StaticJsonDocument<128> doc;
    doc["warmup"]        = get_warmup_sec();
    doc["bright_thresh"] = get_brightness_thresh();
    String out;
    serializeJson(doc, out);
    s_http.send(200, "application/json", out);
}

static void handle_post_warmup() {
    if (s_http.hasArg("warmup"))        nvs_set_warmup_sec(s_http.arg("warmup").toFloat());
    if (s_http.hasArg("bright_thresh")) nvs_set_brightness_thresh(s_http.arg("bright_thresh").toInt());
    s_http.send(200, "text/plain", "OK");
}

// ============================================================
//  v1 公共接口（master 与 slave 均提供）
// ============================================================
static void handle_v1_info() {
    if (!check_api_token()) return;
    handle_web_status();
}

static void handle_v1_capture() {
    if (!check_api_token()) return;
    if (!s_cbs.onLocalCapture) {
        s_http.send(500, "application/json", "{\"error\":\"no_capture_handler\"}");
        return;
    }
    uint8_t* buf = nullptr;
    size_t len = 0;
    if (!s_cbs.onLocalCapture(&buf, &len) || !buf || len == 0) {
        s_http.send(503, "application/json", "{\"error\":\"capture_failed\"}");
        return;
    }
    s_http.setContentLength(len);
    s_http.send(200, "image/jpeg", "");
    WiFiClient client = s_http.client();
    client.write(buf, len);
    free(buf);
}

static void handle_v1_restart() {
    if (!check_api_token()) return;
    s_http.send(200, "application/json", "{\"status\":\"restarting\"}");
    if (s_cbs.onRequestRestart) s_cbs.onRequestRestart();
}

// ============================================================
//  v1 Master 专属接口
// ============================================================
static void handle_v1_register() {
    if (!check_api_token()) return;
    StaticJsonDocument<256> doc;
    if (deserializeJson(doc, s_http.arg("plain")) != DeserializationError::Ok) {
        s_http.send(400, "application/json", "{\"error\":\"invalid_json\"}");
        return;
    }
    String role   = doc["role"] | "";
    String cam_id = doc["cam_id"] | "";
    String ip     = doc["ip"] | s_http.client().remoteIP().toString();
    uint16_t port = doc["port"] | 80;
    String fw     = doc["fw"] | "";

    if (!slavePool.registerNode(role, cam_id, ip, port, fw)) {
        s_http.send(400, "application/json", "{\"error\":\"register_failed\"}");
        return;
    }
    s_http.send(200, "application/json", "{\"status\":\"ok\"}");
}

static bool is_valid_json_object(const String& body) {
    String trimmed = body;
    trimmed.trim();
    if (trimmed.length() < 2 || trimmed.length() > 4096) return false;
    if (trimmed[0] != '{' || trimmed[trimmed.length() - 1] != '}') return false;
    StaticJsonDocument<16> filter;
    filter.set(false);
    StaticJsonDocument<32> doc;
    return deserializeJson(doc, trimmed, DeserializationOption::Filter(filter)) == DeserializationError::Ok;
}

static void handle_v1_controller_status() {
    if (!check_api_token()) return;
    String body = s_http.arg("plain");
    if (!is_valid_json_object(body)) {
        s_http.send(400, "application/json", "{\"error\":\"invalid_json\"}");
        return;
    }
    slavePool.touchController();
    if (s_cbs.onControllerStatus) s_cbs.onControllerStatus(body);
    s_http.send(200, "application/json", "{\"status\":\"ok\"}");
}

static void handle_v1_controller_capture() {
    if (!check_api_token()) return;
    slavePool.touchController();
    StaticJsonDocument<384> doc;
    String cam_id = "all";
    String source = "controller";
    int channel   = 0;
    String cmd_id = "";
    if (deserializeJson(doc, s_http.arg("plain")) == DeserializationError::Ok) {
        cam_id  = doc["cam_id"] | "all";
        source  = doc["source"] | "controller";
        channel = doc["channel"] | 0;
        cmd_id  = doc["cmd_id"] | (doc["event_id"] | "");
    }
    if (s_cbs.onRequestCaptureJob) {
        s_cbs.onRequestCaptureJob(cam_id, source, channel, cmd_id);
    }
    s_http.send(202, "application/json", "{\"status\":\"accepted\"}");
}

static void handle_v1_controller_ack() {
    if (!check_api_token()) return;
    slavePool.touchController();
    String body = s_http.arg("plain");
    if (s_cbs.onControllerAck) s_cbs.onControllerAck(body);
    s_http.send(200, "application/json", "{\"status\":\"ok\"}");
}

static void handle_v1_sync_photos() {
    if (!check_api_token()) return;
    uint32_t since_id = static_cast<uint32_t>(s_http.arg("since_id").toInt());
    int limit = s_http.hasArg("limit") ? s_http.arg("limit").toInt() : 50;
    String json;
    tfStorage.listArchivePhotosJson(since_id, limit, json);
    s_http.send(200, "application/json", json);
}

static void handle_v1_sync_photos_ack() {
    if (!check_api_token()) return;
    StaticJsonDocument<128> doc;
    if (deserializeJson(doc, s_http.arg("plain")) != DeserializationError::Ok) {
        s_http.send(400, "application/json", "{\"error\":\"invalid_json\"}");
        return;
    }
    uint32_t last_id = doc["last_photo_id"] | 0U;
    int deleted = tfStorage.ackArchivePhotos(last_id);
    String resp = "{\"deleted\":" + String(deleted) + "}";
    s_http.send(200, "application/json", resp);
}

// 支持 HTTP Range 断点续传下载归档照片：GET /api/v1/photos?cam_id=xxx&file=yyy
static void handle_v1_download_photo() {
    if (!check_api_token()) return;
    String cam_id = s_http.arg("cam_id");
    String fname  = s_http.arg("file");
    String path   = tfStorage.resolveArchivePhotoPath(cam_id, fname);
    if (path.length() == 0 || !tfStorage.isMounted() || !SD_MMC.exists(path.c_str())) {
        s_http.send(404, "application/json", "{\"error\":\"not_found\"}");
        return;
    }

    File f = SD_MMC.open(path.c_str(), FILE_READ);
    if (!f) {
        s_http.send(500, "application/json", "{\"error\":\"open_failed\"}");
        return;
    }

    size_t total_size = f.size();
    size_t start_pos  = 0;
    int status_code   = 200;

    if (s_http.hasHeader("Range")) {
        String range = s_http.header("Range");
        if (range.startsWith("bytes=")) {
            int dash = range.indexOf('-', 6);
            if (dash > 6) {
                start_pos = static_cast<size_t>(range.substring(6, dash).toInt());
                if (start_pos < total_size) {
                    status_code = 206;
                    f.seek(start_pos);
                    char cr[64];
                    snprintf(cr, sizeof(cr), "bytes %u-%u/%u",
                             static_cast<unsigned>(start_pos),
                             static_cast<unsigned>(total_size - 1),
                             static_cast<unsigned>(total_size));
                    s_http.sendHeader("Content-Range", cr);
                } else {
                    start_pos = 0;
                }
            }
        }
    }

    size_t send_len = total_size - start_pos;
    s_http.sendHeader("Accept-Ranges", "bytes");
    s_http.setContentLength(send_len);
    s_http.send(status_code, "image/jpeg", "");

    WiFiClient client = s_http.client();
    uint8_t chunk[1024];
    while (send_len > 0 && client.connected()) {
        size_t to_read = send_len < sizeof(chunk) ? send_len : sizeof(chunk);
        size_t n = f.read(chunk, to_read);
        if (n == 0) break;
        client.write(chunk, n);
        send_len -= n;
    }
    f.close();
}

static void handle_v1_sync_events() {
    if (!check_api_token()) return;
    uint32_t since_id = static_cast<uint32_t>(s_http.arg("since_id").toInt());
    int limit = s_http.hasArg("limit") ? s_http.arg("limit").toInt() : 50;
    String json;
    tfStorage.listArchiveEventsJson(since_id, limit, json);
    s_http.send(200, "application/json", json);
}

static void handle_v1_sync_events_ack() {
    if (!check_api_token()) return;
    StaticJsonDocument<128> doc;
    if (deserializeJson(doc, s_http.arg("plain")) != DeserializationError::Ok) {
        s_http.send(400, "application/json", "{\"error\":\"invalid_json\"}");
        return;
    }
    uint32_t last_id = doc["last_event_id"] | 0U;
    int deleted = tfStorage.ackArchiveEvents(last_id);
    String resp = "{\"deleted\":" + String(deleted) + "}";
    s_http.send(200, "application/json", resp);
}

static void handle_v1_cmd() {
    if (!check_api_token()) return;
    String body = s_http.arg("plain");
    if (s_cbs.onCommand) s_cbs.onCommand(body, "lan");
    s_http.send(202, "application/json", "{\"status\":\"accepted\"}");
}

static void handle_v1_config() {
    if (!check_api_token()) return;
    String body = s_http.arg("plain");
    if (s_cbs.onConfig) s_cbs.onConfig(body, "lan");
    s_http.send(202, "application/json", "{\"status\":\"accepted\"}");
}

// ============================================================
//  LanServer 公共方法
// ============================================================
void LanServer::init(bool is_master, const LanCallbacks& cbs) {
    _is_master  = is_master;
    s_is_master = is_master;
    _cbs        = cbs;
    s_cbs       = cbs;

    // 注册需要解析的 HTTP 请求头
    const char* header_keys[] = {"X-WST-Token", "Range"};
    s_http.collectHeaders(header_keys, 2);

    // Web 配置页路由
    s_http.on("/",              HTTP_GET,  []() { s_http.send_P(200, "text/html", INDEX_HTML); });
    s_http.on("/api/status",    HTTP_GET,  handle_web_status);
    s_http.on("/api/sysconfig", HTTP_GET,  handle_get_sysconfig);
    s_http.on("/api/sysconfig", HTTP_POST, handle_post_sysconfig);
    s_http.on("/api/warmup",    HTTP_GET,  handle_get_warmup);
    s_http.on("/api/warmup",    HTTP_POST, handle_post_warmup);

    // v1 公共接口
    s_http.on("/api/v1/info",    HTTP_GET,  handle_v1_info);
    s_http.on("/api/v1/capture", HTTP_GET,  handle_v1_capture);
    s_http.on("/api/v1/restart", HTTP_POST, handle_v1_restart);

    if (is_master) {
        s_http.on("/api/v1/register",           HTTP_POST, handle_v1_register);
        s_http.on("/api/v1/controller/status",  HTTP_POST, handle_v1_controller_status);
        s_http.on("/api/v1/controller/capture", HTTP_POST, handle_v1_controller_capture);
        s_http.on("/api/v1/controller/ack",     HTTP_POST, handle_v1_controller_ack);
        s_http.on("/api/v1/sync/photos",        HTTP_GET,  handle_v1_sync_photos);
        s_http.on("/api/v1/sync/photos/ack",    HTTP_POST, handle_v1_sync_photos_ack);
        s_http.on("/api/v1/photos",             HTTP_GET,  handle_v1_download_photo);
        s_http.on("/api/v1/sync/events",        HTTP_GET,  handle_v1_sync_events);
        s_http.on("/api/v1/sync/events/ack",    HTTP_POST, handle_v1_sync_events_ack);
        s_http.on("/api/v1/cmd",                HTTP_POST, handle_v1_cmd);
        s_http.on("/api/v1/config",             HTTP_POST, handle_v1_config);

        s_ws.begin();
        s_ws.onEvent(ws_event_handler);
        s_ws_started = true;
        Serial.printf("[LanServer] Master HTTP:%d + WS:%d (max %d clients) started.\n",
                      HTTP_SERVER_PORT, WS_SERVER_PORT, MAX_WS_CLIENTS);
    } else {
        Serial.printf("[LanServer] Slave HTTP:%d started.\n", HTTP_SERVER_PORT);
    }

    s_http.begin();
}

void LanServer::loop() {
    s_http.handleClient();
    if (s_ws_started) {
        s_ws.loop();
    }
}

void LanServer::broadcastWsEvent(const String& type, const String& data_json) {
    if (!s_ws_started || s_ws.connectedClients() == 0) return;
    String msg = "{\"type\":\"" + type + "\",\"data\":" +
                 (data_json.length() > 0 ? data_json : "{}") + "}";
    s_ws.broadcastTXT(msg);
}

uint8_t LanServer::getWsClientCount() const {
    return s_ws_started ? s_ws.connectedClients() : 0;
}
