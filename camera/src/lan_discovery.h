#pragma once

#include <Arduino.h>
#include <WiFiUdp.h>

class LanDiscovery {
public:
    LanDiscovery() = default;

    void init(bool is_master);
    void loop(unsigned long now);

    // Slave 侧使用：优先返回 NVS 手工配置的 master_addr；留空时返回 UDP 自动发现的地址
    bool getMasterEndpoint(String& out_addr) const;
    // Slave 注册失败时调用，清空已发现的旧 IP 并触发立即重探
    void invalidateMaster();
    // 发现新 master 或 master IP 变更时返回 true（一次性消费）
    bool consumeMasterChanged();

private:
    bool          _is_master      = false;
    bool          _udp_started    = false;
    WiFiUDP       _udp;
    IPAddress     _last_ip        = IPAddress(0, 0, 0, 0);
    unsigned long _last_beacon_ms = 0;

    // Slave 侧状态
    String        _discovered_ip;
    uint16_t      _discovered_port = 80;
    unsigned long _last_probe_ms   = 0;
    bool          _master_changed  = false;

    void _stopUdp();
    String _buildMasterBeaconJson() const;
    void _loopMaster(unsigned long now);
    void _loopSlave(unsigned long now);
};

extern LanDiscovery lanDiscovery;
