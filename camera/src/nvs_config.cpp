#include "nvs_config.h"
#include "config.h"
#include <Preferences.h>

static Preferences s_prefs;
static const char NVS_NAMESPACE[] = "v31_cam_cfg";
static constexpr uint32_t NVS_CONFIG_VERSION = 1;

static String   s_role          = FACTORY_ROLE;
static String   s_cam_id        = FACTORY_CAM_ID;
static String   s_master_addr   = FACTORY_MASTER_ADDR;
static String   s_api_token     = FACTORY_API_TOKEN;
static String   s_station_name  = FACTORY_STATION_NAME;
static String   s_sta_ssid      = FACTORY_WIFI_SSID;
static String   s_sta_password  = FACTORY_WIFI_PASSWORD;
static String   s_mqtt_broker   = FACTORY_MQTT_BROKER;
static int      s_mqtt_port     = FACTORY_MQTT_PORT;
static String   s_mqtt_user     = FACTORY_MQTT_USER;
static String   s_mqtt_pass     = FACTORY_MQTT_PASS;
static float    s_warmup_sec    = 0.8f;
static int      s_bright_thresh = AMBIENT_BRIGHTNESS_THRESHOLD;
static uint32_t s_photo_seq     = 0;
static uint32_t s_event_seq     = 0;

void nvs_reset_to_factory_defaults() {
    Serial.println("[NvsConfig] Writing factory defaults to NVS...");
    s_role          = FACTORY_ROLE;
    s_cam_id        = FACTORY_CAM_ID;
    s_master_addr   = FACTORY_MASTER_ADDR;
    s_api_token     = FACTORY_API_TOKEN;
    s_station_name  = FACTORY_STATION_NAME;
    s_sta_ssid      = FACTORY_WIFI_SSID;
    s_sta_password  = FACTORY_WIFI_PASSWORD;
    s_mqtt_broker   = FACTORY_MQTT_BROKER;
    s_mqtt_port     = FACTORY_MQTT_PORT;
    s_mqtt_user     = FACTORY_MQTT_USER;
    s_mqtt_pass     = FACTORY_MQTT_PASS;
    s_warmup_sec    = 0.8f;
    s_bright_thresh = AMBIENT_BRIGHTNESS_THRESHOLD;
    s_photo_seq     = 0;
    s_event_seq     = 0;

    s_prefs.begin(NVS_NAMESPACE, false);
    s_prefs.putString("role",        s_role);
    s_prefs.putString("cam_id",      s_cam_id);
    s_prefs.putString("master_addr", s_master_addr);
    s_prefs.putString("api_token",   s_api_token);
    s_prefs.putString("sta_name",    s_station_name);
    s_prefs.putString("sta_ssid",    s_sta_ssid);
    s_prefs.putString("sta_pass",    s_sta_password);
    s_prefs.putString("mqtt_broker", s_mqtt_broker);
    s_prefs.putInt("mqtt_port",      s_mqtt_port);
    s_prefs.putString("mqtt_user",   s_mqtt_user);
    s_prefs.putString("mqtt_pass",   s_mqtt_pass);
    s_prefs.putFloat("warmup_sec",   s_warmup_sec);
    s_prefs.putInt("bright_thresh",  s_bright_thresh);
    s_prefs.putUInt("photo_seq",     s_photo_seq);
    s_prefs.putUInt("event_seq",     s_event_seq);
    s_prefs.putUInt("cfg_ver",       NVS_CONFIG_VERSION);
    s_prefs.end();
}

void nvs_config_init() {
    s_prefs.begin(NVS_NAMESPACE, false);
    if (!s_prefs.isKey("cfg_ver")) {
        s_prefs.end();
        nvs_reset_to_factory_defaults();
    } else {
        uint32_t ver    = s_prefs.getUInt("cfg_ver", 0);
        s_role          = s_prefs.getString("role",        FACTORY_ROLE);
        s_cam_id        = s_prefs.getString("cam_id",      FACTORY_CAM_ID);
        s_master_addr   = s_prefs.getString("master_addr", FACTORY_MASTER_ADDR);
        s_api_token     = s_prefs.getString("api_token",   FACTORY_API_TOKEN);
        s_station_name  = s_prefs.getString("sta_name",    FACTORY_STATION_NAME);
        s_sta_ssid      = s_prefs.getString("sta_ssid",    FACTORY_WIFI_SSID);
        s_sta_password  = s_prefs.getString("sta_pass",    FACTORY_WIFI_PASSWORD);
        s_mqtt_broker   = s_prefs.getString("mqtt_broker", FACTORY_MQTT_BROKER);
        s_mqtt_port     = s_prefs.getInt("mqtt_port",      FACTORY_MQTT_PORT);
        s_mqtt_user     = s_prefs.getString("mqtt_user",   FACTORY_MQTT_USER);
        s_mqtt_pass     = s_prefs.getString("mqtt_pass",   FACTORY_MQTT_PASS);
        s_warmup_sec    = s_prefs.getFloat("warmup_sec",   0.8f);
        s_bright_thresh = s_prefs.getInt("bright_thresh",  AMBIENT_BRIGHTNESS_THRESHOLD);
        s_photo_seq     = s_prefs.getUInt("photo_seq",     0);
        s_event_seq     = s_prefs.getUInt("event_seq",     0);

        if (ver < NVS_CONFIG_VERSION) {
            // 增量迁移：保留已有 WiFi/角色/序号配置，仅补齐缺失的新增字段并推进版本号
            s_prefs.putUInt("cfg_ver", NVS_CONFIG_VERSION);
            Serial.printf("[NvsConfig] Migrated config v%u -> v%u (existing config & seq preserved).\n",
                          ver, NVS_CONFIG_VERSION);
        } else if (ver > NVS_CONFIG_VERSION) {
            Serial.printf("[NvsConfig] WARN: Stored cfg_ver=%u > fw=%u, read-compatible mode.\n",
                          ver, NVS_CONFIG_VERSION);
        }
        s_prefs.end();
    }

    Serial.printf("[NvsConfig] role=%s, cam_id=%s, station=%s, master=%s, broker=%s:%d\n",
                  s_role.c_str(), s_cam_id.c_str(), s_station_name.c_str(),
                  s_master_addr.c_str(), s_mqtt_broker.c_str(), s_mqtt_port);
}

String get_device_role()        { return s_role; }
bool   is_master_role()         { return s_role.equalsIgnoreCase("master"); }
String get_cam_id()             { return s_cam_id; }
String get_master_addr()        { return s_master_addr; }
String get_api_token()          { return s_api_token; }
String get_station_name()       { return s_station_name; }
String get_sta_ssid()           { return s_sta_ssid; }
String get_sta_password()       { return s_sta_password; }
String get_mqtt_broker()        { return s_mqtt_broker; }
int    get_mqtt_port()          { return s_mqtt_port; }
String get_mqtt_user()          { return s_mqtt_user; }
String get_mqtt_pass()          { return s_mqtt_pass; }
float  get_warmup_sec()         { return s_warmup_sec; }
int    get_brightness_thresh()  { return s_bright_thresh; }

uint32_t nvs_next_photo_id() {
    s_photo_seq++;
    s_prefs.begin(NVS_NAMESPACE, false);
    s_prefs.putUInt("photo_seq", s_photo_seq);
    s_prefs.end();
    return s_photo_seq;
}

uint32_t nvs_next_event_id() {
    s_event_seq++;
    s_prefs.begin(NVS_NAMESPACE, false);
    s_prefs.putUInt("event_seq", s_event_seq);
    s_prefs.end();
    return s_event_seq;
}

void nvs_sync_photo_seq(uint32_t min_seq) {
    if (min_seq <= s_photo_seq) return;
    s_photo_seq = min_seq;
    s_prefs.begin(NVS_NAMESPACE, false);
    s_prefs.putUInt("photo_seq", s_photo_seq);
    s_prefs.end();
    Serial.printf("[NvsConfig] Synced photo_seq forward to %u from TF index.\n", s_photo_seq);
}

void nvs_sync_event_seq(uint32_t min_seq) {
    if (min_seq <= s_event_seq) return;
    s_event_seq = min_seq;
    s_prefs.begin(NVS_NAMESPACE, false);
    s_prefs.putUInt("event_seq", s_event_seq);
    s_prefs.end();
    Serial.printf("[NvsConfig] Synced event_seq forward to %u from TF log.\n", s_event_seq);
}

static bool put_str_if_changed(const char* key, String& cache, const String& val, bool allow_empty) {
    if ((!allow_empty && val.length() == 0) || val == cache) return false;
    cache = val;
    s_prefs.begin(NVS_NAMESPACE, false);
    s_prefs.putString(key, val);
    s_prefs.end();
    return true;
}

bool nvs_set_device_role(const String& val) {
    String norm = val;
    norm.toLowerCase();
    if (norm != "master" && norm != "slave") return false;
    return put_str_if_changed("role", s_role, norm, false);
}

bool nvs_set_cam_id(const String& val)       { return put_str_if_changed("cam_id", s_cam_id, val, false); }
bool nvs_set_master_addr(const String& val)  { return put_str_if_changed("master_addr", s_master_addr, val, false); }
bool nvs_set_api_token(const String& val)    { return put_str_if_changed("api_token", s_api_token, val, true); }
bool nvs_set_station_name(const String& val) { return put_str_if_changed("sta_name", s_station_name, val, false); }
bool nvs_set_sta_ssid(const String& val)     { return put_str_if_changed("sta_ssid", s_sta_ssid, val, false); }
bool nvs_set_sta_password(const String& val) { return put_str_if_changed("sta_pass", s_sta_password, val, true); }
bool nvs_set_mqtt_broker(const String& val)  { return put_str_if_changed("mqtt_broker", s_mqtt_broker, val, false); }
bool nvs_set_mqtt_user(const String& val)    { return put_str_if_changed("mqtt_user", s_mqtt_user, val, true); }
bool nvs_set_mqtt_pass(const String& val)    { return put_str_if_changed("mqtt_pass", s_mqtt_pass, val, true); }

bool nvs_set_mqtt_port(int val) {
    if (val <= 0 || val > 65535 || val == s_mqtt_port) return false;
    s_mqtt_port = val;
    s_prefs.begin(NVS_NAMESPACE, false);
    s_prefs.putInt("mqtt_port", val);
    s_prefs.end();
    return true;
}

bool nvs_set_warmup_sec(float val) {
    if (val < 0.1f || val > 10.0f || val == s_warmup_sec) return false;
    s_warmup_sec = val;
    s_prefs.begin(NVS_NAMESPACE, false);
    s_prefs.putFloat("warmup_sec", val);
    s_prefs.end();
    return true;
}

bool nvs_set_brightness_thresh(int val) {
    if (val < 0 || val > 255 || val == s_bright_thresh) return false;
    s_bright_thresh = val;
    s_prefs.begin(NVS_NAMESPACE, false);
    s_prefs.putInt("bright_thresh", val);
    s_prefs.end();
    return true;
}
