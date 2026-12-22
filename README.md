# Enable Screenshot (formerly known as Disable FLAG_SECURE)

Enabling screenshots in apps that normally wouldn't allow it, and disabling screenshot (Android 14+) & screen record (Android 15+) detection.

This is a **Zygisk** port: it runs as a native Zygisk module (LSPlant + Dobby) and does **not** require LSPosed.

## Supported OSes
- Android 12-16 (Custom ROMs are **not** supported)
- Xiaomi Hyper OS
- OPlus OS (Color OS/Realme UI/Oxygen OS)
- Samsung One UI

## Requirements
A root solution with Zygisk support:
- **KernelSU** + [ZygiskNext](https://github.com/Dr-TSNG/ZygiskNext) (or [ReZygisk](https://github.com/PerformanC/ReZygisk))
- **FinaSU** with its built-in **FolkZygisk** enabled (or an external provider such as ReZygisk/ZygiskNext)
- **Magisk** with the built-in Zygisk enabled (or ReZygisk)
- **APatch** + ZygiskNext

LSPosed is **not** needed and must not be required.

## Usage
1. Flash the module zip in your root manager (KernelSU/FinaSU/Magisk/APatch)
2. Reboot
3. Done — the module hooks the fixed scope automatically (`system`, SystemUI, MIUI/OPlus/OneUI screenshot apps)

## Scope
The module only loads in these processes (fixed, no scope list to configure):

- `system` (system_server)
- `com.android.systemui`
- `com.flyme.systemuiex`
- `com.miui.screenshot`
- `com.oplus.appplatform`
- `com.oplus.screenshot`
- `com.oplus.screenrecorder`

## Screenshot / screen-recording detection blocking
Apps cannot learn that a screenshot or recording happened. Blocking is done **server-side in
`system_server`** (memory-only hooks), so it works for every app — including apps with KernelSU
"Unmount modules" enabled or on the Zygisk denylist, which defeats client-side modules such as
ih8SecureLock (they get unloaded from the app process).

Hooked (all verified against AOSP android-16.0.0_r1; missing methods on other versions are just logged):

| Path | Hook |
| --- | --- |
| `ActivityTaskManagerService.registerScreenCaptureObserver` | no-op |
| `ActivityRecord.registerCaptureObserver` | no-op (observer never stored) |
| `ActivityRecord.reportScreenCaptured` | no-op (single funnel for all dispatch) |
| `WindowManagerService.notifyScreenshotListeners` | returns empty list (also hides SystemUI's "screenshot detected" notice) |
| `WindowManagerService.registerScreenRecordingCallback` | returns `false` |
| `ScreenRecordingCallbackController.register` / `dispatchCallbacks` | `false` / no-op |

HyperOS: no MIUI-specific detection API was found; it uses the AOSP paths above plus the existing
`WindowManagerServiceImpl.notAllowCaptureDisplay` hook. The `com.android.systemui.SCREENSHOT`
broadcast is protected by a signature permission, so third-party apps cannot receive it.
Not covered: apps polling the media store / file observers for new images in the screenshots folder
(a file-level side channel, not a system callback).

## Safety: pre-requisites, compatibility & bootloop protection

**Install-time pre-requirement checks** (`customize.sh`, runs in Magisk/KernelSU/FinaSU/APatch):
- Android 12 (API 31)+ required (warns when the API is above the tested 37)
- device ABI must be one of the shipped ones (`arm64-v8a`, `armeabi-v7a`, `x86`, `x86_64`) and present in the package
- Zygisk must actually be available — Magisk with Zygisk enabled, FinaSU's built-in FolkZygisk enabled in the FinaSU Manager, or an installed external provider module (ZygiskNext, ReZygisk, NeoZygisk, BreZygisk, OnyxZygisk, YukiZygisk, ShirokoZygisk, ZLoader) on KernelSU/FinaSU/APatch; the install aborts with instructions otherwise. If both FinaSU's FolkZygisk and an external provider are present, FinaSU lets the external provider win and the installer reports that
- reinstalling always clears the safety state (re-install = recovery from safe mode)

**Runtime compatibility checks** (before anything is hooked):
- API-level bounds: refuses API < 31, warns above 37
- embedded dex sanity check, LSPlant initialization, JNI `RegisterNatives` and
  `DisableFlagSecure.onProcessStart` must all succeed — any failure disables
  hooking for that process instead of crashing it
- logs device/OS flavor (HyperOS/MIUI/OneUI) under logcat tag `DisableFlagSecure`

**Bootloop protection** — small state files in `/data/adb/modules/disableflagsecure/`:

| file | meaning |
| --- | --- |
| `.dfs_pending` | a boot attempt is in progress (written before system_server is hooked) |
| `.dfs_bad` | system_server restarted within this boot (framework crash) |
| `.dfs_fail` | consecutive failed boots / framework crashes |
| `.dfs_compat` | consecutive compatibility failures |
| `.dfs_safe` + `disable` | safe mode: the module stays inert |

- `.dfs_pending` is cleared only after `sys.boot_completed=1` is observed with no
  framework crash — a leftover at the next start means that boot attempt failed
  (same boot id = crash loop caught immediately, different id = boot never completed)
- after **3 consecutive failures** (or 3 compatibility failures) the module writes
  `.dfs_safe` + `disable` and stops loading: it disables itself instead of
  bootlooping the device; the reason is logged to logcat (tag `DisableFlagSecure`)
- **Recovery:** re-flash the module zip (resets all state), or delete `disable`,
  `.dfs_safe`, `.dfs_fail`, `.dfs_compat`, `.dfs_pending` and `.dfs_bad` from the
  module directory

## Performance & footprint
The module is built to stay out of the way:

- **App launches:** every app spawn costs one string compare. Out-of-scope processes (everything
  except `system` on Android 14+) never touch the disk, the log or LSPlant, and the library is
  unloaded from them again.
- **No dead work:** SystemUI / `com.miui.screenshot` are only loaded on Android 13 and below, where
  they actually need a hook. On Android 14+ all hooks live in `system_server`.
- **Hot path:** `WindowState.isSecureLocked()` runs for every window on every layout pass. It used to
  walk the stack each call; it now reads a per-thread flag set by the rarely-called surface-creation
  methods, with identical results.
- **Memory:** ART's internal symbols are read on demand from the xz-compressed `.gnu_debugdata` of
  `libart.so` and freed right after LSPlant initialises (nothing is indexed or kept).
- **Size:** `-Os` + thin LTO + `--gc-sections` + a one-symbol export table; the zip is ~0.8 MB.
- **Loader-friendly:** no RELR/TLS relocations, so it also loads under ReZygisk/BreZygisk/FolkZygisk's
  custom ELF loader (not just the system linker).

## Action button
In KernelSU/FinaSU/APatch/Magisk, tap the module's **Action** button for a read-only health report
(active / safe mode, failed-boot counters, recent module log lines).

## Load report
Run `su -c sh /data/adb/modules/disableflagsecure/loadreport.sh` for a 9-second, read-only snapshot of the busiest
processes, the busiest `system_server` threads, pressure stall (CPU/memory/I-O) and the largest swap users.
Add `battery` (`... loadreport.sh battery`) to also list the biggest battery drains since the last charge.
It changes nothing; it exists so you can see what is really slowing the phone down.

## Standalone
Pure Zygisk module: no LSPosed, no APK, no manager app. The Java hook logic is compiled to dex and
embedded in the native library. Build with `gradlew :app:buildModule`.

## Building

```sh
# Requires: Android SDK (local.properties sdk.dir), NDK + CMake are auto-installed by AGP
gradlew :app:buildModule            # the installable module zip (no APK)
```

Output: `app/build/outputs/zygisk/DisableFlagSecure-<version>.zip`

Native build layout:
- `native/tools/demod.ps1` - de-modularizes LSPlant (C++23 modules) into a single-TU amalgamation
  (`native/external/lsplant/generated/lsplant_amalg.cc`). Re-run after updating LSPlant.
- `native/` - Zygisk entry (`src/main.cpp`), JNI bridge (`src/bridge.cpp`), libart symbol resolver
  (`src/symbols.cpp`), vendored LSPlant/DexBuilder/Dobby/xz-embedded/parallel-hashmap under `external/`.
- The Java hook logic in `app/src/main/java/...` is compiled by javac, converted to dex by d8 and
  embedded into the `.so` as a C array; it is loaded at process start via `InMemoryDexClassLoader`.