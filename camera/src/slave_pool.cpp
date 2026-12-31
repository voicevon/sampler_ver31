#include "slave_pool.h"
#include "config.h"
#include "nvs_config.h"
#include <HTTPClient.h>
#include <WiFiClient.h>

SlavePool slavePool;

static void attach_auth_header(HTTPClient& http) {
    String tok = get_api_token();
    if (tok.length() > 0) {
        http.addHeader("X-WST-Token", tok);
    }
}

bool SlavePool::registerNode(const String& role, const String& cam_id,
                             const String& ip, uint16_t port, const String& fw) {
    if (ip.length() == 0) return false;
    if (port == 0) port = 80;

    if (role.equalsIgnoreCase("controller")) {
        _controller.valid        = true;
        _controller.cam_id       = "controller";
        _controller.ip           = ip;
        _controller.port         = port;
        _controller.fw           = fw;
        _controller.last_seen_ms = millis();
        Serial.printf("[Pool] Registered controller @ %s:%u (fw=%s)\n",
                      ip.c_str(), port, fw.c_str());
        return true;
    }

    if (role.equalsIgnoreCase("slave") && cam_id.length() > 0) {
        int empty_idx = -1;
        for (int i = 0; i < MAX_SLAVE_CAMERAS; i++) {
            if (_slaves[i].valid && _slaves[i].cam_id == cam_id) {
                _slaves[i].ip           = ip;
                _slaves[i].port         = port;
                _slaves[i].fw           = fw;
                _slaves[i].last_seen_ms = millis();
                Serial.printf("[Pool] Updated slave '%s' @ %s:%u (fw=%s)\n",
                              cam_id.c_str(), ip.c_str(), port, fw.c_str());
                return true;
            }
            if (!_slaves[i].valid && empty_idx < 0) empty_idx = i;
        }
        if (empty_idx >= 0) {
            _slaves[empty_idx].valid        = true;
            _slaves[empty_idx].cam_id       = cam_id;
            _slaves[empty_idx].ip           = ip;
            _slaves[empty_idx].port         = port;
            _slaves[empty_idx].fw           = fw;
            _slaves[empty_idx].last_seen_ms = millis();
            Serial.printf("[Pool] Added slave '%s' @ %s:%u (fw=%s)\n",
                          cam_id.c_str(), ip.c_str(), port, fw.c_str());
            return true;
        }
    }
    return false;
}

void SlavePool::touchController() {
    if (_controller.valid) {
        _controller.last_seen_ms = millis();
    }
}

std::vector<String> SlavePool::listSlaveCamIds() const {
    std::vector<String> ids;
    unsigned long now = millis();
    for (int i = 0; i < MAX_SLAVE_CAMERAS; i++) {
        if (_slaves[i].isOnline(now)) ids.push_back(_slaves[i].cam_id);
    }
    return ids;
}

bool SlavePool::hasSlave(const String& cam_id) const {
    for (int i = 0; i < MAX_SLAVE_CAMERAS; i++) {
        if (_slaves[i].valid && _slaves[i].cam_id == cam_id) return true;
    }
    return false;
}

bool SlavePool::isSlaveOnline(const String& cam_id) const {
    unsigned long now = millis();
    for (int i = 0; i < MAX_SLAVE_CAMERAS; i++) {
        if (_slaves[i].valid && _slaves[i].cam_id == cam_id) {
            return _slaves[i].isOnline(now);
        }
    }
    return false;
}

bool SlavePool::serialCaptureSlave(const String& cam_id, uint8_t** out_buf, size_t* out_len) {
    if (!out_buf || !out_len) return false;
    *out_buf = nullptr;
    *out_len = 0;

    const RegisteredNode* target = nullptr;
    for (int i = 0; i < MAX_SLAVE_CAMERAS; i++) {
        if (_slaves[i].valid && _slaves[i].cam_id == cam_id) {
            target = &_slaves[i];
            break;
        }
    }
    if (!target) {
        Serial.printf("[Pool] Slave '%s' not registered.\n", cam_id.c_str());
        return false;
    }
    unsigned long now = millis();
    if (!target->isOnline(now)) {
        Serial.printf("[Pool] Slave '%s' offline (age=%lus), skipped.\n",
                      cam_id.c_str(), (now - target->last_seen_ms) / 1000UL);
        return false;
    }

    String url = "http://" + target->ip + ":" + String(target->port) + "/api/v1/capture";
    WiFiClient client;
    HTTPClient http;
    http.setConnectTimeout(SLAVE_CONNECT_TIMEOUT_MS);
    http.setTimeout(SLAVE_CAPTURE_TIMEOUT_MS);
    if (!http.begin(client, url)) {
        return false;
    }
    attach_auth_header(http);

    int code = http.GET();
    if (code != 200) {
        Serial.printf("[Pool] Slave '%s' capture HTTP %d\n", cam_id.c_str(), code);
        http.end();
        return false;
    }

    int content_len = http.getSize();
    if (content_len <= 0 || content_len > 256 * 1024) {
        Serial.printf("[Pool] Slave '%s' invalid JPEG length: %d\n", cam_id.c_str(), content_len);
        http.end();
        return false;
    }

    uint8_t* buf = static_cast<uint8_t*>(psramFound() ? ps_malloc(content_len) : malloc(content_len));
    if (!buf) {
        Serial.printf("[Pool] OOM allocating %d bytes for slave '%s'\n", content_len, cam_id.c_str());
        http.end();
        return false;
    }

    WiFiClient* stream = http.getStreamPtr();
    size_t received = 0;
    unsigned long start_ms = millis();
    while (received < static_cast<size_t>(content_len) &&
           (millis() - start_ms) < SLAVE_CAPTURE_TIMEOUT_MS) {
        size_t avail = stream->available();
        if (avail > 0) {
            size_t to_read = static_cast<size_t>(content_len) - received;
            if (avail < to_read) to_read = avail;
            int n = stream->readBytes(buf + received, to_read);
            if (n > 0) received += static_cast<size_t>(n);
        } else {
            delay(5);
        }
    }
    http.end();

    if (received != static_cast<size_t>(content_len)) {
        Serial.printf("[Pool] Slave '%s' incomplete JPEG (%u/%d)\n",
                      cam_id.c_str(), static_cast<unsigned>(received), content_len);
        free(buf);
        return false;
    }

    *out_buf = buf;
    *out_len = received;
    Serial.printf("[Pool] Pulled %.1f KB from slave '%s'\n", received / 1024.0f, cam_id.c_str());
    return true;
}

bool SlavePool::forwardToController(const String& path, const String& json_body,
                                    int& out_http_code, String& out_resp) {
    out_http_code = 0;
    out_resp = "";
    if (!_controller.valid) {
        out_resp = "controller_offline";
        return false;
    }

    String url = "http://" + _controller.ip + ":" + String(_controller.port) + path;
    WiFiClient client;
    HTTPClient http;
    http.setConnectTimeout(SLAVE_CONNECT_TIMEOUT_MS);
    http.setTimeout(5000);
    if (!http.begin(client, url)) {
        out_resp = "http_begin_failed";
        return false;
    }
    http.addHeader("Content-Type", "application/json");
    attach_auth_header(http);

    out_http_code = http.POST(json_body);
    if (out_http_code > 0) {
        out_resp = http.getString();
    } else {
        out_resp = HTTPClient::errorToString(out_http_code);
    }
    http.end();
    return (out_http_code >= 200 && out_http_code < 300);
}

bool SlavePool::restartSlave(const String& cam_id) {
    unsigned long now = millis();
    for (int i = 0; i < MAX_SLAVE_CAMERAS; i++) {
        if (_slaves[i].valid && _slaves[i].cam_id == cam_id) {
            if (!_slaves[i].isOnline(now)) {
                Serial.printf("[Pool] Slave '%s' offline, restart skipped.\n", cam_id.c_str());
                return false;
            }
            String url = "http://" + _slaves[i].ip + ":" + String(_slaves[i].port) + "/api/v1/restart";
            WiFiClient client;
            HTTPClient http;
            http.setConnectTimeout(SLAVE_CONNECT_TIMEOUT_MS);
            http.setTimeout(3000);
            if (!http.begin(client, url)) return false;
            attach_auth_header(http);
            int code = http.POST("");
            http.end();
            return code >= 200 && code < 300;
        }
    }
    return false;
}

void SlavePool::serializeSlavesJson(JsonArray arr) const {
    unsigned long now = millis();
    for (int i = 0; i < MAX_SLAVE_CAMERAS; i++) {
        if (!_slaves[i].valid) continue;
        JsonObject obj = arr.createNestedObject();
        obj["cam_id"]  = _slaves[i].cam_id;
        obj["ip"]      = _slaves[i].ip;
        obj["fw"]      = _slaves[i].fw;
        obj["online"]  = _slaves[i].isOnline(now);
        obj["age_sec"] = (now - _slaves[i].last_seen_ms) / 1000UL;
    }
}
