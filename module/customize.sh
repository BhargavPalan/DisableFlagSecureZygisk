#!/system/bin/sh
# Install-time pre-requirement checks for the DisableFlagSecure Zygisk module.
# Runs in Magisk, KernelSU, FinaSU and APatch installers (Magisk-compatible layout).
#
# Aborts the install when a hard requirement is missing; prints warnings for
# soft issues. Also clears the runtime safety state so reinstalling the module
# is the documented way to recover from an auto-disabled (safe mode) install.

MIN_SDK=31
MAX_SDK=37
MODULE_ID=disableflagsecure
LIVE_DIR="/data/adb/modules/$MODULE_ID"

ui_print "- Checking requirements..."

######################
# 1. Android version
######################
sdk="$(getprop ro.build.version.sdk)"
[ -z "$sdk" ] && sdk=0
if [ "$sdk" -lt "$MIN_SDK" ]; then
  abort "! Android 12 (API $MIN_SDK) or newer is required (this device: API $sdk)"
fi
if [ "$sdk" -gt "$MAX_SDK" ]; then
  ui_print "! Unchecked Android API $sdk (module is built for API $MIN_SDK-$MAX_SDK)"
fi
ui_print "- Android API $sdk OK"

######################
# 2. CPU ABI
######################
abi="$(getprop ro.product.cpu.abi)"
case "$abi" in
  arm64-v8a|armeabi-v7a|x86|x86_64) ;;
  *) abort "! Unsupported CPU ABI: $abi" ;;
esac
if [ ! -f "$MODPATH/zygisk/$abi.so" ]; then
  abort "! Module package is incomplete: zygisk/$abi.so missing"
fi
ui_print "- ABI $abi OK"

######################
# 3. Zygisk availability
######################
root_solution="unknown"
zygisk_provider=""
has_root=0
has_provider=0
external_provider=""
folkzygisk_engine=0

# The installer exports these; they are authoritative. Directory probing is only
# a fallback because /data/adb/ap etc. can exist on other root solutions.
if [ "$KSU" = "true" ]; then
  root_solution="KernelSU"
  has_root=1
elif [ "$APATCH" = "true" ]; then
  root_solution="APatch"
  has_root=1
elif [ -n "$MAGISK_VER_CODE" ]; then
  root_solution="Magisk"
  has_root=1
elif [ -d /data/adb/ksu ]; then
  root_solution="KernelSU"
  has_root=1
elif [ -d /data/adb/ap ]; then
  root_solution="APatch"
  has_root=1
elif [ -d /data/adb/magisk ]; then
  root_solution="Magisk"
  has_root=1
fi

# FinaSU is KernelSU-based and keeps the KernelSU install environment
# (KSU=true) and module layout, but ships its own built-in FolkZygisk engine.
# Identify it by its engine/config paths or its manager package (me.yuki.fina).
if [ "$root_solution" = "KernelSU" ] && {
     [ -e /data/adb/ksu/bin/folkzygisk ] || [ -e /data/adb/ksu/zygisk.json ] \
     || [ -e /data/adb/ksu/zygisk.lock ] || [ -e /data/adb/ksu/zygisk-boot.json ] \
     || [ -d /data/adb/ksu/.zygisk ] \
     || [ -d /data/user/0/me.yuki.fina ] || [ -d /data/user/0/me.yuki.fina.pr ] \
     || [ -d /data/data/me.yuki.fina ] || [ -d /data/data/me.yuki.fina.pr ]; }; then
  root_solution="FinaSU"
fi

# Built-in Magisk Zygisk must be enabled in Magisk settings.
magisk_zygisk=0
if [ "$root_solution" = "Magisk" ] && command -v magisk >/dev/null 2>&1; then
  zval="$(magisk --sqlite "SELECT value FROM settings WHERE key='zygisk'" 2>/dev/null)"
  case "$zval" in
    *value=1*|*=1*) magisk_zygisk=1 ;;
  esac
fi

# External Zygisk provider modules (needed on KernelSU/APatch/FinaSU when the
# built-in engine is off, optional on Magisk). Module IDs cover those FinaSU
# itself recognizes plus legacy ones: Zygisk Next / NeoZygisk / NyaZygisk
# (zygisksu), ReZygisk, BreZygisk, OnyxZygisk, YukiZygisk, ShirokoZygisk,
# ZLoader and the legacy zygisk_mod/zygisk_next names.
for id in zygisksu zygisknext rezygisk brezygisk neozygisk shirokozygisk \
          onyxzygisk yukizygisk zloader_core zygisk_next zygisk_mod; do
  if [ -d "/data/adb/modules/$id" ] && [ ! -f "/data/adb/modules/$id/disable" ] \
     && [ ! -f "/data/adb/modules/$id/remove" ]; then
    if [ -z "$external_provider" ]; then
      external_provider="$id"
    else
      external_provider="$external_provider, $id"
    fi
  fi
done

# FinaSU built-in FolkZygisk: active when enabled in /data/adb/ksu/zygisk.json
# and the engine binaries are installed. An active external provider takes
# precedence (FinaSU makes its built-in engine step aside on the next boot).
if [ -f /data/adb/ksu/zygisk.json ] \
   && grep -Eq '"enabled"[[:space:]]*:[[:space:]]*true' /data/adb/ksu/zygisk.json; then
  if [ -x /data/adb/ksu/bin/folkzygisk/bin/zygisk-ptrace64 ] \
     && [ -x /data/adb/ksu/bin/folkzygisk/bin/zygiskd64 ] \
     && [ -f /data/adb/ksu/bin/folkzygisk/lib64/libzygisk.so ]; then
    folkzygisk_engine=1
  elif [ -x /data/adb/ksu/bin/folkzygisk/bin/zygisk-ptrace32 ] \
     && [ -x /data/adb/ksu/bin/folkzygisk/bin/zygiskd32 ] \
     && [ -f /data/adb/ksu/bin/folkzygisk/lib/libzygisk.so ]; then
    folkzygisk_engine=1
  fi
fi

if [ -n "$external_provider" ]; then
  has_provider=1
  zygisk_provider="$external_provider"
  if [ "$folkzygisk_engine" = "1" ]; then
    ui_print "- FinaSU built-in FolkZygisk is enabled too; the external provider takes precedence"
  fi
elif [ "$folkzygisk_engine" = "1" ]; then
  has_provider=1
  zygisk_provider="FolkZygisk (FinaSU built-in)"
fi

if [ "$magisk_zygisk" = "1" ]; then
  zygisk_provider="Magisk Zygisk (built-in)"
  has_provider=1
fi

if [ "$has_provider" != "1" ]; then
  if [ "$root_solution" = "FinaSU" ]; then
    if [ ! -e /data/adb/ksu/bin/folkzygisk ]; then
      abort "! FinaSU's built-in FolkZygisk engine is not installed.
         Open the FinaSU Manager, enable FolkZygisk (this installs the engine),
         then flash this module again. Or install ReZygisk/ZygiskNext instead."
    else
      abort "! FinaSU's built-in FolkZygisk is not enabled.
         Enable FolkZygisk in the FinaSU Manager, then flash this module again.
         Or install ReZygisk/ZygiskNext instead."
    fi
  elif [ "$root_solution" = "Magisk" ]; then
    abort "! Zygisk is not enabled. Turn on Zygisk in Magisk settings
       (or install the ZygiskNext/ReZygisk module), then flash again."
  elif [ "$has_root" = "1" ]; then
    abort "! $root_solution has no active Zygisk provider.
       Install ZygiskNext or ReZygisk first, then flash again.
       (FinaSU also ships a built-in FolkZygisk engine you can enable in its Manager.)"
  else
    ui_print "! Could not detect a root solution - flashing anyway."
    ui_print "! This module ONLY works with Zygisk (KernelSU/FinaSU + FolkZygisk,"
    ui_print "! ZygiskNext or ReZygisk; Magisk with Zygisk enabled; APatch + ZygiskNext)."
    zygisk_provider="undetected"
  fi
else
  ui_print "- Zygisk provider: $zygisk_provider"
fi
ui_print "- Root solution: $root_solution"

######################
# 4. Reset safety state
######################
# Reinstalling must always start from a clean slate (recovering from safe mode).
rm -f "$MODPATH/.dfs_pending" "$MODPATH/.dfs_bad" "$MODPATH/.dfs_fail" \
      "$MODPATH/.dfs_compat" "$MODPATH/.dfs_safe" "$MODPATH/.dfs_boot_count" \
      "$MODPATH/.dfs_guard.log" "$MODPATH/disable"
[ -f "$MODPATH/post-fs-data.sh" ] && chmod 755 "$MODPATH/post-fs-data.sh"
[ -f "$MODPATH/service.sh" ] && chmod 755 "$MODPATH/service.sh"
if [ "$MODPATH" != "$LIVE_DIR" ] && [ -d "$LIVE_DIR" ]; then
  rm -f "$LIVE_DIR/.dfs_pending" "$LIVE_DIR/.dfs_bad" "$LIVE_DIR/.dfs_fail" \
        "$LIVE_DIR/.dfs_compat" "$LIVE_DIR/.dfs_safe" "$LIVE_DIR/.dfs_boot_count" \
        "$LIVE_DIR/.dfs_guard.log" "$LIVE_DIR/disable"
fi

ui_print "- All checks passed"
ui_print "- Bootloop protection: auto-disables after 3 failed boots"
