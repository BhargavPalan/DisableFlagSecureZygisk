// Bootloop protection, compatibility checks and pre-requirement state.
//
// State lives as small files inside the module directory (resolved from the
// Zygisk getModuleDir() fd in pre*Specialize, where it is accessible):
//
//   .dfs_pending  "<boot_id> <epoch>"  a boot attempt is in progress
//   .dfs_bad      "<boot_id>"          this boot had a system_server restart
//   .dfs_fail     "<int>"              consecutive unclean boots / framework crashes
//   .dfs_compat   "<int>"              consecutive compatibility failures (never auto-reset)
//   .dfs_safe     (flag)               safe mode: the module stays inert
//   disable       (flag)               standard Magisk/KSU/APatch flag: module not loaded
//
// Rules:
//   - Every preServerSpecialize writes .dfs_pending before touching anything risky.
//   - .dfs_pending is cleared only after sys.boot_completed=1 is observed (by any
//     process's preAppSpecialize, or best-effort by the system_server watchdog
//     thread) and the boot had no framework crash (.dfs_bad).
//   - A pending marker left over at the next preServerSpecialize means the previous
//     boot attempt failed: .dfs_fail is incremented. Same boot_id = framework
//     crash loop caught within the same boot; different id = previous boot never
//     completed.
//   - At kFailLimit (or kCompatLimit compatibility failures) we write .dfs_safe +
//     disable: the module auto-disables itself instead of bootlooping the device.
//     Recovery: reinstall the module (installer clears all state files).
#pragma once

#include <string>

namespace dfs {

constexpr int kMinSdk = 31;    // module is built for Android 12+
constexpr int kMaxSdk = 37;    // compiled/tested up to Android 16 (API 36/37)
constexpr int kFailLimit = 3;  // unclean boots before auto-disabling
constexpr int kCompatLimit = 3;  // compatibility failures before auto-disabling

// Resolve the module directory from a Zygisk getModuleDir() fd via
// /proc/self/fd/<n>. Falls back to /data/adb/modules/disableflagsecure.
std::string ResolveModuleDir(int dirFd);

// Read a system property ("" when unset).
std::string GetProp(const char *key);

// ro.build.version.sdk, 0 if unreadable.
int GetSdkInt();

// Current kernel boot id (/proc/sys/kernel/random/boot_id), "" if unreadable.
std::string CurrentBootId();

struct State {
    std::string dir;   // module directory ("" = unavailable)
    bool safe = false; // safe mode or manager-disabled
    int fail = 0;      // consecutive unclean boots
    int compat = 0;    // consecutive compatibility failures
};

// Load .dfs_safe / disable / .dfs_fail / .dfs_compat from the module dir.
State LoadState(const std::string &dir);

// Clear .dfs_pending (and reset .dfs_fail) when the current boot has really
// completed: sys.boot_completed=1 and no framework crash this boot (.dfs_bad).
// Called from every preAppSpecialize and from the boot watchdog thread.
// Write failures (non-root system_server) are tolerated: the next process
// spawn retries, and preServerSpecialize is always root.
void Reconcile(const State &s);

// preServerSpecialize bookkeeping, before any risky work:
//   - counts a leftover .dfs_pending as a failed boot attempt,
//   - trips safe mode (.dfs_safe + disable) at kFailLimit,
//   - writes a fresh .dfs_pending for this attempt.
// Returns false when safe mode was tripped: the caller must stay inert.
bool BeginBootAttempt(State &s);

// Record a compatibility failure (LSPlant init / module start). Trips safe
// mode at kCompatLimit. Returns true if safe mode is now active.
// clearPending=true for deterministic pre-hook failures: the boot itself will
// proceed cleanly without us. Keep it false when hooks may already be
// installed, so a resulting crash loop still counts as a failed boot.
bool AddCompatFailure(State &s, bool clearPending);

// Best-effort clear used by the system_server watchdog thread once
// sys.boot_completed=1. Same rules as Reconcile(); errors ignored.
void ClearPendingBestEffort(const std::string &dir);

// Pre-requirement / compatibility checks (all log on failure):
bool CheckEmbeddedDex(const unsigned char *dex, unsigned int size);
void LogDeviceCompat();  // Android version + HyperOS/MIUI/OneUI flavor

}  // namespace dfs
