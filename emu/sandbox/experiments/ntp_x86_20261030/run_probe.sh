#!/usr/bin/env bash
# Boot máy x86 N lần (không mẫu) với mạng giả im lặng + DNS6 như lượt đo, ghi sysntpd theo thời gian (ntp_probe.py).
#   bash run_probe.sh [số lần=4] [giây theo dõi=240] [off] > ~/sandbox_var/tmp/ntp_probe_<ngày>.log
set -u
E=$(cd "$(dirname "$0")" && pwd); S=$E/../..
R=~/sandbox_var/responder.conf
cp -p "$R" "$R.before_run"; trap 'mv -f "$R.before_run" "$R"; sudo bash $S/net/sandbox_net.sh sim-down x86 >/dev/null' EXIT
echo "DNS_AAAA=nodata" >> "$R"
sudo systemctl stop iot-sandbox-worker@x86          # nhả máy x86 (worker CIC giữ khoá / tap0)
sudo bash $S/net/sandbox_net.sh sim-up x86 --silent
for i in $(seq "${1:-4}"); do
  echo "=== lần $i $(date '+%T')"
  sudo bash $S/cli/sandbox_worker.sh x86 --run python "$E/ntp_probe.py" "${2:-240}" ${3:-}
done
sudo systemctl start iot-sandbox-worker@x86
