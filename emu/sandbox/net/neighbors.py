"""Giả "máy hàng xóm" như CIC (experiments/inbound_packets_20261028): ở CIC các máy IoT cùng đợt chung 1 mạng lớp 2 và
cùng MAC, nên gói đi ra của máy B lọt sang máy A (đích IP không phải A → A không giao lên, strace không thấy; pcap /
sar thấy). Ở đây: đọc gói máy IoT gửi ra trên tap0 của từng máy, với xác suất p chép sang tap0 của MỖI máy khác cùng
chip (TTL − 1 như CIC thấy ~63, GIỮ MAC đích gốc = MAC gateway bên gửi). MAC đích khác MAC máy nhận → tshark trong
máy (promiscuous) vẫn bắt, nhân máy nhận bỏ ở tầng 2 (PACKET_OTHERHOST) như CIC. Lượt 28/10 tối đổi MAC đích = MAC máy
nhận → máy nhận đưa gói lên tầng IP, trả RST/ACK cho gần mọi SYN chép sang (RST / ACK pcap 3 → 34 %, strace MIPS −34 %).

Cô lập: chỉ chép, một chiều, không có đường lớp mạng nào giữa các netns (socket AF_PACKET mở trong từng netns rồi
quay về netns gốc). Chỉ chép gói IPv4 do chính máy gửi (IP nguồn = IP máy) tới đích ngoài 192.168.0.0/16 → không chép
gói máy chuyển tiếp lại (không vòng), không chép gói tới máy IoT / worker / gateway nào (không đổi strace máy nhận).
Chạy root (sandbox_net.sh nb-up):  python3 -I neighbors.py <máy>=<p>@<IP máy IoT> ...
"""
import os
import random
import select
import socket
import struct
import sys
import time

ETH_P_ALL, PACKET_OUTGOING = 3, 4
PRIV = socket.inet_aton("192.168.0.0")[:2]


def open_tap(slot):
    """Socket thô trên tap0 trong netns sbx-<máy>; None nếu chưa có."""
    me = os.open("/proc/self/ns/net", os.O_RDONLY)
    try:
        fd = os.open(f"/run/netns/sbx-{slot}", os.O_RDONLY)
        try:
            os.setns(fd, os.CLONE_NEWNET)
            k = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(ETH_P_ALL))
            k.bind(("tap0", 0))
            return k
        finally:
            os.close(fd)
            os.setns(me, os.CLONE_NEWNET)
    except OSError:
        return None
    finally:
        os.close(me)


def ip_csum(h):
    s = sum(struct.unpack(f"!{len(h) // 2}H", h))
    s = (s & 0xFFFF) + (s >> 16)
    return ~((s & 0xFFFF) + (s >> 16)) & 0xFFFF


def copy_for(frame):
    """Bản chép gửi sang máy khác: TTL − 1, checksum IP tính lại, MAC giữ nguyên. None nếu TTL hết."""
    ihl = (frame[14] & 15) * 4
    if frame[22] <= 1:
        return None
    f = bytearray(frame)
    f[22] -= 1
    f[24:26] = b"\0\0"
    f[24:26] = struct.pack("!H", ip_csum(bytes(f[14:14 + ihl])))
    return bytes(f)


def wanted(frame, vmip):
    """Gói IPv4 do chính máy gửi (nguồn = IP máy) tới đích ngoài 192.168/16."""
    return (len(frame) >= 34 and frame[12:14] == b"\x08\x00" and frame[26:30] == vmip
            and frame[30:32] != PRIV)


def main():
    slots = {}                                   # máy → (p, IP máy dạng 4 byte)
    for a in sys.argv[1:]:
        s, rest = a.split("=")
        p, ip = rest.split("@")
        slots[s] = (float(p), socket.inet_aton(ip))
    chip = {s: s.split("-")[0] for s in slots}
    socks, up, n_in, n_out = {}, set(), dict.fromkeys(slots, 0), dict.fromkeys(slots, 0)
    last_open = last_log = 0.0
    print(f"neighbors: {' '.join(sys.argv[1:])}", flush=True)
    while True:
        now = time.time()
        if now - last_open > 2:                  # tap0 có thể chưa có / vừa tạo lại: mở lại máy thiếu
            last_open = now
            for s in slots:
                if s not in socks and (k := open_tap(s)):
                    socks[s] = k
                    print(time.strftime("%H:%M:%S"), f"mở tap0 của {s}", flush=True)
        if now - last_log > 60:
            last_log = now
            print(time.strftime("%H:%M:%S"), " ".join(f"{s}:ra{n_in[s]}/vao{n_out[s]}" for s in slots), flush=True)
        r, _, _ = select.select(list(socks.values()), [], [], 1)
        for k in r:
            s = next(x for x, y in socks.items() if y is k)
            try:
                frame, addr = k.recvfrom(65535)
            except OSError:
                k.close()
                del socks[s]
                continue
            if addr[2] == PACKET_OUTGOING or not wanted(frame, slots[s][1]):
                continue                         # gói đi VÀO máy (kể cả bản chép), gói không cần chép
            up.add(s)                            # máy đã gửi gói = QEMU đang chạy
            n_in[s] += 1
            for t, kt in list(socks.items()):
                if t == s or chip[t] != chip[s] or t not in up or random.random() >= slots[s][0]:
                    continue
                f = copy_for(frame)
                if f:
                    try:
                        kt.send(f)
                        n_out[t] += 1
                    except OSError:
                        pass                     # QEMU máy đó chưa / không chạy


def _check():
    ip = socket.inet_aton("192.168.60.3")
    hdr = bytearray(b"\x45\x00\x00\x28\x00\x01\x00\x00\x40\x06\x00\x00" + ip + socket.inet_aton("1.2.3.4"))
    hdr[10:12] = struct.pack("!H", ip_csum(bytes(hdr)))
    fr = b"\xaa" * 6 + b"\x52\x54\x00\x12\x34\x56" + b"\x08\x00" + bytes(hdr) + b"\0" * 20
    assert wanted(fr, ip) and not wanted(fr, socket.inet_aton("192.168.64.3"))
    assert not wanted(fr[:30] + socket.inet_aton("192.168.64.3") + fr[34:], ip)
    c = copy_for(fr)
    assert c[:22] == fr[:22] and c[22] == 63 and ip_csum(c[14:34]) == 0 and c[34:] == fr[34:]
    print("neighbors: _check OK")


if __name__ == "__main__":
    _check() if sys.argv[1:] == ["--check"] else main()
