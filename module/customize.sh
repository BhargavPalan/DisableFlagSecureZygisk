#!/system/bin/sh
# Install-time pre-requirement checks for the DisableFlagSecure Zygisk module.
# Runs in Magisk, KernelSU and APatch installers (Magisk-compatible layout).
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

# Built-in Magisk Zygisk must be enabled in Magisk settings.
magisk_zygisk=0
if [ "$root_solution" = "Magisk" ] && command -v magisk >/dev/null 2>&1; then
  zval="$(magisk --sqlite "SELECT value FROM settings WHERE key='zygisk'" 2>/dev/null)"
  case "$zval" in
    *value=1*|*=1*) magisk_zygisk=1 ;;
  esac
fi

# Zygisk provider modules (needed on KernelSU/APatch, optional on Magisk).
# Covers ZygiskNext, ReZygisk and common forks.
for id in zygisk_next zygisknext rezygisk zygisk_mod; do
  if [ -d "/data/adb/modules/$id" ] && [ ! -f "/data/adb/modules/$id/disable" ] \
     && [ ! -f "/data/adb/modules/$id/remove" ]; then
    has_provider=1
    zygisk_provider="$id"
  fi
done

if [ "$magisk_zygisk" = "1" ]; then
  zygisk_provider="Magisk Zygisk (built-in)"
  has_provider=1
fi

if [ "$has_provider" != "1" ]; then
  if [ "$root_solution" = "Magisk" ]; then
    abort "! Zygisk is not enabled. Turn on Zygisk in Magisk settings
       (or install the ZygiskNext/ReZygisk module), then flash again."
  elif [ "$has_root" = "1" ]; then
    abort "! $root_solution has no built-in Zygisk.
       Install the ZygiskNext module (or ReZygisk) first, then flash again."
  else
    ui_print "! Could not detect a root solution - flashing anyway."
    ui_print "! This module ONLY works with Zygisk (KernelSU + ZygiskNext,"
    ui_print "! Magisk with Zygisk enabled, or APatch + ZygiskNext)."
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
      "$MODPATH/.dfs_compat" "$MODPATH/.dfs_safe" "$MODPATH/disable"
if [ "$MODPATH" != "$LIVE_DIR" ] && [ -d "$LIVE_DIR" ]; then
  rm -f "$LIVE_DIR/.dfs_pending" "$LIVE_DIR/.dfs_bad" "$LIVE_DIR/.dfs_fail" \
        "$LIVE_DIR/.dfs_compat" "$LIVE_DIR/.dfs_safe" "$LIVE_DIR/disable"
fi

ui_print "- All checks passed"
ui_print "- Bootloop protection: auto-disables after 3 failed boots"
