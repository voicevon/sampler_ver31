#pragma once

#include <Arduino.h>

void nvs_config_init();
void nvs_reset_to_factory_defaults();

// ---- 角色与节点 ----
String get_device_role();          // "master" | "slave"
bool   is_master_role();
String get_cam_id();
String get_master_addr();
String get_api_token();
String get_station_name();

// ---- WiFi ----
String get_sta_ssid();
String get_sta_password();

// ---- 公网 MQTT（仅 master 使用） ----
String get_mqtt_broker();
int    get_mqtt_port();
String get_mqtt_user();
String get_mqtt_pass();

// ---- 相机参数 ----
float  get_warmup_sec();
int    get_brightness_thresh();

// ---- 单调自增 ID（持久化到 NVS，无 NTP 离线时亦不回退） ----
uint32_t nvs_next_photo_id();
uint32_t nvs_next_event_id();
void     nvs_sync_photo_seq(uint32_t min_seq);
void     nvs_sync_event_seq(uint32_t min_seq);

// ---- Setter（返回 true 表示已变更并落盘） ----
bool nvs_set_device_role(const String& val);
bool nvs_set_cam_id(const String& val);
bool nvs_set_master_addr(const String& val);
bool nvs_set_api_token(const String& val);
bool nvs_set_station_name(const String& val);
bool nvs_set_sta_ssid(const String& val);
bool nvs_set_sta_password(const String& val);
bool nvs_set_mqtt_broker(const String& val);
bool nvs_set_mqtt_port(int val);
bool nvs_set_mqtt_user(const String& val);
bool nvs_set_mqtt_pass(const String& val);
bool nvs_set_warmup_sec(float val);
bool nvs_set_brightness_thresh(int val);
