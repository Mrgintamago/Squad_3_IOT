#!/usr/bin/env bash
# 4 mạng riêng (network namespace) cho 4 máy IoT, dựng lại đúng trạng thái sau `run.sh` của worker CIC.
# Thiết kế: emu/sandbox/README.md mục 1, worker/CHANGES.md. Gọi qua setup/sandbox_env.sh hoặc trực tiếp:
#
#   sandbox_net.sh up     [chip...]   tạo / sửa lại netns (chạy lại nhiều lần không sao)
#   sandbox_net.sh down   [chip...]   xoá netns (không có chip: xoá cả 4 và luật iptables phía Ubuntu)
#   sandbox_net.sh verify [chip...]   kiểm cấu hình, không đổi gì (-q: chỉ mã thoát)
#   sandbox_net.sh probe  [chip...]   KIỂM THẬT luật cô lập: gắn 1 máy dò vào br0 ở vị trí của máy IoT, thử kết nối
#   sandbox_net.sh status
#
# Mỗi netns sbx-<chip>:
#   eth0 (đầu veth) ─┐
#   tap0 (QEMU)     ─┴─ br0 192.168.6x.2/24, route mặc định qua 192.168.6x.1
# Phía Ubuntu: sbx-<chip>-h 192.168.6x.1/24 (gateway của máy IoT), không chuyển tiếp đi đâu.
#
# Luật cô lập (kiểm bằng `probe`):
#   - Trong netns: gói vào br0 chỉ được tới cổng worker (TCP 8011); IPv6 tắt (giống container Docker).
#   - Phía Ubuntu: mọi gói vào/ra qua sbx-* bị DROP ở INPUT và FORWARD (IPv4 và IPv6), luật đứng đầu chuỗi.
#   Máy IoT vẫn ARP được .1 và gửi gói ra (như CIC ALLOW_VM_INTERNET=false), chỉ không có trả lời.
set -euo pipefail

# shellcheck source=emu/sandbox/setup/lib.sh
. "$(cd "$(dirname "${BASH_SOURCE[0]}")/../setup" && pwd)/lib.sh"

if [ "$(id -u)" -ne 0 ]; then
  exec sudo bash "${BASH_SOURCE[0]}" "$@"
fi

QUIET=0
ROOT_CHAIN="SBX-ISO"
NS_CHAIN="SBX-VM"

ipt_all() { iptables "$@" && ip6tables "$@"; }

# ---------------------------------------------------------------- luật phía Ubuntu (root namespace)
root_rules_up() {
  local t
  for t in iptables ip6tables; do
    $t -N "$ROOT_CHAIN" 2>/dev/null || true
    $t -F "$ROOT_CHAIN"
    $t -A "$ROOT_CHAIN" -j DROP
    # Xoá mọi bản cũ rồi chèn lên đầu chuỗi, để luật của Docker/ufw thêm sau không đứng trước.
    while $t -D INPUT   -i sbx-+ -j "$ROOT_CHAIN" 2>/dev/null; do :; done
    while $t -D FORWARD -i sbx-+ -j "$ROOT_CHAIN" 2>/dev/null; do :; done
    while $t -D FORWARD -o sbx-+ -j "$ROOT_CHAIN" 2>/dev/null; do :; done
    $t -I INPUT 1   -i sbx-+ -j "$ROOT_CHAIN"
    $t -I FORWARD 1 -i sbx-+ -j "$ROOT_CHAIN"
    $t -I FORWARD 1 -o sbx-+ -j "$ROOT_CHAIN"
  done
}

root_rules_down() {
  local t
  for t in iptables ip6tables; do
    while $t -D INPUT   -i sbx-+ -j "$ROOT_CHAIN" 2>/dev/null; do :; done
    while $t -D FORWARD -i sbx-+ -j "$ROOT_CHAIN" 2>/dev/null; do :; done
    while $t -D FORWARD -o sbx-+ -j "$ROOT_CHAIN" 2>/dev/null; do :; done
    $t -F "$ROOT_CHAIN" 2>/dev/null || true
    $t -X "$ROOT_CHAIN" 2>/dev/null || true
  done
}

# ---------------------------------------------------------------- 1 netns
ns_ipv6_off() {   # kernel không có IPv6 thì thôi
  ip netns exec "$1" sh -c '[ ! -d /proc/sys/net/ipv6 ] || sysctl -qw net.ipv6.conf.all.disable_ipv6=1 net.ipv6.conf.default.disable_ipv6=1'
}

chip_busy() {   # QEMU hoặc analysis.py của chip đang chạy?
  local c="$1" lock="$SBX_VAR/tmp/$1/sandbox_worker.lock"
  [ -e "$lock" ] && ! flock -n "$lock" true 2>/dev/null && return 0
  ip netns pids "$(sbx_ns "$c")" 2>/dev/null | xargs -r -I{} cat /proc/{}/comm 2>/dev/null | grep -q '^qemu-system' && return 0
  return 1
}

up_chip() {
  local c="$1" ns h gw wip uid
  ns="$(sbx_ns "$c")"; h="$(sbx_hveth "$c")"; gw="$(sbx_gw "$c")"; wip="$(sbx_wip "$c")"
  uid="$(id -u "$SBX_USER")"
  say "  netns $ns: br0 $wip/24, gateway $gw ($h), tap0 thuộc user $SBX_USER"

  # File /run/netns/<ns> còn nhưng namespace đã mất (khởi động lại mà /run không bị xoá): xoá rồi tạo lại
  if ip netns list | grep -qw "^$ns" && ! ip netns exec "$ns" true 2>/dev/null; then
    say "  $ns: netns cũ hỏng (còn file, mất namespace), tạo lại"
    ip netns del "$ns" 2>/dev/null || rm -f "/run/netns/$ns"
    ip link del "$h" 2>/dev/null || true
  fi
  ip netns list | grep -qw "^$ns" || ip netns add "$ns"
  local nx=(ip netns exec "$ns")
  # Tắt IPv6 trước khi có card: container Docker mặc định cũng tắt, và để br0 không gửi RS/MLD ra tap0 (lọt vào pcap).
  ns_ipv6_off "$ns"
  ip -n "$ns" link set lo up

  # veth: đầu sbx-<chip>-h ở Ubuntu, đầu kia là eth0 trong netns. Hỏng một nửa thì làm lại cả cặp.
  if ip link show "$h" >/dev/null 2>&1 && ! ip -n "$ns" link show eth0 >/dev/null 2>&1; then
    ip link del "$h"
  fi
  if ! ip link show "$h" >/dev/null 2>&1; then
    ip -n "$ns" link del eth0 2>/dev/null || true
    ip link add "$h" type veth peer name "sbxt-$c"
    ip link set "sbxt-$c" netns "$ns"
    ip -n "$ns" link set "sbxt-$c" name eth0
  fi
  [ ! -d "/proc/sys/net/ipv6/conf/$h" ] || sysctl -qw "net.ipv6.conf.$h.disable_ipv6=1"
  ip addr replace "$gw/24" dev "$h"
  ip link set "$h" up

  # tap0 phải thuộc user chạy QEMU (không chạy QEMU bằng root)
  if ip -n "$ns" link show tap0 >/dev/null 2>&1; then
    if [ "$("${nx[@]}" cat /sys/class/net/tap0/owner 2>/dev/null)" != "$uid" ]; then
      chip_busy "$c" && die "tap0 của $ns thuộc user khác nhưng chip $c đang chạy, không tạo lại được. Dừng chip rồi chạy lại."
      ip -n "$ns" link del tap0
    fi
  fi
  ip -n "$ns" link show tap0 >/dev/null 2>&1 || ip -n "$ns" tuntap add dev tap0 mode tap user "$SBX_USER"
  ip -n "$ns" link show br0  >/dev/null 2>&1 || ip -n "$ns" link add br0 type bridge
  ip -n "$ns" link set tap0 master br0
  ip -n "$ns" link set eth0 master br0
  ip -n "$ns" link set tap0 up
  ip -n "$ns" link set eth0 up
  ip -n "$ns" addr replace "$wip/24" brd + dev br0
  ip -n "$ns" link set br0 up
  ip -n "$ns" route replace default via "$gw" dev br0

  # Luật trong netns: gói từ br0 (máy IoT, hoặc từ phía Ubuntu) chỉ được tới cổng worker.
  "${nx[@]}" iptables -N "$NS_CHAIN" 2>/dev/null || true
  "${nx[@]}" iptables -F "$NS_CHAIN"
  "${nx[@]}" iptables -A "$NS_CHAIN" -m conntrack --ctstate ESTABLISHED,RELATED -j ACCEPT
  "${nx[@]}" iptables -A "$NS_CHAIN" -p tcp --dport "$SBX_WORKER_PORT" -j ACCEPT
  "${nx[@]}" iptables -A "$NS_CHAIN" -j DROP
  while "${nx[@]}" iptables -D INPUT -i br0 -j "$NS_CHAIN" 2>/dev/null; do :; done
  "${nx[@]}" iptables -I INPUT 1 -i br0 -j "$NS_CHAIN"
  "${nx[@]}" iptables -P FORWARD DROP
  "${nx[@]}" ip6tables -P INPUT DROP
  "${nx[@]}" ip6tables -P FORWARD DROP
  "${nx[@]}" sysctl -qw net.ipv4.ip_forward=0

  # Thư mục /tmp riêng của chip (file khoá của worker CIC nằm ở /tmp)
  sbx_mkdir "$SBX_VAR/tmp/$c"
  chmod 700 "$SBX_VAR/tmp/$c"
}

down_chip() {
  local c="$1" ns
  ns="$(sbx_ns "$c")"
  if chip_busy "$c"; then
    [ "${FORCE:-0}" = "1" ] || die "Chip $c đang chạy (QEMU hoặc analysis.py). Dừng trước, hoặc thêm --force."
    ip netns pids "$ns" 2>/dev/null | xargs -r kill 2>/dev/null || true
    sleep 1
  fi
  ip netns del "$ns" 2>/dev/null || true
  ip link del "$(sbx_hveth "$c")" 2>/dev/null || true
  say "  đã xoá $ns"
}

# ---------------------------------------------------------------- kiểm cấu hình (không đổi gì)
VERIFY_FAIL=0
vchk() {   # vchk "mô tả" lệnh...
  local d="$1"; shift
  if "$@" >/dev/null 2>&1; then
    [ "$QUIET" = 1 ] || ok "$d"
  else
    VERIFY_FAIL=1
    [ "$QUIET" = 1 ] || bad "$d"
  fi
}
has_line() { local pat="$1"; shift; "$@" 2>/dev/null | grep -qE -- "$pat"; }

verify_root() {
  vchk "Ubuntu: chuỗi $ROOT_CHAIN chỉ có DROP (IPv4)" has_line '^-A SBX-ISO -j DROP$' iptables -S "$ROOT_CHAIN"
  vchk "Ubuntu: chuỗi $ROOT_CHAIN chỉ có DROP (IPv6)" has_line '^-A SBX-ISO -j DROP$' ip6tables -S "$ROOT_CHAIN"
  local t
  for t in iptables ip6tables; do
    vchk "Ubuntu ($t): INPUT -i sbx-+ → DROP ở đầu chuỗi" bash -c "$t -S INPUT | sed -n 2p | grep -qx -- '-A INPUT -i sbx-+ -j $ROOT_CHAIN'"
    vchk "Ubuntu ($t): FORWARD -i/-o sbx-+ → DROP ở đầu chuỗi" bash -c "$t -S FORWARD | sed -n 2,3p | grep -c -- '-j $ROOT_CHAIN' | grep -qx 2"
  done
}

# shellcheck disable=SC2086  # $nxs cố ý tách thành nhiều từ
verify_chip() {
  local c="$1" ns h gw wip uid
  ns="$(sbx_ns "$c")"; h="$(sbx_hveth "$c")"; gw="$(sbx_gw "$c")"; wip="$(sbx_wip "$c")"
  uid="$(id -u "$SBX_USER")"
  if ! ip netns list | grep -qw "^$ns" || ! ip netns exec "$ns" true 2>/dev/null; then
    VERIFY_FAIL=1; [ "$QUIET" = 1 ] || bad "$c: chưa có netns $ns (hoặc netns hỏng)"; return
  fi
  local nxs="ip netns exec $ns"
  vchk "$c: $h có $gw/24 và đang bật" has_line "inet $gw/24" ip addr show dev "$h" up
  vchk "$c: $h tắt IPv6" bash -c "[ ! -d /proc/sys/net/ipv6 ] || grep -qx 1 /proc/sys/net/ipv6/conf/$h/disable_ipv6"
  vchk "$c: eth0 và tap0 nằm trong br0" bash -c "ip -n $ns -o link show master br0 | grep -c -E ': (eth0|tap0)@?' | grep -qx 2"
  vchk "$c: chỉ có lo, eth0, tap0, br0 trong netns" bash -c "[ \"\$(ip -n $ns -o link | awk -F': ' '{sub(/@.*/,\"\",\$2); print \$2}' | sort | tr '\n' ' ')\" = 'br0 eth0 lo tap0 ' ]"
  vchk "$c: br0 có $wip/24" has_line "inet $wip/24" ip -n "$ns" addr show dev br0 up
  vchk "$c: route mặc định qua $gw" has_line "^default via $gw dev br0" ip -n "$ns" route
  vchk "$c: tap0 thuộc user $SBX_USER" has_line "^$uid\$" $nxs cat /sys/class/net/tap0/owner
  vchk "$c: IPv6 tắt trong netns" $nxs sh -c '[ ! -d /proc/sys/net/ipv6 ] || grep -qx 1 /proc/sys/net/ipv6/conf/all/disable_ipv6'
  vchk "$c: INPUT -i br0 → $NS_CHAIN ở đầu chuỗi" bash -c "$nxs iptables -S INPUT | sed -n 2p | grep -qx -- '-A INPUT -i br0 -j $NS_CHAIN'"
  vchk "$c: $NS_CHAIN chỉ mở cổng $SBX_WORKER_PORT" bash -c "[ \"\$($nxs iptables -S $NS_CHAIN | tail -n +2 | tr '\n' '|')\" = '-A $NS_CHAIN -m conntrack --ctstate RELATED,ESTABLISHED -j ACCEPT|-A $NS_CHAIN -p tcp -m tcp --dport $SBX_WORKER_PORT -j ACCEPT|-A $NS_CHAIN -j DROP|' ]"
  vchk "$c: không chuyển tiếp gói trong netns" has_line '^0$' $nxs sysctl -n net.ipv4.ip_forward
}

# ---------------------------------------------------------------- kiểm thật bằng máy dò
# Máy dò: netns sbxp-<chip>, cắm 1 veth vào br0 (cùng chỗ với tap0), IP .250. Mọi luật cô lập áp theo br0 và
# theo card phía Ubuntu, không theo IP, nên máy dò bị chặn y như máy IoT. Chỉ chạy khi chip rảnh, xoá ngay sau đó.
PROBE_FAIL=0
PROBE_CLEAN=()    # "netns máy dò|netns chip|veth" cần xoá, kể cả khi bị ngắt giữa chừng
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
probe_tcp() {   # probe_tcp ns ip port → in open|blocked
  local rc=0
  ip netns exec "$1" timeout 3 bash -c "exec 3<>/dev/tcp/$2/$3" 2>/dev/null || rc=$?
  # 0 = kết nối được, 1 = bị từ chối (RST: vẫn tới được), 124 = hết giờ (bị DROP)
  if [ $rc -eq 124 ]; then echo blocked; else echo open; fi
}
probe_ping() {
  if ip netns exec "$1" ping -n -c1 -W2 "$2" >/dev/null 2>&1; then echo open; else echo blocked; fi
}

probe_chip() {
  local c="$1" ns pns="sbxp-$1" pv="sbxq-$1" gw wip pip
  ns="$(sbx_ns "$c")"; gw="$(sbx_gw "$c")"; wip="$(sbx_wip "$c")"; pip="192.168.${SBX_NET[$c]}.250"
  if ! ip netns list | grep -qw "^$ns"; then bad "$c: chưa có netns $ns, không kiểm được"; PROBE_FAIL=1; return; fi
  if chip_busy "$c"; then warn "$c: đang chạy mẫu, bỏ qua kiểm thật lần này (không gắn máy dò vào br0 lúc đang thu pcap)"; PROBE_FAIL=1; return; fi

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

  # Danh sách phép thử: "mô tả|kiểu|đích|cổng|kỳ vọng"
  local tests=() o
  tests+=("tới cổng worker $wip:$SBX_WORKER_PORT|tcp|$wip|$SBX_WORKER_PORT|open")
  tests+=("cổng khác của worker ($wip:22)|tcp|$wip|22|blocked")
  tests+=("ping worker $wip|ping|$wip||blocked")
  tests+=("Ubuntu qua gateway ($gw:22)|tcp|$gw|22|blocked")
  tests+=("ping Ubuntu (gateway $gw)|ping|$gw||blocked")
  local hip="${HOSTONLY_IP%/*}"
  [ -n "$hip" ] && tests+=("Ubuntu qua IP Host-only ($hip:22)|tcp|$hip|22|blocked")
  local d
  for d in "${SBX_CHIPS[@]}"; do
    [ "$d" = "$c" ] && continue
    tests+=("máy IoT khác: worker $d ($(sbx_wip "$d"):$SBX_WORKER_PORT)|tcp|$(sbx_wip "$d")|$SBX_WORKER_PORT|blocked")
    tests+=("máy IoT khác: $d ($(sbx_vmip "$d"))|ping|$(sbx_vmip "$d")||blocked")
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
  # Đối chứng: máy dò phải ARP được gateway, tức là đường L2 tới Ubuntu có thật và chặn là do tường lửa.
  local arp_ok=0
  ip -n "$pns" neigh show "$gw" | grep -qE 'lladdr' && arp_ok=1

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
usage() { sed -n '2,20p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit "${1:-0}"; }

cmd="${1:-status}"; shift || true
FORCE=0
chips=()
for a in "$@"; do
  case "$a" in
    -q) QUIET=1 ;;
    --force) FORCE=1 ;;
    -h|--help) usage ;;
    *) sbx_is_chip "$a" || die "Không có chip '$a'. Chọn trong: ${SBX_CHIPS[*]}"; chips+=("$a") ;;
  esac
done
[ ${#chips[@]} -eq 0 ] && chips=("${SBX_CHIPS[@]}")
sbx_conf_load
[ -n "$SBX_LOG" ] || sbx_log_open net

case "$cmd" in
  up)
    for t in ip iptables ip6tables flock; do command -v $t >/dev/null || die "Thiếu lệnh $t (gói iproute2 / iptables / util-linux)."; done
    [ -c /dev/net/tun ] || die "Không có /dev/net/tun: kernel thiếu module tun (thử: modprobe tun)."
    root_rules_up
    for c in "${chips[@]}"; do up_chip "$c"; done
    ;;
  down)
    for c in "${chips[@]}"; do down_chip "$c"; done
    [ $# -eq 0 ] || [ "${#chips[@]}" -eq "${#SBX_CHIPS[@]}" ] && { root_rules_down; say "  đã gỡ luật $ROOT_CHAIN phía Ubuntu"; }
    ;;
  verify)
    verify_root
    for c in "${chips[@]}"; do verify_chip "$c"; done
    exit $VERIFY_FAIL
    ;;
  probe)
    for t in ping timeout; do command -v $t >/dev/null || die "Thiếu lệnh $t (gói iputils-ping / coreutils), không kiểm thật được."; done
    VERIFY_FAIL=0; QUIET=1; verify_root; QUIET=0
    if [ $VERIFY_FAIL = 1 ]; then bad "Luật phía Ubuntu chưa đủ, chạy: sandbox_net.sh up"; exit 1; fi
    for c in "${chips[@]}"; do probe_chip "$c"; done
    exit $PROBE_FAIL
    ;;
  status)
    for c in "${SBX_CHIPS[@]}"; do
      ns="$(sbx_ns "$c")"
      if ip netns list | grep -qw "^$ns"; then
        s="có"; chip_busy "$c" && s="có, đang chạy"
      else s="chưa có"; fi
      printf '  %-7s %-11s %-15s → máy IoT %-14s %s\n' "$c" "$ns" "$(sbx_wip "$c")" "$(sbx_vmip "$c")" "$s"
    done
    ;;
  *) usage 2 ;;
esac
