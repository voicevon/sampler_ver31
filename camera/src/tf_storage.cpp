#include "tf_storage.h"
#include "config.h"
#include "nvs_config.h"
#include <SD_MMC.h>
#include <time.h>

TfStorage tfStorage;

static const char* DIR_REALTIME       = "/realtime";
static const char* DIR_ARCHIVE        = "/archive";
static const char* DIR_ARCHIVE_PHOTOS = "/archive/photos";
static const char* DIR_ARCHIVE_EVENTS = "/archive/events";
static const char* FILE_RT_STATUS     = "/realtime/status.json";
static const char* FILE_PHOTO_INDEX   = "/archive/photos_index.jsonl";
static const char* FILE_PHOTO_TMP     = "/archive/photos_index.tmp";
static const char* FILE_PHOTO_BAK     = "/archive/photos_index.bak";
static const char* FILE_EVENT_LOG     = "/archive/events/events.jsonl";
static const char* FILE_EVENT_TMP     = "/archive/events/events.tmp";
static const char* FILE_EVENT_BAK     = "/archive/events/events.bak";

void PhotoMeta::toJson(String& out_json) const {
    StaticJsonDocument<768> doc;
    doc["photo_id"] = photo_id;
    doc["cam_id"]   = cam_id;
    doc["filename"] = filename;
    doc["url"]      = "/api/v1/photos?cam_id=" + cam_id + "&file=" + filename;
    doc["size"]     = size;
    doc["ts"]       = ts;
    doc["ts_valid"] = ts_valid;
    doc["uptime_s"] = uptime_s;
    doc["source"]   = source;
    doc["channel"]  = channel;
    out_json = "";
    serializeJson(doc, out_json);
}

bool TfStorage::_isTimeValid(int64_t& out_ts) {
    time_t now = time(nullptr);
    if (now > 1700000000L) {
        out_ts = static_cast<int64_t>(now);
        return true;
    }
    out_ts = 0;
    return false;
}

void TfStorage::_recoverAtomicFile(const char* target, const char* tmp, const char* bak) {
    if (!_mounted) return;
    if (!SD_MMC.exists(target) && SD_MMC.exists(bak)) {
        if (SD_MMC.rename(bak, target)) {
            Serial.printf("[TF] Recovered %s from backup.\n", target);
        }
    }
    if (SD_MMC.exists(tmp)) {
        SD_MMC.remove(tmp);
    }
    if (SD_MMC.exists(target) && SD_MMC.exists(bak)) {
        SD_MMC.remove(bak);
    }
}

bool TfStorage::_atomicCommit(const char* target, const char* tmp, const char* bak) {
    if (!_mounted || !SD_MMC.exists(tmp)) return false;
    if (SD_MMC.exists(bak)) {
        SD_MMC.remove(bak);
    }
    bool had_target = SD_MMC.exists(target);
    if (had_target && !SD_MMC.rename(target, bak)) {
        Serial.printf("[TF] Atomic backup failed: %s -> %s\n", target, bak);
        SD_MMC.remove(tmp);
        return false;
    }
    if (!SD_MMC.rename(tmp, target)) {
        Serial.printf("[TF] Atomic commit failed: %s -> %s\n", tmp, target);
        if (had_target && SD_MMC.exists(bak)) {
            SD_MMC.rename(bak, target);
        }
        return false;
    }
    if (had_target && SD_MMC.exists(bak)) {
        SD_MMC.remove(bak);
    }
    return true;
}

bool TfStorage::init() {
    // 强制 1-bit 模式：mode1bit = true，避免 GPIO4 闪光灯随 TF 卡读写闪烁
    if (!SD_MMC.begin("/sdcard", true)) {
        Serial.println("[TF] SD_MMC 1-bit mount FAILED! Running without TF storage.");
        _mounted = false;
        return false;
    }
    uint8_t cardType = SD_MMC.cardType();
    if (cardType == CARD_NONE) {
        Serial.println("[TF] No SD card detected.");
        _mounted = false;
        return false;
    }

    _mounted = true;
    _ensureDirs();
    _recoverAtomicFile(FILE_PHOTO_INDEX, FILE_PHOTO_TMP, FILE_PHOTO_BAK);
    _recoverAtomicFile(FILE_EVENT_LOG, FILE_EVENT_TMP, FILE_EVENT_BAK);
    _scanIndicesOnBoot();
    _refreshSpaceCacheIfNeeded(true);
    enforceSpaceQuota();

    Serial.printf("[TF] Mounted (1-bit mode). Total=%u MB, Free=%u MB, PendingPhotos=%u, MaxPID=%u, MaxEID=%u\n",
                  getTotalMB(), getFreeMB(), _pending_photos, _max_photo_id, _max_event_id);
    return true;
}

void TfStorage::_ensureDirs() {
    if (!_mounted) return;
    if (!SD_MMC.exists(DIR_REALTIME))       SD_MMC.mkdir(DIR_REALTIME);
    if (!SD_MMC.exists(DIR_ARCHIVE))        SD_MMC.mkdir(DIR_ARCHIVE);
    if (!SD_MMC.exists(DIR_ARCHIVE_PHOTOS)) SD_MMC.mkdir(DIR_ARCHIVE_PHOTOS);
    if (!SD_MMC.exists(DIR_ARCHIVE_EVENTS)) SD_MMC.mkdir(DIR_ARCHIVE_EVENTS);
}

void TfStorage::_refreshSpaceCacheIfNeeded(bool force) const {
    if (!_mounted) return;
    unsigned long now = millis();
    if (!force && _space_cache_valid && (now - _space_cache_ms < TF_FREE_CACHE_MS)) {
        return;
    }
    uint64_t total = SD_MMC.totalBytes();
    uint64_t used  = SD_MMC.usedBytes();
    _cached_total_mb   = static_cast<uint32_t>(total / (1024ULL * 1024ULL));
    _cached_free_mb    = (used >= total) ? 0U : static_cast<uint32_t>((total - used) / (1024ULL * 1024ULL));
    _space_cache_ms    = now;
    _space_cache_valid = true;
}

uint32_t TfStorage::getTotalMB() const {
    if (!_mounted) return 0;
    _refreshSpaceCacheIfNeeded(false);
    return _cached_total_mb;
}

uint32_t TfStorage::getFreeMB() const {
    if (!_mounted) return 0;
    _refreshSpaceCacheIfNeeded(false);
    return _cached_free_mb;
}

// ============================================================
//  ① 实时类（/realtime/）：单快照覆盖，发完即删
// ============================================================
bool TfStorage::saveRealtimeStatus(const String& json) {
    if (!_mounted) return false;
    File f = SD_MMC.open(FILE_RT_STATUS, FILE_WRITE);
    if (!f) return false;
    f.print(json);
    f.close();
    return true;
}

bool TfStorage::hasRealtimeStatus() const {
    return _mounted && SD_MMC.exists(FILE_RT_STATUS);
}

String TfStorage::readRealtimeStatus() {
    if (!hasRealtimeStatus()) return "";
    File f = SD_MMC.open(FILE_RT_STATUS, FILE_READ);
    if (!f) return "";
    String out = f.readString();
    f.close();
    return out;
}

void TfStorage::clearRealtimeStatus() {
    if (_mounted && SD_MMC.exists(FILE_RT_STATUS)) {
        SD_MMC.remove(FILE_RT_STATUS);
    }
}

static String rt_photo_path(const String& cam_id) {
    return String(DIR_REALTIME) + "/photo_" + cam_id + ".jpg";
}

bool TfStorage::saveRealtimePhoto(const String& cam_id, const uint8_t* data, size_t len) {
    if (!_mounted || !data || len == 0) return false;
    String path = rt_photo_path(cam_id);
    File f = SD_MMC.open(path.c_str(), FILE_WRITE);
    if (!f) return false;
    size_t written = f.write(data, len);
    f.close();
    return written == len;
}

void TfStorage::clearRealtimePhoto(const String& cam_id) {
    if (!_mounted) return;
    String path = rt_photo_path(cam_id);
    if (SD_MMC.exists(path.c_str())) {
        SD_MMC.remove(path.c_str());
    }
}

std::vector<String> TfStorage::listRealtimePhotoCamIds() {
    std::vector<String> ids;
    if (!_mounted) return ids;
    File dir = SD_MMC.open(DIR_REALTIME);
    if (!dir || !dir.isDirectory()) return ids;
    File entry = dir.openNextFile();
    while (entry) {
        if (!entry.isDirectory()) {
            String name = String(entry.name());
            int slash = name.lastIndexOf('/');
            if (slash >= 0) name = name.substring(slash + 1);
            if (name.startsWith("photo_") && name.endsWith(".jpg")) {
                ids.push_back(name.substring(6, name.length() - 4));
            }
        }
        entry.close();
        entry = dir.openNextFile();
    }
    dir.close();
    return ids;
}

bool TfStorage::readRealtimePhoto(const String& cam_id, uint8_t** out_buf, size_t* out_len) {
    if (!_mounted || !out_buf || !out_len) return false;
    String path = rt_photo_path(cam_id);
    File f = SD_MMC.open(path.c_str(), FILE_READ);
    if (!f) return false;
    size_t sz = f.size();
    if (sz == 0) {
        f.close();
        return false;
    }
    uint8_t* buf = static_cast<uint8_t*>(psramFound() ? ps_malloc(sz) : malloc(sz));
    if (!buf) {
        f.close();
        return false;
    }
    size_t rd = f.read(buf, sz);
    f.close();
    if (rd != sz) {
        free(buf);
        return false;
    }
    *out_buf = buf;
    *out_len = sz;
    return true;
}

// ============================================================
//  ② 归档类（/archive/）：未取走全保留，desktop ack 后即删
// ============================================================
bool TfStorage::saveArchivePhoto(const String& cam_id, const uint8_t* data, size_t len,
                                 const String& source, int channel, PhotoMeta& out_meta) {
    if (!_mounted || !data || len == 0) return false;
    enforceSpaceQuota();

    String cam_dir = String(DIR_ARCHIVE_PHOTOS) + "/" + cam_id;
    if (!SD_MMC.exists(cam_dir.c_str())) {
        SD_MMC.mkdir(cam_dir.c_str());
    }

    uint32_t pid = nvs_next_photo_id();
    uint32_t up  = millis() / 1000UL;
    int64_t  ts  = 0;
    bool ts_ok   = _isTimeValid(ts);

    char fname[64];
    if (ts_ok) {
        snprintf(fname, sizeof(fname), "%06u_%lld.jpg", pid, static_cast<long long>(ts));
    } else {
        snprintf(fname, sizeof(fname), "%06u_up%u.jpg", pid, up);
    }

    String full_path = cam_dir + "/" + fname;
    File f = SD_MMC.open(full_path.c_str(), FILE_WRITE);
    if (!f) {
        Serial.printf("[TF] Failed to open archive photo: %s\n", full_path.c_str());
        return false;
    }
    size_t written = f.write(data, len);
    f.close();
    if (written != len) {
        SD_MMC.remove(full_path.c_str());
        return false;
    }

    out_meta.photo_id = pid;
    out_meta.cam_id   = cam_id;
    out_meta.filename = String(fname);
    out_meta.path     = full_path;
    out_meta.size     = len;
    out_meta.ts       = ts;
    out_meta.ts_valid = ts_ok;
    out_meta.uptime_s = up;
    out_meta.source   = source;
    out_meta.channel  = channel;

    // 追加到照片索引 JSONL，供 /api/v1/sync/photos 快速游标查询
    String meta_line;
    out_meta.toJson(meta_line);

    File idx = SD_MMC.open(FILE_PHOTO_INDEX, FILE_APPEND);
    if (idx) {
        idx.println(meta_line);
        idx.close();
    }
    _pending_photos++;
    if (pid > _max_photo_id) _max_photo_id = pid;
    return true;
}

String TfStorage::resolveArchivePhotoPath(const String& cam_id, const String& filename) const {
    // 防止路径穿越攻击
    if (cam_id.indexOf("..") >= 0 || cam_id.indexOf('/') >= 0 ||
        filename.indexOf("..") >= 0 || filename.indexOf('/') >= 0) {
        return "";
    }
    return String(DIR_ARCHIVE_PHOTOS) + "/" + cam_id + "/" + filename;
}

bool TfStorage::listArchivePhotosJson(uint32_t since_id, int limit, String& out_json) {
    out_json = "{\"photos\":[";
    if (!_mounted || !SD_MMC.exists(FILE_PHOTO_INDEX)) {
        out_json += "]}";
        return true;
    }
    if (limit <= 0) limit = 50;
    if (limit > 100) limit = 100;

    File idx = SD_MMC.open(FILE_PHOTO_INDEX, FILE_READ);
    if (!idx) {
        out_json += "]}";
        return false;
    }

    int count = 0;
    while (idx.available() && count < limit) {
        String line = idx.readStringUntil('\n');
        line.trim();
        if (line.length() == 0) continue;

        StaticJsonDocument<768> doc;
        if (deserializeJson(doc, line) != DeserializationError::Ok) continue;
        uint32_t pid = doc["photo_id"] | 0U;
        if (pid <= since_id) continue;

        if (count > 0) out_json += ",";
        out_json += line;
        count++;
    }
    idx.close();
    out_json += "]}";
    return true;
}

int TfStorage::ackArchivePhotos(uint32_t last_photo_id) {
    if (!_mounted || !SD_MMC.exists(FILE_PHOTO_INDEX)) return 0;

    File in  = SD_MMC.open(FILE_PHOTO_INDEX, FILE_READ);
    File out = SD_MMC.open(FILE_PHOTO_TMP, FILE_WRITE);
    if (!in || !out) {
        if (in) in.close();
        if (out) out.close();
        return 0;
    }

    std::vector<String> to_delete;
    uint32_t remaining = 0;
    while (in.available()) {
        String line = in.readStringUntil('\n');
        line.trim();
        if (line.length() == 0) continue;

        StaticJsonDocument<768> doc;
        if (deserializeJson(doc, line) != DeserializationError::Ok) continue;
        uint32_t pid = doc["photo_id"] | 0U;
        if (pid <= last_photo_id) {
            String cid   = doc["cam_id"] | "";
            String fname = doc["filename"] | "";
            String path  = resolveArchivePhotoPath(cid, fname);
            if (path.length() > 0) to_delete.push_back(path);
        } else {
            out.println(line);
            remaining++;
        }
    }
    in.close();
    out.flush();
    out.close();

    if (!_atomicCommit(FILE_PHOTO_INDEX, FILE_PHOTO_TMP, FILE_PHOTO_BAK)) {
        return 0;
    }

    // 索引原子提交后再删除照片文件
    for (const auto& path : to_delete) {
        if (SD_MMC.exists(path.c_str())) {
            SD_MMC.remove(path.c_str());
        }
    }

    _pending_photos = remaining;
    if (!to_delete.empty()) invalidateSpaceCache();
    Serial.printf("[TF] Acked & deleted %u archived photos (remaining=%u).\n",
                  static_cast<unsigned>(to_delete.size()), remaining);
    return static_cast<int>(to_delete.size());
}

bool TfStorage::appendArchiveEvent(const String& type, const String& payload_json, uint32_t& out_event_id) {
    if (!_mounted) return false;
    enforceSpaceQuota();

    uint32_t eid = nvs_next_event_id();
    int64_t  ts  = 0;
    bool ts_ok   = _isTimeValid(ts);
    uint32_t up  = millis() / 1000UL;

    File f = SD_MMC.open(FILE_EVENT_LOG, FILE_APPEND);
    if (!f) return false;

    String line = "{\"event_id\":" + String(eid) +
                  ",\"type\":\"" + type +
                  "\",\"ts\":" + String(static_cast<long long>(ts)) +
                  ",\"ts_valid\":" + String(ts_ok ? "true" : "false") +
                  ",\"uptime_s\":" + String(up) +
                  ",\"data\":" + (payload_json.length() > 0 ? payload_json : "{}") + "}";
    f.println(line);
    f.close();

    out_event_id = eid;
    if (eid > _max_event_id) _max_event_id = eid;
    return true;
}

bool TfStorage::listArchiveEventsJson(uint32_t since_id, int limit, String& out_json) {
    out_json = "{\"events\":[";
    if (!_mounted || !SD_MMC.exists(FILE_EVENT_LOG)) {
        out_json += "]}";
        return true;
    }
    if (limit <= 0) limit = 50;
    if (limit > 100) limit = 100;

    File f = SD_MMC.open(FILE_EVENT_LOG, FILE_READ);
    if (!f) {
        out_json += "]}";
        return false;
    }

    int count = 0;
    while (f.available() && count < limit) {
        String line = f.readStringUntil('\n');
        line.trim();
        if (line.length() == 0) continue;

        // 轻量解析 event_id，避免大 payload 触发 JsonDocument 溢出
        int key_pos = line.indexOf("\"event_id\":");
        if (key_pos < 0) continue;
        uint32_t eid = static_cast<uint32_t>(line.substring(key_pos + 11).toInt());
        if (eid <= since_id) continue;

        if (count > 0) out_json += ",";
        out_json += line;
        count++;
    }
    f.close();
    out_json += "]}";
    return true;
}

int TfStorage::ackArchiveEvents(uint32_t last_event_id) {
    if (!_mounted || !SD_MMC.exists(FILE_EVENT_LOG)) return 0;

    File in  = SD_MMC.open(FILE_EVENT_LOG, FILE_READ);
    File out = SD_MMC.open(FILE_EVENT_TMP, FILE_WRITE);
    if (!in || !out) {
        if (in) in.close();
        if (out) out.close();
        return 0;
    }

    int deleted = 0;
    while (in.available()) {
        String line = in.readStringUntil('\n');
        line.trim();
        if (line.length() == 0) continue;
        int key_pos = line.indexOf("\"event_id\":");
        uint32_t eid = (key_pos >= 0) ? static_cast<uint32_t>(line.substring(key_pos + 11).toInt()) : 0;
        if (eid <= last_event_id) {
            deleted++;
        } else {
            out.println(line);
        }
    }
    in.close();
    out.flush();
    out.close();

    if (!_atomicCommit(FILE_EVENT_LOG, FILE_EVENT_TMP, FILE_EVENT_BAK)) {
        return 0;
    }
    if (deleted > 0) invalidateSpaceCache();
    return deleted;
}

void TfStorage::_scanIndicesOnBoot() {
    _pending_photos = 0;
    _max_photo_id   = 0;
    _max_event_id   = 0;
    if (!_mounted) return;

    if (SD_MMC.exists(FILE_PHOTO_INDEX)) {
        File idx = SD_MMC.open(FILE_PHOTO_INDEX, FILE_READ);
        if (idx) {
            while (idx.available()) {
                String line = idx.readStringUntil('\n');
                line.trim();
                if (line.length() == 0) continue;
                _pending_photos++;
                int pos = line.indexOf("\"photo_id\":");
                if (pos >= 0) {
                    uint32_t pid = static_cast<uint32_t>(line.substring(pos + 11).toInt());
                    if (pid > _max_photo_id) _max_photo_id = pid;
                }
            }
            idx.close();
        }
    }

    if (SD_MMC.exists(FILE_EVENT_LOG)) {
        File f = SD_MMC.open(FILE_EVENT_LOG, FILE_READ);
        if (f) {
            while (f.available()) {
                String line = f.readStringUntil('\n');
                line.trim();
                if (line.length() == 0) continue;
                int pos = line.indexOf("\"event_id\":");
                if (pos >= 0) {
                    uint32_t eid = static_cast<uint32_t>(line.substring(pos + 11).toInt());
                    if (eid > _max_event_id) _max_event_id = eid;
                }
            }
            f.close();
        }
    }
}

int TfStorage::_evictOldestArchivePhotos(int max_count) {
    if (!_mounted || max_count <= 0 || !SD_MMC.exists(FILE_PHOTO_INDEX)) return 0;

    File in  = SD_MMC.open(FILE_PHOTO_INDEX, FILE_READ);
    File out = SD_MMC.open(FILE_PHOTO_TMP, FILE_WRITE);
    if (!in || !out) {
        if (in) in.close();
        if (out) out.close();
        return 0;
    }

    std::vector<String> to_delete;
    int evicted = 0;
    uint32_t remaining = 0;
    while (in.available()) {
        String line = in.readStringUntil('\n');
        line.trim();
        if (line.length() == 0) continue;

        if (evicted < max_count) {
            StaticJsonDocument<768> doc;
            if (deserializeJson(doc, line) == DeserializationError::Ok) {
                String cid   = doc["cam_id"] | "";
                String fname = doc["filename"] | "";
                String path  = resolveArchivePhotoPath(cid, fname);
                if (path.length() > 0) to_delete.push_back(path);
            }
            evicted++;
        } else {
            out.println(line);
            remaining++;
        }
    }
    in.close();
    out.flush();
    out.close();

    if (evicted == 0) {
        SD_MMC.remove(FILE_PHOTO_TMP);
        return 0;
    }
    if (!_atomicCommit(FILE_PHOTO_INDEX, FILE_PHOTO_TMP, FILE_PHOTO_BAK)) {
        return 0;
    }

    for (const auto& path : to_delete) {
        if (SD_MMC.exists(path.c_str())) {
            SD_MMC.remove(path.c_str());
        }
    }
    _pending_photos = remaining;
    invalidateSpaceCache();
    Serial.printf("[TF] Low-space FIFO evicted %d oldest photos (remaining=%u).\n", evicted, remaining);
    return evicted;
}

bool TfStorage::_truncateOldestEvents() {
    if (!_mounted || !SD_MMC.exists(FILE_EVENT_LOG)) return false;

    File count_f = SD_MMC.open(FILE_EVENT_LOG, FILE_READ);
    if (!count_f) return false;
    uint32_t total_lines = 0;
    while (count_f.available()) {
        String line = count_f.readStringUntil('\n');
        line.trim();
        if (line.length() > 0) total_lines++;
    }
    count_f.close();
    if (total_lines == 0) return false;

    uint32_t drop_lines = (total_lines > 1) ? (total_lines / 2) : 1;
    File in  = SD_MMC.open(FILE_EVENT_LOG, FILE_READ);
    File out = SD_MMC.open(FILE_EVENT_TMP, FILE_WRITE);
    if (!in || !out) {
        if (in) in.close();
        if (out) out.close();
        return false;
    }

    uint32_t idx = 0;
    while (in.available()) {
        String line = in.readStringUntil('\n');
        line.trim();
        if (line.length() == 0) continue;
        if (idx >= drop_lines) {
            out.println(line);
        }
        idx++;
    }
    in.close();
    out.flush();
    out.close();

    if (!_atomicCommit(FILE_EVENT_LOG, FILE_EVENT_TMP, FILE_EVENT_BAK)) {
        return false;
    }
    invalidateSpaceCache();
    Serial.printf("[TF] Low-space truncated %u/%u oldest archive events.\n", drop_lines, total_lines);
    return true;
}

void TfStorage::enforceSpaceQuota() {
    if (!_mounted) return;
    uint32_t total_mb = getTotalMB();
    uint32_t free_mb  = getFreeMB();
    if (total_mb == 0) return;

    uint32_t free_pct = (free_mb * 100U) / total_mb;
    _tf_warn = (free_mb < TF_LOW_SPACE_MB || free_pct < TF_LOW_SPACE_PCT);
    if (!_tf_warn) return;

    // 确认低空间时先刷新一次真实剩余空间
    _refreshSpaceCacheIfNeeded(true);
    free_mb  = _cached_free_mb;
    free_pct = (free_mb * 100U) / total_mb;
    _tf_warn = (free_mb < TF_LOW_SPACE_MB || free_pct < TF_LOW_SPACE_PCT);

    // 优先批量 FIFO 淘汰最旧照片（每次 16 张，单次原子重写索引）
    for (int round = 0; _tf_warn && round < 4; round++) {
        if (_evictOldestArchivePhotos(16) == 0) break;
        _refreshSpaceCacheIfNeeded(true);
        free_mb  = _cached_free_mb;
        free_pct = (free_mb * 100U) / total_mb;
        _tf_warn = (free_mb < TF_LOW_SPACE_MB || free_pct < TF_LOW_SPACE_PCT);
    }

    // 照片已无可删但仍空间不足时，截断最旧一半事件日志防止撑爆卡
    if (_tf_warn && _truncateOldestEvents()) {
        _refreshSpaceCacheIfNeeded(true);
        free_mb  = _cached_free_mb;
        free_pct = (free_mb * 100U) / total_mb;
        _tf_warn = (free_mb < TF_LOW_SPACE_MB || free_pct < TF_LOW_SPACE_PCT);
    }
}
