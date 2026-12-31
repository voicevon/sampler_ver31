#pragma once

// ============================================================
//  Version 3.1 Camera 固件全局配置（单工程双角色：master / slave）
//  目标硬件：AI-Thinker ESP32-CAM
// ============================================================

#define FW_VERSION "3.1.0"

// -------- WiFi 网络出厂默认配置 --------
#define FACTORY_WIFI_SSID       "Juanjifen"
#define FACTORY_WIFI_PASSWORD   "12344321"

// -------- 软 AP 热点配置 --------
#define AP_SSID                 "AP_Camera_V31"
#define AP_PASSWORD             "12344321"

// STA 断线重连指数退避（20s→40s→80s→160s→320s 封顶，保证 AP 广播稳定）
#define WIFI_RECONNECT_BASE_MS           20000UL
#define WIFI_RECONNECT_BACKOFF_MAX_SHIFT 4

// -------- 角色与节点默认配置 --------
#define FACTORY_ROLE            "master"        // "master" 或 "slave"
#define FACTORY_CAM_ID          "cam_main"      // 如 cam_main / cam_2 / cam_3
#define FACTORY_MASTER_ADDR     ""              // 留空表示局域网 UDP 自动发现；填 IP/域名则强制直连（跨路由兜底）
#define FACTORY_API_TOKEN       ""              // 留空表示局域网免密；非空时校验 X-WST-Token
#define FACTORY_STATION_NAME    "home"          // 站点 ID，用于公网 MQTT w/{station}/...

// -------- 公网 MQTT Broker 出厂配置（仅 role=master 使用） --------
#define FACTORY_MQTT_BROKER     "voicevon.vicp.io"
#define FACTORY_MQTT_PORT       1883
#define FACTORY_MQTT_USER       ""
#define FACTORY_MQTT_PASS       ""
#define MQTT_RECONNECT_INTERVAL_MS 5000UL

// -------- 局域网服务端口与并发限制 --------
#define HTTP_SERVER_PORT        80
#define WS_SERVER_PORT          81
#define DISCOVERY_UDP_PORT      18830           // 局域网 UDP 自动发现端口（master 回复/信标，slave/controller/desktop 探针）
#define DISCOVERY_BEACON_INTERVAL_MS 15000UL    // master 定期广播信标间隔
#define DISCOVERY_RETRY_INTERVAL_MS  5000UL     // slave 未发现 master 时的探针重试间隔
#define MAX_WS_CLIENTS          2   // AI-Thinker ESP32-CAM 内存安全并发上限
#define MAX_SLAVE_CAMERAS       6   // 最多注册 6 台从摄像头
#define SLAVE_CAPTURE_TIMEOUT_MS   8000UL
#define SLAVE_CONNECT_TIMEOUT_MS   2000
#define SLAVE_REGISTER_INTERVAL_MS 60000UL
#define SLAVE_OFFLINE_MS           (SLAVE_REGISTER_INTERVAL_MS * 3UL) // 180s 无保活判离线
#define CAPTURE_QUEUE_SIZE         4   // 串行抓拍环形队列深度

// -------- TF 卡低空间兜底阈值与事件限频（仅 role=master） --------
#define TF_LOW_SPACE_MB              50UL
#define TF_LOW_SPACE_PCT             10U
#define TF_FREE_CACHE_MS             30000UL   // 空间查询结果缓存 30s，避免每次写入扫 FAT
#define EVENT_STATUS_MIN_INTERVAL_MS 300000UL  // 相同 controller 状态至少间隔 5 分钟归档一次

// -------- 摄像头图像参数 --------
#define CAMERA_FRAME_SIZE       FRAMESIZE_VGA
#define CAMERA_JPEG_QUALITY     8

// -------- 闪光灯与亮度评估配置 --------
// 注意：AI-Thinker ESP32-CAM 的 GPIO4 复用为 SD_MMC 4-bit DATA1；
// 本固件强制使用 SD_MMC 1-bit 模式，释放 GPIO4 专供闪光灯使用。
#define FLASH_GPIO_NUM                4
#define AMBIENT_BRIGHTNESS_THRESHOLD  80
#define BRIGHTNESS_EVAL_INTERVAL_MS   60000UL

// -------- 板载状态指示灯 --------
#define STATUS_LED_GPIO_NUM     33  // 低电平点亮
#define STATUS_LED_ON           LOW
#define STATUS_LED_OFF          HIGH

// -------- AI-Thinker ESP32-CAM 摄像头引脚定义 --------
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27

#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22
