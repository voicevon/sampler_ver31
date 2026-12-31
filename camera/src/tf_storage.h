#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>

struct PhotoMeta {
    uint32_t photo_id;
    String   cam_id;
    String   filename;
    String   path;
    size_t   size;
    int64_t  ts;
    bool     ts_valid;
    uint32_t uptime_s;
    String   source;
    int      channel;

    void toJson(String& out_json) const;
};

class TfStorage {
public:
    TfStorage() = default;

    // 强制 SD_MMC 1-bit 模式挂载（释放 GPIO4 给闪光灯）
    bool init();
    bool isMounted() const { return _mounted; }
    bool isLowSpaceWarn() const { return _tf_warn; }
    uint32_t getFreeMB() const;
    uint32_t getTotalMB() const;
    uint32_t getPendingPhotoCount() const { return _pending_photos; }
    uint32_t getMaxPhotoId() const { return _max_photo_id; }
    uint32_t getMaxEventId() const { return _max_event_id; }
    void invalidateSpaceCache() const { _space_cache_valid = false; }

    // ---- ① 实时类（/realtime/）：单快照覆盖，发完公网即删 ----
    bool saveRealtimeStatus(const String& json);
    bool hasRealtimeStatus() const;
    String readRealtimeStatus();
    void clearRealtimeStatus();

    bool saveRealtimePhoto(const String& cam_id, const uint8_t* data, size_t len);
    void clearRealtimePhoto(const String& cam_id);
    std::vector<String> listRealtimePhotoCamIds();
    bool readRealtimePhoto(const String& cam_id, uint8_t** out_buf, size_t* out_len);

    // ---- ② 归档类（/archive/）：未取走全保留，desktop ack 后即删 ----
    bool saveArchivePhoto(const String& cam_id, const uint8_t* data, size_t len,
                          const String& source, int channel, PhotoMeta& out_meta);
    bool listArchivePhotosJson(uint32_t since_id, int limit, String& out_json);
    int  ackArchivePhotos(uint32_t last_photo_id);
    String resolveArchivePhotoPath(const String& cam_id, const String& filename) const;

    bool appendArchiveEvent(const String& type, const String& payload_json, uint32_t& out_event_id);
    bool listArchiveEventsJson(uint32_t since_id, int limit, String& out_json);
    int  ackArchiveEvents(uint32_t last_event_id);

    // 空间兜底：剩余 < 10% 或 < 50MB 时 FIFO 删除最旧 archive 文件并置位 tf_warn
    void enforceSpaceQuota();

private:
    bool     _mounted = false;
    bool     _tf_warn = false;
    uint32_t _pending_photos = 0;
    uint32_t _max_photo_id   = 0;
    uint32_t _max_event_id   = 0;

    mutable uint32_t      _cached_total_mb   = 0;
    mutable uint32_t      _cached_free_mb    = 0;
    mutable unsigned long _space_cache_ms    = 0;
    mutable bool          _space_cache_valid = false;

    void _ensureDirs();
    void _refreshSpaceCacheIfNeeded(bool force) const;
    void _recoverAtomicFile(const char* target, const char* tmp, const char* bak);
    bool _atomicCommit(const char* target, const char* tmp, const char* bak);
    void _scanIndicesOnBoot();
    int  _evictOldestArchivePhotos(int max_count);
    bool _truncateOldestEvents();
    static bool _isTimeValid(int64_t& out_ts);
};

extern TfStorage tfStorage;
