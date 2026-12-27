/*
 * journal.cpp - implementation. Directory fsync helper follows the standard
 * durability idiom (open dir O_RDONLY, fsync, close) so renames survive power
 * loss on ext4-backed /cache. Sequence numbers stay monotonic across restarts
 * by rescanning the rotation chain at Open().
 */
#include "journal.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace lab {

std::string UtcNowString() {
    char buf[32];
    time_t now = time(NULL);
    struct tm tmv;
    gmtime_r(&now, &tmv);
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmv);
    return std::string(buf);
}

static bool FsyncDir(const std::string& path) {
    size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return false;
    std::string dir = path.substr(0, slash);
    int fd = open(dir.c_str(), O_RDONLY);
    if (fd < 0) return false;
    bool ok = (fsync(fd) == 0);
    close(fd);
    return ok;
}

bool StateLoad(const std::string& path, LabState& out, std::string& err) {
    FILE* fp = fopen(path.c_str(), "rb");
    if (fp == NULL) {
        err = "state missing: " + path;
        return false;
    }
    std::string text;
    char chunk[4096];
    size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk), fp)) > 0) text.append(chunk, n);
    fclose(fp);
    JsonValue root;
    if (!JsonParse(text, root, err)) {
        err = "state unparsable: " + err;
        return false;
    }
    LabState fresh;
    const JsonValue* v;
    if ((v = root.Find("proto")) != NULL) { long long p; if (v->AsInt(p)) fresh.proto = (int)p; }
    if ((v = root.Find("pid")) != NULL) { long long p; if (v->AsInt(p)) fresh.pid = (long)p; }
    if ((v = root.Find("heartbeat_utc")) != NULL) v->AsString(fresh.heartbeat_utc);
    if ((v = root.Find("phase")) != NULL) v->AsString(fresh.phase);
    if ((v = root.Find("batch_id")) != NULL) v->AsString(fresh.batch_id);
    if ((v = root.Find("item_seq")) != NULL) { long long s; if (v->AsInt(s)) fresh.item_seq = s; }
    if ((v = root.Find("item_cls")) != NULL) v->AsString(fresh.item_cls);
    if ((v = root.Find("verdict")) != NULL) v->AsString(fresh.verdict);
    if ((v = root.Find("activate_pending")) != NULL) v->AsString(fresh.activate_pending);
    if ((v = root.Find("restart_count")) != NULL) { long long c; if (v->AsInt(c)) fresh.restart_count = (int)c; }
    if ((v = root.Find("progress_target")) != NULL) v->AsString(fresh.progress_target);
    if ((v = root.Find("progress_chunk")) != NULL) { long long c; if (v->AsInt(c) && c >= 0) fresh.progress_chunk = (unsigned long long)c; }
    if ((v = root.Find("progress_chunks")) != NULL) { long long c; if (v->AsInt(c) && c >= 0) fresh.progress_chunks = (unsigned long long)c; }
    if ((v = root.Find("progress_pct")) != NULL) { long long c; if (v->AsInt(c) && c >= 0 && c <= 100) fresh.progress_pct = (unsigned int)c; }
    const JsonValue* sw = root.Find("active_swap");
    if (sw != NULL && sw->type == JsonValue::T_OBJ) {
        const JsonValue* t;
        if ((t = sw->Find("target")) != NULL) t->AsString(fresh.active_swap.target);
        if ((t = sw->Find("backup_path")) != NULL) t->AsString(fresh.active_swap.backup_path);
        if ((t = sw->Find("staged_sha")) != NULL) t->AsString(fresh.active_swap.staged_sha);
        if ((t = sw->Find("backup_sha")) != NULL) t->AsString(fresh.active_swap.backup_sha);
        if ((t = sw->Find("extent_len")) != NULL) { long long e; if (t->AsInt(e)) fresh.active_swap.extent_len = e; }
        if ((t = sw->Find("started_utc")) != NULL) t->AsString(fresh.active_swap.started_utc);
        if ((t = sw->Find("force_ro_cleared")) != NULL) { bool b; if (t->AsBool(b)) fresh.active_swap.force_ro_cleared = b; }
        fresh.active_swap.valid = !fresh.active_swap.target.empty();
    }
    const JsonValue* ledger = root.Find("executed_ledger");
    if (ledger != NULL && ledger->type == JsonValue::T_ARR) {
        for (size_t i = 0; i < ledger->arr.size(); i++) {
            std::string s;
            if (ledger->arr[i].AsString(s)) fresh.executed_ledger.push_back(s);
        }
    }
    out = fresh;
    return true;
}

bool StateSave(const std::string& path, const LabState& state, std::string& err) {
    std::string tmp = path + ".tmp";
    std::string body = "{";
    body += "\"proto\":" + std::to_string(state.proto);
    body += ",\"pid\":" + std::to_string(state.pid);
    std::string esc;
    JsonEscapeString(state.heartbeat_utc, esc);
    body += ",\"heartbeat_utc\":\"" + esc + "\"";
    JsonEscapeString(state.phase, esc);
    body += ",\"phase\":\"" + esc + "\"";
    JsonEscapeString(state.batch_id, esc);
    body += ",\"batch_id\":\"" + esc + "\"";
    body += ",\"item_seq\":" + std::to_string(state.item_seq);
    JsonEscapeString(state.item_cls, esc);
    body += ",\"item_cls\":\"" + esc + "\"";
    JsonEscapeString(state.verdict, esc);
    body += ",\"verdict\":\"" + esc + "\"";
    JsonEscapeString(state.activate_pending, esc);
    body += ",\"activate_pending\":\"" + esc + "\"";
    body += ",\"restart_count\":" + std::to_string(state.restart_count);
    JsonEscapeString(state.progress_target, esc);
    body += ",\"progress_target\":\"" + esc + "\"";
    body += ",\"progress_chunk\":" + std::to_string(state.progress_chunk);
    body += ",\"progress_chunks\":" + std::to_string(state.progress_chunks);
    body += ",\"progress_pct\":" + std::to_string(state.progress_pct);
    if (state.active_swap.valid) {
        body += ",\"active_swap\":{";
        JsonEscapeString(state.active_swap.target, esc);
        body += "\"target\":\"" + esc + "\"";
        JsonEscapeString(state.active_swap.backup_path, esc);
        body += ",\"backup_path\":\"" + esc + "\"";
        JsonEscapeString(state.active_swap.staged_sha, esc);
        body += ",\"staged_sha\":\"" + esc + "\"";
        JsonEscapeString(state.active_swap.backup_sha, esc);
        body += ",\"backup_sha\":\"" + esc + "\"";
        body += ",\"extent_len\":" + std::to_string(state.active_swap.extent_len);
        JsonEscapeString(state.active_swap.started_utc, esc);
        body += ",\"started_utc\":\"" + esc + "\"";
        body += ",\"force_ro_cleared\":" + std::string(state.active_swap.force_ro_cleared ? "true" : "false") + "}";
    }
    body += ",\"executed_ledger\":[";
    for (size_t i = 0; i < state.executed_ledger.size(); i++) {
        if (i) body += ",";
        JsonEscapeString(state.executed_ledger[i], esc);
        body += "\"" + esc + "\"";
    }
    body += "]}";

    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        err = "state tmp open failed: " + tmp;
        return false;
    }
    const char* p = body.c_str();
    size_t left = body.size();
    while (left > 0) {
        ssize_t w = write(fd, p, left);
        if (w <= 0) {
            close(fd);
            unlink(tmp.c_str());
            err = "state write failed";
            return false;
        }
        p += w;
        left -= (size_t)w;
    }
    if (fsync(fd) != 0) {
        close(fd);
        unlink(tmp.c_str());
        err = "state fsync failed";
        return false;
    }
    close(fd);
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        unlink(tmp.c_str());
        err = "state rename failed";
        return false;
    }
    return FsyncDir(path);
}

static long long ScanFileMaxSeq(const std::string& path, bool& found) {
    found = false;
    FILE* fp = fopen(path.c_str(), "rb");
    if (fp == NULL) return 0;
    long long max_seq = 0;
    static char line[8192];
    /* scan backwards cheaply: read whole small lines forward is fine for 8MiB */
    while (fgets(line, sizeof(line), fp) != NULL) {
        const char* key = "\"seq\":";
        char* pos = strstr(line, key);
        if (pos == NULL) continue;
        long long v = strtoll(pos + strlen(key), NULL, 10);
        if (v > max_seq) max_seq = v;
        found = true;
    }
    fclose(fp);
    return max_seq;
}

bool Journal::Open(const std::string& base_dir, std::string& err) {
    path_ = base_dir + "/journal.jsonl";
    long long best = 0;
    bool found = false;
    /* Rescan newest-first across the rotation chain so seq stays monotonic
     * after restarts (spec section 5.1 audit-trail requirement). */
    std::string order[5];
    order[0] = path_;
    for (int i = keep_; i >= 1; i--) {
        char name[512];
        snprintf(name, sizeof(name), "%s.%d", path_.c_str(), i);
        order[keep_ + 1 - i] = name;
    }
    for (int i = 0; i <= keep_; i++) {
        long long v = ScanFileMaxSeq(order[i], found);
        if (found && v > best) best = v;
    }
    seq_ = best;
    fd_ = open(path_.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    if (fd_ < 0) {
        err = "journal open failed: " + path_;
        return false;
    }
    return true;
}

void Journal::Close() {
    if (fd_ >= 0) {
        fsync(fd_);
        close(fd_);
        fd_ = -1;
    }
}

bool Journal::Record(const std::string& batch_id, const std::string& event,
                     const std::string& verdict_mnemonic, const std::string& detail,
                     const std::vector<std::string>& sha256s,
                     const std::string& extra_fields_json, std::string& err) {
    if (fd_ < 0) {
        err = "journal not open";
        return false;
    }
    seq_++;
    std::string esc_detail;
    JsonEscapeString(detail, esc_detail);
    std::string line = "{";
    line += "\"proto\":" + std::to_string((long)TW_LAB_PROTO_VERSION);
    line += ",\"batch_id\":";
    std::string esc_bid;
    JsonEscapeString(batch_id, esc_bid);
    line += "\"" + esc_bid + "\"";
    line += ",\"seq\":" + std::to_string(seq_);
    std::string ts = UtcNowString();
    std::string esc_ts;
    JsonEscapeString(ts, esc_ts);
    line += ",\"ts_utc\":\"" + esc_ts + "\"";
    std::string esc_ev;
    JsonEscapeString(event, esc_ev);
    line += ",\"event\":\"" + esc_ev + "\"";
    std::string esc_v;
    JsonEscapeString(verdict_mnemonic, esc_v);
    line += ",\"verdict\":\"" + esc_v + "\"";
    line += ",\"detail\":\"" + esc_detail + "\"";
    line += ",\"sha256s\":[";
    for (size_t i = 0; i < sha256s.size(); i++) {
        if (i) line += ",";
        std::string esc_s;
        JsonEscapeString(sha256s[i], esc_s);
        line += "\"" + esc_s + "\"";
    }
    line += "]";
    if (!extra_fields_json.empty()) {
        line += ",";
        line += extra_fields_json;
    }
    line += "}\n";

    const char* p = line.c_str();
    size_t left = line.size();
    while (left > 0) {
        ssize_t w = write(fd_, p, left);
        if (w <= 0) {
            err = "journal write failed";
            return false;
        }
        p += w;
        left -= (size_t)w;
    }
    if (fsync(fd_) != 0) {
        err = "journal fsync failed";
        return false;
    }
    return RotateIfNeeded(err);
}

bool Journal::RotateIfNeeded(std::string& err) {
    struct stat st;
    if (fstat(fd_, &st) != 0) {
        err = "journal fstat failed";
        return false;
    }
    if (st.st_size <= (off_t)TW_LAB_JOURNAL_MAX_BYTES) return true;

    if (close(fd_) != 0) {
        err = "journal rotate close failed";
        fd_ = -1;
        return false;
    }
    char src[512], dst[512];
    /* Drop oldest archive, shift the rest down, current becomes .1 */
    snprintf(src, sizeof(src), "%s.%d", path_.c_str(), keep_);
    unlink(src);
    for (int i = keep_ - 1; i >= 1; i--) {
        snprintf(src, sizeof(src), "%s.%d", path_.c_str(), i);
        snprintf(dst, sizeof(dst), "%s.%d", path_.c_str(), i + 1);
        if (rename(src, dst) != 0 && errno != ENOENT) {
            err = "journal rotate rename failed";            return false;
        }
    }
    snprintf(dst, sizeof(dst), "%s.1", path_.c_str());
    if (rename(path_.c_str(), dst) != 0) {
        err = "journal rotate current failed";
        return false;
    }
    FsyncDir(path_);
    fd_ = open(path_.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    if (fd_ < 0) {
        err = "journal reopen after rotate failed";
        return false;
    }
    return true;
}

}  // namespace lab