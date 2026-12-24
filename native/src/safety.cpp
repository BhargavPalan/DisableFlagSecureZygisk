#include "safety.h"

#include <fcntl.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <android/log.h>

#define LOG_TAG "DisableFlagSecure"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

namespace dfs {
namespace {

constexpr const char *kFallbackDir = "/data/adb/modules/disableflagsecure";

std::string Join(const std::string &dir, const char *name) {
    return dir + "/" + name;
}

// Read a whole file ("" on error / missing).
std::string ReadFile(const std::string &path) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    std::string out;
    char buf[256];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) out.append(buf, static_cast<size_t>(n));
    close(fd);
    return out;
}

// Write a whole file, truncating. Returns false on error (e.g. EACCES when
// called from a non-root system_server; callers tolerate that).
bool WriteFile(const std::string &path, const std::string &content) {
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;
    size_t off = 0;
    while (off < content.size()) {
        ssize_t n = write(fd, content.data() + off, content.size() - off);
        if (n <= 0) {
            close(fd);
            return false;
        }
        off += static_cast<size_t>(n);
    }
    close(fd);
    return true;
}

bool Exists(const std::string &path) { return access(path.c_str(), F_OK) == 0; }

void Unlink(const std::string &path) { unlink(path.c_str()); }

int ReadInt(const std::string &path, int fallback) {
    std::string s = ReadFile(path);
    if (s.empty()) return fallback;
    return static_cast<int>(strtol(s.c_str(), nullptr, 10));
}

void WriteInt(const std::string &path, int value) {
    WriteFile(path, std::to_string(value));
}

std::string FirstToken(const std::string &s) {
    auto pos = s.find_first_of(" \t\r\n");
    return pos == std::string::npos ? s : s.substr(0, pos);
}

std::string Trimmed(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' ||
                          s.back() == '\t')) {
        s.pop_back();
    }
    return s;
}

std::string PendingPath(const State &s) { return Join(s.dir, ".dfs_pending"); }
std::string BadPath(const State &s) { return Join(s.dir, ".dfs_bad"); }
std::string FailPath(const State &s) { return Join(s.dir, ".dfs_fail"); }
std::string CompatPath(const State &s) { return Join(s.dir, ".dfs_compat"); }
std::string SafePath(const State &s) { return Join(s.dir, ".dfs_safe"); }
std::string DisablePath(const State &s) { return Join(s.dir, "disable"); }

void TripSafeMode(State &s, const char *why) {
    LOGE("SAFE MODE: %s - auto-disabling module (delete 'disable' and .dfs_* in "
         "/data/adb/modules/disableflagsecure, or reinstall, to re-enable)",
         why);
    WriteFile(SafePath(s), "");
    WriteFile(DisablePath(s), "");
    s.safe = true;
}

}  // namespace

std::string ResolveModuleDir(int dirFd) {
    if (dirFd >= 0) {
        char link[64];
        snprintf(link, sizeof(link), "/proc/self/fd/%d", dirFd);
        char buf[512];
        ssize_t n = readlink(link, buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = '\0';
            return buf;
        }
    }
    LOGW("getModuleDir failed (%d), falling back to %s", dirFd, kFallbackDir);
    return kFallbackDir;
}

std::string GetProp(const char *key) {
    char buf[PROP_VALUE_MAX] = {};
    int len = __system_property_get(key, buf);
    return len > 0 ? std::string(buf, static_cast<size_t>(len)) : std::string();
}

int GetSdkInt() { return atoi(GetProp("ro.build.version.sdk").c_str()); }

std::string CurrentBootId() {
    int fd = open("/proc/sys/kernel/random/boot_id", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    char buf[80] = {};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    return n > 0 ? Trimmed(std::string(buf, static_cast<size_t>(n))) : std::string();
}

State LoadState(const std::string &dir) {
    State s;
    s.dir = dir;
    if (dir.empty()) return s;
    s.safe = Exists(SafePath(s)) || Exists(DisablePath(s));
    s.fail = ReadInt(FailPath(s), 0);
    s.compat = ReadInt(CompatPath(s), 0);
    return s;
}

void Reconcile(const State &s) {
    if (s.dir.empty() || s.safe) return;
    std::string pending = PendingPath(s);
    if (!Exists(pending)) return;
    if (GetProp("sys.boot_completed") != "1") return;
    // A framework crash this boot (.dfs_bad matches) must keep counting even
    // though sys.boot_completed stays 1 after a soft reboot.
    if (Trimmed(ReadFile(BadPath(s))) == CurrentBootId()) return;
    Unlink(pending);
    Unlink(Join(s.dir, ".dfs_boot_count"));
    if (s.fail != 0) WriteInt(FailPath(s), 0);
}

bool BeginBootAttempt(State &s) {
    if (s.dir.empty()) return false;
    if (s.safe) return false;

    // Stale marker from a previous boot never got cleaned up.
    Unlink(BadPath(s));

    std::string bootId = CurrentBootId();
    std::string pending = Trimmed(ReadFile(PendingPath(s)));
    if (!pending.empty()) {
        // The previous attempt never reached a clean boot_completed.
        s.fail++;
        if (FirstToken(pending) == bootId && !bootId.empty()) {
            // Same boot: system_server restarted => framework crash loop.
            WriteFile(BadPath(s), bootId);
        }
        LOGW("boot attempt %d did not complete cleanly (fail=%d)", s.fail, s.fail);
        if (s.fail >= kFailLimit) {
            TripSafeMode(s, "module failed to boot 3 times in a row");
            return false;
        }
    }

    WriteFile(PendingPath(s), bootId + " " + std::to_string(time(nullptr)));
    WriteInt(FailPath(s), s.fail);
    return true;
}

bool AddCompatFailure(State &s, bool clearPending) {
    if (s.dir.empty()) return s.safe;
    s.compat++;
    WriteInt(CompatPath(s), s.compat);
    if (clearPending) Unlink(PendingPath(s));
    LOGE("compatibility failure %d/%d", s.compat, kCompatLimit);
    if (s.compat >= kCompatLimit && !s.safe) {
        TripSafeMode(s, "module is incompatible with this device");
    }
    return s.safe;
}

void ClearPendingBestEffort(const std::string &dir) {
    if (dir.empty()) return;
    State s = LoadState(dir);
    if (s.safe) return;
    if (Trimmed(ReadFile(BadPath(s))) == CurrentBootId()) return;
    Unlink(PendingPath(s));
    Unlink(Join(s.dir, ".dfs_boot_count"));
    if (s.fail != 0) WriteInt(FailPath(s), 0);
}

bool CheckEmbeddedDex(const unsigned char *dex, unsigned int size) {
    // "dex\n035\0" magic
    if (size < 8 || !dex || memcmp(dex, "dex\n", 4) != 0) {
        LOGE("embedded module dex is missing or corrupt (%u bytes)", size);
        return false;
    }
    return true;
}

void LogDeviceCompat() {
    std::string sdk = GetProp("ro.build.version.sdk");
    std::string release = GetProp("ro.build.version.release");
    std::string miui = GetProp("ro.miui.ui.version.name");
    std::string hyper = GetProp("ro.mi.os.version.name");
    std::string oneui = GetProp("ro.oneui.version");
    LOGI("device: Android %s (API %s)%s%s%s%s%s", release.c_str(), sdk.c_str(),
         miui.empty() ? "" : ", MIUI ", miui.c_str(),
         hyper.empty() ? "" : ", HyperOS ", hyper.c_str(),
         oneui.empty() ? "" : "");
    if (!oneui.empty()) LOGI("device: OneUI %s", oneui.c_str());
}

}  // namespace dfs
