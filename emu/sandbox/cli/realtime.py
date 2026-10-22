#!/usr/bin/env python3
"""Đọc realtime strace / sar / pcap của 1 máy IoT đang chạy mẫu, từ PHÍA UBUNTU, rồi gửi đi như một forwarder.

Không cài gì vào máy IoT (image CIC là OpenWrt 32-bit; agent trong máy làm lệch sar/strace, thêm gói vào pcap và phải
mở đường mạng ra ngoài). Nguồn:
  - strace.log: đọc từ RAM máy IoT (bộ nhớ tiến trình QEMU, /proc/<pid>/mem — cli/ram_read.py). strace ghi vào page
    cache của kernel máy IoT NGAY nên dòng xuất hiện trong RAM trễ < 1 s; ghi xuống đĩa mới trễ ~10–40 s. Cần quyền
    root để đọc /proc/<pid>/mem (forwarder được sandbox_worker chạy bằng sudo). Không có RAM (vd chạy không root) thì tự
    chuyển sang đọc đĩa như cũ. ~4–5% dòng vắt qua 2 trang 4 KB không đọc được từ RAM ngay → bù từ file đĩa.
  - sar.out: dựng lại từ RAM (cli/sar_ram.py) rồi giải mã bằng `sadf` 12.7.9 như dataset (ARM nâng định dạng `-c`, build ở
    setup/sandbox_env.sh). mips/mipsel/x86 realtime đầy đủ; ARM (bản ghi > 4 KB) phần đuôi chưa ghi đĩa theo trễ đĩa.
  - Đĩa (nền + bù): data/<sha>/image/root.ext4, chép thưa ra /dev/shm + `e2fsck -E journal_only` (replay journal) rồi
    debugfs, không mount, không ghi vào image máy IoT đang dùng.
  - Cuối lượt: đối chiếu mọi dòng đã gửi với strace.log thật worker nhận ở pha 2 (summary.verified / extra_strace).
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
import pcapread  # noqa: E402     (đọc dần pcap/pcapng, giờ quy về micro giây)
import edge_ndjson  # noqa: E402  (luồng NDJSON v1 cho pipeline sống của Tâm)
import ram_read  # noqa: E402     (đọc strace từ RAM tiến trình QEMU)
import sar_ram  # noqa: E402      (dựng lại sar.out từ RAM, giải mã bằng sadf ghim)

ROOTFS = "/image/root.ext4"        # image_rootfs_path của cả 4 chip trong ARCH_CONFIGS (worker/service/analysis.py)
GUEST_STRACE = "/strace.log"       # analysis.py: strace -o /strace.log
GUEST_SAR = "/sar.out"             # analysis.py: sar -o sar.out, shell đứng ở / (cả ARM)
MAX_FORWARD_PER_TICK = 5000        # strace của mẫu có thể rất dày: JSONL ghi đủ, gửi đi tối đa từng này mỗi lượt đọc
ARGS_MAX = 1024                    # cắt chuỗi tham số syscall khi gửi đi
PAGE = 4096
SADF_VERSION = "12.7.9"           # bản sadf CIC dùng ra dataset (setup/build_sadf.sh), cho cả 4 chip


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
    """Gói mới của network.pcap (pcapng hoặc pcap): list (ts giây kiểu float, bytes). Giờ quy về micro giây như
    pipeline CIC (cli/pcapread.py), không phụ thuộc tshark ghi micro hay nano giây."""

    def __init__(self, path):
        self.s = pcapread.PcapStream(path)

    def feed(self):
        """[(ts, gói, sec, usec)]: sec/usec nguyên để tính cửa sổ pcap đúng như convert/ (pcap2csv)."""
        return [(sec + usec / 1e6, pkt, sec, usec) for sec, usec, pkt, _lt in self.s.feed()]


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
    """Máy nhận realtime: Wazuh (RT_SYSLOG) HOẶC Splunk (RT_HEC_URL), không gửi cả hai."""
    out = []
    if conf.get("RT_SYSLOG") and conf.get("RT_HEC_URL"):
        raise SystemExit("sandbox.conf đặt cả RT_SYSLOG (Wazuh) lẫn RT_HEC_URL (Splunk): chỉ chọn 1 "
                         "(lab realtime-setup, hoặc xoá 1 dòng trong " + sbx.CONF_PATH + ")")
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


def reexec_root():
    """Đọc /proc/<pid QEMU>/mem cần root. Nếu chưa phải root và có quyền sudo không mật khẩu (setup cài luật sudoers
    hẹp cho đúng lệnh này), tự chạy lại bằng sudo. Không có thì chạy tiếp bằng user thường (tự lùi về đọc đĩa)."""
    if os.geteuid() == 0 or os.environ.get("SBX_RT_NOROOT"):
        return
    try:
        if subprocess.run(["sudo", "-n", "true"], capture_output=True, timeout=5).returncode != 0:
            return
    except (OSError, subprocess.SubprocessError):
        return
    os.execvp("sudo", ["sudo", "-n", sys.executable, os.path.abspath(__file__)] + sys.argv[1:])


OWNER = None     # (uid, gid) của người dùng sở hữu sandbox: để chown file khi forwarder chạy bằng root


def _owner():
    global OWNER
    if OWNER is None:
        import pwd
        name = sbx.etc_conf().get("SBX_OWNER") or ""
        try:
            p = pwd.getpwnam(name)
            OWNER = (p.pw_uid, p.pw_gid)
        except KeyError:
            OWNER = (-1, -1)
    return OWNER


def own_fix(path):
    """Khi chạy bằng root: trả quyền sở hữu file/thư mục về người dùng sandbox (để `sandbox run` user gom kết quả được)."""
    if os.geteuid() != 0:
        return
    uid, gid = _owner()
    if uid < 0:
        return
    try:
        os.chown(path, uid, gid)
    except OSError:
        pass


def sadf_bin(chip):
    """sadf 12.7.9 (setup/build_sadf.sh → ~/sandbox_var/tools/sadf-12.7.9/, kèm sysstat.ioconf): cùng bản CIC đã
    dùng ra dataset, đọc được file của cả 4 chip (ARM qua `sadf -c`)."""
    return sbx.P("tools", f"sadf-{SADF_VERSION}", "sadf")


def open_ram(image):
    """Tìm tiến trình QEMU của mẫu và vùng RAM máy IoT. (pid, region) hoặc (None, None) nếu không đọc được (cần root)."""
    pid = ram_read.qemu_pid(image)
    if not pid:
        return None, None
    region = ram_read.ram_region(pid, ram_read.ram_bytes_of(pid))
    if not region:
        return None, None
    if ram_read.read_region(pid, (region[0], min(region[1], region[0] + PAGE))) is None:
        return None, None            # không có quyền đọc /proc/<pid>/mem
    return pid, region


AGENT_PORTS = (8012, 8013)        # forwarder có sẵn trong máy (cli/sandbox.py AGENT_PORTS, net/sandbox_net.sh)


def follow(slot, sha=None, interval=2.0, quiet=False, wait=60, source="ram"):
    """source="ram": đọc RAM máy IoT từ ngoài (không đổi gì trong máy). source="agent": đọc bản sao strace.log /
    sar.out do forwarder có sẵn trong máy (busybox tail | nc) gửi tới bộ thu cli/rt_collect.py (live/<máy>/<sha>/agent/);
    gói của chính forwarder bị bỏ khỏi luồng pcap và đếm riêng (agent_traffic)."""
    conf = sbx.load_conf()
    cur = wait_job(slot, sha, wait)
    if not cur:
        print(f"{slot}: không có mẫu nào đang chạy" + (f" (chờ {sha[:12]} {wait} s)" if sha else ""), flush=True)
        return 2
    sha, chip = cur["sha"], sbx.slot_chip(slot)
    task = sbx.P("data", sha)
    image = task + ROOTFS
    live = sbx.P("live", slot, sha)
    os.makedirs(live, exist_ok=True)
    own_fix(live); own_fix(os.path.dirname(live))
    view = ImageView(image, "replay", slot)         # đĩa: bù dòng strace vắt trang + nền dựng lại sar + bản cuối
    agent_dir = os.path.join(live, "agent")
    pid, region = (None, None) if source == "agent" else open_ram(image)
    # since: file sar của lượt này tạo sau lúc bộ đọc bắt đầu (trừ 120 s cho đồng hồ máy IoT trôi)
    sar = sar_ram.SarRam(sadf_bin(chip), chip, os.path.join(live, "sar_recon.sar"), since=time.time() - 120)
    # "agent": forwarder trong máy; "ram": đọc từ RAM (trễ < 1 s); "disk": chỉ đọc đĩa (thiếu quyền root để đọc RAM)
    read = "agent" if source == "agent" else ("ram" if pid else "disk")
    at = LineTail()
    agent_traffic = {}            # giây (Ubuntu) → [số gói, số byte] của forwarder trên tap0: để trừ khỏi cột mạng sar
    base = {"sandbox": {"slot": slot, "chip": chip, "arch": sbx.ARCH[chip], "sha256": sha, "run_kind": cur.get("kind"),
                        "fake_net": bool(cur.get("fake_net")), "rt_read": read}}
    fwd = Forwarder([JsonlSink(os.path.join(live, "events.jsonl")), JsonlSink(sbx.P("live", "events.jsonl"))],
                    remote_sinks(conf))
    own_fix(os.path.join(live, "events.jsonl")); own_fix(sbx.P("live", "events.jsonl"))
    n = sbx.subnet(slot)
    edge = edge_ndjson.EdgeStream(
        os.path.join(live, "edge.ndjson"), conf.get("RT_EDGE", ""), slot, chip, sha, cur.get("kind"),
        cur.get("fake_net"), read, {k: conf.get(k) for k in ("ANALYSIS_DURATION", "POST_ANALYSIS_WAIT", "MAX_PARALLEL")},
        agent=(AGENT_PORTS, f"192.168.{n}.3", f"192.168.{n}.2") if source == "agent" else None,
        marker=os.path.join(task, "strace_started"))
    st, ptail = LineTail(), PcapTail(os.path.join(task, "network.pcap"))
    seen = {"strace_lines": 0, "pcap_packets": 0, "sar_records": 0, "ram_strace": 0, "backfill_strace": 0}
    seen_lines = set()           # văn bản từng dòng strace đã phát (khử trùng RAM ↔ đĩa)
    t0, last_sar = time.time(), 0
    line_lags = []               # trễ từng dòng strace lúc bộ đọc thấy nó (giờ Ubuntu − giờ trên dòng, gồm lệch đồng hồ)
    last_guest = [None]

    def ev(typ, **kw):
        return dict(base, **{"@timestamp": now_iso(), "type": typ}, **kw)

    def strace_emit(lines, now, source):
        """lines: danh sách văn bản dòng strace (chưa phát). Khử trùng, xếp theo giờ máy IoT, phát."""
        fresh = []
        for ln in lines:
            if ln and ln not in seen_lines:
                seen_lines.add(ln)
                fresh.append(ln)
        # theo giờ máy IoT trên dòng ("PID  HH:MM:SS.uuuuuu ..."), không theo PID trước: gần thứ tự trong strace.log
        # (cửa sổ 20 syscall phụ thuộc thứ tự); dòng không có giờ giữ thứ tự cũ, xếp cuối
        fresh.sort(key=lambda s: (m.group(2) if (m := STRACE_RE.match(s)) else "~"))
        out = []
        for ln in fresh:
            seen["strace_lines"] += 1
            if source == "ram":
                seen["ram_strace"] += 1
            elif source == "agent":
                seen["agent_strace"] = seen.get("agent_strace", 0) + 1
            elif source == "backfill":
                seen["backfill_strace"] += 1
            e = parse_strace(ln)
            if "guest_time" in e:
                e["lag_s"] = guest_lag(e["guest_time"], now)
                last_guest[0] = e["guest_time"]
                if source != "upload":
                    line_lags.append(e["lag_s"])
            e["line_no"], e["from"] = seen["strace_lines"], source
            out.append(ev("strace", **e))
            edge.strace(ln, now, e.get("guest_time"))
        return out

    fwd.emit([ev("status", status="start", note="forwarder bắt đầu đọc", interval_s=interval, read=read,
                 sinks=[s.name for s in fwd.remote])])
    if not quiet:
        note = {"ram": "đọc từ RAM máy IoT (trễ < 1 s)", "disk": "chỉ đọc từ đĩa (cần root để đọc RAM; trễ 10–40 s)",
                "agent": "forwarder có sẵn trong máy (tail | nc)"}[read]
        print(f"{slot}: realtime mẫu {sha[:12]} ({chip}) mỗi {interval} s, {note} → {live}/events.jsonl"
              + (f" + {', '.join(s.name for s in fwd.remote)}" if fwd.remote else ""), flush=True)
    final, verified = False, None
    while True:
        t = time.time()
        batch = []
        uploaded = os.path.join(task, "strace.log")
        if source == "ram" and pid is None:
            # worker bật QEMU sau khi nhận mẫu 10–20 s (giải nén image, boot): tìm lại mỗi vòng tới khi thấy
            pid, region = open_ram(image)
            if pid:
                read = base["sandbox"]["rt_read"] = "ram"
        if not edge.started and edge.marker_time() is not None:
            edge.start()
        rambuf = ram_read.read_region(pid, region) if pid else None
        if pid and rambuf is None:
            pid = None                               # QEMU pha 1 đã tắt: thôi đọc RAM, phần còn lại lấy từ đĩa / upload
        if os.path.isfile(uploaded):
            # pha 2: strace.log thật đã lên worker. Đọc nốt mọi dòng chưa phát, đối chiếu rồi dừng.
            full = open(uploaded, "rb").read()
            truth = [ln for ln in full.decode("utf-8", "replace").split("\n") if ln]
            batch += strace_emit(truth, time.time(), "upload")
            verified = all(ln in seen_lines for ln in truth)
            seen["extra_strace"] = sum(1 for ln in seen_lines if ln not in set(truth))
            final = True
        elif source == "agent":
            try:
                batch += strace_emit(at.feed(open(os.path.join(agent_dir, "strace.log"), "rb").read()), time.time(), "agent")
            except OSError:
                pass
            try:
                data = open(os.path.join(agent_dir, "sar.out"), "rb").read()
            except OSError:
                data = b""
            recs, _ = sar.poll_file(data)
            for rec in recs:
                seen["sar_records"] += 1
                batch.append(ev("sar", second=rec.get("timestamp", {}).get("time"), n=seen["sar_records"], sar=rec))
                edge.sar(rec, time.time())
        elif os.path.isdir(task):
            if rambuf is not None:                   # strace từ RAM (chính)
                lines = [x.decode("utf-8", "replace").rstrip("\n") for x in ram_read.scan_buf(rambuf)]
                batch += strace_emit(lines, time.time(), "ram")
            snap = view.snapshot()                   # đĩa: bù dòng vắt trang + (nếu không có RAM) nguồn chính
            sz = guest_size(snap, GUEST_STRACE)
            if sz and sz > st.off:
                disk_lines = st.feed(guest_read(snap, GUEST_STRACE))
                batch += strace_emit(disk_lines, time.time(), "backfill" if rambuf is not None else "disk")
            # sar: dựng lại từ RAM đè lên file đĩa, giải mã bằng sadf ghim; ARM phần đuôi theo trễ đĩa
            disk_sar = guest_read(snap, GUEST_SAR)
            ss = len(disk_sar)
            if ss > last_sar:
                with open(os.path.join(live, "sar.out"), "wb") as f:
                    f.write(disk_sar)
                last_sar = ss
            recs, _ = sar.poll(rambuf, disk_sar) if rambuf is not None else ([], 0)
            for rec in recs:
                seen["sar_records"] += 1
                batch.append(ev("sar", second=rec.get("timestamp", {}).get("time"), n=seen["sar_records"], sar=rec))
                edge.sar(rec, time.time())
        for pts, pkt, psec, pusec in ptail.feed():
            edge.packet(psec, pusec, pkt, time.time())        # tự bỏ gói của forwarder trong máy (lượt agent)
            pk = parse_packet(pts, pkt)
            if source == "agent" and pk.get("transport") == "tcp" and (pk.get("sport") in AGENT_PORTS
                                                                      or pk.get("dport") in AGENT_PORTS):
                a = agent_traffic.setdefault(int(pts), [0, 0])
                a[0] += 1
                a[1] += len(pkt)
                continue                             # gói của chính forwarder: không phải hành vi của mẫu
            seen["pcap_packets"] = seen.get("pcap_packets", 0) + 1
            batch.append(ev("pcap", n=seen["pcap_packets"], **pk))
        fwd.emit(batch)
        edge.tick(time.time())
        if not quiet and batch:
            print(f"  +{time.time() - t0:5.0f} s  strace {seen['strace_lines']} dòng"
                  f"{f' (trễ dòng mới nhất {line_lags[-1]} s)' if line_lags else ''}  sar {seen['sar_records']} giây"
                  f"  pcap {seen.get('pcap_packets', 0)} gói", flush=True)
        if final or not os.path.isdir(task) or (not sbx.busy(slot) and time.time() - t0 > 20):
            break
        time.sleep(max(0.2, interval - (time.time() - t)))
    view.close()
    lag_sorted = sorted(line_lags)

    def q(p):
        return lag_sorted[min(len(lag_sorted) - 1, int(p * len(lag_sorted)))]
    if agent_traffic:
        with open(os.path.join(live, "agent_traffic.tsv"), "w") as f:    # giây \t gói \t byte (để trừ khỏi cột mạng sar)
            f.writelines(f"{k}\t{v[0]}\t{v[1]}\n" for k, v in sorted(agent_traffic.items()))
    summary = {"lines": seen["strace_lines"], "ram_strace": seen["ram_strace"], "backfill_strace": seen["backfill_strace"],
               "agent_strace": seen.get("agent_strace", 0),
               "agent_traffic": {"packets": sum(v[0] for v in agent_traffic.values()),
                                 "bytes": sum(v[1] for v in agent_traffic.values())} if source == "agent" else None,
               "sar_records": seen["sar_records"], "pcap_packets": seen.get("pcap_packets", 0),
               "seconds": round(time.time() - t0), "complete": final, "read": read,
               # verified: mọi dòng trong strace.log thật đều đã được phát; extra_strace: dòng đã phát mà file thật không có
               "verified": verified, "extra_strace": seen.get("extra_strace"),
               # trễ từng dòng lúc tới bộ đọc (không tính dòng chỉ có ở bản cuối); gồm lệch đồng hồ máy IoT (vài trăm ms)
               "lag_s": {"median": q(0.5), "p99": q(0.99), "max": lag_sorted[-1], "n": len(lag_sorted)}
               if lag_sorted else None,
               "sent": fwd.sent, "failed": fwd.failed, "dropped_forward": fwd.dropped, "errors": fwd.last_error}
    summary["edge"] = edge.end(time.time(), "complete" if final else "stopped", verified)
    fwd.emit([ev("status", status="end", summary=summary)])
    fwd.close()
    json.dump(summary, open(os.path.join(live, "summary.json"), "w"), ensure_ascii=False, indent=1)
    for f in ("summary.json", "events.jsonl", "edge.ndjson", "sar.out", "sar_recon.sar"):
        own_fix(os.path.join(live, f))
    if not quiet:
        lg = summary["lag_s"]
        print(f"{slot}: xong {sha[:12]}: strace {summary['lines']} dòng ({seen['ram_strace']} từ RAM), "
              f"sar {summary['sar_records']} giây, pcap {summary['pcap_packets']} gói"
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
    p.add_argument("--source", choices=["ram", "agent"], default="ram",
                   help="ram: đọc RAM máy IoT từ ngoài; agent: nhận từ forwarder có sẵn trong máy (tail | nc)")
    sub.add_parser("test")
    a = ap.parse_args()
    if a.cmd == "test":
        return test()
    if not sbx.is_slot(a.slot):
        ap.error(f"không có máy '{a.slot}'")
    if a.source == "ram":
        reexec_root()                    # cần root để đọc RAM máy IoT; không có sudo thì chạy tiếp (lùi về đọc đĩa)
    return follow(a.slot, a.sha, a.interval, a.quiet, a.wait, a.source)


if __name__ == "__main__":
    sys.exit(main())
