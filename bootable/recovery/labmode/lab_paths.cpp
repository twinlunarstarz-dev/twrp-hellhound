/*
 * lab_paths.cpp - filesystem layout helpers shared by the daemon and the
 * host rig: directory-tree creation, lab-root path mapping with containment
 * checks (spec 2.1 / 3; card t_c3f8b82a). Lives in its own TU so every host
 * test links the identical implementations used on-device.
 */
#include "labd.hpp"
#include "lab_common.hpp"

#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>

#include <ctime>

namespace lab {

std::string SessionId(LabdContext& ctx) {
    if (!ctx.session_id.empty()) return ctx.session_id;
    static unsigned long counter = 0;
    ++counter;
    ctx.session_id = "s" + std::to_string((long long)getpid()) + "-" +
                     std::to_string((long long)time(NULL)) + "-" +
                     std::to_string(counter);
    return ctx.session_id;
}

void BuildPaths(Paths& p, const std::string& base) {
    p.base = base;
    p.inbox = base + "/inbox";
    p.run = base + "/run";
    p.cmds = p.run + "/cmds";
    p.commit = p.run + "/commit";
    p.logs = base + "/logs";
    p.stage = base + "/stage";
    p.backup = base + "/backup";
    p.journal_path = base + "/journal.jsonl";
    p.state_path = base + "/state.json";
    p.pidfile = p.run + "/labd.pid";
    p.active_swap_path = p.run + "/active-swap.json";
}

bool EnsureDirTree(const std::string& dir) {
    if (dir.empty()) return false;
    if (mkdir(dir.c_str(), 0755) == 0) return true;
    if (errno != EEXIST) {
        std::string acc;
        for (size_t i = 0; i <= dir.size(); i++) {
            if (i < dir.size()) acc.push_back(dir[i]);
            if (i == dir.size() || dir[i] == '/') {
                if (!acc.empty() && acc != "/") mkdir(acc.c_str(), 0755);
            }
        }
        return mkdir(dir.c_str(), 0755) == 0 || errno == EEXIST;
    }
    struct stat st;
    return stat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool MakeDirsForContext(LabdContext& ctx, std::string& err) {
    const char* dirs[] = {ctx.paths.inbox.c_str(), ctx.paths.run.c_str(),
                          ctx.paths.cmds.c_str(), ctx.paths.commit.c_str(),
                          ctx.paths.logs.c_str(), ctx.paths.stage.c_str(),
                          ctx.paths.backup.c_str()};
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        if (!EnsureDirTree(dirs[i])) {
            err = std::string("mkdir failed: ") + dirs[i];
            return false;
        }
    }
    return true;
}

static bool PathHasPrefix(const std::string& path, const std::string& prefix) {
    if (prefix.empty() || path.size() < prefix.size() ||
        path.compare(0, prefix.size(), prefix) != 0) return false;
    return path.size() == prefix.size() || path[prefix.size()] == '/';
}

bool MapLabPath(const LabdContext& ctx, const std::string& declared, std::string& mapped,
                std::string& err) {
    mapped = declared;
    if (declared.empty() || declared.find('\0') != std::string::npos) {
        err = "empty or NUL-containing lab ref refused";
        return false;
    }
    size_t start = 0;
    while (start <= declared.size()) {
        size_t end = declared.find('/', start);
        std::string component = declared.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (component == "..") {
            err = "ref containing .. refused";
            return false;
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    const std::string canonical_prefix = TW_LAB_BASE_DIR;
    if (PathHasPrefix(mapped, canonical_prefix)) {
        mapped = ctx.paths.base + mapped.substr(canonical_prefix.size());
    } else if (!mapped.empty() && mapped[0] != '/') {
        mapped = ctx.paths.base + "/" + mapped;
    } else if (!PathHasPrefix(mapped, ctx.paths.base)) {
        if (ctx.opts.sim_blocks.empty()) {
            err = "ref outside lab root refused: " + declared;
            return false;
        }
    }
    if (!PathHasPrefix(mapped, ctx.paths.base) && ctx.opts.sim_blocks.empty()) {
        err = "ref outside lab root refused: " + declared;
        return false;
    }
    return true;
}

static bool SafePathComponent(const std::string& value) {
    if (value.empty() || value == "." || value == "..") return false;
    for (size_t i = 0; i < value.size(); ++i) {
        char c = value[i];
        if (c == '/' || c == '\\' || c == '\0') return false;
    }
    return true;
}

bool MapBatchBlob(const LabdContext& ctx, const std::string& batch_id, const std::string& ref,
                  std::string& mapped, std::string& err) {
    if (!SafePathComponent(batch_id)) {
        err = "unsafe batch id for blob ref";
        return false;
    }
    if (!ref.empty() && ref[0] == '/') {
        if (!MapLabPath(ctx, ref, mapped, err)) return false;
        const std::string batch_dir = ctx.paths.inbox + "/" + batch_id;
        if (PathHasPrefix(mapped, batch_dir)) return true;
        if (!ctx.opts.sim_blocks.empty()) return true;
        err = "absolute blob ref outside batch directory refused";
        return false;
    }
    if (!SafePathComponent(ref)) {
        err = "blob ref must be one safe filename";
        return false;
    }
    mapped = ctx.paths.inbox + "/" + batch_id + "/" + ref;
    return true;
}

}  // namespace lab
