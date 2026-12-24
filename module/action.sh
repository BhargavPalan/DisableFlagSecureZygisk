#!/system/bin/sh
# Action button: prints the module's health. Read-only.
MODDIR="${0%/*}"
echo "DisableFlagSecure status"
echo "------------------------"
if [ -f "$MODDIR/.dfs_safe" ] || [ -f "$MODDIR/disable" ]; then
  echo "State : SAFE MODE (module disabled to protect your boot)"
  echo "Fix   : reflash the module zip to reset"
else
  echo "State : active"
fi
[ -f "$MODDIR/.dfs_fail" ] && echo "Failed boots : $(cat "$MODDIR/.dfs_fail")"
[ -f "$MODDIR/.dfs_boot_count" ] && echo "Boot attempts: $(cat "$MODDIR/.dfs_boot_count")"
[ -f "$MODDIR/.dfs_compat" ] && echo "Compat errors: $(cat "$MODDIR/.dfs_compat")"
echo "Android API  : $(getprop ro.build.version.sdk)"
echo
echo "Load report (what is using CPU/memory right now):"
echo "  su -c sh $MODDIR/loadreport.sh"
echo
echo "Recent module log:"
logcat -d -s DisableFlagSecure:V 2>/dev/null | tail -n 8
[ -z "$(logcat -d -s DisableFlagSecure:V 2>/dev/null | tail -n 1)" ] && echo "(log buffer rotated - reboot to see boot messages)"
