#!/usr/bin/env python3
"""Hồ sơ hành vi 1 lượt sandbox cho người xem (GVPB): mẫu chạy ở đâu (bằng chứng máy IoT ảo) và đã làm gì (dòng thời gian
hành vi + lưu lượng mạng). Spec: specs/003-malware-behavior-showcase.

  python emu/sandbox/showcase/behavior_report.py RUN_DIR [RUN_DIR2] [--label Mirai] [--label2 Benign] [-o out.html]

RUN_DIR = .../runs/<chip>/<sha256>/ (qemu.log, strace.log, network.pcap, run.json). Chỉ đọc. Trang ra là 1 file HTML tự
chứa (JSON nhúng + JS vẽ SVG), mở không cần mạng. Mọi chuỗi từ log có thể do mã độc tạo: trang chỉ gán bằng textContent,
JSON nhúng đã thoát '<' để không đóng được thẻ <script>.
"""
import argparse
import datetime
import json
import os
import re
import socket
import sys
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
WORKER_PORTS = range(8011, 8014)          # kênh worker CIC (nộp mẫu / nhận log), không phải hành vi mẫu
SCAN_MIN_DST, SCAN_WIN_S = 10, 10.0       # quét = ≥ 10 đích khác nhau cùng cổng trong ≤ 10 s

# ---------- strace (-f -tt -T -y -yy) ----------
LINE = re.compile(r"^(\d+)\s+(\d\d):(\d\d):(\d\d\.\d+)\s+(.*)$")
CALL = re.compile(r"^(\w+)\((.*)\)\s+=\s+(.*?)(?:\s+<[\d.]+>)?$")
ADDR = re.compile(r'sin_port=htons\((\d+)\), sin_addr=inet_addr\("([\d.]+)"\)')
STR = re.compile(r'"((?:[^"\\]|\\.)*)"')


def _secs(h, m, s):
    return int(h) * 3600 + int(m) * 60 + float(s)


class StraceParser:
    """Tách từng dòng strace → (pid, ts, syscall, args, ret) hoặc None; ghép <unfinished ...> / <... resumed> theo pid.
    Dùng cho cả file (read_strace) lẫn luồng sống (src/realtime/live.py)."""

    def __init__(self):
        self.pending = {}

    def feed(self, raw, no=0):
        """→ (no, pid, ts, syscall, args, ret) ; no của lời gọi bị tách = dòng mở đầu."""
        m = LINE.match(raw)
        if not m:
            return None
        pid, ts, rest = int(m.group(1)), _secs(*m.group(2, 3, 4)), m.group(5)
        if rest.endswith("<unfinished ...>"):
            self.pending[pid] = (no, ts, rest[: -len("<unfinished ...>")].rstrip())
            return None
        if rest.startswith("<... "):
            if pid not in self.pending:
                return None
            no, ts, head = self.pending.pop(pid)
            rest = head + rest.split("resumed>", 1)[1]
        if rest.startswith("+++ exited") or rest.startswith("+++ killed"):
            return no, pid, ts, "_exit", rest, ""
        c = CALL.match(rest)
        return (no, pid, ts, c.group(1), c.group(2), c.group(3)) if c else None


def read_strace(path):
    """→ [(lineno, pid, ts, syscall, args, ret, raw)], bỏ byte NUL."""
    with open(path, "rb") as f:
        text = f.read().replace(b"\0", b"").decode("utf-8", "replace")
    sp, out = StraceParser(), []
    for no, raw in enumerate(text.splitlines(), 1):
        c = sp.feed(raw, no)
        if c:
            out.append((*c, raw))
    return out


def _q(s, n=60):
    s = s if len(s) <= n else s[:n] + "…"
    return s


def label_line(sys_, args, ret, pid):
    """1 lời gọi → (nhóm, nhãn, chi tiết) hoặc None. Thuần, live.py dùng lại được (US3)."""
    ok = not ret.startswith("-1")
    if sys_ == "execve" and ok:
        p = STR.search(args)
        return "exec", "Chạy file", p.group(1) if p else ""
    if sys_ in ("clone", "clone3", "fork", "vfork") and ret.split()[0].isdigit():
        return "spawn", "Sinh tiến trình con", ret.split()[0]
    if sys_ == "setsid" and ok:
        return "daemon", "Tách khỏi terminal (tạo phiên mới)", ""
    if sys_ == "close" and re.match(r"[012]</dev/(tty|console)", args):
        return "daemon", "Đóng terminal", args.split("<")[0]
    if sys_ == "prctl" and "PR_SET_NAME" in args:
        p = STR.search(args)
        return "rename", "Đổi tên tiến trình (giấu tên thật)", f'"{p.group(1)}"' if p else ""
    if sys_ in ("socket",) and ("SOCK_RAW" in args or "AF_PACKET" in args):
        return "rawsock", "Mở socket thô (tự dựng gói tin)", _q(args)
    if sys_ in ("open", "openat") and "watchdog" in args:
        return "watchdog", "Mở watchdog (chặn máy tự khởi động lại)", STR.search(args).group(1)
    if sys_ == "ioctl" and "watchdog" in args:
        return "watchdog", "Điều khiển watchdog", _q(args)
    a = ADDR.search(args)
    if sys_ == "bind" and a and ok and a.group(1) != "0":       # cổng 0 = hệ điều hành tự chọn, chỉ là chuẩn bị gửi
        if a.group(2).startswith("127."):
            return "lock", "Mở cổng cục bộ (khoá chỉ chạy 1 bản)", f"{a.group(2)}:{a.group(1)}"
        return "lock", "Mở cổng chờ kết nối", f"{a.group(2)}:{a.group(1)}"
    if sys_ in ("connect", "sendto") and a and a.group(1) == "53":
        return "dns", "Hỏi DNS", a.group(2)
    if sys_ == "connect" and a and not a.group(2).startswith("127."):
        return "connect", "Kết nối ra ngoài", f"{a.group(2)}:{a.group(1)}"
    if sys_ in ("open", "openat") and ok:
        p = STR.search(args)
        path = p.group(1) if p else ""
        if re.match(r"/proc/\d+/", path):
            return "kill", "Dò tiến trình khác (/proc)", path
        if re.search(r"O_WRONLY|O_RDWR|O_CREAT|O_TRUNC", args) and not path.startswith("/dev/"):
            return "file", "Ghi / tạo file", path
    if sys_ in ("unlink", "unlinkat", "rename", "renameat", "chmod", "fchmodat") and ok:
        p = STR.search(args)
        verb = {"unlink": "Xoá file", "unlinkat": "Xoá file", "rename": "Đổi tên file", "renameat": "Đổi tên file"}
        return "file", verb.get(sys_, "Đổi quyền file"), p.group(1) if p else ""
    if sys_ in ("kill", "tgkill") and ok:
        tgt = args.split(",")[0].strip()
        if tgt.lstrip("-").isdigit() and int(tgt) not in (0, pid):
            return "kill", "Gửi tín hiệu tới tiến trình khác", f"pid {tgt}, {args.split(',')[-1].strip()}"
    if sys_ == "write" and re.match(r"[12]<", args):
        p = STR.search(args)
        if p and p.group(1).strip("\\n"):
            return "print", "In ra màn hình", f'"{_q(p.group(1), 40)}"'
    return None


def outbound(calls):
    """(t, pid, dst, port, line, raw) của connect / sendto ra ngoài (trừ DNS, 127.*)."""
    res = []
    for no, pid, ts, sys_, args, ret, raw in calls:
        if sys_ in ("connect", "sendto"):
            a = ADDR.search(args)
            if a and a.group(1) != "53" and not a.group(2).startswith("127."):
                res.append((ts, pid, a.group(2), int(a.group(1)), no, raw))
    return res


def find_scans(attempts, key=lambda x: x[3]):
    """Gộp các lần thử cùng cổng (key) thành đợt quét: ≥ SCAN_MIN_DST đích khác nhau trong cửa sổ ≤ SCAN_WIN_S.
    attempts: [(t, pid, dst, port, …)] → [{port, t0, t1, n_dst, n, first}] (đợt liền nhau gộp làm một)."""
    by = defaultdict(list)
    for x in sorted(attempts):
        by[key(x)].append(x)
    out = []
    for port, xs in by.items():
        i, cur, win = 0, None, defaultdict(int)        # win: số lần mỗi đích trong cửa sổ trượt
        for j, x in enumerate(xs):
            win[x[2]] += 1
            while xs[i][0] < x[0] - SCAN_WIN_S:
                win[xs[i][2]] -= 1
                if not win[xs[i][2]]:
                    del win[xs[i][2]]
                i += 1
            if len(win) >= SCAN_MIN_DST:
                if cur and xs[i][0] <= cur["t1"] + SCAN_WIN_S:
                    cur["t1"] = x[0]
                else:
                    cur = {"port": port, "t0": xs[i][0], "t1": x[0], "first": xs[i]}
                    out.append(cur)
        for c in out:
            if c["port"] == port:
                seg = [y for y in xs if c["t0"] <= y[0] <= c["t1"]]
                c["n"], c["n_dst"] = len(seg), len({y[2] for y in seg})
    return out


class ScanTracker:
    """Quét trên luồng sống: cùng luật find_scans (≥ SCAN_MIN_DST đích khác nhau cùng cổng trong SCAN_WIN_S).
    feed() trả dict sự kiện mới khi 1 đợt bắt đầu; các đích sau của đợt đó cộng vào chính dict ấy (n_dst)."""

    def __init__(self):
        self.win, self.cur = defaultdict(list), {}

    def feed(self, t, dst, port):
        w = self.win[port]
        w.append((t, dst))
        while w[0][0] < t - SCAN_WIN_S:
            w.pop(0)
        cur = self.cur.get(port)
        if cur and t <= cur["t1"] + SCAN_WIN_S:
            cur["t1"] = t
            if dst not in cur["_seen"]:
                cur["_seen"].add(dst)
                cur["n_dst"] = len(cur["_seen"])
            return None
        seen = {d for _, d in w}
        if len(seen) < SCAN_MIN_DST:
            return None
        self.cur[port] = cur = {"port": port, "t0": w[0][0], "t1": t, "_seen": seen, "n_dst": len(seen)}
        return cur


# ---------- pcap / pcapng ----------
def read_pcap(path, vm_ip):
    import dpkt
    f = open(path, "rb")
    try:
        rd = dpkt.pcap.Reader(f)
    except ValueError:
        f.seek(0)
        rd = dpkt.pcapng.Reader(f)
    pk, src_count = [], defaultdict(int)
    for ts, buf in rd:
        try:
            ip = dpkt.ethernet.Ethernet(buf).data
        except Exception:
            continue
        if not isinstance(ip, dpkt.ip.IP):
            continue
        s, d, p = socket.inet_ntoa(ip.src), socket.inet_ntoa(ip.dst), ip.data
        src_count[s] += 1
        pk.append((ts, s, d, p))
    vm_ip = vm_ip or (max(src_count, key=src_count.get) if src_count else None)
    conns = []
    for ts, s, d, p in pk:
        if s != vm_ip:
            continue
        proto = type(p).__name__
        dport = getattr(p, "dport", None)
        flags = ""
        if proto == "TCP":
            if not (p.flags & 0x02) or (p.flags & 0x10):        # chỉ lấy SYN (lần thử mở kết nối), bỏ gói giữa phiên
                continue
            flags = "SYN"
        sandbox = dport in WORKER_PORTS or getattr(p, "sport", None) in WORKER_PORTS
        conns.append({"ts": ts, "proto": proto, "dst": d, "dport": dport, "flags": flags, "sandbox": sandbox})
    return conns, vm_ip


# ---------- bằng chứng môi trường ----------
QEMU_PAT = [
    ("iot", "Nhân Linux của máy IoT", re.compile(r"Linux version (\S+)")),
    ("iot", "CPU của máy IoT", re.compile(r"CPU0? (?:revision is: \S+ \((.+)\)|: (\S+ Processor .*?)(?:,|$))")),
    ("iot", "Bo mạch ảo", re.compile(r"Machine model: (.+)")),
    ("iot", "Hệ điều hành (dấu nhắc lệnh)", re.compile(r"(root@\w+):")),
    ("iot", "IP riêng của máy IoT", re.compile(r"^ip addr add ([\d.]+)/")),
    ("iot", "Gateway (ngõ cụt của sandbox)", re.compile(r"^route add default gw ([\d.]+)")),
]


def qemu_evidence(path):
    ev, seen = [], set()
    with open(path, encoding="utf-8", errors="replace") as f:
        for no, line in enumerate(f, 1):
            line = line.rstrip()
            for layer, key, pat in QEMU_PAT:
                if key in seen:
                    continue
                m = pat.search(line)
                if m and not (key.startswith("Hệ điều hành") and "(none)" in line):
                    val = next(g for g in m.groups() if g)
                    if key.startswith("Nhân") and "OpenWrt" in line:
                        val += " (OpenWrt)"
                    ev.append({"layer": layer, "key": key, "value": val, "quote": _q(line, 200), "src": f"qemu.log:{no}"})
                    seen.add(key)
    return ev


def strace_evidence(calls):
    ev, seen = [], set()
    for no, pid, ts, sys_, args, ret, raw in calls:
        m = re.search(r"</dev/(tty\w+)", args)
        if m and "tty" not in seen:
            seen.add("tty")
            ev.append({"layer": "iot", "key": "Màn hình của mẫu là cổng nối tiếp ảo", "value": "/dev/" + m.group(1),
                       "quote": _q(raw, 200), "src": f"strace.log:{no}"})
        if sys_ == "getsockname" and "ip" not in seen:
            a = ADDR.search(args)
            if a and not a.group(2).startswith(("0.", "127.")):
                seen.add("ip")
                ev.append({"layer": "iot", "key": "IP mẫu tự đọc được", "value": a.group(2), "quote": _q(raw, 200),
                           "src": f"strace.log:{no}"})
    return ev


def net_mode(fake):
    if not fake:
        return "cô lập (không dịch vụ giả)"
    tool = fake.get("tool", "")
    if "respond" in json.dumps(fake) or fake.get("silent"):
        return "im lặng + responder (gateway trả lời giả, phần còn lại bị chặn)"
    return f"{tool}: gateway giả lập dịch vụ, không ra Internet"


def run_evidence(rj):
    ev = []
    prov = rj.get("provenance") or {}
    if prov.get("qemu"):
        ev.append({"layer": "ubuntu", "key": "Trình giả lập", "value": prov["qemu"][0].split("(")[0].strip(),
                   "quote": prov["qemu"][0], "src": "run.json provenance.qemu"})
    img = (prov.get("image_zip_sha256") or {}).get(rj.get("arch", ""))
    if img:
        ev.append({"layer": "ubuntu", "key": "Ảnh đĩa máy IoT (của CIC, mỗi mẫu giải nén mới)", "value": img[:16] + "…",
                   "quote": f"image_zip_sha256.{rj.get('arch')} = {img}", "src": "run.json provenance"})
    fake = rj.get("fake_net")
    ev.append({"layer": "ubuntu", "key": "Mạng của máy IoT", "value": net_mode(fake),
               "quote": _q(json.dumps(fake.get("redirect") if fake else None, ensure_ascii=False), 200),
               "src": "run.json fake_net"})
    ev.append({"layer": "laptop", "key": "Vai trò laptop", "value": "chỉ điều khiển qua SSH, nhận log; không chạy mẫu",
               "quote": rj.get("worker", ""), "src": "run.json worker"})
    return ev


# ---------- ghép 1 lượt ----------
def build_run(run_dir, label=None):
    rd = os.path.abspath(run_dir)
    rj, missing = {}, []
    if os.path.exists(os.path.join(rd, "run.json")):
        rj = json.load(open(os.path.join(rd, "run.json"), encoding="utf-8"))
    else:
        missing.append("run.json")
    calls = read_strace(os.path.join(rd, "strace.log")) if os.path.exists(os.path.join(rd, "strace.log")) else []
    if not calls:
        missing.append("strace.log")
    t0 = next((c[2] for c in calls if c[3] == "execve"), calls[0][2] if calls else 0.0)
    rel = lambda ts: round(ts - t0, 3)

    # tiến trình
    procs = {}
    for no, pid, ts, sys_, args, ret, raw in calls:
        p = procs.setdefault(pid, {"pid": pid, "ppid": None, "start": rel(ts), "end": None, "names": []})
        if sys_ in ("clone", "clone3", "fork", "vfork") and ret.split()[0].isdigit():
            c = int(ret.split()[0])
            procs.setdefault(c, {"pid": c, "ppid": pid, "start": rel(ts), "end": None, "names": []})["ppid"] = pid
        if sys_ in ("exit_group", "_exit"):
            p["end"] = rel(ts)
        if sys_ == "prctl" and "PR_SET_NAME" in args and STR.search(args):
            p["names"].append(STR.search(args).group(1))

    # sự kiện: 1 dòng → nhãn; gộp sự kiện trùng (cùng pid, nhóm, nhãn, chi tiết) liền nhau thành 1 kèm số lần
    events, last = [], {}
    for no, pid, ts, sys_, args, ret, raw in calls:
        r = label_line(sys_, args, ret, pid)
        if not r:
            continue
        g, lab, det = r
        k = (pid, g, lab, det if g not in ("kill", "file") else "")
        if k in last and rel(ts) - last[k]["t"] < 5:
            last[k]["n"] += 1
            continue
        e = {"t": rel(ts), "pid": pid, "group": g, "label": lab, "detail": det, "raw": _q(raw, 300), "line": no, "n": 1}
        events.append(e)
        last[k] = e

    att = outbound(calls)
    scans = find_scans(att)
    for s in scans:
        f = s["first"]
        events.append({"t": rel(s["t0"]), "t1": rel(s["t1"]), "pid": f[1], "group": "scan",
                       "label": "Quét: gửi gói tới nhiều IP" + (" (socket thô)" if s["port"] == 0 else f" cổng {s['port']}"),
                       "detail": f"{s['n_dst']} IP khác nhau, {s['n']} lần gửi trong {s['t1'] - s['t0']:.1f} s".replace(".", ","),
                       "raw": _q(f[5], 300), "line": f[4], "n": s["n"]})
    in_scan = {(rel(x[0]), x[2]) for s in scans for x in att if x[3] == s["port"] and s["t0"] <= x[0] <= s["t1"]}
    events = [e for e in events if not (e["group"] == "connect" and (e["t"], e["detail"].split(":")[0]) in in_scan)]

    ev = []
    if os.path.exists(os.path.join(rd, "qemu.log")):
        ev += qemu_evidence(os.path.join(rd, "qemu.log"))
    else:
        missing.append("qemu.log")
    ev += strace_evidence(calls) + (run_evidence(rj) if rj else [])
    vm_ip = next((e["value"] for e in ev if e["key"] in ("IP riêng của máy IoT", "IP mẫu tự đọc được")), None)

    conns, pcap_scans = [], []
    pcap = os.path.join(rd, "network.pcap")
    if os.path.exists(pcap) and os.path.getsize(pcap) > 0:
        try:
            raw_c, vm_ip = read_pcap(pcap, vm_ip)
        except Exception as e:                                  # pcap hỏng: phần mạng ghi thiếu, phần khác vẫn ra
            raw_c, missing = [], missing + [f"network.pcap ({type(e).__name__})"]
        # Đồng hồ máy chủ (pcap) và máy IoT (strace) lệch nhau: căn bằng đích đầu tiên có ở cả hai (cùng IP đích, lần đầu),
        # không có thì DNS đầu tiên, không nữa thì gói đầu tiên ≈ lời gọi mạng đầu tiên của strace
        off = None
        st_first = {}
        for x in sorted(att):
            st_first.setdefault(x[2], x[0])
        for c in raw_c:
            if not c["sandbox"] and c["dst"] in st_first:
                off = rel(st_first[c["dst"]]) - c["ts"]
                break
        if off is None:
            dns_st = next((rel(c[2]) for c in calls if c[3] in ("connect", "sendto") and "htons(53)" in c[4]), None)
            dns_pk = next((c["ts"] for c in raw_c if c["dport"] == 53), None)
            if dns_st is not None and dns_pk is not None:
                off = dns_st - dns_pk
        if off is None:
            off = next((rel(c[2]) for c in calls if c[3] in ("connect", "sendto")), 0.0) - (raw_c[0]["ts"] if raw_c else 0)
        for c in raw_c:
            c["t"] = round(c.pop("ts") + off, 3)
        conns = raw_c
        mine = [(c["t"], None, c["dst"], c["dport"]) for c in conns if not c["sandbox"] and c["dport"] not in (53,)]
        for s in find_scans(mine):
            pcap_scans.append(s)
            events.append({"t": s["t0"], "t1": s["t1"], "pid": None, "group": "scan",
                           "label": f"Quét cổng {s['port']} (thấy trên mạng)",
                           "detail": f"{s['n_dst']} IP khác nhau, {s['n']} gói SYN trong {s['t1'] - s['t0']:.1f} s".replace(".", ","),
                           "raw": f"network.pcap: SYN → {s['first'][2]}:{s['port']} …", "line": None, "n": s["n"]})
    else:
        missing.append("network.pcap")
    if len(conns) > 20000:                                      # giới hạn: lấy mẫu đều khi quá nhiều chấm, đủ cho hình
        step = len(conns) // 20000 + 1
        conns = conns[::step]

    events.sort(key=lambda e: e["t"])
    return {
        "sha256": rj.get("sha256") or os.path.basename(rd.rstrip("/\\")), "chip": rj.get("chip", ""),
        "arch": rj.get("arch", ""), "slot": rj.get("slot", ""), "kind": rj.get("kind", ""),
        "label": label or {"benign": "Lành tính", "selftest": "Chạy thử"}.get(rj.get("kind"), "Mã độc"),
        "net_mode": net_mode(rj.get("fake_net")) if rj else "", "started": rj.get("started", ""),
        "seconds": rj.get("seconds"), "duration": rj.get("analysis_duration") or 120, "vm_ip": vm_ip,
        "evidence": ev, "procs": sorted(procs.values(), key=lambda p: p["start"]), "events": events,
        "conns": conns, "summary": summarize(events, conns, procs), "missing": missing,
    }


def summarize(events, conns, procs):
    g = defaultdict(list)
    for e in events:
        g[e["group"]].append(e)
    s = []
    if g["exec"]:
        n = max(0, len(procs) - 1)
        s.append(f"Mẫu được chạy trong máy IoT và sinh {n} tiến trình con." if n else "Mẫu chạy trong máy IoT, 1 tiến trình, không sinh tiến trình con.")
    hide = [x for k in ("rename", "daemon", "watchdog", "lock") for x in g[k][:1] if k != "lock" or "khoá" in x["label"]]
    if hide:
        s.append("Tự che giấu / giữ mình: " + "; ".join(e["label"].lower() + (f" {e['detail']}" if e["detail"] and e["group"] == "rename" else "") for e in hide) + ".")
    if g["dns"]:
        s.append(f"Hỏi DNS {sum(e['n'] for e in g['dns'])} lần (tới {', '.join(sorted({e['detail'] for e in g['dns']}))}).")
    if g["connect"]:
        top = defaultdict(int)
        for e in g["connect"]:
            top[e["detail"]] += e["n"]
        best = sorted(top.items(), key=lambda x: -x[1])[:3]
        s.append(f"Kết nối ra ngoài tới {len(top)} địa chỉ, nhiều nhất: " + ", ".join(f"{k} ({v} lần)" for k, v in best) + ".")
    kills = [e for e in g["kill"] if "tín hiệu" in e["label"]]
    if kills:
        s.append(f"Gửi tín hiệu dừng tới {len({e['detail'].split(',')[0] for e in kills})} tiến trình khác trong máy IoT.")
    net_scan = [e for e in g["scan"] if e["pid"] is None]          # quét thấy trên mạng có cổng thật; không có thì lấy từ strace
    for e in net_scan or g["scan"]:
        s.append(f"{e['label']}: {e['detail']}.")
    mine = [c for c in conns if not c["sandbox"]]
    if conns:
        s.append(f"Mọi gói rời máy IoT ({len(mine)} lần thử) dừng ở gateway ngõ cụt của sandbox, không tới Internet thật.")
    if not g["exec"] and not events:
        s.append("Không có dữ liệu hành vi (thiếu strace).")
    elif len(events) <= 2 and not conns:
        s.append("Mẫu gần như không làm gì trong thời gian quan sát.")
    return s


# ---------- trang ----------
def render(runs, out):
    tpl = open(os.path.join(HERE, "report_template.html"), encoding="utf-8").read()
    data = {"runs": runs, "generated": datetime.datetime.now().isoformat(timespec="seconds")}
    js = json.dumps(data, ensure_ascii=False).replace("<", "\\u003c")     # không đóng được </script> dù log chứa gì
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write(tpl.replace("/*__DATA__*/null", js))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("run_dir")
    ap.add_argument("run_dir2", nargs="?")
    ap.add_argument("--label")
    ap.add_argument("--label2")
    ap.add_argument("-o", "--out")
    a = ap.parse_args(argv)
    for d in filter(None, (a.run_dir, a.run_dir2)):
        if not any(os.path.exists(os.path.join(d, f)) for f in ("run.json", "strace.log")):
            print(f"{d}: không có run.json lẫn strace.log", file=sys.stderr)
            return 2
    runs = [build_run(a.run_dir, a.label)] + ([build_run(a.run_dir2, a.label2)] if a.run_dir2 else [])
    name = f"{runs[0]['chip']}_{runs[0]['sha256'][:8]}" + (f"_vs_{runs[1]['sha256'][:8]}" if len(runs) > 1 else "")
    out = render(runs, a.out or os.path.join(REPO, "outputs", "results", "showcase", name + ".html"))
    print(out)
    for r in runs:
        cnt = defaultdict(int)
        for e in r["events"]:
            cnt[e["group"]] += 1
        print(f"  {r['chip']} {r['sha256'][:12]} {r['label']}: sự kiện {dict(cnt)}; kết nối mẫu "
              f"{sum(not c['sandbox'] for c in r['conns'])}, sandbox {sum(c['sandbox'] for c in r['conns'])}; thiếu {r['missing']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
