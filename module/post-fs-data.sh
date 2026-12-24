#!/system/bin/sh
# Root-level bootloop guard. Runs during post-fs-data before the module is
# injected, so it still works when system_server cannot write the state files.
MODDIR="${0%/*}"
COUNT_FILE="$MODDIR/.dfs_boot_count"
LOG_FILE="$MODDIR/.dfs_guard.log"
SAFE_FLAG="$MODDIR/.dfs_safe"
DISABLE_FLAG="$MODDIR/disable"

log() {
  echo "$(date '+%Y-%m-%d %H:%M:%S') $*" >> "$LOG_FILE" 2>/dev/null
}

count=0
if [ -f "$COUNT_FILE" ]; then
  count="$(cat "$COUNT_FILE" 2>/dev/null)"
  case "$count" in ''|*[!0-9]*) count=0 ;; esac
fi
count=$((count + 1))
echo "$count" > "$COUNT_FILE" 2>/dev/null

if [ "$count" -ge 3 ]; then
  log "boot did not complete after $count attempts; disabling module"
  : > "$SAFE_FLAG" 2>/dev/null
  : > "$DISABLE_FLAG" 2>/dev/null
  exit 0
fi

log "boot attempt $count"
exit 0
