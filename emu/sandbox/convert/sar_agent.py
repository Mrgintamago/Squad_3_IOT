"""Trừ lưu lượng forwarder trong máy (`--realtime agent`: busybox tail -F | nc) khỏi cột mạng của sar.

Đo (handoff 2026-10-22): lượt agent lệch tcpsck +2, softnet +1 gói/s, net-dev/net-ip/net-tcp theo số gói forwarder,
pgtbl +50–170 kB. Cái gì trừ được thì trừ đúng theo gói thật trong network.pcap (bắt ở tap0 phía Ubuntu):

  - net-dev (giao diện forwarder đi qua, runs.AGENT_IFACES): rxpck/txpck −số gói, rxkB/txkB −byte khung/1024
    (br-lan đếm byte nhận không có 14 byte header Ethernet: trừ bớt 14 B/gói; đo trên lượt mips/x86 thật);
  - net-ip: irec, idel −gói nhận; orq −gói gửi;
  - net-tcp: iseg −gói nhận; oseg −gói gửi; active −SYN máy IoT gửi;
  - softnet[*].total −2 × gói nhận khi giao diện là cổng của bridge (gói vào lõi nhận gói ở eth0 rồi lại ở br-lan;
    hồi quy trên 8 lượt mips/x86: 2,15 × gói nhận); máy IoT 1 CPU: dòng "all" và cpu0 như nhau;
  - net-sock: totsck, tcpsck −số kết nối forwarder đang mở trong giây đó (SYN → FIN/RST/gói cuối).

Không trừ được (ghi rõ trong kết quả): CPU, ldavg, pgtbl, bộ nhớ, ifutil-percent, retrseg (gói gửi lại không tách được),
tcp-tw (kết nối forwarder đóng xong vào TIME_WAIT). Tập agent vẫn tách riêng (features/_agent...), không trộn tập sạch.

Canh đồng hồ: giờ sar là giờ máy IoT, giờ pcap là giờ Ubuntu. sar lấy mẫu không đúng đầu giây và lệch dần (ngủ 1 s +
thời gian xử lý: có giây bị nhảy, vd 11:00:41 → 11:00:43), nên ranh giới giây nguyên trượt 1 s giữa chừng. Vì vậy:
  - sysstat 12.x (MIPS/MIPSEL/x86): thời điểm lấy mẫu chính xác 10 ms từ header bản ghi trong sar.out (`uptime_cs`;
    giờ boot = giao các khoảng [ust − uptime, ust − uptime + 1)). Bản ghi k phủ (mẫu k−1, mẫu k]. Dò lệch máy IoT →
    Ubuntu theo bước SHIFT_STEP trong ±MAX_SHIFT;
  - sysstat 11.6.0 (ARM) hoặc không đọc được header: giây nguyên, bản ghi giờ T phủ (T − interval, T], dò lệch nguyên giây.
Lệch chọn theo phần chồng lớn nhất giữa "gói forwarder gửi trong khoảng" và txpck của giao diện forwarder; hoà thì lấy
|lệch| nhỏ nhất.
"""
import bisect
import calendar
import math
import os
import re
import socket
import sys
import time

import dpkt

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "cli"))
import pcapread  # noqa: E402
import sarfile  # noqa: E402

MAX_SHIFT = 30
SHIFT_STEP = 0.05
ROUND_TOL = 0.011
ETH_HDR = 14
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


def sample_times(sar_path, recs):
    """[(đầu, cuối)] giờ máy IoT (epoch, giây thực) của từng bản ghi sadf trong recs, từ header bản ghi sar.out.
    None nếu không dùng được (sysstat 11.x, không khớp số bản ghi)."""
    try:
        buf = open(sar_path, "rb").read()
        lay, raw, _ = sarfile.records(buf)
    except (OSError, ValueError):
        return None
    if lay.fmt != 0x2175:
        return None
    st = [(h[1], h[0] / 100.0) for _, _, h in raw if h[2] == sarfile.R_STATS]     # (ust, uptime giây)
    if len(st) < 2:
        return None
    boot = max(u - t for u, t in st)                    # giờ boot (epoch) ∈ [max(ust − up), min(ust − up) + 1)
    if boot >= min(u - t for u, t in st) + 1:
        return None
    out, i = [], 1                                      # sadf bỏ bản ghi đầu (mốc), bản ghi k so với k−1
    for r in recs:
        u = sec_of(r["timestamp"])
        while i < len(st) and st[i][0] < u:
            i += 1
        if i >= len(st) or st[i][0] != u:
            return None
        out.append((boot + st[i - 1][1], boot + st[i][1]))
        i += 1
    return out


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


def find_shift_precise(recs, spans, pkts, ifaces):
    """Như find_shift nhưng theo khoảng lấy mẫu thật (spans), lệch theo bước SHIFT_STEP. Trả (lệch, phần chồng)."""
    tx = sorted(p[0] for p in pkts if p[1] == "tx")
    sar_tx = []
    for r, (a, b) in zip(recs, spans):
        cols = iface_cols(r, ifaces)
        if cols:
            sar_tx.append((a, b, (r.get(cols[0] + ".txpck") or 0) * (b - a)))
    n = int(round(MAX_SHIFT / SHIFT_STEP))
    best = (0.0, -1.0)
    for k in sorted(range(-n, n + 1), key=abs):
        d = k * SHIFT_STEP
        ov = sum(min(bisect.bisect_right(tx, b + d) - bisect.bisect_right(tx, a + d), m) for a, b, m in sar_tx)
        if ov > best[1] + 1e-9:
            best = (round(d, 2), ov)
    return best


def correct(recs, pcap, ports, vm_ip, worker_ip, ifaces, sar_path=None):
    """Trừ tại chỗ (sửa recs). Trả dict tóm tắt ghi vào run.json["convert"]["sar"]["agent_correction"].
    sar_path: sar.out của lượt (để lấy thời điểm lấy mẫu chính xác); None → theo giây nguyên."""
    if not os.path.isfile(pcap) or os.path.getsize(pcap) == 0:
        return {"applied": False, "note": "không có network.pcap: không đếm được gói forwarder"}
    pkts = agent_packets(pcap, tuple(ports), vm_ip, worker_ip)
    if not pkts:
        return {"applied": False, "note": "pcap không có gói forwarder (cổng %s)" % list(ports)}
    span = open_conns(pkts)
    spans = sample_times(sar_path, recs) if sar_path else None
    if spans:
        shift, ov = find_shift_precise(recs, spans, pkts, ifaces)
        mode = "uptime_cs"
        ts_sorted = sorted(pkts, key=lambda p: p[0])
        keys = [p[0] for p in ts_sorted]
    else:
        sec = per_second(pkts)
        shift, ov = find_shift(recs, sec, ifaces)
        mode = "giây nguyên"
    clamped = {}                                  # nhóm cột → [số ô âm quá sai số làm tròn, âm nhiều nhất]
    tot = {"tx": 0, "rx": 0}

    def sub(r, col, v):
        if col not in r or r[col] is None or not v:
            return
        x = r[col] - v
        if x < 0:
            # sadf làm tròn 2 chữ số: âm tới ROUND_TOL coi như 0 đúng; quá thì ghi lại (trừ nhiều hơn sar đếm)
            if x < -ROUND_TOL:
                g = clamped.setdefault(re.sub(r"\[\d+\]", "[]", col), [0, 0.0])
                g[0] += 1
                g[1] = round(min(g[1], x), 3)
            x = 0.0
        r[col] = round(x, 2) if isinstance(r[col], float) else x

    # gói nhận qua cổng bridge vào lõi nhận gói 2 lần (eth0, rồi br-lan đưa lên lại): softnet đếm mỗi lần
    hops = 2 if any(x.startswith("br-") for x in ifaces) else 1
    for idx, r in enumerate(recs):
        if spans:
            a, t = spans[idx][0] + shift, spans[idx][1] + shift
            iv = t - a
            n = dict.fromkeys(("tx", "rx", "txB", "rxB", "syn_tx"), 0)
            for _, d, ln, flags, _c in ts_sorted[bisect.bisect_right(keys, a):bisect.bisect_right(keys, t)]:
                n[d] += 1
                n[d + "B"] += ln
                if d == "tx" and flags & dpkt.tcp.TH_SYN and not flags & dpkt.tcp.TH_ACK:
                    n["syn_tx"] += 1
        else:
            t = sec_of(r["timestamp"]) + shift
            iv = r.get("interval") or 1
            a = t - iv
            win = [sec.get(t - k, {}) for k in range(int(iv))]
            n = {k: sum(w.get(k, 0) for w in win) for k in ("tx", "rx", "txB", "rxB", "syn_tx")}
        tot["tx"] += n["tx"]
        tot["rx"] += n["rx"]
        for p in iface_cols(r, ifaces):
            # bridge đếm byte nhận sau khi đã bỏ header Ethernet (14 B), byte gửi thì tính cả header
            hdr = ETH_HDR if r[p + ".iface"].startswith("br-") else 0
            sub(r, p + ".txpck", n["tx"] / iv)
            sub(r, p + ".rxpck", n["rx"] / iv)
            sub(r, p + ".txkB", n["txB"] / 1024 / iv)
            sub(r, p + ".rxkB", (n["rxB"] - hdr * n["rx"]) / 1024 / iv)
        sub(r, "network.net-ip.irec", n["rx"] / iv)
        sub(r, "network.net-ip.idel", n["rx"] / iv)
        sub(r, "network.net-ip.orq", n["tx"] / iv)
        sub(r, "network.net-tcp.iseg", n["rx"] / iv)
        sub(r, "network.net-tcp.oseg", n["tx"] / iv)
        sub(r, "network.net-tcp.active", n["syn_tx"] / iv)
        i = 0
        while f"network.softnet[{i}].total" in r:
            sub(r, f"network.softnet[{i}].total", hops * n["rx"] / iv)
            i += 1
        k = sum(1 for c0, c1 in span.values() if c0 <= t and c1 > a)      # kết nối mở trong (a, t]
        sub(r, "network.net-sock.totsck", k)
        sub(r, "network.net-sock.tcpsck", k)
    return {"applied": True, "align": mode, "clock_shift_s": shift, "shift_overlap_pkts": ov, "agent_pkts": len(pkts),
            "agent_pkts_in_sar_rows": tot, "conns": len(span), "clamped_cells": sum(g[0] for g in clamped.values()), "clamped": clamped,
            "ifaces": list(ifaces), "not_corrected": NOT_CORRECTED}
