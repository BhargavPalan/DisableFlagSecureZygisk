#!/system/bin/sh
# Read-only load report: what is using CPU / memory right now. Changes nothing.
# Run:  su -c sh /data/adb/modules/disableflagsecure/loadreport.sh [battery]
W=8
T=/data/local/tmp/.dfs_lr
mkdir -p $T
# "pid jiffies" for every process (or thread of $1) using one bulk read
cpu() { cat $1 2>/dev/null | awk '{s=$0; sub(/^[0-9]+ \(.*\) /,"",s); split(s,f," "); print $1, f[12]+f[13]}'; }
echo "== Pressure (share of time tasks stalled, last 10s / 60s)"
for r in cpu memory io; do echo "$r: $(grep some /proc/pressure/$r | cut -d' ' -f2,3)"; done
echo "== Memory"
awk '/MemTotal|MemAvailable|SwapTotal|SwapFree/{printf "%s %d MB  ", $1, $2/1024} END{print ""}' /proc/meminfo
echo "processes: $(ls -d /proc/[0-9]* | wc -l)   swappiness: $(cat /proc/sys/vm/swappiness)"
SS=$(pidof system_server)
echo "== Sampling for ${W}s ..."
cpu "/proc/[0-9]*/stat" > $T/a; [ -n "$SS" ] && cpu "/proc/$SS/task/*/stat" > $T/sa
sleep $W
cpu "/proc/[0-9]*/stat" > $T/b; [ -n "$SS" ] && cpu "/proc/$SS/task/*/stat" > $T/sb
echo "== Busiest processes (percent of ONE core)"
awk -v W=$W 'NR==FNR{a[$1]=$2;next} ($1 in a){d=$2-a[$1]; if(d>W) print d, $1}' $T/a $T/b | sort -rn | head -10 | while read d p; do
  n=$(tr '\0' ' ' < /proc/$p/cmdline 2>/dev/null | cut -c1-50); [ -z "$n" ] && n="[$(cat /proc/$p/comm 2>/dev/null)]"
  echo "$((d / W))%  $n"
done
if [ -n "$SS" ]; then
  echo "== system_server busiest threads (percent of ONE core)"
  awk -v W=$W 'NR==FNR{a[$1]=$2;next} ($1 in a){d=$2-a[$1]; if(d>W) print d, $1}' $T/sa $T/sb | sort -rn | head -6 | while read d t; do
    echo "$((d / W))%  $(cat /proc/$SS/task/$t/comm 2>/dev/null)"
  done
fi
echo "== Largest swap users"
grep -H VmSwap /proc/[0-9]*/status 2>/dev/null | awk '$2>60000{split($1,a,"/"); print int($2/1024), a[3]}' | sort -rn | head -6 | while read m p; do
  echo "$m MB  $(tr '\0' ' ' < /proc/$p/cmdline 2>/dev/null | cut -c1-50)"
done
if [ "$1" = "battery" ]; then
  echo "== Battery drain since last charge (from batterystats)"
  dumpsys batterystats 2>/dev/null > $T/bs
  awk '/Estimated power use/{f=1} f&&/Computed drain/{print "total: " $0; exit}' $T/bs | sed 's/^ *//'
  awk '/Estimated power use/{f=1} f&&/^    (screen|cpu|mobile_radio|phone|audio|wakelock|sensors):/{print "  " $1, $2, "mAh"} /\(on battery, screen on\)/{exit}' $T/bs
  pm list packages -U 2>/dev/null | sed -E 's/package:([^ ]+) uid:([0-9]+)/\2 \1/' > $T/map
  echo "-- top apps (mAh)"
  grep -E "^  UID [a-z0-9]+: [0-9.]+ " $T/bs | awk '{gsub(":","",$2); print $3, $2}' | sort -rn | head -12 | while read p u; do
    case $u in u0a*) id=$((10000 + ${u#u0a}));; u999a*) id=$((99910000 + ${u#u999a}));; *) id=$u;; esac
    n=$(awk -v u=$id '$1==u{print $2; exit}' $T/map)
    [ "$id" = "1000" ] && n="Android system uid (system_server, powerkeeper, MIUI services...)"
    echo "$(printf %5.0f $p)  ${n:-system/native uid $u}"
  done
fi
rm -rf $T
