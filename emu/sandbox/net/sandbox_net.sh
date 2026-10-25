#!/usr/bin/env bash
# shellcheck disable=SC2119  # sbx_slots không tham số = mọi chip, cố ý
# Mạng riêng cho từng MÁY IoT (slot). Mỗi chip có SLOTS_PER_CHIP máy chạy song song, như CIC nhân bản block
# sandbox-worker-N trong docker-compose.yml (lý do: docs/.../cic_sandbox_doi_chieu.md mục "CIC chạy song song").
# Thiết kế: emu/sandbox/README.md mục 1, worker/CHANGES.md. Gọi qua setup/sandbox_env.sh hoặc trực tiếp:
#
#   sandbox_net.sh up      [slot...]   tạo / sửa lại netns (chạy lại nhiều lần không sao)
#   sandbox_net.sh down    [slot...]   xoá netns (không có slot: xoá mọi slot đang dùng + dọn bản cũ)
#   sandbox_net.sh verify  [slot...]   kiểm cấu hình, không đổi gì (-q: chỉ mã thoát)
#   sandbox_net.sh probe   [slot...]   KIỂM THẬT luật cô lập (máy dò gắn vào br0 ở vị trí máy IoT, thử kết nối)
#   sandbox_net.sh sim-up  [slot...]   bật mạng giả (INetSim + DNS giả) trong netns gateway của slot
#   sandbox_net.sh sim-down [slot...] [--save THƯ_MỤC]
#                                      tắt mạng giả, trở lại cô lập; --save chép log INetSim/DNS vào THƯ_MỤC
#   sandbox_net.sh sim-info            in 1 dòng JSON: phiên bản INetSim/dnsmasq, dịch vụ, cổng REDIRECT
#   sandbox_net.sh agent-up | agent-down [slot...]   mở / đóng cổng forwarder có sẵn trong máy IoT (tail | nc)
#                                      tới bộ thu trên IP worker, chỉ trong lượt chạy bật forwarder
#   sandbox_net.sh status
#
# slot: chip (arm = máy 1) hoặc chip-k (arm-2 = máy 2). Không có slot: mọi slot theo SLOTS_PER_CHIP.
#
# Mỗi máy có 2 network namespace:
#   sbx-<slot>  : eth0(veth)─┐
#                 tap0(QEMU)─┴─ br0 192.168.<n>.2/24 (= worker), máy IoT 192.168.<n>.3, route mặc định qua .1
#   sbxg-<slot> : gw0 192.168.<n>.1/24  (đầu kia của veth) — "phía Internet". Mặc định DROP hết (cô lập).
#                 Khi sim-up: chạy INetSim + DNS giả, REDIRECT mọi gói máy IoT gửi ra vào các dịch vụ giả này.
#   n = SBX_NET[chip] + 4*(k-1), nên subnet không trùng nhau (arm 60, arm-2 64, arm-3 68, ...).
#
# Cô lập: máy IoT đi qua gateway .1 là sang netns sbxg, một ngõ cụt — không có route ra Ubuntu, ra mạng thật, hay
# sang máy IoT khác. Khác bản cũ (gateway .1 nằm trên Ubuntu, chặn bằng luật SBX-ISO ở host): giờ Ubuntu KHÔNG có
# card nào trong các subnet này, nên máy IoT không có đường chạm tới host. INetSim chỉ là dịch vụ trong ngõ cụt đó.
#   Luật (kiểm bằng `probe`):
#   - sbx-<slot> (SBX-VM): gói vào br0 chỉ tới được cổng worker (TCP 8011); IPv6 tắt.
#   - sbxg-<slot> (SBX-GW): cô lập → DROP mọi gói vào; sim → REDIRECT về dịch vụ giả nghe trên .1 (không forward đi đâu).
set -euo pipefail

# shellcheck source=emu/sandbox/setup/lib.sh
. "$(cd "$(dirname "${BASH_SOURCE[0]}")/../setup" && pwd)/lib.sh"

if [ "$(id -u)" -ne 0 ]; then
  exec sudo bash "${BASH_SOURCE[0]}" "$@"
fi

QUIET=0
NS_CHAIN="SBX-VM"      # trong sbx-<slot>: lọc gói vào br0 (tới chính worker)
BR_CHAIN="SBX-BR"      # trong sbx-<slot>: lọc gói đi QUA br0 (khi kernel có br_netfilter)
GW_CHAIN="SBX-GW"      # trong sbxg-<slot>: cô lập / cho dịch vụ giả
GWO_CHAIN="SBX-GWO"    # trong sbxg-<slot>: gateway không tự mở kết nối nào

# Cổng dịch vụ INetSim nghe sẵn (REDIRECT giữ nguyên cổng). Phần còn lại dồn vào dummy (cổng 1).
INETSIM_TCP_PORTS="21,25,80,110,443,6667"
INETSIM_UDP_PORTS="69,123"
INETSIM_DUMMY_PORT=1
# Forwarder có sẵn trong máy IoT: `tail -F /strace.log | nc <IP worker> 8012`, `tail -c +1 -F /sar.out | nc ... 8013`.
# Bộ thu (cli/rt_collect.py) nghe trong netns sbx-<slot> trên IP worker. Lượt thường: 2 cổng này DROP như mọi cổng khác.
AGENT_PORTS="8012:8013"

# Bản cũ đặt gateway .1 trên Ubuntu và chặn bằng chuỗi SBX-ISO ở host. Giờ host không có card nào trong các subnet
# này nên chuỗi đó thừa: gỡ đi khi up/down để iptables của Ubuntu sạch.
legacy_root_rules_down() {
  local t
  for t in iptables ip6tables; do
    while $t -D INPUT   -i sbx-+ -j SBX-ISO 2>/dev/null; do :; done
    while $t -D FORWARD -i sbx-+ -j SBX-ISO 2>/dev/null; do :; done
    while $t -D FORWARD -o sbx-+ -j SBX-ISO 2>/dev/null; do :; done
    $t -F SBX-ISO 2>/dev/null || true
    $t -X SBX-ISO 2>/dev/null || true
  done
}

# ---------------------------------------------------------------- 1 netns gateway (sbxg-<slot>)
gw_rules_isolated() {   # gw_rules_isolated <tên mảng lệnh netns>: đóng cổng — không nhận, không nat
  local -n g="$1"
  "${g[@]}" iptables -t nat -F 2>/dev/null || true
  "${g[@]}" iptables -N "$GW_CHAIN" 2>/dev/null || true
  "${g[@]}" iptables -F "$GW_CHAIN"
  "${g[@]}" iptables -A "$GW_CHAIN" -i lo -j ACCEPT
  "${g[@]}" iptables -A "$GW_CHAIN" -j DROP
}
gw_rules_base() {   # luật luôn có, kể cả lúc mạng giả bật
  local -n g="$1"
  "${g[@]}" iptables -N "$GW_CHAIN" 2>/dev/null || true
  while "${g[@]}" iptables -D INPUT -j "$GW_CHAIN" 2>/dev/null; do :; done
  "${g[@]}" iptables -I INPUT 1 -j "$GW_CHAIN"
  # INetSim/dnsmasq chỉ được TRẢ LỜI, không tự kết nối tới worker .2 hay máy IoT
  "${g[@]}" iptables -N "$GWO_CHAIN" 2>/dev/null || true
  "${g[@]}" iptables -F "$GWO_CHAIN"
  "${g[@]}" iptables -A "$GWO_CHAIN" -o lo -j ACCEPT
  "${g[@]}" iptables -A "$GWO_CHAIN" -m conntrack --ctstate ESTABLISHED,RELATED -j ACCEPT
  "${g[@]}" iptables -A "$GWO_CHAIN" -j DROP
  while "${g[@]}" iptables -D OUTPUT -j "$GWO_CHAIN" 2>/dev/null; do :; done
  "${g[@]}" iptables -I OUTPUT 1 -j "$GWO_CHAIN"
  "${g[@]}" iptables -P FORWARD DROP
}

up_gw() {
  local c="$1" ns gns gw
  ns="$(sbx_ns "$c")"; gns="$(sbx_gns "$c")"; gw="$(sbx_gw "$c")"
  # như netns máy: file còn mà namespace đã mất → xoá rồi tạo lại
  if ip netns list 2>/dev/null | grep -E "^$gns( |$)" >/dev/null && ! ip netns exec "$gns" true 2>/dev/null; then
    ip netns del "$gns" 2>/dev/null || rm -f "/run/netns/$gns"
  fi
  ip netns list 2>/dev/null | grep -E "^$gns( |$)" >/dev/null || ip netns add "$gns"
  local gx=(ip netns exec "$gns")
  ns_ipv6_off "$gns"
  ip -n "$gns" link set lo up
  # Cặp veth: gw0 trong sbxg ↔ eth0 trong sbx-<slot> (ghép vào br0 ở up_chip)
  if ip -n "$gns" link show gw0 >/dev/null 2>&1 && ! ip -n "$ns" link show eth0 >/dev/null 2>&1; then
    ip -n "$gns" link del gw0
  fi
  if ! ip -n "$gns" link show gw0 >/dev/null 2>&1; then
    ip -n "$ns" link del eth0 2>/dev/null || true
    ip -n "$gns" link add gw0 type veth peer name eth0 netns "$ns"
  fi
  ip -n "$gns" addr replace "$gw/24" dev gw0
  ip -n "$gns" link set gw0 up
  "${gx[@]}" sysctl -qw net.ipv4.ip_forward=0
  gw_rules_base gx
  # Đang chạy mẫu với mạng giả (vd ensure_net gọi up giữa chừng) thì không đóng cổng
  sim_running "$c" || gw_rules_isolated gx
}

# ---------------------------------------------------------------- 1 netns máy IoT (sbx-<slot>)
ns_ipv6_off() {   # kernel không có IPv6 thì thôi
  ip netns exec "$1" sh -c '[ ! -d /proc/sys/net/ipv6 ] || sysctl -qw net.ipv6.conf.all.disable_ipv6=1 net.ipv6.conf.default.disable_ipv6=1'
}

chip_busy() {   # QEMU hoặc analysis.py của slot đang chạy?
  local c="$1" lock="$SBX_VAR/tmp/$1/sandbox_worker.lock"
  [ -e "$lock" ] && ! flock -n "$lock" true 2>/dev/null && return 0
  ip netns pids "$(sbx_ns "$c")" 2>/dev/null | xargs -r -I{} cat /proc/{}/comm 2>/dev/null | grep '^qemu-system' >/dev/null && return 0
  return 1
}

up_chip() {
  local c="$1" ns gw wip uid
  ns="$(sbx_ns "$c")"; gw="$(sbx_gw "$c")"; wip="$(sbx_wip "$c")"
  uid="$(id -u "$SBX_USER")"
  say "  $c: netns $ns (br0 $wip/24, máy IoT $(sbx_vmip "$c")) + gateway $(sbx_gns "$c") ($gw), tap0 user $SBX_USER"

  # File /run/netns/<ns> còn nhưng namespace đã mất (khởi động lại mà /run không bị xoá): xoá rồi tạo lại
  if ip netns list 2>/dev/null | grep -E "^$ns( |$)" >/dev/null && ! ip netns exec "$ns" true 2>/dev/null; then
    ip netns del "$ns" 2>/dev/null || rm -f "/run/netns/$ns"
  fi
  ip netns list | grep -E "^$ns( |$)" >/dev/null || ip netns add "$ns"
  local nx=(ip netns exec "$ns")
  ns_ipv6_off "$ns"
  ip -n "$ns" link set lo up

  up_gw "$c"      # tạo gateway netns + đầu eth0 của veth trong ns này

  ip -n "$ns" link show eth0 >/dev/null 2>&1 || die "$c: thiếu eth0 trong $ns sau up_gw"
  ip -n "$ns" link set eth0 up

  # tap0 phải thuộc user chạy QEMU (không chạy QEMU bằng root)
  if ip -n "$ns" link show tap0 >/dev/null 2>&1; then
    if [ "$("${nx[@]}" cat /sys/class/net/tap0/owner 2>/dev/null)" != "$uid" ]; then
      chip_busy "$c" && die "tap0 của $ns thuộc user khác nhưng $c đang chạy. Dừng rồi chạy lại."
      ip -n "$ns" link del tap0
    fi
  fi
  ip -n "$ns" link show tap0 >/dev/null 2>&1 || ip -n "$ns" tuntap add dev tap0 mode tap user "$SBX_USER"
  ip -n "$ns" link show br0  >/dev/null 2>&1 || ip -n "$ns" link add br0 type bridge
  ip -n "$ns" link set tap0 master br0
  ip -n "$ns" link set eth0 master br0
  ip -n "$ns" link set tap0 up
  ip -n "$ns" link set br0 up
  ip -n "$ns" addr replace "$wip/24" brd + dev br0
  ip -n "$ns" route replace default via "$gw" dev br0

  # Luật trong netns máy IoT: gói từ br0 chỉ được tới cổng worker.
  "${nx[@]}" iptables -N "$NS_CHAIN" 2>/dev/null || true
  "${nx[@]}" iptables -F "$NS_CHAIN"
  "${nx[@]}" iptables -A "$NS_CHAIN" -m conntrack --ctstate ESTABLISHED,RELATED -j ACCEPT
  "${nx[@]}" iptables -A "$NS_CHAIN" -p tcp --dport "$SBX_WORKER_PORT" -j ACCEPT
  "${nx[@]}" iptables -A "$NS_CHAIN" -j DROP
  while "${nx[@]}" iptables -D INPUT -i br0 -j "$NS_CHAIN" 2>/dev/null; do :; done
  "${nx[@]}" iptables -I INPUT 1 -i br0 -j "$NS_CHAIN"
  # Gói đi QUA br0: chỉ ra eth0 (tới gateway) và gói trả lời từ eth0 về. Không có br_netfilter thì kernel không
  # đưa gói bridge qua iptables (luật này không khớp gì), khi đó gateway tự DROP/không tự mở kết nối vẫn giữ cô lập.
  # Lưu ý: luật physdev làm kernel nạp module br_netfilter.
  "${nx[@]}" iptables -N "$BR_CHAIN" 2>/dev/null || true
  "${nx[@]}" iptables -F "$BR_CHAIN"
  "${nx[@]}" iptables -A "$BR_CHAIN" -m physdev --physdev-is-bridged --physdev-out eth0 -j ACCEPT
  "${nx[@]}" iptables -A "$BR_CHAIN" -m physdev --physdev-is-bridged --physdev-in eth0 -m conntrack --ctstate ESTABLISHED,RELATED -j ACCEPT
  "${nx[@]}" iptables -A "$BR_CHAIN" -j DROP
  while "${nx[@]}" iptables -D FORWARD -j "$BR_CHAIN" 2>/dev/null; do :; done
  "${nx[@]}" iptables -I FORWARD 1 -j "$BR_CHAIN"
  "${nx[@]}" iptables -P FORWARD DROP
  "${nx[@]}" ip6tables -P INPUT DROP 2>/dev/null || true
  "${nx[@]}" ip6tables -P FORWARD DROP 2>/dev/null || true
  "${nx[@]}" sysctl -qw net.ipv4.ip_forward=0

  sbx_mkdir "$SBX_VAR/tmp/$c"
  chmod 700 "$SBX_VAR/tmp/$c"
}

down_chip() {
  local c="$1" ns gns
  ns="$(sbx_ns "$c")"; gns="$(sbx_gns "$c")"
  if chip_busy "$c"; then
    [ "${FORCE:-0}" = "1" ] || die "$c đang chạy (QEMU hoặc analysis.py). Dừng trước, hoặc thêm --force."
    ip netns pids "$ns" 2>/dev/null | xargs -r kill 2>/dev/null || true
    sleep 1
  fi
  sim_down_chip "$c" 2>/dev/null || true
  ip netns del "$ns" 2>/dev/null || true
  ip netns del "$gns" 2>/dev/null || true
  ip link del "$(sbx_hveth "$c")" 2>/dev/null || true   # dọn veth phía Ubuntu của bản cũ nếu còn
  say "  đã xoá $ns + $gns"
}

# ---------------------------------------------------------------- mạng giả INetSim (trong sbxg-<slot>)
inetsim_conf() {   # inetsim_conf <bind-ip> <dns-ip>
  cat <<EOF
# Sinh bởi sandbox_net.sh, đừng sửa tay. Mạng giả cho 1 máy IoT (INetSim bind $1).
# DNS do dnsmasq lo (INetSim 1.3.2 + Net::DNS mới không bind được cổng 53), nên KHÔNG start_service dns ở đây.
service_bind_address $1
dns_default_ip $2
dummy_tcp_bind_port $INETSIM_DUMMY_PORT
dummy_udp_bind_port $INETSIM_DUMMY_PORT
create_reports yes
start_service http
start_service https
start_service smtp
start_service pop3
start_service ftp
start_service tftp
start_service irc
start_service ntp
start_service finger
start_service time_tcp
start_service time_udp
start_service daytime_tcp
start_service daytime_udp
start_service echo_tcp
start_service echo_udp
start_service discard_tcp
start_service discard_udp
start_service quotd_tcp
start_service quotd_udp
start_service chargen_tcp
start_service chargen_udp
start_service dummy_tcp
start_service dummy_udp
EOF
}

# Log ở /var/log/inetsim/... (thuộc user inetsim): dịch vụ INetSim chạy bằng user đó, không vào được ~ (Ubuntu 24.04
# để thư mục nhà quyền 750). pid + cấu hình ở /run/iot-sandbox/<slot>. `sim-down --save` chép log về thư mục kết quả.
sim_log() { echo "/var/log/inetsim/iot-sandbox/$1"; }
sim_run() { echo "/run/iot-sandbox/$1"; }

sim_running() {   # có tiến trình inetsim của slot này không
  local pf; pf="$(sim_run "$1")/inetsim.pid"
  [ -r "$pf" ] && kill -0 "$(cat "$pf")" 2>/dev/null
}

sim_up_chip() {
  local c="$1" gns gw d r
  gns="$(sbx_gns "$c")"; gw="$(sbx_gw "$c")"
  ip netns list | grep -E "^$gns( |$)" >/dev/null || die "$c: chưa có gateway netns $gns. Chạy: sandbox_net.sh up $c"
  if ! command -v inetsim >/dev/null || ! id inetsim >/dev/null 2>&1; then die "Chưa cài inetsim (sandbox check cài gói)."; fi
  sim_running "$c" && sim_down_chip "$c"      # lần trước chưa tắt: tắt hẳn để log mỗi mẫu riêng
  d="$(sim_log "$c")"; r="$(sim_run "$c")"
  rm -rf "$d"
  install -d -o inetsim -g inetsim -m 2770 "$d" "$d/report"
  install -d -m 700 "$r"
  inetsim_conf "$gw" "$gw" > "$r/inetsim.conf"

  local gxs=(ip netns exec "$gns")
  # DNS giả: trả .1 cho MỌI tên (dnsmasq, không có upstream). Máy IoT đặt resolv.conf 8.8.8.8 → REDIRECT về đây.
  command -v dnsmasq >/dev/null || die "Chưa cài dnsmasq-base (sandbox check cài gói)."
  "${gxs[@]}" dnsmasq --conf-file=/dev/null --bind-interfaces --listen-address="$gw" --port=53 \
      --no-resolv --no-hosts --no-poll --address="/#/$gw" \
      --pid-file="$r/dnsmasq.pid" --log-facility="$d/dns.log" --log-queries \
      --user=inetsim --group=inetsim || die "$c: dnsmasq không chạy được trong $gns"
  # INetSim: các dịch vụ TCP/UDP giả, bind .1
  "${gxs[@]}" env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin setsid inetsim \
      --config="$r/inetsim.conf" --log-dir="$d" --report-dir="$d/report" \
      --data-dir=/var/lib/inetsim --pidfile="$r/inetsim.pid" --session="$c" \
      >"$d/inetsim.out" 2>&1 </dev/null &
  # Chờ dịch vụ nghe thật (INetSim fork từng dịch vụ mất vài giây): DNS 53, HTTP 80, dummy.
  local tries=0
  until "${gxs[@]}" ss -lnt | grep -q "$gw:80 " && "${gxs[@]}" ss -lnt | grep -q "$gw:$INETSIM_DUMMY_PORT " \
        && "${gxs[@]}" ss -lnu | grep -q "$gw:53 "; do
    tries=$((tries + 1))
    if [ $tries -gt 50 ]; then
      sed 's/^/    /' "$d/inetsim.out" >&2
      sim_down_chip "$c"
      die "$c: mạng giả không lên đủ dịch vụ sau 15 s (xem $d/inetsim.out)"
    fi
    sleep 0.3
  done

  # REDIRECT: mọi gói máy IoT gửi ra (vào gw0) đổ vào dịch vụ giả nghe trên .1 trong netns này.
  "${gxs[@]}" iptables -t nat -F
  "${gxs[@]}" iptables -t nat -A PREROUTING -i gw0 -p udp --dport 53 -j REDIRECT --to-ports 53
  "${gxs[@]}" iptables -t nat -A PREROUTING -i gw0 -p tcp --dport 53 -j REDIRECT --to-ports 53
  "${gxs[@]}" iptables -t nat -A PREROUTING -i gw0 -p tcp -m multiport --dports "$INETSIM_TCP_PORTS" -j REDIRECT
  "${gxs[@]}" iptables -t nat -A PREROUTING -i gw0 -p udp -m multiport --dports "$INETSIM_UDP_PORTS" -j REDIRECT
  "${gxs[@]}" iptables -t nat -A PREROUTING -i gw0 -p tcp -j REDIRECT --to-ports "$INETSIM_DUMMY_PORT"
  "${gxs[@]}" iptables -t nat -A PREROUTING -i gw0 -p udp -j REDIRECT --to-ports "$INETSIM_DUMMY_PORT"
  "${gxs[@]}" iptables -t nat -A PREROUTING -i gw0 -p icmp -j DNAT --to-destination "$gw"
  # Cho gói (đã REDIRECT về .1) vào được dịch vụ giả; vẫn không forward đi đâu.
  "${gxs[@]}" iptables -F "$GW_CHAIN"
  "${gxs[@]}" iptables -A "$GW_CHAIN" -j ACCEPT
  say "  $c: mạng giả BẬT (INetSim + DNS giả trên $gw, log $d)"
}

sim_down_chip() {   # sim_down_chip <slot> [thư mục lưu log]
  local c="$1" save="${2:-}" gns d r gxs
  gns="$(sbx_gns "$c")"; d="$(sim_log "$c")"; r="$(sim_run "$c")"
  if ip netns list | grep -E "^$gns( |$)" >/dev/null; then
    gxs=(ip netns exec "$gns")
    gw_rules_isolated gxs       # đóng cổng trước (DROP + xoá nat), rồi mới dừng dịch vụ
  fi
  local was=0
  sim_running "$c" && was=1
  local pf
  for pf in "$r/inetsim.pid" "$r/dnsmasq.pid"; do
    if [ -r "$pf" ]; then kill -TERM "$(cat "$pf")" 2>/dev/null || true; fi
  done
  # chờ INetSim dừng hẳn (ghi report), tối đa 10 s; còn sót tiến trình nào trong netns gateway thì kill -9
  local t=0; while sim_running "$c" && [ $t -lt 50 ]; do sleep 0.2; t=$((t + 1)); done
  ip netns pids "$gns" 2>/dev/null | xargs -r kill -9 2>/dev/null || true
  rm -f "$r/inetsim.pid" "$r/dnsmasq.pid"
  if [ -n "$save" ] && [ -d "$d" ]; then
    sbx_mkdir "$save"
    cp -r "$d/." "$save/"
    chown -R "$SBX_USER:" "$save"
  fi
  [ $was = 1 ] && say "  $c: mạng giả TẮT (cô lập trở lại)${save:+, log → $save}"
  return 0
}

# ---------------------------------------------------------------- kiểm cấu hình (không đổi gì)
VERIFY_FAIL=0
vchk() {
  local d="$1"; shift
  if "$@" >/dev/null 2>&1; then [ "$QUIET" = 1 ] || ok "$d"
  else VERIFY_FAIL=1; [ "$QUIET" = 1 ] || bad "$d"; fi
}
# grep đọc hết đầu vào (không -q): -q thoát ở dòng khớp đầu tiên, lệnh trước ghi tiếp thì bị SIGPIPE → pipefail báo
# hỏng giả (gặp ở "route mặc định" khi nhiều worker cùng bật).
has_line() { local pat="$1"; shift; "$@" 2>/dev/null | grep -E -- "$pat" >/dev/null; }

# Luật mở cổng forwarder: đúng IP máy IoT → đúng IP worker, TCP 8012–8013, chèn trước luật DROP của $NS_CHAIN.
agent_rule() { echo "-s $(sbx_vmip "$1")/32 -d $(sbx_wip "$1")/32 -p tcp -m tcp --dport $AGENT_PORTS -j ACCEPT"; }
agent_on() { [ -e "$(sim_run "$1")/agent" ]; }
agent_up_chip() {
  local c="$1" ns; ns="$(sbx_ns "$c")"
  ip netns list | grep -E "^$ns( |$)" >/dev/null || die "$c: chưa có netns $ns. Chạy: sandbox_net.sh up $c"
  # shellcheck disable=SC2046
  while ip netns exec "$ns" iptables -D "$NS_CHAIN" $(agent_rule "$c") 2>/dev/null; do :; done
  # shellcheck disable=SC2046
  ip netns exec "$ns" iptables -I "$NS_CHAIN" 2 $(agent_rule "$c")
  install -d -m 700 "$(sim_run "$c")"; : > "$(sim_run "$c")/agent"
  info "  $c: mở cổng forwarder $(sbx_vmip "$c") → $(sbx_wip "$c"):${AGENT_PORTS/:/–}"
}
agent_down_chip() {
  local c="$1" ns; ns="$(sbx_ns "$c")"
  # shellcheck disable=SC2046
  while ip netns exec "$ns" iptables -D "$NS_CHAIN" $(agent_rule "$c") 2>/dev/null; do :; done
  rm -f "$(sim_run "$c")/agent"
}

# shellcheck disable=SC2086
verify_chip() {
  local c="$1" ns gns gw wip uid
  ns="$(sbx_ns "$c")"; gns="$(sbx_gns "$c")"; gw="$(sbx_gw "$c")"; wip="$(sbx_wip "$c")"
  uid="$(id -u "$SBX_USER")"
  if ! ip netns list | grep -E "^$ns( |$)" >/dev/null || ! ip netns exec "$ns" true 2>/dev/null; then
    VERIFY_FAIL=1; [ "$QUIET" = 1 ] || bad "$c: chưa có netns $ns (hoặc netns hỏng)"; return
  fi
  if ! ip netns list | grep -E "^$gns( |$)" >/dev/null || ! ip netns exec "$gns" true 2>/dev/null; then
    VERIFY_FAIL=1; [ "$QUIET" = 1 ] || bad "$c: chưa có gateway netns $gns"; return
  fi
  local nxs="ip netns exec $ns" gxv="ip netns exec $gns"
  vchk "$c: gateway $gns có $gw/24" has_line "inet $gw/24" ip -n "$gns" addr show dev gw0 up
  vchk "$c: gateway tắt IPv6" $gxv sh -c '[ ! -d /proc/sys/net/ipv6 ] || grep -qx 1 /proc/sys/net/ipv6/conf/all/disable_ipv6'
  vchk "$c: gateway không forward" has_line '^0$' $gxv sysctl -n net.ipv4.ip_forward
  vchk "$c: eth0 và tap0 nằm trong br0" bash -c "ip -n $ns -o link show master br0 | grep -c -E ': (eth0|tap0)@?' | grep -qx 2"
  vchk "$c: chỉ có lo, eth0, tap0, br0 trong netns" bash -c "[ \"\$(ip -n $ns -o link | awk -F': ' '{sub(/@.*/,\"\",\$2); print \$2}' | sort | tr '\n' ' ')\" = 'br0 eth0 lo tap0 ' ]"
  vchk "$c: br0 có $wip/24" has_line "inet $wip/24" ip -n "$ns" addr show dev br0 up
  vchk "$c: route mặc định qua $gw" has_line "^default via $gw dev br0" ip -n "$ns" route
  vchk "$c: tap0 thuộc user $SBX_USER" has_line "^$uid\$" $nxs cat /sys/class/net/tap0/owner
  vchk "$c: IPv6 tắt trong netns" $nxs sh -c '[ ! -d /proc/sys/net/ipv6 ] || grep -qx 1 /proc/sys/net/ipv6/conf/all/disable_ipv6'
  vchk "$c: INPUT -i br0 → $NS_CHAIN ở đầu chuỗi" bash -c "$nxs iptables -S INPUT | sed -n 2p | grep -qx -- '-A INPUT -i br0 -j $NS_CHAIN'"
  local want_vm="-A $NS_CHAIN -m conntrack --ctstate RELATED,ESTABLISHED -j ACCEPT|" ports="$SBX_WORKER_PORT"
  if agent_on "$c"; then want_vm="$want_vm-A $NS_CHAIN $(agent_rule "$c")|"; ports="$ports + forwarder ${AGENT_PORTS/:/–} (đang bật)"; fi
  want_vm="$want_vm-A $NS_CHAIN -p tcp -m tcp --dport $SBX_WORKER_PORT -j ACCEPT|-A $NS_CHAIN -j DROP|"
  vchk "$c: $NS_CHAIN chỉ mở cổng $ports" bash -c "[ \"\$($nxs iptables -S $NS_CHAIN | tail -n +2 | tr '\n' '|')\" = '$want_vm' ]"
  vchk "$c: không chuyển tiếp gói trong netns" has_line '^0$' $nxs sysctl -n net.ipv4.ip_forward
  vchk "$c: FORWARD → $BR_CHAIN ở đầu chuỗi" bash -c "$nxs iptables -S FORWARD | sed -n 2p | grep -qx -- '-A FORWARD -j $BR_CHAIN'"
  vchk "$c: $BR_CHAIN chỉ cho qua bridge tới gateway (eth0) + gói trả lời" bash -c "[ \"\$($nxs iptables -S $BR_CHAIN | tail -n +2 | tr '\n' '|')\" = '-A $BR_CHAIN -m physdev --physdev-out eth0 --physdev-is-bridged -j ACCEPT|-A $BR_CHAIN -m physdev --physdev-in eth0 --physdev-is-bridged -m conntrack --ctstate RELATED,ESTABLISHED -j ACCEPT|-A $BR_CHAIN -j DROP|' ]"
  vchk "$c: gateway không tự mở kết nối ($GWO_CHAIN)" bash -c "[ \"\$($gxv iptables -S $GWO_CHAIN | tail -n +2 | tr '\n' '|')\" = '-A $GWO_CHAIN -o lo -j ACCEPT|-A $GWO_CHAIN -m conntrack --ctstate RELATED,ESTABLISHED -j ACCEPT|-A $GWO_CHAIN -j DROP|' ]"
  if sim_running "$c"; then
    vchk "$c: mạng giả đang bật: $GW_CHAIN cho vào dịch vụ giả" bash -c "[ \"\$($gxv iptables -S $GW_CHAIN | tail -n +2 | tr '\n' '|')\" = '-A $GW_CHAIN -j ACCEPT|' ]"
  else
    vchk "$c: gateway cô lập ($GW_CHAIN DROP, không nat)" bash -c "[ \"\$($gxv iptables -S $GW_CHAIN | tail -n +2 | tr '\n' '|')\" = '-A $GW_CHAIN -i lo -j ACCEPT|-A $GW_CHAIN -j DROP|' ] && [ -z \"\$($gxv iptables -t nat -S PREROUTING | tail -n +2)\" ]"
  fi
}

# ---------------------------------------------------------------- kiểm thật bằng máy dò
# Chạy ở trạng thái CÔ LẬP (sim tắt): máy dò ở vị trí máy IoT chỉ được tới cổng worker, không tới gateway/Internet.
PROBE_FAIL=0
PROBE_CLEAN=()
probe_cleanup() {
  local e pns ns pv
  for e in "${PROBE_CLEAN[@]}"; do
    IFS='|' read -r pns ns pv <<< "$e"
    ip netns del "$pns" 2>/dev/null || true
    ip -n "$ns" link del "$pv" 2>/dev/null || true
  done
  PROBE_CLEAN=()
}
trap probe_cleanup EXIT
probe_tcp() {
  local rc=0
  ip netns exec "$1" timeout 3 bash -c "exec 3<>/dev/tcp/$2/$3" 2>/dev/null || rc=$?
  if [ $rc -eq 124 ]; then echo blocked; else echo open; fi
}
probe_ping() {
  if ip netns exec "$1" ping -n -c1 -W2 "$2" >/dev/null 2>&1; then echo open; else echo blocked; fi
}

probe_chip() {
  local c="$1" ns pns="sbxp-$1" pv="sbxq-$1" gw wip pip n
  ns="$(sbx_ns "$c")"; gw="$(sbx_gw "$c")"; wip="$(sbx_wip "$c")"; n="$(sbx_subnet "$c")"; pip="192.168.$n.250"
  if ! ip netns list | grep -E "^$ns( |$)" >/dev/null; then bad "$c: chưa có netns $ns, không kiểm được"; PROBE_FAIL=1; return; fi
  if chip_busy "$c"; then warn "$c: đang chạy mẫu, bỏ qua kiểm thật lần này"; PROBE_FAIL=1; return; fi
  if sim_running "$c"; then warn "$c: mạng giả đang bật, bỏ qua (probe chỉ kiểm lúc cô lập). Tắt: sandbox_net.sh sim-down $c"; PROBE_FAIL=1; return; fi

  ip netns del "$pns" 2>/dev/null || true
  ip -n "$ns" link del "$pv" 2>/dev/null || true
  ip netns add "$pns"
  PROBE_CLEAN+=("$pns|$ns|$pv")
  ns_ipv6_off "$pns"
  ip -n "$ns" link add "$pv" type veth peer name eth0 netns "$pns"
  ip -n "$ns" link set "$pv" master br0
  ip -n "$ns" link set "$pv" up
  ip -n "$pns" link set lo up
  ip -n "$pns" link set eth0 up
  ip -n "$pns" addr add "$pip/24" dev eth0
  ip -n "$pns" route add default via "$gw"
  sleep 1

  local tests=() o
  tests+=("tới cổng worker $wip:$SBX_WORKER_PORT|tcp|$wip|$SBX_WORKER_PORT|open")
  tests+=("cổng khác của worker ($wip:22)|tcp|$wip|22|blocked")
  tests+=("ping worker $wip|ping|$wip||blocked")
  tests+=("gateway .1 ($gw:22)|tcp|$gw|22|blocked")
  tests+=("ping gateway ($gw)|ping|$gw||blocked")
  local hip="${HOSTONLY_IP%/*}"
  [ -n "$hip" ] && tests+=("Ubuntu qua IP Host-only ($hip:22)|tcp|$hip|22|blocked")
  local d
  for d in $(sbx_slots); do
    [ "$d" = "$c" ] && continue
    tests+=("máy khác: worker $d ($(sbx_wip "$d"):$SBX_WORKER_PORT)|tcp|$(sbx_wip "$d")|$SBX_WORKER_PORT|blocked")
  done
  tests+=("Internet: 8.8.8.8:53 (TCP)|tcp|8.8.8.8|53|blocked")
  tests+=("Internet: 1.1.1.1:443|tcp|1.1.1.1|443|blocked")
  tests+=("Internet: ping 8.8.8.8|ping|8.8.8.8||blocked")

  local tmp i=0; tmp="$(mktemp -d)"
  for o in "${tests[@]}"; do
    IFS='|' read -r _ kind dst port _ <<< "$o"
    if [ "$kind" = tcp ]; then probe_tcp "$pns" "$dst" "$port" > "$tmp/$i" &
    else probe_ping "$pns" "$dst" > "$tmp/$i" & fi
    i=$((i + 1))
  done
  wait
  local arp_ok=0
  ip -n "$pns" neigh show "$gw" | grep -E 'lladdr' >/dev/null && arp_ok=1

  i=0
  local desc kind dst port want got
  for o in "${tests[@]}"; do
    IFS='|' read -r desc kind dst port want <<< "$o"
    got="$(cat "$tmp/$i")"; i=$((i + 1))
    local w="bị chặn"; [ "$want" = open ] && w="tới được"
    if [ "$got" = "$want" ]; then ok "$c: $desc: $w"
    else bad "$c: $desc: KHÔNG $w như yêu cầu"; PROBE_FAIL=1; fi
  done
  rm -rf "$tmp"
  probe_cleanup
  if [ $arp_ok = 1 ]; then ok "$c: đối chứng: máy dò ARP được gateway (đường mạng có thật, chặn là do luật)"
  else bad "$c: đối chứng: máy dò không ARP được gateway, kết quả trên không đáng tin"; PROBE_FAIL=1; fi
}

# ---------------------------------------------------------------- main
usage() { sed -n '3,19p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit "${1:-0}"; }

cmd="${1:-status}"; shift || true
FORCE=0
SAVE=""
ALL=0
slots=()
sbx_conf_load      # cần SLOTS_PER_CHIP trước khi mở rộng danh sách slot
while [ $# -gt 0 ]; do
  case "$1" in
    -q) QUIET=1 ;;
    --force) FORCE=1 ;;
    --save) SAVE="${2:-}"; [ -n "$SAVE" ] || die "--save cần thư mục"; shift ;;
    -h|--help) usage ;;
    *) sbx_is_slot "$1" || die "Không có máy '$1'. Chọn: chip (${SBX_CHIPS[*]}) hoặc chip-k (vd arm-2, k ≤ $SBX_MAX_SLOTS)"
       slots+=("$1") ;;
  esac
  shift
done
if [ ${#slots[@]} -eq 0 ]; then
  ALL=1
  if [ "$cmd" = down ]; then
    # down không ghi máy: xoá mọi máy đang có, kể cả máy thừa sau khi giảm SLOTS_PER_CHIP
    mapfile -t slots < <(ip netns list | awk '{print $1}' | sed -n 's/^sbxg\{0,1\}-//p' | sort -u \
                         | while read -r s; do sbx_is_slot "$s" && echo "$s"; done)
  else
    mapfile -t slots < <(sbx_slots)
  fi
fi
[ -n "$SBX_LOG" ] || sbx_log_open net

case "$cmd" in
  up)
    for t in ip iptables ip6tables flock; do command -v $t >/dev/null || die "Thiếu lệnh $t (gói iproute2 / iptables / util-linux)."; done
    [ -c /dev/net/tun ] || die "Không có /dev/net/tun: kernel thiếu module tun (thử: modprobe tun)."
    legacy_root_rules_down
    for c in "${slots[@]}"; do up_chip "$c"; done
    ;;
  down)
    for c in "${slots[@]}"; do down_chip "$c"; done
    [ "$ALL" = 1 ] && legacy_root_rules_down
    ;;
  verify)
    for c in "${slots[@]}"; do verify_chip "$c"; done
    exit $VERIFY_FAIL
    ;;
  probe)
    for t in ping timeout; do command -v $t >/dev/null || die "Thiếu lệnh $t (gói iputils-ping / coreutils), không kiểm thật được."; done
    # mọi máy cùng lúc (netns / subnet / tên veth riêng từng máy); mỗi máy ~4,5 s vì kết nối bị chặn phải chờ hết timeout
    # 3 s, lần lượt thì 12 máy mất ~53 s. In kết quả theo thứ tự máy
    ptmp="$(mktemp -d)"; pids=()
    for c in "${slots[@]}"; do
      ( trap probe_cleanup EXIT; probe_chip "$c"; exit $PROBE_FAIL ) > "$ptmp/$c" 2>&1 &
      pids+=($!)
    done
    rc=0
    for i in "${!slots[@]}"; do wait "${pids[$i]}" || rc=1; cat "$ptmp/${slots[$i]}"; done
    rm -rf "$ptmp"
    exit $rc
    ;;
  sim-up)
    for c in "${slots[@]}"; do sim_up_chip "$c"; done
    ;;
  sim-down)
    [ -z "$SAVE" ] || [ ${#slots[@]} -eq 1 ] || die "--save chỉ dùng với 1 máy"
    for c in "${slots[@]}"; do sim_down_chip "$c" "$SAVE"; done
    ;;
  agent-up)
    for c in "${slots[@]}"; do agent_up_chip "$c"; done
    ;;
  agent-down)
    for c in "${slots[@]}"; do agent_down_chip "$c"; done
    ;;
  sim-info)   # 1 dòng JSON mô tả mạng giả, sandbox.py ghi vào run.json (fake_net)
    svc="$(inetsim_conf x x | sed -n 's/^start_service //p' | sed 's/.*/"&"/' | paste -sd, - | sed 's/,/, /g')"
    printf '{"tool": "inetsim+dnsmasq", "inetsim": "%s", "dnsmasq": "%s", "services": [%s], "dns": "dnsmasq: mọi tên miền → .1", "redirect": {"tcp_ports": "%s", "udp_ports": "%s", "tcp_udp_khac": "dummy cổng %s", "icmp": "DNAT về .1"}}\n' \
      "$(dpkg-query -W -f='${Version}' inetsim 2>/dev/null)" "$(dpkg-query -W -f='${Version}' dnsmasq-base 2>/dev/null)" \
      "$svc" "$INETSIM_TCP_PORTS" "$INETSIM_UDP_PORTS" "$INETSIM_DUMMY_PORT"
    ;;
  status)
    for c in $(sbx_slots); do
      ns="$(sbx_ns "$c")"
      if ip netns list | grep -E "^$ns( |$)" >/dev/null; then
        s="có"; chip_busy "$c" && s="có, đang chạy"; sim_running "$c" && s="$s, mạng giả BẬT"
      else s="chưa có"; fi
      printf '  %-9s %-13s %-15s → máy IoT %-15s %s\n' "$c" "$ns" "$(sbx_wip "$c")" "$(sbx_vmip "$c")" "$s"
    done
    ;;
  *) usage 2 ;;
esac
