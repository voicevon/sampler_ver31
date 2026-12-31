#include "lan_discovery.h"
#include "config.h"
#include "nvs_config.h"
#include <WiFi.h>
#include <ArduinoJson.h>

LanDiscovery lanDiscovery;

void LanDiscovery::init(bool is_master) {
    _is_master       = is_master;
    _udp_started     = false;
    _last_ip         = IPAddress(0, 0, 0, 0);
    _last_beacon_ms  = 0;
    _discovered_ip   = "";
    _discovered_port = HTTP_SERVER_PORT;
    _last_probe_ms   = 0;
    _master_changed  = false;
}

void LanDiscovery::_stopUdp() {
    if (_udp_started) {
        _udp.stop();
        _udp_started = false;
    }
}

String LanDiscovery::_buildMasterBeaconJson() const {
    StaticJsonDocument<256> doc;
    doc["role"]    = "master";
    doc["station"] = get_station_name();
    doc["cam_id"]  = get_cam_id();
    doc["ip"]      = WiFi.localIP().toString();
    doc["http"]    = HTTP_SERVER_PORT;
    doc["ws"]      = WS_SERVER_PORT;
    doc["fw"]      = FW_VERSION;
    String out;
    serializeJson(doc, out);
    return out;
}

void LanDiscovery::_loopMaster(unsigned long now) {
    if (WiFi.status() != WL_CONNECTED) {
        _stopUdp();
        _last_ip = IPAddress(0, 0, 0, 0);
        return;
    }

    if (!_udp_started) {
        if (!_udp.begin(DISCOVERY_UDP_PORT)) return;
        _udp_started    = true;
        _last_beacon_ms = 0;
        Serial.printf("[Discovery] Master UDP listening on :%u\n", DISCOVERY_UDP_PORT);
    }

    IPAddress local_ip = WiFi.localIP();

    // 1. 响应来自 desktop / slave / controller 的主动探针
    int pkt_len = 0;
    while ((pkt_len = _udp.parsePacket()) > 0) {
        char buf[256];
        int n = _udp.read(buf, sizeof(buf) - 1);
        if (n <= 0) continue;
        buf[n] = '\0';

        // 忽略本机自己发出的广播回环
        if (_udp.remoteIP() == local_ip) continue;

        StaticJsonDocument<192> req;
        if (deserializeJson(req, buf) != DeserializationError::Ok) continue;

        String cmd = req["cmd"] | "";
        if (cmd != "discover") continue;

        String req_station = req["station"] | "";
        String my_station  = get_station_name();
        if (req_station.length() > 0 && req_station != my_station) continue;

        String reply = _buildMasterBeaconJson();
        _udp.beginPacket(_udp.remoteIP(), _udp.remotePort());
        _udp.write(reinterpret_cast<const uint8_t*>(reply.c_str()), reply.length());
        _udp.endPacket();
    }

    // 2. 首次连上 WiFi / IP 变更 / 定时发送广播信标，帮助对端秒级感知新 IP
    bool ip_changed = (local_ip != _last_ip);
    if (ip_changed || _last_beacon_ms == 0 || (now - _last_beacon_ms >= DISCOVERY_BEACON_INTERVAL_MS)) {
        _last_ip        = local_ip;
        _last_beacon_ms = now;
        String beacon   = _buildMasterBeaconJson();
        _udp.beginPacket(IPAddress(255, 255, 255, 255), DISCOVERY_UDP_PORT);
        _udp.write(reinterpret_cast<const uint8_t*>(beacon.c_str()), beacon.length());
        _udp.endPacket();
        if (ip_changed) {
            Serial.printf("[Discovery] Broadcasted master beacon @ %s\n", local_ip.toString().c_str());
        }
    }
}

void LanDiscovery::_loopSlave(unsigned long now) {
    // 手工配置了 master_addr 时强制直连，不启 UDP 自动发现
    if (get_master_addr().length() > 0) {
        _stopUdp();
        return;
    }

    if (WiFi.status() != WL_CONNECTED) {
        _stopUdp();
        _discovered_ip = "";
        return;
    }

    if (!_udp_started) {
        if (!_udp.begin(DISCOVERY_UDP_PORT)) return;
        _udp_started   = true;
        _last_probe_ms = 0;
        Serial.printf("[Discovery] Slave UDP auto-discovery started on :%u\n", DISCOVERY_UDP_PORT);
    }

    IPAddress local_ip = WiFi.localIP();
    String my_station  = get_station_name();

    // 1. 接收 master 的单播回复或定时信标（master 换 IP 时可立刻感知）
    int pkt_len = 0;
    while ((pkt_len = _udp.parsePacket()) > 0) {
        char buf[256];
        int n = _udp.read(buf, sizeof(buf) - 1);
        if (n <= 0) continue;
        buf[n] = '\0';

        if (_udp.remoteIP() == local_ip) continue;

        StaticJsonDocument<256> doc;
        if (deserializeJson(doc, buf) != DeserializationError::Ok) continue;

        String role    = doc["role"] | "";
        String station = doc["station"] | "";
        if (role != "master" || station != my_station) continue;

        String ip = doc["ip"] | _udp.remoteIP().toString();
        uint16_t port = doc["http"] | HTTP_SERVER_PORT;
        if (port == 0) port = HTTP_SERVER_PORT;

        if (ip.length() > 0 && (ip != _discovered_ip || port != _discovered_port)) {
            _discovered_ip   = ip;
            _discovered_port = port;
            _master_changed  = true;
            Serial.printf("[Discovery] Found master (station=%s) @ %s:%u\n",
                          my_station.c_str(), _discovered_ip.c_str(), _discovered_port);
        }
    }

    // 2. 尚未发现 master 时，每 5s 广播一次主动探针
    if (_discovered_ip.length() == 0 &&
        (_last_probe_ms == 0 || (now - _last_probe_ms >= DISCOVERY_RETRY_INTERVAL_MS))) {
        _last_probe_ms = now;
        StaticJsonDocument<128> req;
        req["cmd"]     = "discover";
        req["station"] = my_station;
        String payload;
        serializeJson(req, payload);

        _udp.beginPacket(IPAddress(255, 255, 255, 255), DISCOVERY_UDP_PORT);
        _udp.write(reinterpret_cast<const uint8_t*>(payload.c_str()), payload.length());
        _udp.endPacket();
        Serial.printf("[Discovery] Sent UDP probe for station='%s'...\n", my_station.c_str());
    }
}

void LanDiscovery::loop(unsigned long now) {
    if (_is_master) {
        _loopMaster(now);
    } else {
        _loopSlave(now);
    }
}

bool LanDiscovery::getMasterEndpoint(String& out_addr) const {
    String manual = get_master_addr();
    if (manual.length() > 0) {
        out_addr = manual;
        return true;
    }
    if (_discovered_ip.length() == 0) {
        out_addr = "";
        return false;
    }
    if (_discovered_port != 80) {
        out_addr = _discovered_ip + ":" + String(_discovered_port);
    } else {
        out_addr = _discovered_ip;
    }
    return true;
}

void LanDiscovery::invalidateMaster() {
    if (get_master_addr().length() > 0) return;
    if (_discovered_ip.length() > 0) {
        Serial.printf("[Discovery] Invalidated stale master %s, will re-probe.\n",
                      _discovered_ip.c_str());
    }
    _discovered_ip = "";
    _last_probe_ms = 0;
}

bool LanDiscovery::consumeMasterChanged() {
    if (!_master_changed) return false;
    _master_changed = false;
    return true;
}
