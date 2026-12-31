#pragma once

#include "esp_camera.h"

class CameraHandler {
public:
    CameraHandler() = default;
    bool init();
    camera_fb_t* capture();
    camera_fb_t* captureWithFlash(bool use_flash);
    void release(camera_fb_t* fb);
    int get_yavg();
};

extern CameraHandler camera;
