#!/system/bin/sh
# Clears the boot-attempt counter once Android has really finished booting.
MODDIR="${0%/*}"
COUNT_FILE="$MODDIR/.dfs_boot_count"

(
  i=0
  while [ "$i" -lt 360 ]; do
    if [ "$(getprop sys.boot_completed 2>/dev/null)" = "1" ]; then
      rm -f "$COUNT_FILE"
      exit 0
    fi
    sleep 5
    i=$((i + 1))
  done
) >/dev/null 2>&1 &
