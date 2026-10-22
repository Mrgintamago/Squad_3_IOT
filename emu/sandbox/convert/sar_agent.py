"""Trừ lưu lượng forwarder trong máy (`--realtime agent`: busybox tail -F | nc) khỏi cột mạng của sar.

Đo (handoff 2026-10-22): lượt agent lệch tcpsck +2, softnet +1 gói/s, net-dev/net-ip/net-tcp theo số gói forwarder,
pgtbl +50–170 kB. Cái gì trừ được thì trừ đúng theo gói thật trong network.pcap (bắt ở tap0 phía Ubuntu):

  - net-dev (giao diện forwarder đi qua, runs.AGENT_IFACES): rxpck/txpck −số gói, rxkB/txkB −byte khung/1024
    (byte khung Ethernet; /proc/net/dev của br-lan có thể không tính 14 byte đầu → sai tối đa 14 B/gói);
  - net-ip: irec, idel −gói nhận; orq −gói gửi;
  - net-tcp: iseg −gói nhận; oseg −gói gửi; active −SYN máy IoT gửi;
  - softnet[*].total −gói nhận (máy IoT 1 CPU: dòng "all" và cpu0 như nhau);
  - net-sock: totsck, tcpsck −số kết nối forwarder đang mở trong giây đó (SYN → FIN/RST/gói cuối).

Không trừ được (ghi rõ trong kết quả): CPU, ldavg, pgtbl, bộ nhớ, ifutil-percent, retrseg (gói gửi lại không tách được),
tcp-tw (kết nối forwarder đóng xong vào TIME_WAIT). Tập agent vẫn tách riêng (features/_agent...), không trộn tập sạch.

Canh đồng hồ: giờ sar là giờ máy IoT, giờ pcap là giờ Ubuntu. Lệch tìm bằng cách dò độ lệch nguyên giây (±MAX_SHIFT)
để chuỗi "gói forwarder gửi mỗi giây" khớp nhiều nhất với txpck của giao diện forwarder (phần chồng lên nhau lớn nhất);
hoà thì lấy |lệch| nhỏ nhất. Bản ghi sar giờ T phủ khoảng (T − interval, T].
"""
import calendar
import math
import os
import socket
import sys
import time

import dpkt

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "cli"))
import pcapread  # noqa: E402

MAX_SHIFT = 30
NOT_CORRECTED = ["cpu-load", "queue (ldavg)", "paging (pgtbl, ...)", "memory", "net-dev ifutil-percent",
                 "net-etcp.retrseg", "net-sock.tcp-tw"]


def sec_of(ts_text):
    """'YYYY-MM-DD HH:MM:SS' (UTC, như sadf -j) → epoch giây."""
    return calendar.timegm(time.strptime(ts_text, "%Y-%m-%d %H:%M:%S"))


def agent_packets(pcap, ports, vm_ip, worker_ip):
    """Gói forwarder trong pcap: list (ts, hướng 'tx'|'rx' nhìn từ máy IoT, độ dài khung, cờ TCP, khoá kết nối)."""
    vm, wk = socket.inet_aton(vm_ip), socket.inet_aton(worker_ip)
    out = []
    for sec, usec, buf, lt in pcapread.PcapStream(pcap).feed():
        if lt != 1:
            continue
        try:
            eth = dpkt.ethernet.Ethernet(buf)
        except Exception:  # noqa: BLE001
            continue
        ip = eth.data
        if eth.type != dpkt.ethernet.ETH_TYPE_IP or type(ip.data) is not dpkt.tcp.TCP or {ip.src, ip.dst} != {vm, wk}:
            continue
        tcp = ip.data
        if tcp.sport not in ports and tcp.dport not in ports:
            continue
        tx = ip.src == vm
        conn = (tcp.sport, tcp.dport) if tx else (tcp.dport, tcp.sport)      # (cổng máy IoT, cổng worker)
        out.append((sec + usec / 1e6, "tx" if tx else "rx", len(buf), tcp.flags, conn))
    return out


def per_second(pkts):
    """Đếm theo giây pcap (làm tròn lên: gói lúc t thuộc giây ceil(t), khớp quy ước (T−1, T] của sar)."""
    sec = {}
    for ts, d, ln, flags, _ in pkts:
        s = sec.setdefault(math.ceil(ts), {"tx": 0, "rx": 0, "txB": 0, "rxB": 0, "syn_tx": 0})
        s[d] += 1
        s[d + "B"] += ln
        if d == "tx" and flags & dpkt.tcp.TH_SYN and not flags & dpkt.tcp.TH_ACK:
            s["syn_tx"] += 1
    return sec


def open_conns(pkts):
    """Khoảng mở của từng kết nối forwarder: {conn: [đầu, cuối]} theo giờ pcap."""
    span = {}
    for ts, _, _, flags, conn in pkts:
        a = span.setdefault(conn, [ts, ts])
        a[1] = ts
        if flags & dpkt.tcp.TH_SYN and not flags & dpkt.tcp.TH_ACK:
            a[0] = ts
    return span


def iface_cols(rec, ifaces):
    """Tiền tố cột net-dev của các giao diện forwarder đi qua (theo giá trị cột iface của bản ghi)."""
    out = []
    i = 0
    while f"network.net-dev[{i}].iface" in rec:
        if rec[f"network.net-dev[{i}].iface"] in ifaces:
            out.append(f"network.net-dev[{i}]")
        i += 1
    return out


def find_shift(recs, sec, ifaces):
    """Lệch (giây) cộng vào giờ sar để ra giờ pcap. Trả (lệch, phần chồng lên nhau)."""
    if not sec or not recs:
        return 0, 0.0
    sar_tx = []
    for r in recs:
        cols = iface_cols(r, ifaces)
        if not cols:
            continue
        iv = r.get("interval") or 1
        sar_tx.append((sec_of(r["timestamp"]), iv, (r.get(cols[0] + ".txpck") or 0) * iv))
    best = (0, -1.0)
    for d in sorted(range(-MAX_SHIFT, MAX_SHIFT + 1), key=abs):
        ov = 0.0
        for t, iv, n in sar_tx:
            fw = sum(sec.get(t + d - k, {}).get("tx", 0) for k in range(int(iv)))
            ov += min(fw, n)
        if ov > best[1]:
            best = (d, ov)
    return best


def correct(recs, pcap, ports, vm_ip, worker_ip, ifaces):
    """Trừ tại chỗ (sửa recs). Trả dict tóm tắt ghi vào run.json["convert"]["sar"]["agent_correction"]."""
    if not os.path.isfile(pcap) or os.path.getsize(pcap) == 0:
        return {"applied": False, "note": "không có network.pcap: không đếm được gói forwarder"}
    pkts = agent_packets(pcap, tuple(ports), vm_ip, worker_ip)
    if not pkts:
        return {"applied": False, "note": "pcap không có gói forwarder (cổng %s)" % list(ports)}
    sec = per_second(pkts)
    span = open_conns(pkts)
    shift, ov = find_shift(recs, sec, ifaces)
    clamped = 0
    tot = {"tx": 0, "rx": 0}

    def sub(r, col, v):
        nonlocal clamped
        if col not in r or r[col] is None or not v:
            return
        x = r[col] - v
        if x < 0:
            clamped += 1
            x = 0.0
        r[col] = round(x, 2) if isinstance(r[col], float) else x

    for r in recs:
        t = sec_of(r["timestamp"]) + shift
        iv = r.get("interval") or 1
        win = [sec.get(t - k, {}) for k in range(int(iv))]
        n = {k: sum(w.get(k, 0) for w in win) for k in ("tx", "rx", "txB", "rxB", "syn_tx")}
        tot["tx"] += n["tx"]
        tot["rx"] += n["rx"]
        for p in iface_cols(r, ifaces):
            sub(r, p + ".txpck", n["tx"] / iv)
            sub(r, p + ".rxpck", n["rx"] / iv)
            sub(r, p + ".txkB", n["txB"] / 1024 / iv)
            sub(r, p + ".rxkB", n["rxB"] / 1024 / iv)
        sub(r, "network.net-ip.irec", n["rx"] / iv)
        sub(r, "network.net-ip.idel", n["rx"] / iv)
        sub(r, "network.net-ip.orq", n["tx"] / iv)
        sub(r, "network.net-tcp.iseg", n["rx"] / iv)
        sub(r, "network.net-tcp.oseg", n["tx"] / iv)
        sub(r, "network.net-tcp.active", n["syn_tx"] / iv)
        i = 0
        while f"network.softnet[{i}].total" in r:
            sub(r, f"network.softnet[{i}].total", n["rx"] / iv)
            i += 1
        k = sum(1 for a, b in span.values() if a <= t and b > t - iv)     # kết nối mở trong (t − iv, t]
        sub(r, "network.net-sock.totsck", k)
        sub(r, "network.net-sock.tcpsck", k)
    return {"applied": True, "clock_shift_s": shift, "shift_overlap_pkts": ov, "agent_pkts": len(pkts),
            "agent_pkts_in_sar_rows": tot, "conns": len(span), "clamped_cells": clamped,
            "ifaces": list(ifaces), "not_corrected": NOT_CORRECTED}
