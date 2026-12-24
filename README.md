# DisableFlagSecure (Zygisk)

Zygisk module that enables screenshots and screen recording in apps that set `FLAG_SECURE`, and
blocks screenshot/screen-recording detection on Android 12+.

No LSPosed and no companion app are required. The Java hook logic is compiled to dex and embedded
in the native library.

## Features

- Allows screenshots and screen recording in protected apps.
- Blocks screenshot and screen-recording detection in `system_server`, including for apps that
  are unmounted from root or on the Zygisk denylist.
- Supports AOSP, HyperOS/MIUI, ColorOS/Realme UI/OxygenOS and One UI.
- Install-time prerequisite checks and bootloop protection (auto-disables after repeated failed
  boots).

## Requirements

- Android 12 (API 31) or newer.
- A root solution with a Zygisk provider:
  - KernelSU with ZygiskNext or ReZygisk
  - FinaSU with its built-in FolkZygisk (or an external provider such as ReZygisk/ZygiskNext)
  - Magisk with built-in Zygisk enabled (or ReZygisk)
  - APatch with ZygiskNext

If both FinaSU's built-in FolkZygisk and an external provider are installed, FinaSU uses the
external provider; the installer detects the same precedence.

## Installation

1. Flash the module zip in your root manager.
2. Reboot.

## Scope

Only these processes are hooked (fixed in native code):

- `system` (system_server)
- `com.android.systemui` and `com.miui.screenshot` (Android 13 and below)
- `com.flyme.systemuiex`
- `com.oplus.appplatform`, `com.oplus.screenshot`, `com.oplus.screenrecorder`

All other processes return before LSPlant or the dex loader is loaded.

## Detection blocking

Screenshot and screen-recording callbacks are blocked in `system_server`; missing methods on other
Android versions are logged and skipped.

| Target | Hook |
| --- | --- |
| `ActivityTaskManagerService.registerScreenCaptureObserver` | no-op |
| `ActivityRecord.registerCaptureObserver` | no-op |
| `ActivityRecord.reportScreenCaptured` | no-op |
| `WindowManagerService.notifyScreenshotListeners` | returns empty list |
| `WindowManagerService.registerScreenRecordingCallback` | returns `false` |
| `ScreenRecordingCallbackController.register` / `dispatchCallbacks` | `false` / no-op |

The `com.android.systemui.SCREENSHOT` broadcast is protected by a signature permission and is not
reachable by normal apps. Apps polling the media store for new screenshots are not covered.

## Bootloop protection

State files live in `/data/adb/modules/disableflagsecure/`:

| File | Meaning |
| --- | --- |
| `.dfs_pending` | a boot attempt is in progress |
| `.dfs_bad` | system_server restarted during this boot |
| `.dfs_fail` | consecutive failed boots / framework crashes |
| `.dfs_compat` | consecutive compatibility failures |
| `.dfs_boot_count` | root-level count of boots that never reached `boot_completed` |
| `.dfs_safe` + `disable` | safe mode: the module stays inert |

There are two guards: the native state machine inside `system_server`, and a root-level
`post-fs-data.sh` counter that disables the module after three incomplete boots even if the
module hangs before `system_server` can run. A successful boot clears the counter via
`service.sh`.

Recovery: reinstall the module zip, or delete `disable`, `.dfs_safe`, `.dfs_fail`,
`.dfs_compat`, `.dfs_pending`, `.dfs_bad` and `.dfs_boot_count` from the module directory.

## Diagnostics

- Tap the module's **Action** button in KernelSU/FinaSU/APatch/Magisk for a read-only health
  report (state, failed-boot counters, recent module log).
- `su -c sh /data/adb/modules/disableflagsecure/loadreport.sh` prints a short snapshot of CPU,
  memory, pressure stall and swap usage. Add `battery` to include battery drain stats from
  `batterystats`.
- Module logs use the `DisableFlagSecure` logcat tag.

## Building

Requires JDK 21 and the Android SDK (platform 37.1, build-tools 36.1.0, NDK 29.0.13846066 and
CMake 4.1.0; install any missing SDK components through SDK Manager). Set `sdk.dir` in
`local.properties` or `ANDROID_HOME`.

Linux/macOS:

```sh
./gradlew :app:buildModule
```

Windows:

```bat
gradlew.bat :app:buildModule
```

Output: `app/build/outputs/zygisk/DisableFlagSecure-<version>.zip` (for example
`DisableFlagSecure-5.0.3.zip`). Flash that zip in your root manager and reboot. No APK is built.

The build compiles the Java sources with `javac`, converts them to dex with `d8`, embeds the dex
in C++, and cross-compiles the native library with CMake/Ninja for `arm64-v8a`, `armeabi-v7a`,
`x86` and `x86_64`.

Releases are tag-driven: bump `moduleVersionName` in `app/build.gradle` (the version code is
derived from it), commit, then push a matching tag (for example `v5.0.3`). CI verifies the tag
matches `module.prop` and publishes the module zip as a GitHub release.

Native sources live in `native/`:

- `src/` - Zygisk entry point, JNI bridge, libart symbol resolver, bootloop state machine
- `external/lsplant/` - LSPlant amalgamation and headers
- `external/DexBuilder/` - dex writer used by LSPlant
- `external/Dobby/` - inline hooking
- `external/xz-embedded/` - xz decompression for ART's `.gnu_debugdata`
- `external/parallel-hashmap/` - hash map headers used by DexBuilder and LSPlant

## Credits

Based on [DisableFlagSecure](https://github.com/LSPosed/DisableFlagSecure) by the LSPosed
contributors. Uses LSPlant, Dobby, DexBuilder, parallel-hashmap and xz-embedded; their licenses
are in the corresponding `native/external/` directories.
