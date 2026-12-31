#include "camera_handler.h"
#include "config.h"
#include "nvs_config.h"
#include <Arduino.h>

CameraHandler camera;

bool CameraHandler::init() {
    camera_config_t config = {};
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer   = LEDC_TIMER_0;
    config.pin_d0       = Y2_GPIO_NUM;
    config.pin_d1       = Y3_GPIO_NUM;
    config.pin_d2       = Y4_GPIO_NUM;
    config.pin_d3       = Y5_GPIO_NUM;
    config.pin_d4       = Y6_GPIO_NUM;
    config.pin_d5       = Y7_GPIO_NUM;
    config.pin_d6       = Y8_GPIO_NUM;
    config.pin_d7       = Y9_GPIO_NUM;
    config.pin_xclk     = XCLK_GPIO_NUM;
    config.pin_pclk     = PCLK_GPIO_NUM;
    config.pin_vsync    = VSYNC_GPIO_NUM;
    config.pin_href     = HREF_GPIO_NUM;
    config.pin_sccb_sda = SIOD_GPIO_NUM;
    config.pin_sccb_scl = SIOC_GPIO_NUM;
    config.pin_pwdn     = PWDN_GPIO_NUM;
    config.pin_reset    = RESET_GPIO_NUM;
    config.xclk_freq_hz = 10000000;
    config.pixel_format = PIXFORMAT_JPEG;
    config.grab_mode    = CAMERA_GRAB_LATEST;
    config.jpeg_quality = CAMERA_JPEG_QUALITY;

    if (psramFound()) {
        config.frame_size  = CAMERA_FRAME_SIZE;
        config.fb_count    = 2;
        config.fb_location = CAMERA_FB_IN_PSRAM;
    } else {
        Serial.println("[Camera] WARN: PSRAM not found, falling back to DRAM.");
        config.frame_size  = FRAMESIZE_VGA;
        config.fb_count    = 1;
        config.fb_location = CAMERA_FB_IN_DRAM;
    }

    esp_err_t err = esp_camera_init(&config);
    if (err != ESP_OK) {
        Serial.printf("[Camera] Init failed, err=0x%x\n", err);
        return false;
    }

    sensor_t* s = esp_camera_sensor_get();
    if (s) {
        s->set_brightness(s, 0);
        s->set_contrast(s, 2);
        s->set_saturation(s, 1);
        s->set_sharpness(s, 2);
        s->set_whitebal(s, 1);
        s->set_awb_gain(s, 1);
        s->set_wb_mode(s, 0);
        s->set_exposure_ctrl(s, 1);
        s->set_aec2(s, 1);
        s->set_ae_level(s, 0);
        s->set_aec_value(s, 300);
        s->set_gain_ctrl(s, 1);
        s->set_agc_gain(s, 0);
        s->set_gainceiling(s, (gainceiling_t)4);
        s->set_bpc(s, 1);
        s->set_wpc(s, 1);
        s->set_raw_gma(s, 1);
        s->set_lenc(s, 1);
        s->set_dcw(s, 1);
        s->set_hmirror(s, 0);
        s->set_vflip(s, 0);
    }

    Serial.printf("[Camera] Init OK (Heap=%u, PSRAM=%u)\n",
                  ESP.getFreeHeap(), ESP.getFreePsram());
    return true;
}

camera_fb_t* CameraHandler::capture() {
    camera_fb_t* fb = esp_camera_fb_get();
    if (fb) {
        esp_camera_fb_return(fb);
    } else {
        delay(100);
    }

    fb = esp_camera_fb_get();
    if (!fb) {
        Serial.println("[Camera] Capture failed (nullptr).");
        return nullptr;
    }
    Serial.printf("[Camera] Captured %.1f KB (%ux%u)\n",
                  fb->len / 1024.0f, fb->width, fb->height);
    return fb;
}

camera_fb_t* CameraHandler::captureWithFlash(bool use_flash) {
    if (use_flash) {
        digitalWrite(FLASH_GPIO_NUM, HIGH);
        delay((int)(get_warmup_sec() * 1000.0f));
    } else {
        digitalWrite(FLASH_GPIO_NUM, LOW);
    }

    camera_fb_t* fb = capture();

    if (use_flash) {
        digitalWrite(FLASH_GPIO_NUM, LOW);
    }
    return fb;
}

void CameraHandler::release(camera_fb_t* fb) {
    if (fb) esp_camera_fb_return(fb);
}

int CameraHandler::get_yavg() {
    sensor_t* s = esp_camera_sensor_get();
    if (!s) return -1;
    return s->get_reg(s, 0x12F, 0xFF);
}
