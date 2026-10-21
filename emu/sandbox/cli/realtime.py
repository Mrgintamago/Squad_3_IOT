#!/usr/bin/env python3
"""Đọc realtime strace / sar / pcap của 1 máy IoT đang chạy mẫu, từ PHÍA UBUNTU, rồi gửi đi như một forwarder.

Không cài gì vào máy IoT (image CIC là OpenWrt 32-bit; agent trong máy làm lệch sar/strace, thêm gói vào pcap và phải
mở đường mạng ra ngoài). Nguồn:
  - strace.log, sar.out: đọc từ file đĩa root.ext4 máy IoT đang dùng (data/<sha>/image/root.ext4), không mount, không
    ghi vào image. RT_READ="replay" (mặc định): mỗi lượt chép thưa image ra RAM (/dev/shm) + `e2fsck -E journal_only`
    trên bản chép rồi debugfs (~0,1 s): cần cho MIPS/MIPSEL/x86, vì cỡ file mới chỉ nằm trong journal ext4.
    RT_READ="direct": debugfs thẳng trên image (rẻ hơn, chỉ đủ cho ARM). Kernel máy IoT ghi xuống đĩa trễ (dirty_expire
    30 s); RT_DIRTY_CENTISECS="100" hạ còn 1 s nhưng lệch sar_disk_* (handoff mục 5, 8).
  - Cuối lượt: so phần strace đã gửi với strace.log thật worker nhận ở pha 2 (summary.verified).
  - network.pcap: tshark của worker ghi ở phía Ubuntu → thấy gói gần như ngay.
Đích:
  - luôn ghi: ~/sandbox_var/live/events.jsonl (mọi máy, 1 dòng JSON / sự kiện) và live/<máy>/<sha>/events.jsonl
  - RT_SYSLOG="host:port[/tcp|/udp]"  → Wazuh manager (remote syslog), mỗi sự kiện 1 dòng JSON trần
  - RT_HEC_URL + RT_HEC_TOKEN        → Splunk HTTP Event Collector
  Máy nhận nên là 1 VM riêng (headless) cùng mạng Host-only; máy IoT không tới được nó (sandbox check kiểm thật).

  realtime.py follow <máy> [--sha SHA] [--interval 2] [--quiet]   theo 1 lượt chạy mẫu tới khi worker lấy xong log
  realtime.py test                                                 gửi 1 sự kiện thử tới mọi đích đã cấu hình
Người dùng gọi qua menu của lab.sh / lab.ps1 (Chạy mẫu → Theo dõi realtime: Có; Cài đặt realtime; Gửi thử).
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sandbox as sbx  # noqa: E402  (đường dẫn, cấu hình, máy: dùng chung với lệnh sandbox)

ROOTFS = "/image/root.ext4"        # image_rootfs_path của cả 4 chip trong ARCH_CONFIGS (worker/service/analysis.py)
GUEST_STRACE = "/strace.log"       # analysis.py: strace -o /strace.log
GUEST_SAR = "/sar.out"             # analysis.py: sar -o sar.out, shell đứng ở / (cả ARM)
MAX_FORWARD_PER_TICK = 5000        # strace của mẫu có thể rất dày: JSONL ghi đủ, gửi đi tối đa từng này mỗi lượt đọc
ARGS_MAX = 1024                    # cắt chuỗi tham số syscall khi gửi đi


def now_iso():
    return datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="milliseconds")


# ---------------------------------------------------------------- đọc file trong image ext4 (không mount)
def debugfs(image, req):
    r = subprocess.run(["debugfs", "-R", req, image], capture_output=True)
    return r.stdout


def guest_size(image, path):
    m = re.search(rb"Size: (\d+)", debugfs(image, f"stat {path}"))
    return int(m.group(1)) if m else None


def guest_read(image, path):
    return debugfs(image, f"cat {path}")


class ImageView:
    """Bản nhìn được của image đang chạy. 'direct': chính image. 'replay': bản chép thưa ra RAM, đã replay journal
    (e2fsck chỉ chạy trên bản chép; image máy IoT đang dùng không bị đụng tới)."""

    def __init__(self, image, mode="replay", tag="x"):
        self.image, self.mode = image, mode
        d = "/dev/shm" if os.path.isdir("/dev/shm") and os.access("/dev/shm", os.W_OK) else tempfile.gettempdir()
        self.tmp = os.path.join(d, f"iot-sandbox-rt-{tag}-{os.getpid()}.ext4")

    def snapshot(self):
        if self.mode == "direct":
            return self.image
        r = subprocess.run(["cp", "--sparse=always", self.image, self.tmp], capture_output=True)
        if r.returncode != 0:
            return self.image
        subprocess.run(["e2fsck", "-E", "journal_only", "-y", self.tmp], capture_output=True)  # 0/1 = đã replay
        return self.tmp

    def close(self):
        try:
            os.remove(self.tmp)
        except OSError:
            pass


class LineTail:
    """Các dòng TRỌN VẸN mới của 1 file đang được ghi (bỏ dòng cuối chưa có '\\n'; phần đĩa chưa ghi đọc ra là byte 0)."""

    def __init__(self):
        self.off = 0
        self.h = hashlib.sha256()     # băm phần đã đọc, để đối chiếu với file thật lúc cuối

    def feed(self, data):
        data = data.split(b"\0", 1)[0]
        if len(data) <= self.off:
            return []
        end = data.rfind(b"\n", self.off)
        if end < 0:
            return []
        chunk = data[self.off:end + 1]
        self.off = end + 1
        self.h.update(chunk)
        return chunk.decode("utf-8", errors="replace").splitlines()

    def verify(self, full):
        """Phần đã đọc có trùng từng byte với đầu file thật không"""
        return hashlib.sha256(full[:self.off]).hexdigest() == self.h.hexdigest()


STRACE_RE = re.compile(r"^(\d+)\s+(\d\d:\d\d:\d\d\.\d+)\s+(.*)$")
CALL_RE = re.compile(r"^(?:<\.\.\. )?([a-z_][a-z0-9_]*)(?: resumed>|\()(.*)$")
RET_RE = re.compile(r"\)\s+=\s+(\S+)(.*?)(?:\s+<(\d+\.\d+)>)?$")


def parse_strace(line):
    """1 dòng strace -f -tt -T -y -yy → dict. Dòng lạ vẫn giữ nguyên ở 'raw'."""
    ev = {"raw": line[:ARGS_MAX]}
    m = STRACE_RE.match(line)
    if not m:
        return ev
    ev.update(pid=int(m.group(1)), guest_time=m.group(2))
    rest = m.group(3)
    if rest.startswith("+++"):
        ev["event"] = "exit"
        mm = re.search(r"exited with (\d+)|killed by (\w+)", rest)
        if mm:
            ev["exit"] = mm.group(1) or mm.group(2)
        return ev
    if rest.startswith("---"):
        ev["event"] = "signal"
        mm = re.match(r"--- (\w+)", rest)
        ev["signal"] = mm.group(1) if mm else ""
        return ev
    mm = CALL_RE.match(rest)
    if mm:
        ev["event"] = "syscall"
        ev["syscall"] = mm.group(1)
        if "<unfinished ...>" in rest:
            ev["unfinished"] = True
        r = RET_RE.search(rest)
        if r:
            ev["ret"] = r.group(1)
            if r.group(3):
                ev["dur"] = float(r.group(3))
    return ev


def guest_lag(guest_hms, now):
    """Độ trễ ước lượng: giờ Ubuntu bây giờ − giờ trên dòng strace. QEMU đặt đồng hồ máy IoT theo giờ UTC của Ubuntu
    lúc boot (-rtc mặc định), máy IoT không có NTP → lệch nhau chỉ vài giây trong 1 lượt chạy."""
    h, mi, s = guest_hms.split(":")
    t = datetime.datetime.fromtimestamp(now, datetime.timezone.utc)
    g = t.replace(hour=int(h), minute=int(mi), second=0, microsecond=0) + datetime.timedelta(seconds=float(s))
    lag = (t - g).total_seconds()
    if lag < -43200:           # qua nửa đêm
        lag += 86400
    return round(lag, 2)


# ---------------------------------------------------------------- pcap / pcapng của tshark (đọc dần)
class PcapTail:
    def __init__(self, path):
        self.path, self.off, self.endian, self.kind = path, 0, "<", None

    def feed(self):
        try:
            with open(self.path, "rb") as f:
                f.seek(self.off)
                data = f.read()
        except OSError:
            return []
        out, pos = [], 0
        if self.kind is None:
            if len(data) < 12:
                return []
            if data[:4] in (b"\xd4\xc3\xb2\xa1", b"\xa1\xb2\xc3\xd4"):
                self.kind, self.endian = "pcap", "<" if data[:4] == b"\xd4\xc3\xb2\xa1" else ">"
                pos = 24
            else:
                self.kind = "pcapng"
                self.endian = "<" if data[8:12] == b"\x4d\x3c\x2b\x1a" else ">"
        e = self.endian
        while True:
            if self.kind == "pcap":
                if pos + 16 > len(data):
                    break
                sec, usec, incl = struct.unpack(e + "III", data[pos:pos + 12])
                if pos + 16 + incl > len(data):
                    break
                out.append((sec + usec / 1e6, data[pos + 16:pos + 16 + incl]))
                pos += 16 + incl
            else:
                if pos + 12 > len(data):
                    break
                btype, blen = struct.unpack(e + "II", data[pos:pos + 8])
                if blen < 12 or pos + blen > len(data):
                    break
                if btype == 6:      # Enhanced Packet Block (dumpcap: độ phân giải mặc định micro giây)
                    hi, lo, cap = struct.unpack(e + "III", data[pos + 12:pos + 24])
                    out.append((((hi << 32) | lo) / 1e6, data[pos + 28:pos + 28 + cap]))
                pos += blen
        self.off += pos
        return out


def parse_packet(ts, pkt):
    ev = {"pkt_time": datetime.datetime.fromtimestamp(ts, datetime.timezone.utc).isoformat(timespec="microseconds"),
          "len": len(pkt)}
    if len(pkt) < 14:
        return ev
    mac = lambda b: ":".join(f"{x:02x}" for x in b)   # noqa: E731
    ev.update(eth_dst=mac(pkt[0:6]), eth_src=mac(pkt[6:12]))
    et = struct.unpack(">H", pkt[12:14])[0]
    p = pkt[14:]
    if et == 0x0806:
        ev["proto"] = "arp"
        if len(p) >= 28:
            ev.update(src_ip=socket.inet_ntoa(p[14:18]), dst_ip=socket.inet_ntoa(p[24:28]))
        return ev
    if et == 0x86DD:
        ev["proto"] = "ipv6"
        return ev
    if et != 0x0800 or len(p) < 20:
        ev["proto"] = f"0x{et:04x}"
        return ev
    ihl = (p[0] & 15) * 4
    ev.update(proto="ipv4", ttl=p[8], src_ip=socket.inet_ntoa(p[12:16]), dst_ip=socket.inet_ntoa(p[16:20]))
    ip_p, l4 = p[9], p[ihl:]
    if ip_p in (6, 17) and len(l4) >= 4:
        ev.update(transport="tcp" if ip_p == 6 else "udp", sport=struct.unpack(">H", l4[0:2])[0],
                  dport=struct.unpack(">H", l4[2:4])[0])
        if ip_p == 6 and len(l4) >= 14:
            ev["tcp_flags"] = "".join(f for b, f in zip(range(5, -1, -1), "UAPRSF") if l4[13] >> b & 1)
    elif ip_p == 1:
        ev["transport"] = "icmp"
        if l4:
            ev["icmp_type"] = l4[0]
    else:
        ev["transport"] = str(ip_p)
    return ev


# ---------------------------------------------------------------- đích gửi
class JsonlSink:
    def __init__(self, path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        self.f = open(path, "a")
        self.name = path

    def send(self, events):
        for e in events:
            self.f.write(json.dumps(e, ensure_ascii=False) + "\n")
        self.f.flush()


class SyslogSink:
    """Wazuh manager nhận syslog từ xa (ossec.conf <remote><connection>syslog</connection>). Mỗi sự kiện 1 dòng JSON
    trần (không header syslog): decoder `json` có sẵn của Wazuh chỉ bắt dòng bắt đầu bằng '{' — có header
    "<pri>Mmm dd hh:mm:ss máy iot-sandbox:" thì không khớp decoder nào (đã thử bằng wazuh-logtest 4.14.9). remoted tự
    ghi IP nguồn. Luật: realtime/wazuh_local_rules.xml. TCP: mỗi sự kiện kết thúc bằng '\\n'."""

    def __init__(self, spec):
        hp, _, proto = spec.partition("/")
        host, _, port = hp.rpartition(":")
        self.host, self.port, self.proto = host or hp, int(port or 514), (proto or "tcp").lower()
        self.name = f"syslog {self.host}:{self.port}/{self.proto}"
        self.sock, self.me = None, socket.gethostname()

    def _msg(self, e):
        return json.dumps(dict(e, sandbox=dict(e.get("sandbox", {}), host=self.me)), ensure_ascii=False)

    def send(self, events):
        if self.proto == "udp":
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            for e in events:
                s.sendto(self._msg(e).encode()[:60000], (self.host, self.port))
            s.close()
            return
        if self.sock is None:
            self.sock = socket.create_connection((self.host, self.port), timeout=5)
        try:
            self.sock.sendall("".join(self._msg(e) + "\n" for e in events).encode())
        except OSError:
            self.close()
            raise

    def close(self):
        if self.sock is not None:
            self.sock.close()
            self.sock = None


class HecSink:
    """Splunk HTTP Event Collector: POST nhiều sự kiện 1 lần, sourcetype iot:sandbox:<loại>. http:// dùng được trong mạng
    Host-only riêng của lab; https:// thì kiểm chứng chỉ bình thường (RT_HEC_CA: file CA của Splunk nếu tự ký)."""

    def __init__(self, url, token, ca=""):
        self.url, self.token, self.name = url, token, f"HEC {url}"
        self.ctx = None
        if url.startswith("https://"):
            import ssl
            self.ctx = ssl.create_default_context(cafile=ca or None)
            if ca:
                # CA riêng chỉ để tin đúng máy Splunk này: chứng chỉ mặc định của Splunk có CN=SplunkServerDefaultCert
                # (không khớp IP) và thiếu phần mở rộng mà Python 3.13 đòi khi kiểm chặt → vẫn kiểm chuỗi theo CA đó
                self.ctx.check_hostname = False
                self.ctx.verify_flags &= ~ssl.VERIFY_X509_STRICT

    def send(self, events):
        body = "".join(json.dumps({"time": e["_t"], "host": socket.gethostname(), "source": "iot-sandbox",
                                   "sourcetype": f"iot:sandbox:{e.get('type', 'event')}",
                                   "event": {k: v for k, v in e.items() if k != "_t"}}, ensure_ascii=False)
                       for e in events).encode()
        req = urllib.request.Request(self.url, data=body, method="POST",
                                     headers={"Authorization": f"Splunk {self.token}", "Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=10, context=self.ctx) as r:
            r.read()

    def close(self):
        pass


def remote_sinks(conf):
    out = []
    if conf.get("RT_SYSLOG"):
        out.append(SyslogSink(conf["RT_SYSLOG"]))
    if conf.get("RT_HEC_URL"):
        if not conf.get("RT_HEC_TOKEN"):
            raise SystemExit("RT_HEC_URL có nhưng thiếu RT_HEC_TOKEN trong sandbox.conf")
        out.append(HecSink(conf["RT_HEC_URL"], conf["RT_HEC_TOKEN"], conf.get("RT_HEC_CA", "")))
    return out


class Forwarder:
    """Ghi JSONL (đủ hết) + gửi đi (tối đa MAX_FORWARD_PER_TICK sự kiện mỗi lượt; đích lỗi thì đếm, không dừng đọc)."""

    def __init__(self, local, remote):
        self.local, self.remote = local, remote
        self.sent = {s.name: 0 for s in remote}
        self.failed = {s.name: 0 for s in remote}
        self.dropped = 0
        self.last_error = {}

    def emit(self, events):
        if not events:
            return
        for e in events:
            e.setdefault("_t", time.time())
        clean = [{k: v for k, v in e.items() if k != "_t"} for e in events]
        for s in self.local:
            s.send(clean)
        fwd = events[:MAX_FORWARD_PER_TICK]
        self.dropped += len(events) - len(fwd)
        for s in self.remote:
            try:
                s.send(fwd if isinstance(s, HecSink) else [{k: v for k, v in e.items() if k != "_t"} for e in fwd])
                self.sent[s.name] += len(fwd)
            except (OSError, ValueError) as ex:
                self.failed[s.name] += len(fwd)
                self.last_error[s.name] = f"{type(ex).__name__}: {ex}"[:200]

    def close(self):
        for s in self.remote:
            s.close()


# ---------------------------------------------------------------- theo 1 lượt chạy mẫu
def wait_job(slot, sha, timeout):
    end = time.time() + timeout
    while time.time() < end:
        cur = sbx.current(slot)
        if cur.get("sha") and (not sha or cur["sha"] == sha) and cur.get("status") == "running":
            return cur
        time.sleep(1)
    return None


def follow(slot, sha=None, interval=2.0, quiet=False, wait=60):
    conf = sbx.load_conf()
    cur = wait_job(slot, sha, wait)
    if not cur:
        print(f"{slot}: không có mẫu nào đang chạy" + (f" (chờ {sha[:12]} {wait} s)" if sha else ""), flush=True)
        return 2
    sha, chip = cur["sha"], sbx.slot_chip(slot)
    task = sbx.P("data", sha)
    image = task + ROOTFS
    read_mode = conf.get("RT_READ") or "replay"
    view = ImageView(image, read_mode, slot)
    live = sbx.P("live", slot, sha)
    os.makedirs(live, exist_ok=True)
    try:
        rt_dirty = open(sbx.P("worker", slot, "rt_dirty_cs")).read().strip()
    except OSError:
        rt_dirty = ""
    base = {"sandbox": {"slot": slot, "chip": chip, "arch": sbx.ARCH[chip], "sha256": sha, "run_kind": cur.get("kind"),
                        "fake_net": bool(cur.get("fake_net")), "rt_dirty_cs": rt_dirty or None}}
    fwd = Forwarder([JsonlSink(os.path.join(live, "events.jsonl")), JsonlSink(sbx.P("live", "events.jsonl"))],
                    remote_sinks(conf))
    st, ptail = LineTail(), PcapTail(os.path.join(task, "network.pcap"))
    seen = {"strace_lines": 0, "pcap_packets": 0, "sar_bytes": 0}
    lags, t0, last_sar = [], time.time(), 0
    last_guest = [None]          # giờ (trong máy IoT) của dòng strace mới nhất đã thấy

    def ev(typ, **kw):
        return dict(base, **{"@timestamp": now_iso(), "type": typ}, **kw)

    def strace_events(lines, now, source):
        out = []
        for ln in lines:
            seen["strace_lines"] += 1
            e = parse_strace(ln)
            if "guest_time" in e:
                e["lag_s"] = guest_lag(e["guest_time"], now)
            e["line_no"], e["from"] = seen["strace_lines"], source
            out.append(ev("strace", **e))
            if "guest_time" in e:
                last_guest[0] = e["guest_time"]
        return out

    fwd.emit([ev("status", status="start", note="forwarder bắt đầu đọc", interval_s=interval,
                 sinks=[s.name for s in fwd.remote])])
    if not quiet:
        print(f"{slot}: đọc realtime mẫu {sha[:12]} ({chip}) mỗi {interval} s ({read_mode}) → {live}/events.jsonl"
              + (f" + {', '.join(s.name for s in fwd.remote)}" if fwd.remote else "")
              + (f"; RT_DIRTY_CENTISECS={rt_dirty}" if rt_dirty else "; giữ nguyên máy IoT (trễ ~26 s)"), flush=True)
    final, verified = False, None
    while True:
        t = time.time()
        batch = []
        uploaded = os.path.join(task, "strace.log")
        if os.path.isfile(uploaded):
            # pha 2 đã gửi strace.log lên worker: bản cuối cùng, đối chiếu, đọc nốt phần còn thiếu rồi dừng
            full = open(uploaded, "rb").read()
            verified = st.verify(full)
            batch += strace_events(st.feed(full), t, "upload")
            final = True
        elif os.path.isfile(image):
            snap = view.snapshot()
            sz = guest_size(snap, GUEST_STRACE)
            if sz and sz > st.off:
                batch += strace_events(st.feed(guest_read(snap, GUEST_STRACE)), t, "image")
            if last_guest[0]:
                # mỗi lượt: dòng mới nhất thấy được đã cũ bao lâu (độ trễ thật sự của forwarder)
                lags.append(guest_lag(last_guest[0], t))
            ss = guest_size(snap, GUEST_SAR) or 0
            if ss > last_sar:
                data = guest_read(snap, GUEST_SAR)
                with open(os.path.join(live, "sar.out"), "wb") as f:
                    f.write(data)
                last_sar = seen["sar_bytes"] = ss
                # sar.out là file nhị phân của sysstat trong máy IoT: chuyển thành số ở convert/ (sadf), ở đây báo cỡ
                batch.append(ev("sar", bytes=ss, records_est=None))
        for pts, pkt in ptail.feed():
            seen["pcap_packets"] += 1
            batch.append(ev("pcap", n=seen["pcap_packets"], **parse_packet(pts, pkt)))
        fwd.emit(batch)
        if not quiet and batch:
            print(f"  +{time.time() - t0:5.0f} s  strace {seen['strace_lines']} dòng"
                  f"{f' (trễ {lags[-1]} s)' if lags else ''}  pcap {seen['pcap_packets']} gói  sar.out {seen['sar_bytes']} B",
                  flush=True)
        if final or not os.path.isdir(task) or (not sbx.busy(slot) and time.time() - t0 > 20):
            break
        time.sleep(max(0.2, interval - (time.time() - t)))
    view.close()
    lag_sorted = sorted(lags)
    summary = {"lines": seen["strace_lines"], "pcap_packets": seen["pcap_packets"], "sar_bytes": seen["sar_bytes"],
               "seconds": round(time.time() - t0), "complete": final, "read_mode": read_mode,
               # True: mọi dòng strace đã gửi trùng từng byte với strace.log thật; False: có dòng đọc lúc image ghi dở
               "verified": verified,
               "lag_s": {"median": lag_sorted[len(lag_sorted) // 2], "max": lag_sorted[-1], "n": len(lags)} if lags else None,
               "sent": fwd.sent, "failed": fwd.failed, "dropped_forward": fwd.dropped, "errors": fwd.last_error,
               "rt_dirty_cs": rt_dirty or None}
    fwd.emit([ev("status", status="end", summary=summary)])
    fwd.close()
    json.dump(summary, open(os.path.join(live, "summary.json"), "w"), ensure_ascii=False, indent=1)
    if not quiet:
        lg = summary["lag_s"]
        print(f"{slot}: xong {sha[:12]}: strace {summary['lines']} dòng, pcap {summary['pcap_packets']} gói"
              + (f", trễ strace trung vị {lg['median']} s / tối đa {lg['max']} s" if lg else "")
              + {True: ", khớp strace.log thật", False: ", KHÔNG khớp strace.log thật", None: ""}[verified]
              + "".join(f", {k}: gửi {fwd.sent[k]}, lỗi {fwd.failed[k]}" for k in fwd.sent), flush=True)
    return 0


def test(conf=None):
    conf = conf or sbx.load_conf()
    sinks = remote_sinks(conf)
    if not sinks:
        print("Chưa cấu hình máy nhận: đặt RT_SYSLOG (Wazuh) hoặc RT_HEC_URL + RT_HEC_TOKEN (Splunk) trong " + sbx.CONF_PATH)
        return 1
    rc = 0
    for s in sinks:
        e = {"@timestamp": now_iso(), "type": "status", "status": "test", "note": "iot-sandbox: sự kiện thử",
             "sandbox": {"slot": "test", "chip": "-", "sha256": "test"}, "_t": time.time()}
        try:
            s.send([e] if isinstance(s, HecSink) else [{k: v for k, v in e.items() if k != "_t"}])
            print(f"  ĐẠT: {s.name} nhận sự kiện thử (tìm type=status status=test bên Wazuh/Splunk)")
        except (OSError, ValueError) as ex:
            rc = 1
            print(f"  HỎNG: {s.name}: {type(ex).__name__}: {ex}")
        s.close()
    return rc


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("follow")
    p.add_argument("slot")
    p.add_argument("--sha")
    p.add_argument("--interval", type=float, default=2.0)
    p.add_argument("--wait", type=int, default=60, help="chờ mẫu bắt đầu tối đa bao nhiêu giây")
    p.add_argument("--quiet", action="store_true")
    sub.add_parser("test")
    a = ap.parse_args()
    if a.cmd == "test":
        return test()
    if not sbx.is_slot(a.slot):
        ap.error(f"không có máy '{a.slot}'")
    return follow(a.slot, a.sha, a.interval, a.quiet, a.wait)


if __name__ == "__main__":
    sys.exit(main())
