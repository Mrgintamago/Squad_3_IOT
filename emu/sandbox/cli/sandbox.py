#!/usr/bin/env python3
"""Lệnh `sandbox` trong Ubuntu: điều khiển các máy IoT (worker CIC trong netns sbx-<máy>).

Máy: mỗi chip có SLOTS_PER_CHIP máy (sandbox.conf), như CIC nhân bản sandbox-worker-N. Máy 1 mang tên chip (arm),
máy k là <chip>-k (arm-2). Hàng đợi và kết quả vẫn theo chip: samples/queue/<chip>/, runs/<chip>/<sha256>/.

  sandbox                    menu
  sandbox status [--plain]   bảng trạng thái 1 lần, mỗi dòng 1 máy
  sandbox watch  [--plain]   bảng trạng thái, tự làm mới (Ctrl-C thoát)
  sandbox start  [máy...] [--all]   dựng mạng riêng nếu thiếu, bật worker (mặc định máy 1 của 4 chip; --all: mọi máy)
  sandbox stop   [máy...] [--force]  dừng worker (mặc định mọi máy)
  sandbox queue [--password P]  xếp mẫu trong inbox (mặc định ~/sandbox_var/samples/inbox/) vào hàng đợi theo chip;
                             zip/7z giải nén bằng 7z với SAMPLE_ZIP_PASSWORD trong sandbox.conf
  sandbox path var|inbox|conf   in đường dẫn (lab.sh / lab.ps1 dùng)
  sandbox drive [link] [--limit N]   lấy hết zip mẫu trong thư mục Google Drive (rclone, remote gdrive) vào inbox;
                             chỉ đưa file chưa đưa lần nào (samples/drive_sent.txt). Mặc định GDRIVE_FOLDER trong
                             sandbox.conf, rồi trong .env của repo. lab push gọi lệnh này
  sandbox run    [--max-parallel N] [--gap S] [--inetsim | --silent] [--chips-parallel] [--limit N] [--until HH:MM]
                 [--only FILE] [--benign [--benign-model M]] [chip...]
                             chạy hàng đợi (cần SAMPLE_RUN_APPROVED=yes và kiểm thật cô lập đạt). Mặc định theo đợt
                             từng chip như CIC: hết chip này mới sang chip khác, mỗi lúc tối đa
                             min(SLOTS_PER_CHIP, MAX_PARALLEL) máy. --gap: tối thiểu S giây giữa hai lần bắt đầu mẫu.
                             --inetsim: bật mạng giả (INetSim + DNS giả) cho máy đang chạy mẫu; mặc định tắt (cô lập)
                             --silent: mạng giả im lặng (chỉ DNS + dịch vụ INetSim trả lời, gói khác DROP)
                             --benign: thay hàng đợi bằng lành tính tự build (benign/build.sh → manifest.tsv, đúng
                             sha256); không cần SAMPLE_RUN_APPROVED (nguồn trong git), vẫn kiểm cô lập; tập riêng model-…
  sandbox selftest [--inetsim] [máy...]   chạy busybox lấy từ chính image (không phải mẫu) qua analysis.py,
                             kiểm đủ 4 log. Mặc định máy 1 của 4 chip, chạy song song
  sandbox console <chip|máy> [--follow]   xem console máy IoT đang chạy (chip: máy đang chạy của chip đó); rảnh thì
                             hỏi bật 1 máy để thao tác tay
  sandbox realtime [chip|máy] [--follow] [--interval S]   đọc realtime strace/sar/pcap của mẫu đang chạy (từ phía
                             Ubuntu), ghi live/events.jsonl (+ luồng NDJSON tới RT_EDGE nếu có)
  (run/selftest --realtime: tự đọc realtime cho mỗi mẫu, lưu vào runs/<chip>/<sha>/live/)
  sandbox net <up|down|verify|probe|status|sim-up|sim-down> [máy...]   = net/sandbox_net.sh
  sandbox convert <sha256…|--all> log runs/<chip>/<sha>/ → bảng cửa sổ giống dataset ở features/_<tập>/<chip>/; tập =
                             mạng giả / forwarder / realtime / selftest + nhóm phần cứng hw<vCPU>x<số máy>
                             (vd _inetsim+hw8x4): không trộn lượt chạy trên máy chủ khác cấu hình
  sandbox rtstats [--since T] [--json]   gộp summary realtime các lượt theo chip × loại × điều kiện: mỗi nguồn tới
                             sau mốc chạy mẫu bao lâu, trễ strace, lệch đồng hồ máy IoT (cho pipeline sống của Tâm)
  sandbox conf get KHOÁ... | conf set KHOÁ=GIÁ_TRỊ...   đọc / sửa sandbox.conf (lab dùng cho mục Cài đặt realtime)
  sandbox tmux               1 ô bảng trạng thái + 4 ô console (tự mở khi đăng nhập ở cửa sổ VMware)
  sandbox check [...]        = setup/sandbox_env.sh check [...]

Người dùng gọi qua lab.sh / lab.ps1 (emu/sandbox/): trên laptop qua SSH, trong Ubuntu tại chỗ. Thiết kế: emu/sandbox/README.md.
"""
import argparse
import csv
import datetime
import glob
import json
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
from zipfile import ZipFile

CLI_DIR = os.path.dirname(os.path.abspath(__file__))
SBX_DIR = os.path.dirname(CLI_DIR)
REPO = os.path.normpath(os.path.join(SBX_DIR, "..", ".."))
IMG_DIR = os.path.join(REPO, "emu", "cic_images")
NET_SH = os.path.join(SBX_DIR, "net", "sandbox_net.sh")
WORKER_SH = os.path.join(CLI_DIR, "sandbox_worker.sh")
ENV_SH = os.path.join(SBX_DIR, "setup", "sandbox_env.sh")
RT_PY = os.path.join(CLI_DIR, "realtime.py")

CHIPS = ["arm", "mips", "mipsel", "x86"]
ARCH = {"arm": "ARM", "mips": "MIPS", "mipsel": "MIPSEL", "x86": "x86"}
CHIP_OF_ARCH = {v: k for k, v in ARCH.items()}
NET = {"arm": 60, "mips": 61, "mipsel": 62, "x86": 63}
MAX_SLOTS = 10            # = SBX_MAX_SLOTS trong setup/lib.sh
PORT = 8011
BASE_URL = "/api/v1/sandbox-worker"
LOG_FILES = ["strace.log", "sar.out", "network.pcap", "qemu.log"]


# ---------------------------------------------------------------- đường dẫn, cấu hình
def etc_conf():
    """/etc/iot-sandbox.conf do sandbox_env.sh ghi: SBX_OWNER, SBX_REPO, SBX_VAR"""
    out = {}
    try:
        for line in open("/etc/iot-sandbox.conf"):
            m = re.match(r'^([A-Z_]+)="?([^"\n]*)"?', line.strip())
            if m:
                out[m.group(1)] = m.group(2)
    except OSError:
        pass
    return out


def var_dir():
    """Thư mục dữ liệu: biến môi trường SBX_VAR > SBX_VAR trong /etc/iot-sandbox.conf (của đúng user đó) > ~/sandbox_var"""
    if os.environ.get("SBX_VAR"):
        return os.environ["SBX_VAR"]
    import pwd
    e = etc_conf()
    me = pwd.getpwuid(os.geteuid()).pw_name
    owner = e.get("SBX_OWNER", "")
    if owner and (me == owner or os.geteuid() == 0):
        if e.get("SBX_VAR"):
            return e["SBX_VAR"]
        try:
            return os.path.join(pwd.getpwnam(owner).pw_dir, "sandbox_var")
        except KeyError:
            pass
    return os.path.join(os.path.expanduser("~"), "sandbox_var")


VAR = var_dir()
CONF_PATH = os.path.join(VAR, "sandbox.conf")


def P(*parts):
    return os.path.join(VAR, *parts)


def load_conf():
    conf = {"MAX_PARALLEL": "4", "SLOTS_PER_CHIP": "3", "ANALYSIS_DURATION": "30", "POST_ANALYSIS_WAIT": "5", "EXFILTRATE": "disk",
            "SAMPLE_RUN_APPROVED": "no", "SAMPLE_ZIP_PASSWORD": "infected", "SAMPLE_INBOX": "", "HOSTONLY_IP": "",
            "RT_EDGE": "", "RT_INTERVAL": "0.5", "RUN_GAP": "25", "SKIP_UNKNOWN": "yes"}
    try:
        for line in open(CONF_PATH):
            m = re.match(r'^([A-Z][A-Z0-9_]*)="?([^"\n]*)"?\s*$', line.strip())   # khoá có số: SLOTS_X86
            if m:
                conf[m.group(1)] = m.group(2)
    except OSError:
        pass
    return conf


LOG = None


def log(msg):
    """In ra màn hình và ghi nhật ký ~/sandbox_var/logs/sandbox_<ngày>.log"""
    global LOG
    print(msg, flush=True)
    try:
        if LOG is None:
            os.makedirs(P("logs"), exist_ok=True)
            LOG = open(P("logs", f"sandbox_{datetime.date.today():%Y%m%d}.log"), "a")
        LOG.write(f"{datetime.datetime.now():%H:%M:%S} {msg}\n")
        LOG.flush()
    except OSError:
        pass


def sudo(cmd):
    return cmd if os.geteuid() == 0 else ["sudo"] + cmd


def run(cmd, check=False, capture=False, show=True):
    if show:
        log("  $ " + " ".join(cmd))
    return subprocess.run(cmd, check=check, text=True,
                          stdout=subprocess.PIPE if capture else None, stderr=subprocess.STDOUT if capture else None)


def has_systemd():
    return os.path.isdir("/run/systemd/system") and os.path.exists("/etc/systemd/system/iot-sandbox-worker@.service")


# ---------------------------------------------------------------- máy (slot), cùng quy ước với setup/lib.sh
def slot_name(chip, k):
    return chip if k == 1 else f"{chip}-{k}"


def slot_chip(slot):
    return slot.split("-")[0]


def slot_idx(slot):
    return int(slot.split("-")[1]) if "-" in slot else 1


def slot_key(slot):
    return CHIPS.index(slot_chip(slot)), slot_idx(slot)


def is_slot(s):
    m = re.fullmatch(r"([a-z0-9]+)(?:-([1-9][0-9]?))?", s)
    return bool(m) and m.group(1) in CHIPS and int(m.group(2) or 1) <= MAX_SLOTS \
        and slot_name(m.group(1), int(m.group(2) or 1)) == s


def slots_per_chip(conf):
    try:
        return min(max(int(conf["SLOTS_PER_CHIP"]), 1), MAX_SLOTS)
    except ValueError:
        return 1


def slots_of(chip, conf):
    return [slot_name(chip, k) for k in range(1, slots_per_chip(conf) + 1)]


# Song song + nhịp bắt đầu theo chip như CIC (cic_sandbox_doi_chieu.md mục 3: ARM trung vị 2 máy, cách 60 s; MIPS /
# MIPSEL / x86 3 máy, 24–27 s): SLOTS_<CHIP> ≤ SLOTS_PER_CHIP (số netns đã dựng), RUN_GAP_<CHIP>; thiếu thì dùng chung.
def run_slots(chip, conf):
    try:
        return min(max(int(conf.get("SLOTS_" + chip.upper()) or slots_per_chip(conf)), 1), slots_per_chip(conf))
    except ValueError:
        return slots_per_chip(conf)


def run_gap(chip, conf):
    try:
        return int(conf.get("RUN_GAP_" + chip.upper()) or conf.get("RUN_GAP") or 0)
    except ValueError:
        return 0


def all_slots(conf, chips=None):
    return [s for c in chips or CHIPS for s in slots_of(c, conf)]


def existing_slots():
    """Máy đang có netns, kể cả máy thừa sau khi giảm SLOTS_PER_CHIP"""
    try:
        names = os.listdir("/run/netns")
    except OSError:
        return []
    return sorted((n[4:] for n in names if n.startswith("sbx-") and is_slot(n[4:])), key=slot_key)


def known_slots(conf):
    return sorted(set(all_slots(conf)) | set(existing_slots()), key=slot_key)


def subnet(slot):
    """192.168.<n>.0/24 của máy: máy 1 giữ 60–63, máy k cộng 4(k-1) (sbx_subnet trong lib.sh)"""
    return NET[slot_chip(slot)] + 4 * (slot_idx(slot) - 1)


# ---------------------------------------------------------------- trạng thái (không cần root)
def ns_inode(slot):
    try:
        return os.stat(f"/run/netns/sbx-{slot}").st_ino
    except OSError:
        return None


def procs_in_ns(slot):
    """[(pid, comm, cmdline)] của tiến trình trong netns sbx-<máy> (chỉ thấy được tiến trình của mình hoặc khi là root)"""
    ino = ns_inode(slot)
    out = []
    if ino is None:
        return out
    for d in os.listdir("/proc"):
        if not d.isdigit():
            continue
        try:
            if os.stat(f"/proc/{d}/ns/net").st_ino != ino:
                continue
            comm = open(f"/proc/{d}/comm").read().strip()
            cmd = open(f"/proc/{d}/cmdline", "rb").read().replace(b"\0", b" ").decode(errors="replace")
            out.append((int(d), comm, cmd))
        except OSError:
            continue
    return out


def lock_held(slot):
    """File khoá của worker CIC đang bị giữ? Đọc /proc/locks, KHÔNG thử flock (thử khoá có thể làm worker báo
    'Another analysis is already running' đúng lúc nó vừa nhận mẫu)."""
    try:
        ino = os.stat(P("tmp", slot, "sandbox_worker.lock")).st_ino
    except OSError:
        return False
    try:
        for line in open("/proc/locks"):
            f = line.split()
            if "FLOCK" in f and f[-3].split(":")[-1] == str(ino):
                return True
    except OSError:
        pass
    return False


def worker_up(slot, procs=None):
    procs = procs if procs is not None else procs_in_ns(slot)
    return any("worker/server.py" in c for _, _, c in procs)


def worker_ready(slot):
    """server.py đã nghe cổng (trả lời /healthcheck). Tiến trình có rồi nhưng uvicorn chưa bind thì gửi mẫu sẽ hỏng."""
    r = subprocess.run(sudo(["ip", "netns", "exec", f"sbx-{slot}", "curl", "-s", "-m", "2", "-o", "/dev/null",
                             "-w", "%{http_code}", f"http://192.168.{subnet(slot)}.2:{PORT}/healthcheck"]),
                       capture_output=True, text=True)
    return r.stdout.strip() == "200"


def qemu_up(procs):
    return any(comm.startswith("qemu-system") for _, comm, _ in procs)


def busy(slot):
    return lock_held(slot) or qemu_up(procs_in_ns(slot))


def current(slot):
    try:
        return json.load(open(P("run", slot + ".json")))
    except (OSError, ValueError):
        return {}


def pcap_packets(path):
    """Đếm gói trong file pcapng (dumpcap ghi) mà không cần tshark; file đang ghi dở thì đếm phần đã xong."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError:
        return None
    if len(data) < 12:
        return 0
    if data[:4] == b"\xd4\xc3\xb2\xa1" or data[:4] == b"\xa1\xb2\xc3\xd4":      # pcap thường
        e = "<" if data[:4] == b"\xd4\xc3\xb2\xa1" else ">"
        n, off = 0, 24
        while off + 16 <= len(data):
            incl = struct.unpack(e + "I", data[off + 8:off + 12])[0]
            off += 16 + incl
            if off > len(data):
                break
            n += 1
        return n
    e = "<" if data[8:12] == b"\x4d\x3c\x2b\x1a" else ">"
    n, off = 0, 0
    while off + 12 <= len(data):
        btype, blen = struct.unpack(e + "II", data[off:off + 8])
        if blen < 12 or off + blen > len(data):
            break
        if btype in (3, 6):
            n += 1
        off += blen
    return n


def fmt_size(n):
    if n is None:
        return "-"
    for u in ("B", "KB", "MB", "GB"):
        if n < 1024 or u == "GB":
            return f"{n:.0f} {u}" if u == "B" else f"{n:.1f} {u}"
        n /= 1024


def fsize(path):
    try:
        return os.path.getsize(path)
    except OSError:
        return None


def slot_state(slot, conf):
    chip = slot_chip(slot)
    procs = procs_in_ns(slot)
    st = {"slot": slot, "chip": chip, "net": ns_inode(slot) is not None, "worker": worker_up(slot, procs),
          "busy": lock_held(slot), "qemu": qemu_up(procs), "queue": None, "sample": "", "phase": "", "fake": False,
          "pcap": None, "strace": None, "sar": None}
    if slot_idx(slot) == 1:         # hàng đợi theo chip: chỉ ghi ở dòng máy 1
        try:
            st["queue"] = len(os.listdir(P("samples", "queue", chip)))
        except OSError:
            st["queue"] = 0
    cur = current(slot)
    dur, post = int(conf["ANALYSIS_DURATION"]), int(conf["POST_ANALYSIS_WAIT"])
    if not st["net"]:
        st["phase"] = "chưa có mạng riêng"
    elif not st["busy"] and not st["qemu"]:
        if st["worker"]:
            st["phase"] = "rảnh"
        else:
            st["phase"] = "worker dừng" if slot_idx(slot) == 1 else "tắt (run tự bật khi cần)"
        if cur.get("status") in ("failed", "cancelled"):
            st["phase"] += f" (lần trước: {'lỗi' if cur['status'] == 'failed' else 'huỷ'})"
    if slot not in all_slots(conf):
        st["phase"] += f" (thừa: SLOTS_PER_CHIP={slots_per_chip(conf)})"
    if (st["busy"] or st["qemu"]) and cur.get("sha"):
        st["fake"] = bool(cur.get("fake_net"))
        d = P("data", cur["sha"])
        st["sample"] = cur["sha"][:12] + ("  (selftest)" if cur.get("kind") == "selftest" else "")
        pcap, strace, sar = (os.path.join(d, f) for f in ("network.pcap", "strace.log", "sar.out"))
        st["pcap"], st["strace"], st["sar"] = pcap_packets(pcap), fsize(strace), fsize(sar)
        # pha 1 strace / sar còn trong máy IoT (tới pha 2 mới có file); có realtime thì có bản sống ở live/<máy>/<sha>/<cách>/
        for f, k in (("strace.log", "strace"), ("sar.out", "sar")):
            t0 = os.path.getmtime(d) if os.path.isdir(d) else 0     # bỏ bản sống sót lại từ lần chạy trước cùng mẫu
            lv = [fsize(x) for x in glob.glob(os.path.join(P("live", slot, cur["sha"]), "*", f))
                  if os.path.getmtime(x) >= t0]
            st[k + "_live"] = max((x for x in lv if x is not None), default=None)
        if cur.get("kind") == "console":
            st["phase"] = "console tay"
        elif not os.path.exists(os.path.join(d, "qemu.log")):
            st["phase"] = "chuẩn bị (giải nén image)"
        elif st["pcap"] is None:
            st["phase"] = "pha 1: khởi động máy IoT"
        elif st["strace"] is None:
            age = time.time() - os.path.getctime(pcap)
            if age < dur + 3:
                st["phase"] = f"pha 1: đang chạy {int(age)}/{dur} s"
            elif age < dur + post + 5:
                st["phase"] = f"pha 1: chờ ghi đĩa {int(age - dur)}/{post} s"
            else:
                st["phase"] = "pha 2: boot lại để lấy log"
        elif st["sar"] is None:
            st["phase"] = "pha 2: gửi log"
        else:
            st["phase"] = "pha 2: tắt máy IoT"
    elif st["busy"] or st["qemu"]:
        st["phase"] = "đang chạy (không rõ mẫu)"
    return st


def live_size(s, k):
    """Cỡ file pha 2; chưa có mà có bản sống (realtime) thì "~cỡ" """
    if s.get(k) is None and s.get(k + "_live") is not None:
        return "~" + fmt_size(s[k + "_live"])
    return fmt_size(s.get(k))


def host_load():
    """Tải máy chủ lúc gọi: load 1 / 5 phút, số vCPU, RAM còn dùng được (MB). Ghi vào run.json để audit quá tải."""
    avail = None
    try:
        for line in open("/proc/meminfo"):
            if line.startswith("MemAvailable:"):
                avail = int(line.split()[1]) // 1024
    except OSError:
        pass
    l1, l5, _ = os.getloadavg()
    return {"load1": round(l1, 2), "load5": round(l5, 2), "vcpu": os.cpu_count(), "mem_avail_mb": avail, "cpu": cpu_ticks()}


def cpu_ticks():
    """/proc/stat dòng cpu: [tổng, rảnh (idle + iowait), steal]. steal = thời gian VMware không cho máy ảo chạy vì
    Windows / app khác đang chiếm CPU: cách duy nhất nhìn thấy tải Windows từ trong Ubuntu."""
    try:
        v = [int(x) for x in open("/proc/stat").readline().split()[1:]]
        return [sum(v[:8]), v[3] + v[4], v[7]]
    except (OSError, ValueError, IndexError):
        return None


def host_during(start):
    """% CPU bận và % steal của cả máy chủ từ lúc mẫu bắt đầu tới giờ."""
    a, b = (start or {}).get("cpu"), cpu_ticks()
    if not a or not b or b[0] <= a[0]:
        return None
    t = b[0] - a[0]
    return {"busy_pct": round(100 * (t - (b[1] - a[1])) / t, 1), "steal_pct": round(100 * (b[2] - a[2]) / t, 1)}


def mem_line():
    m = {}
    for line in open("/proc/meminfo"):
        k, v = line.split(":")
        m[k] = int(v.split()[0]) // 1024
    return f"RAM: còn {m['MemAvailable']} / {m['MemTotal']} MB"


def probe_line():
    try:
        p = json.load(open(P("run", "probe.json")))
        return f"kiểm thật cô lập: {'ĐẠT' if p['ok'] else 'KHÔNG ĐẠT'} lúc {p['time']}"
    except (OSError, ValueError, KeyError):
        return "kiểm thật cô lập: chưa chạy lần nào (sandbox check)"


def net_label(s):
    if not s["net"]:
        return "-"
    return "giả" if s["fake"] else "cô lập"


def conf_line(conf):
    return (f"tối đa {conf['MAX_PARALLEL']} máy cùng lúc, {slots_per_chip(conf)} máy/chip  ·  "
            f"ANALYSIS_DURATION {conf['ANALYSIS_DURATION']} s")


def render_plain(states, conf):
    lines = [f"{'Máy':<9} {'Worker':<7} {'Mạng':<6} {'Trạng thái':<30} {'Mẫu':<26} {'pcap':>6} {'strace':>9} {'sar.out':>9}"
             f" {'Chờ':>4}"]
    for s in states:
        lines.append(f"{s['slot']:<9} {'chạy' if s['worker'] else 'dừng':<7} {net_label(s):<6} {s['phase'][:30]:<30}"
                     f" {s['sample'][:26]:<26} {'-' if s['pcap'] is None else s['pcap']:>6} {live_size(s, 'strace'):>9}"
                     f" {live_size(s, 'sar'):>9} {'' if s['queue'] is None else s['queue']:>4}")
    lines.append(f"{mem_line()}  |  {conf_line(conf)}  |  {probe_line()}")
    return "\n".join(lines)


def render_rich(states, conf, width=200):
    """width < 110 (bảng nằm ở nửa màn hình, cạnh các bước của lab e2e): bỏ cột Worker / Mạng / Chờ, cắt ngắn mẫu,
    ẩn máy đang tắt (chỉ đếm), để bảng không gãy dòng."""
    from rich.table import Table
    narrow = width < 110
    shown = [s for s in states if not (narrow and s["phase"].startswith("tắt"))]
    hidden = len(states) - len(shown)
    t = Table(title=f"IoT sandbox  {datetime.datetime.now():%H:%M:%S}",
              caption=(f"{hidden} máy tắt (run tự bật khi cần)  ·  " if hidden else "")
              + f"{mem_line()}  ·  {conf_line(conf)}  ·  {probe_line()}")
    cols = (("Máy", "left"), ("Worker", "left"), ("Mạng", "left"), ("Trạng thái", "left"), ("Mẫu", "left"),
            ("pcap (gói)", "right"), ("strace.log", "right"), ("sar.out", "right"), ("Chờ", "right"))
    keep = [i for i, (c, _) in enumerate(cols) if not (narrow and c in ("Worker", "Mạng", "Chờ"))]
    for i in keep:
        t.add_column(cols[i][0], justify=cols[i][1])
    for s in shown:
        ph = s["phase"]
        style = "green" if ph.startswith("rảnh") else ("yellow" if ph.startswith("pha") or "console" in ph or "chuẩn" in ph
                                                       else "dim" if ph.startswith("tắt") else "red")
        row = (s["slot"], "[green]chạy[/]" if s["worker"] else "[dim]dừng[/]",
               "[magenta]giả[/]" if s["fake"] else net_label(s), f"[{style}]{ph}[/]",
               s["sample"][:12] if narrow else s["sample"],
               "-" if s["pcap"] is None else str(s["pcap"]), live_size(s, "strace"), live_size(s, "sar"),
               "" if s["queue"] is None else str(s["queue"]))
        t.add_row(*[row[i] for i in keep])
    return t


def use_rich(args):
    if getattr(args, "plain", False) or os.environ.get("SBX_PLAIN") or not sys.stdout.isatty():
        return False
    try:
        import rich  # noqa: F401
        return True
    except ImportError:
        return False


def states_now(conf):
    return [slot_state(s, conf) for s in known_slots(conf)]


def cmd_status(args):
    conf = load_conf()
    states = states_now(conf)
    if getattr(args, "json", False):        # bảng theo dõi của lab trên laptop (lab_board.py) đọc cái này, không tách cột chữ
        print(json.dumps({"states": states, "footer": [mem_line(), conf_line(conf), probe_line()],
                          "max_parallel": conf["MAX_PARALLEL"]}, ensure_ascii=False, default=str))
        return 0
    if use_rich(args):
        from rich.console import Console
        con = Console()
        con.print(render_rich(states, conf, con.width))
    else:
        print(render_plain(states, conf))
    return 0


def cmd_watch(args):
    conf = load_conf()
    try:
        if use_rich(args):
            from rich.console import Console
            from rich.live import Live
            con = Console()
            with Live(render_rich(states_now(conf), conf, con.width), console=con, refresh_per_second=1, screen=False) as live:
                while True:
                    time.sleep(2)
                    conf = load_conf()
                    live.update(render_rich(states_now(conf), conf, con.width))   # con.width đọc lại: kéo pane là đổi
        else:
            while True:
                conf = load_conf()
                print("\033[2J\033[H" + datetime.datetime.now().strftime("%H:%M:%S") + "  IoT sandbox (Ctrl-C thoát)\n"
                      + render_plain(states_now(conf), conf), flush=True)
                time.sleep(2)
    except KeyboardInterrupt:
        return 0


# ---------------------------------------------------------------- start / stop
def net_ok(slots):
    return run(sudo(["bash", NET_SH, "verify", "-q"] + slots), show=False).returncode == 0


def ensure_net(slots):
    if net_ok(slots):
        return True
    log("Mạng riêng / luật cô lập chưa đúng, dựng lại:")
    # Gọi thẳng `up` cho đúng các máy cần: chạy lại nhiều lần không sao, không đụng máy khác đang chạy mẫu. Không restart
    # iot-sandbox-net.service: dừng unit đó là `down --force` mọi máy và dừng mọi worker (BindsTo).
    run(sudo(["bash", NET_SH, "up"] + slots))
    return net_ok(slots)


def start_workers(slots):
    """Bật worker cho các máy (dựng mạng nếu thiếu), chờ tối đa 20 s. Trả về danh sách máy KHÔNG bật được."""
    if not ensure_net(slots):
        log("LỖI: không dựng được mạng riêng. Xem: sandbox check")
        return list(slots)
    for s in slots:
        if worker_up(s):
            log(f"{s}: worker đang chạy")
            continue
        if has_systemd():
            run(sudo(["systemctl", "start", f"iot-sandbox-worker@{s}"]))
        else:
            os.makedirs(P("logs"), exist_ok=True)
            # sudo chạy ở tiền cảnh (hỏi được mật khẩu, dùng lại sudo vừa nhập), setsid -f tự đẩy worker ra nền
            with open(P("logs", f"worker_{s}.log"), "a") as lf:
                subprocess.run(sudo(["setsid", "-f", "bash", WORKER_SH, s]), stdout=lf, stderr=subprocess.STDOUT,
                               stdin=subprocess.DEVNULL)
            log(f"  (không có systemd) đã chạy nền sandbox_worker.sh {s}, nhật ký {P('logs', f'worker_{s}.log')}")
    deadline = time.time() + 20
    while time.time() < deadline and not all(worker_up(s) and worker_ready(s) for s in slots):
        time.sleep(1)
    bad = [s for s in slots if not (worker_up(s) and worker_ready(s))]
    for s in slots:
        log(f"{s}: worker {'chạy' if s not in bad else 'KHÔNG chạy (xem ' + P('logs', f'worker_{s}.log') + ')'}")
    return bad


def cmd_start(args):
    conf = load_conf()
    slots = args.machines or (all_slots(conf) if args.all else [slot_name(c, 1) for c in CHIPS])
    return 1 if start_workers(slots) else 0


def stop_workers(slots, force=False, quiet=False):
    """Dừng worker. Máy đang chạy mẫu: bỏ qua, trừ khi force (huỷ mẫu, tắt mạng giả nếu đang bật).
    quiet: không báo máy vốn không có worker. Trả về các máy bị bỏ qua vì đang chạy."""
    busy_now = [s for s in slots if busy(s)]
    if busy_now and not force:
        log(f"Đang chạy mẫu trên: {', '.join(busy_now)}. Chờ xong, hoặc thêm --force (huỷ mẫu đang chạy).")
    for s in slots:
        if s in busy_now and not force:
            continue
        if not worker_up(s) and s not in busy_now:
            if not quiet:
                log(f"{s}: worker không chạy")
            continue
        if s in busy_now:
            open(P("tmp", s, "sandbox_stop_requested"), "w").close()
        if has_systemd():
            run(sudo(["systemctl", "stop", f"iot-sandbox-worker@{s}"]))
        else:
            pids = [str(p) for p, comm, cmd in procs_in_ns(s)]
            if pids:
                run(sudo(["kill"] + pids))
        end = time.time() + 15
        while time.time() < end and worker_up(s):
            time.sleep(0.5)
        if s in busy_now:
            sim_down(s)
        log(f"{s}: {'đã dừng worker' if not worker_up(s) else 'worker CHƯA dừng sau 15 s'}")
    return [] if force else busy_now


def cmd_stop(args):
    conf = load_conf()
    left = stop_workers(args.machines or known_slots(conf), args.force, quiet=not args.machines)
    return 1 if left else 0


# ---------------------------------------------------------------- hàng đợi
def detect_arch(path):
    """Giống detect_arch() của analysis.py CIC (dựa vào lệnh `file`)."""
    out = subprocess.run(["file", path], capture_output=True, text=True).stdout
    if "MIPS" in out and "MSB" in out:
        return "MIPS", out
    if "MIPS" in out and "LSB" in out:
        return "MIPSEL", out
    if "ARM" in out:
        return "ARM", out
    if "80386" in out:
        return "x86", out
    return None, out


def sha256(path):
    import hashlib
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def reject(path, reason):
    os.makedirs(P("samples", "rejected"), exist_ok=True)
    dst = P("samples", "rejected", os.path.basename(path))
    shutil.move(path, dst)
    with open(dst + ".reason.txt", "w") as f:
        f.write(reason + "\n")
    log(f"  loại: {os.path.basename(path)}: {reason}")


_FAMILY = None


def family_of(h):
    """(họ, chip) của hash trong outputs/results/hash_list.csv (dataset CIC), hoặc (None, None) nếu không có."""
    global _FAMILY
    if _FAMILY is None:
        _FAMILY = {}
        try:
            for r in csv.DictReader(open(os.path.join(REPO, "outputs", "results", "hash_list.csv"))):
                _FAMILY[r["Hash"]] = (r["MalwareFamily"], r["Arch"].lower())
        except OSError:
            pass
    return _FAMILY.get(h, (None, None))


def enqueue_file(path, skip_unknown=True):
    if not os.path.isfile(path) or os.path.islink(path):
        return reject(path, "không phải file thường")
    if open(path, "rb").read(4) != b"\x7fELF":
        return reject(path, "không phải ELF")
    arch, out = detect_arch(path)
    if arch is None:
        return reject(path, "chip không thuộc ARM/MIPS/MIPSEL/x86: " + out.strip())
    if "64-bit" in out:
        return reject(path, "ELF 64-bit, image CIC là 32-bit: " + out.strip())
    h = sha256(path)
    chip = CHIP_OF_ARCH[arch]
    fam, ds_chip = family_of(h)
    if skip_unknown and fam == "Unknown":
        return reject(path, "họ Unknown trong hash_list.csv (src/ bỏ Unknown; đặt SKIP_UNKNOWN=no để vẫn chạy)")
    if ds_chip and ds_chip != chip:
        log(f"  LƯU Ý {h[:12]}: lệnh file nhận {chip}, dataset ghi {ds_chip}")
    dst = P("samples", "queue", chip, h)
    if os.path.exists(dst) or os.path.isdir(P("runs", chip, h)):
        os.remove(path)
        log(f"  bỏ qua {h[:12]} ({chip}): đã có trong hàng đợi hoặc đã chạy")
        return
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.move(path, dst)
    os.chmod(dst, 0o600)
    log(f"  xếp {h[:12]} → {chip}")


def inbox_dir(conf):
    return conf.get("SAMPLE_INBOX") or P("samples", "inbox")


def unzip_sample(path, passwords, dest):
    """Giải nén zip mẫu bằng 7z (đọc được cả AES lẫn ZipCrypto; `unzip` không đọc được AES), thử lần lượt từng
    mật khẩu. Trả về (True, mật khẩu đúng) hoặc (False, lỗi)."""
    exe = shutil.which("7z") or shutil.which("7za") or shutil.which("7zz")
    err = ""
    for pw in passwords:
        shutil.rmtree(dest, ignore_errors=True)
        os.makedirs(dest)
        if exe:
            r = subprocess.run([exe, "x", "-y", f"-p{pw}", f"-o{dest}", path], capture_output=True, text=True)
        else:
            r = subprocess.run(["unzip", "-q", "-o", "-P", pw, path, "-d", dest], capture_output=True, text=True)
        if r.returncode == 0:
            return True, pw
        err = (r.stderr or r.stdout).strip().splitlines()[-1:] or [f"mã {r.returncode}"]
        err = err[0][:200]
    if not exe:
        err += " (chưa có 7z: zip AES cần gói p7zip-full, chạy sandbox check)"
    return False, err


def cmd_queue(args):
    conf = load_conf()
    inbox = inbox_dir(conf)
    # Bỏ file ẩn (.<tên>.part): lab push chép vào tên tạm rồi mới đổi tên, để không xếp hàng file đang chép dở
    names = sorted(n for n in os.listdir(inbox) if not n.startswith(".")) if os.path.isdir(inbox) else []
    if not names:
        log(f"Không có gì trong {inbox}")
        return 0
    pws = [args.password] if getattr(args, "password", None) else conf["SAMPLE_ZIP_PASSWORD"].split("|")
    skip = conf.get("SKIP_UNKNOWN", "yes") != "no"
    for n in names:
        p = os.path.join(inbox, n)
        if n.lower().endswith((".zip", ".7z")):
            os.makedirs(P("tmp"), exist_ok=True)
            tmp = tempfile.mkdtemp(dir=P("tmp"))
            okk, info = unzip_sample(p, pws, tmp)
            if not okk:
                shutil.rmtree(tmp, ignore_errors=True)
                reject(p, f"giải nén lỗi (mật khẩu trong SAMPLE_ZIP_PASSWORD của {CONF_PATH} sai?): {info}")
                continue
            for root, _, files in os.walk(tmp):
                for f in files:
                    enqueue_file(os.path.join(root, f), skip)
            shutil.rmtree(tmp, ignore_errors=True)
            os.remove(p)
        else:
            enqueue_file(p, skip)
    return 0


def drive_folder_id(link):
    """Link thư mục Google Drive (…/folders/<id>, …?id=<id>) hoặc chính id → id; không hiểu thì None."""
    m = re.search(r"/folders/([A-Za-z0-9_-]+)", link) or re.search(r"[?&]id=([A-Za-z0-9_-]+)", link)
    if m:
        return m.group(1)
    return link if re.fullmatch(r"[A-Za-z0-9_-]{20,}", link) else None


def cmd_drive(args):
    """Kéo zip mẫu từ thư mục Google Drive vào inbox bằng rclone. queue xoá zip khỏi inbox sau khi xếp hàng, nên giữ
    bản sao Drive ở samples/drive/ (rclone copy chỉ tải file mới) và ghi tên đã đưa vào inbox ở samples/drive_sent.txt:
    chạy lại chỉ đưa file mới."""
    conf = load_conf()
    link = args.link or conf.get("GDRIVE_FOLDER", "")
    if not link and os.path.exists(os.path.join(REPO, ".env")):   # .env của repo (download_samples.py dùng)
        for line in open(os.path.join(REPO, ".env"), encoding="utf-8"):
            if line.startswith("GDRIVE_FOLDER="):
                link = line.split("=", 1)[1].strip().strip('"')
    fid = drive_folder_id(link)
    if not fid:
        log(f"Không hiểu link thư mục Drive: '{link}' (cần https://drive.google.com/drive/folders/<id>; "
            f"hoặc đặt GDRIVE_FOLDER trong {CONF_PATH})")
        return 1
    exe = shutil.which("rclone")
    if not exe:
        log("Chưa có rclone: sudo apt-get install -y rclone (lab push từ laptop tự hỏi cài)")
        return 1
    remotes = subprocess.run([exe, "listremotes"], capture_output=True, text=True).stdout.split()
    if f"{args.remote}:" not in remotes:
        log(f"rclone chưa có remote '{args.remote}' (Google Drive). Từ laptop: lab push (tự chép cấu hình "
            f"rclone của laptop sang), hoặc trong Ubuntu: rclone config")
        return 1
    cache = P("samples", "drive")
    os.makedirs(cache, exist_ok=True)
    rlog = P("logs", "rclone_drive.log")
    os.makedirs(os.path.dirname(rlog), exist_ok=True)
    # zip mẫu nhỏ (~40 KB) nên cổ chai là độ trễ mỗi file của API Drive, không phải băng thông: 16 luồng thay vì 4
    # mặc định (đo 2026-10-24: 0,57 → 2,6 file/s)
    log(f"$ rclone copy {args.remote}: {cache} --drive-root-folder-id {fid} --include *.zip --include *.7z --transfers 16")
    rc = subprocess.call([exe, "copy", f"{args.remote}:", cache, "--drive-root-folder-id", fid, "--include", "*.zip",
                          "--include", "*.7z", "--transfers", "16", "--checkers", "16", "-P", "--log-file", rlog,
                          "--log-level", "ERROR"])
    if rc != 0:
        try:
            err = open(rlog, encoding="utf-8", errors="replace").read()[-4000:]
        except OSError:
            err = ""
        low = err.lower()
        hint = ("Ubuntu không ra được Internet (card NAT của máy ảo? DNS?)"
                if "no such host" in low or "dial tcp" in low or "i/o timeout" in low else
                "Drive giới hạn tải (quota / rate limit): đợi rồi chạy lại, phần đã tải được giữ nguyên"
                if "quota" in low or "ratelimit" in low or "rate limit" in low else
                "tài khoản Drive trong rclone không thấy / không có quyền thư mục này: sai link, hoặc thư mục chưa "
                "chia sẻ cho tài khoản đó" if any(w in low for w in ("notfound", "error 404", "error 403",
                                                                     "insufficientpermissions")) else
                "token Google Drive hết hạn / bị thu hồi: trên laptop chạy `rclone config reconnect gdrive:`, rồi "
                "trong Ubuntu xoá mục [gdrive] ở ~/.config/rclone/rclone.conf để lab push chép lại"
                if any(w in low for w in ("invalid_grant", "oauth client", "empty token", "token expired")) else
                "ổ Ubuntu đầy" if "no space" in low else f"xem {rlog}")
        log(f"rclone lỗi (mã {rc}): {hint}")
        last = [ln for ln in err.splitlines() if ln.strip()][-3:]
        for ln in last:
            log("  " + ln[:300])
        return 1
    archives = sorted(n for n in os.listdir(cache) if n.endswith((".zip", ".7z")))
    if not archives:
        log(f"Thư mục Drive {fid} không có file .zip / .7z nào (hoặc tài khoản rclone không thấy file trong đó).")
        return 1
    sent_path = P("samples", "drive_sent.txt")
    sent = set(open(sent_path).read().split()) if os.path.exists(sent_path) else set()
    new = [n for n in archives if n not in sent]
    if args.limit:
        new = new[:args.limit]
    inbox = inbox_dir(conf)
    os.makedirs(inbox, exist_ok=True)
    need = sum(os.path.getsize(os.path.join(cache, n)) for n in new)
    free = shutil.disk_usage(inbox).free
    if need * 3 > free:      # zip vào inbox + giải nén lúc queue + log chạy mẫu
        log(f"Ổ chứa {inbox} còn {free >> 20} MB, cần ~{(need * 3) >> 20} MB cho {len(new)} file: dọn ổ, hoặc "
            f"lab push --limit N để đưa từng phần.")
        return 1
    done = 0
    try:
        with open(sent_path, "a") as f:
            for n in new:
                # tên tạm ẩn rồi đổi tên: queue bỏ qua file ẩn nên không xếp hàng file đang chép dở
                tmp = os.path.join(inbox, "." + n + ".part")
                shutil.copyfile(os.path.join(cache, n), tmp)
                os.replace(tmp, os.path.join(inbox, n))
                f.write(n + "\n")       # ghi sau khi file đã nằm trong inbox: ngắt giữa chừng thì lần sau đưa lại
                f.flush()
                done += 1
    except OSError as e:
        log(f"LỖI khi chép vào {inbox} sau {done}/{len(new)} file: {e}. Đã đưa {done} file; sửa rồi chạy lại "
            f"(file chưa đưa sẽ được đưa tiếp).")
        return 1
    left = sum(1 for n in archives if n not in sent) - done
    log(f"Đã đưa {done} file mới vào {inbox} (trước đó đã đưa {len(sent)}, còn {left} chưa đưa). "
        f"Xếp hàng + chạy: lab run")
    return 0


def cmd_path(args):
    """In đường dẫn cho lab.sh / lab.ps1 (thư mục dữ liệu có thể đổi lúc cài)."""
    conf = load_conf()
    print({"var": VAR, "inbox": inbox_dir(conf), "conf": CONF_PATH}[args.what])
    return 0


# ---------------------------------------------------------------- chạy mẫu qua worker CIC
def probe(slots):
    """Kiểm thật luật cô lập bằng máy dò (net/sandbox_net.sh probe). Ghi kết quả cho bảng trạng thái."""
    log(f"Kiểm thật luật cô lập ({', '.join(slots)}):")
    r = run(sudo(["bash", NET_SH, "probe"] + slots), capture=True, show=False)
    for line in r.stdout.splitlines():
        if "HỎNG" in line or "LƯU Ý" in line or "LỖI" in line:
            log(line)
    ok = r.returncode == 0
    log("  ĐẠT: máy IoT chỉ tới được cổng worker" if ok else "  KHÔNG ĐẠT")
    try:
        os.makedirs(P("run"), exist_ok=True)
        json.dump({"ok": ok, "time": f"{datetime.datetime.now():%Y-%m-%d %H:%M}", "slots": slots},
                  open(P("run", "probe.json"), "w"))
    except OSError:
        pass
    return ok


# Mạng giả (INetSim + DNS giả) trong netns gateway sbxg-<máy>: chỉ bật lúc chạy mẫu với --inetsim, tắt ngay khi lấy
# xong log. Tắt là trở lại cô lập (gateway DROP hết, máy IoT có gói hỏi, không có trả lời).
def net_sh_quiet(args):
    r = run(sudo(["bash", NET_SH] + args), capture=True, show=False)
    out = [x for x in (r.stdout or "").splitlines() if x.strip()]
    return r.returncode == 0, out


def sim_up(slot, silent=False):
    # INetSim 1.3.2 lúc máy bận (3 QEMU + 3 INetSim cùng khởi động) đôi khi dừng ngay khi đọc cấu hình, báo
    # "No such configuration option/parameter '<tên ngẫu nhiên>'" (25/10: 1/5 lượt; máy rảnh 6/6 lên được) → thử lại 1 lần
    for attempt in (1, 2):
        okk, out = net_sh_quiet(["sim-up", slot] + (["--silent"] if silent else []))
        if okk or attempt == 2:
            break
        log(f"{slot}: mạng giả chưa lên, thử lại 1 lần")
        net_sh_quiet(["sim-down", slot])
    for line in out:
        log(line)
    return okk


def sim_down(slot, save=None):
    okk, out = net_sh_quiet(["sim-down", slot] + (["--save", save] if save else []))
    for line in out:
        log(line)
    if not okk:
        log(f"LỖI: {slot}: không tắt được mạng giả. Chạy: sudo bash {NET_SH} sim-down {slot} && sandbox check")
    return okk


def sim_info(silent=False):
    okk, out = net_sh_quiet(["sim-info"] + (["--silent"] if silent else []))
    try:
        return json.loads(out[-1]) if okk else None
    except (IndexError, ValueError):
        return None


def submit(slot, sha, path):
    for f in ("sandbox_stop_requested",):
        try:
            os.remove(P("tmp", slot, f))
        except FileNotFoundError:
            pass
    d = P("data", sha)
    if os.path.exists(d):
        shutil.rmtree(d)        # thư mục làm việc cũ của lần chạy hỏng; server.py cần tạo mới
    url = f"http://192.168.{subnet(slot)}.2:{PORT}{BASE_URL}/submit-task/{sha}"
    r = run(sudo(["ip", "netns", "exec", f"sbx-{slot}", "curl", "-s", "-m", "30", "-F", f"file=@{path}", url]),
            capture=True, show=False)
    return "TASK_RECEIVED" in (r.stdout or ""), (r.stdout or "").strip()


AGENT_PORTS = (8012, 8013)     # = AGENT_PORTS trong net/sandbox_net.sh (strace, sar)
COLLECT_PY = os.path.join(CLI_DIR, "rt_collect.py")
AGENT_INFO = {"tool": "busybox tail -F | nc (có sẵn trong image)", "ports": list(AGENT_PORTS), "guest_processes": 4,
              "note": "máy IoT chạy thêm 2 lệnh trước sar: lượt này KHÔNG trộn với lượt không có forwarder"}


def agent_up(slot, sha):
    """Bật forwarder có sẵn trong máy IoT cho 1 lượt: mở 2 cổng (sandbox_net.sh agent-up), chạy bộ thu trong netns trên
    IP worker, ghi worker/<máy>/rt_agent để analysis.py thêm 2 lệnh tail | nc. Trả về tiến trình bộ thu hoặc None."""
    okk, out = net_sh_quiet(["agent-up", slot])
    for line in out:
        log(line)
    if not okk:
        return None
    out_dir = P("live", slot, sha, "agent")
    os.makedirs(out_dir, exist_ok=True)
    os.makedirs(P("logs"), exist_ok=True)
    lf = open(P("logs", f"rt_collect_{slot}.log"), "a")
    wip = f"192.168.{subnet(slot)}.2"
    pr = subprocess.Popen(sudo(["ip", "netns", "exec", f"sbx-{slot}", "setpriv", f"--reuid={os.getuid()}",
                                f"--regid={os.getgid()}", "--init-groups", sys.executable, COLLECT_PY, "--host", wip,
                                "--out", out_dir, "--strace-port", str(AGENT_PORTS[0]), "--sar-port", str(AGENT_PORTS[1])]),
                          stdout=lf, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
    with open(P("worker", slot, "rt_agent"), "w") as f:
        f.write(" ".join(map(str, AGENT_PORTS)) + "\n")
    return pr


def agent_down(job):
    """Tắt forwarder của lượt: báo worker (xoá rt_agent), dừng bộ thu, đóng 2 cổng."""
    slot = job["slot"]
    try:
        os.remove(P("worker", slot, "rt_agent"))
    except OSError:
        pass
    pr = job.get("agent_proc")
    if pr and pr.poll() is None:
        pr.terminate()
        try:
            pr.wait(10)
        except subprocess.TimeoutExpired:
            pr.kill()
    okk, out = net_sh_quiet(["agent-down", slot])
    for line in out:
        log(line)
    if not okk:
        log(f"LỖI: {slot}: không đóng được cổng forwarder. Chạy: sudo bash {NET_SH} agent-down {slot} && sandbox check")
    return okk


def start_reader(slot, sha, mode="ram", interval="0.5"):
    """Chạy realtime.py follow cho 1 mẫu (tiến trình riêng, nhật ký logs/realtime_<máy>.log). realtime.py tự xin quyền
    root bằng sudo không mật khẩu (luật sudoers hẹp do setup cài) để đọc RAM máy IoT; không có thì lùi về đọc đĩa."""
    os.makedirs(P("logs"), exist_ok=True)
    lf = open(P("logs", f"realtime_{slot}.log"), "a")
    # chu kỳ quét RT_INTERVAL (sandbox.conf, mặc định 0,5 s). Đo 2026-10-26: 3 bộ đọc 0,5 s ăn ~120 % / 400 % CPU (ARM 160 %,
    # hơn cả QEMU) → thử 1 s ở đợt đo ngắn
    extra = ["--interval", interval]
    # nice 19: bộ đọc không được giành CPU của QEMU (đo 2026-10-25: 3 bộ đọc RAM ~100 % CPU mỗi cái, QEMU còn 9–27 % →
    # máy IoT chạy chậm, lệch dữ liệu). sudo trong realtime.py giữ nguyên mức nice
    return subprocess.Popen(["nice", "-n", "19", sys.executable, RT_PY, "follow", slot, "--sha", sha, "--wait", "30",
                             "--source", mode]
                            + extra, stdout=lf,
                            stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)


def stop_reader(job, dst):
    """Chờ bộ đọc đọc nốt (nó tự dừng khi worker nhận strace.log ở pha 2), chuyển live/<máy>/<sha> vào kết quả."""
    pr = job["rt_proc"]
    try:
        pr.wait(30)
    except subprocess.TimeoutExpired:
        pr.terminate()                   # bộ đọc bắt SIGTERM: thôi đọc, ghi summary phần đã đọc rồi thoát
        try:
            pr.wait(30)
        except subprocess.TimeoutExpired:
            pr.kill()
    src = P("live", job["slot"], job["sha"])
    summary = None
    if os.path.isdir(src):
        shutil.move(src, os.path.join(dst, "live"))
        try:
            summary = json.load(open(os.path.join(dst, "live", "summary.json")))
        except (OSError, ValueError):
            summary = {"error": "bộ đọc không ghi summary.json (xem logs/realtime_" + job["slot"] + ".log)"}
    return summary


def disk_logs(d, dst, missing, present):
    """Pha 2 không gửi được strace.log / sar.out (gặp 2026-10-24: Mirai phá /usr/libexec/login.sh, boot lại không vào
    được shell) → đọc thẳng file đó từ ổ đĩa ảo của máy IoT trên Ubuntu bằng debugfs (chỉ đọc, không boot): cùng file
    pha 2 lẽ ra gửi lên, nên giữ được lượt mẫu phá máy mà CIC mất. Trả danh sách file lấy được."""
    img = os.path.join(d, "image", "root.ext4")
    got = []
    if not os.path.isfile(img) or not shutil.which("debugfs"):
        return got
    for f in (x for x in missing if x in ("strace.log", "sar.out")):
        out = os.path.join(dst, f)
        subprocess.run(["debugfs", "-R", f"dump /{f} {out}", img], capture_output=True, timeout=60)
        if os.path.isfile(out) and os.path.getsize(out):
            present[f] = os.path.getsize(out)
            got.append(f)
    return got


P2_ERR = re.compile(r"Failed to (?:execute|start)|Permission denied|Kernel panic|can't (?:open|execute|run)|not found|"
                    r"Segmentation fault|Read-only file system|No such file|EXT4-fs error|Bus error|Illegal instruction")


def phase2_errors(qemu_log):
    """Dòng lỗi trong qemu.log của lần boot lại (pha 2): dấu hiệu mẫu đã phá máy IoT (xoá / đổi quyền file hệ thống)."""
    try:
        txt = open(qemu_log, errors="replace").read()
    except OSError:
        return []
    out = []
    for ln in txt.splitlines():
        ln = re.sub(r"\x1b\[[0-9;]*m", "", ln).strip()
        if P2_ERR.search(ln) and ln not in out:
            out.append(ln[:200])
    return out[-10:]


def verify_live(dst):
    """Lấy strace.log từ ổ đĩa thì bộ đọc realtime chưa đối chiếu được (nó chờ file pha 2): đối chiếu ở đây, bản sống
    (live/<cách>/strace.log) có đủ mọi dòng của file thật không."""
    truth = open(os.path.join(dst, "strace.log"), "rb").read().decode("utf-8", "replace").splitlines()
    truth = [ln for ln in truth if ln]
    live = set()
    for f in glob.glob(os.path.join(dst, "live", "*", "strace.log")):
        live.update(ln for ln in open(f, "rb").read().decode("utf-8", "replace").splitlines() if ln)
    if not live:
        return {"verified_disk": None}
    return {"verified_disk": all(ln in live for ln in truth), "missing_live_lines": sum(ln not in live for ln in truth)}


def collect(job, status, conf):
    chip, slot, sha = job["chip"], job["slot"], job["sha"]
    d = P("data", sha)
    dst = P("runs", chip, sha)
    if os.path.exists(dst):
        dst += datetime.datetime.now().strftime("_%Y%m%d%H%M%S")
    os.makedirs(dst)
    fake_logs = None
    if job.get("fake_net"):
        # tắt mạng giả trước (đóng cổng), chép log INetSim/DNS của đúng mẫu này vào runs/<chip>/<sha>/inetsim/
        if not sim_down(slot, os.path.join(dst, "inetsim")) and status == "done":
            status = "failed"
        try:
            fake_logs = sorted(os.listdir(os.path.join(dst, "inetsim")))
        except OSError:
            fake_logs = []
    if job.get("rt_agent"):
        agent_down(job)           # dừng bộ thu, đóng cổng trước khi chuyển live/ (có agent/) vào kết quả
    rt = None
    if job.get("rt_proc"):
        rt = stop_reader(job, dst)
    present = {}
    for f in LOG_FILES:
        src = os.path.join(d, f)
        if os.path.isfile(src):
            shutil.copy2(src, dst)
            present[f] = os.path.getsize(src)
    missing = [f for f in LOG_FILES if not present.get(f)]
    recovered = disk_logs(d, dst, missing, present)
    missing = [f for f in LOG_FILES if not present.get(f)]
    p2err = phase2_errors(os.path.join(d, "qemu.log")) if recovered or missing else []
    # strace.log đuôi byte 0: máy IoT tắt khi dữ liệu chưa xuống đĩa → mất đuôi (đếm byte 0 cuối file)
    try:
        tail = open(os.path.join(dst, "strace.log"), "rb").read()
        nul_tail = len(tail) - len(tail.rstrip(b"\0"))
    except OSError:
        nul_tail = 0
    if recovered and isinstance(rt, dict) and "error" not in rt:
        rt.update(verify_live(dst))
    if status == "done" and missing:
        status = "failed"
    try:                                       # giờ Ubuntu (epoch) lúc worker gửi lệnh strace ./exec — data/ bị xoá ngay dưới
        t_exec = float(open(os.path.join(d, "strace_started")).read())
    except (OSError, ValueError):
        t_exec = None
    info = {"sha256": sha, "chip": chip, "arch": ARCH[chip], "slot": slot, "kind": job["kind"], "status": status,
            "started": job["started"], "finished": datetime.datetime.now().isoformat(timespec="seconds"),
            "seconds": round(time.time() - job["t0"]), "files": present, "missing": missing,
            # mốc 0 của thời gian phát hiện (như run_start.t_exec_host của pipeline sống); null = worker cũ / không có file
            "t_exec_host": t_exec,
            "pcap_packets": pcap_packets(os.path.join(dst, "network.pcap")),
            "analysis_duration": int(conf["ANALYSIS_DURATION"]), "post_analysis_wait": int(conf["POST_ANALYSIS_WAIT"]),
            "worker": "CIC commit 0ce8796 (emu/sandbox/worker)", "note": job.get("note", ""),
            # null = cô lập (gateway không trả lời gì); khác null = có mạng giả, KHÔNG trộn với mẫu chạy cô lập
            "fake_net": job.get("fake_net"), "fake_net_logs": fake_logs,
            # máy IoT chạy đúng chuỗi lệnh CIC (đọc realtime từ RAM máy IoT, không đổi gì bên trong); "realtime": tóm tắt forwarder
            "realtime": rt,
            # null = máy IoT chạy đúng chuỗi lệnh CIC; khác null = có forwarder trong máy (tail | nc), tách tập riêng
            "rt_agent": job.get("rt_agent"),
            "concurrent_at_start": job.get("concurrent", []), "dispatch": job.get("dispatch", {}),
            # tải máy chủ lúc mẫu bắt đầu (provenance chỉ có vCPU / RAM tổng, không cho biết máy chủ đang quá tải hay không)
            "host_at_start": job.get("host"),
            # trong suốt lượt: % CPU máy chủ bận, % steal (Windows chiếm CPU) → lọc lượt chạy lúc máy chủ không ổn định
            "host_during": host_during(job.get("host")),
            "provenance": job.get("provenance", {}),
            # khác null: pha 2 không gửi được (mẫu phá máy IoT), các file này đọc thẳng từ ổ đĩa ảo pha 1 (debugfs)
            "recovered_from_disk": recovered or None,
            # mẫu làm hỏng máy IoT: pha 2 boot lại không gửi được log; phase2_errors = dòng lỗi lúc boot lại (qemu.log)
            "guest_damaged": bool(recovered or (missing and p2err)), "phase2_errors": p2err or None,
            "strace_nul_tail_bytes": nul_tail or None}
    if (missing or recovered) and os.path.isfile(os.path.join(d, "qemu.log")):
        info["qemu_log_tail"] = open(os.path.join(d, "qemu.log"), errors="replace").read()[-1500:]
    json.dump(info, open(os.path.join(dst, "run.json"), "w"), ensure_ascii=False, indent=1)
    shutil.rmtree(d, ignore_errors=True)       # có image đã chạy mẫu + bản sao mẫu: không giữ
    cur = current(slot)
    cur.update(status=status, fake_net=False)
    json.dump(cur, open(P("run", slot + ".json"), "w"))
    return status, dst, info


def _out(cmd):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, timeout=30).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return ""


def _hash_tree(root):
    """SHA-256 gộp của mọi file trong thư mục (bỏ __pycache__), để biết code worker có bị sửa không."""
    import hashlib
    h = hashlib.sha256()
    # sorted(os.walk) duyệt hết cây trước nên không cắt nhánh qua dirs[:] được → lọc __pycache__ (.pyc khác theo máy) ở đây
    for d, _, files in sorted(os.walk(root)):
        if "__pycache__" in d.split(os.sep):
            continue
        for f in sorted(files):
            fp = os.path.join(d, f)
            h.update(os.path.relpath(fp, root).encode() + b"\0")
            h.update(open(fp, "rb").read())
    return h.hexdigest()


def provenance(chips, conf):
    """Những gì làm số đo thay đổi, ghi vào run.json của mỗi mẫu để chạy lại / đối chiếu được về sau
    (code trong repo, kể cả src/, có thể đổi; image, QEMU, tshark, cấu hình thì ghi lại bản đã dùng)."""
    import platform
    dirty = _out(["git", "-C", REPO, "status", "--porcelain", "--", "emu/sandbox", "emu/cic_images"])
    mem = 0
    for line in open("/proc/meminfo"):
        if line.startswith("MemTotal:"):
            mem = int(line.split()[1]) // 1024
    os_name = ""
    try:
        os_name = re.search(r'^PRETTY_NAME="?([^"\n]*)', open("/etc/os-release").read(), re.M).group(1)
    except (OSError, AttributeError):
        pass
    freeze = _out([sys.executable, "-m", "pip", "freeze"])
    return {
        "repo_commit": _out(["git", "-C", REPO, "rev-parse", "HEAD"]),
        "repo_dirty_sandbox": dirty.splitlines(),          # sửa chưa commit trong emu/sandbox, emu/cic_images
        # lab đồng bộ code bằng git archive (không đẩy .git) nên repo_commit ở trên là bản clone cũ; bản code thật =
        # commit "sync" (git stash create trên laptop, giữ ở refs/sync/*) do lab ghi vào .sync_rev mỗi lần đồng bộ
        "code_sync": dict(l.split("=", 1) for l in _out(["cat", os.path.join(REPO, ".sync_rev")]).splitlines() if "=" in l),
        "code_sha256": {d: _hash_tree(os.path.join(SBX_DIR, d)) for d in ("cli", "net", "convert")},
        "worker_code_sha256": _hash_tree(os.path.join(SBX_DIR, "worker")),
        "image_zip_sha256": {ARCH[c]: sha256(os.path.join(IMG_DIR, ARCH[c], "image.zip")) for c in chips},
        "qemu": _out(["qemu-system-arm", "--version"]).splitlines()[:1],
        "tshark": _out(["tshark", "--version"]).splitlines()[:1],
        "python": platform.python_version(),
        "pip_freeze": freeze.splitlines(),
        "os": os_name, "kernel": platform.release(), "virt": _out(["systemd-detect-virt"]),
        "vcpu": os.cpu_count(), "mem_total_mb": mem,
        "conf": {k: conf[k] for k in ("ANALYSIS_DURATION", "POST_ANALYSIS_WAIT", "MAX_PARALLEL", "SLOTS_PER_CHIP")},
    }


def dispatch(jobs, plan, max_parallel, conf, waves=True, gap=None, inetsim=False, realtime=False, deadline=0):
    """jobs: [{chip, sha, path, kind, slot?}] → chạy qua worker CIC. plan: {chip: [máy được dùng]}.
    Mỗi máy 1 mẫu một lúc, tổng tối đa max_parallel máy. Job có "slot" chỉ chạy trên đúng máy đó.
    waves: theo đợt từng chip như CIC (docs/.../cic_sandbox_doi_chieu.md): hết chip này mới sang chip khác, trong
    đợt mỗi máy rảnh nhận mẫu kế tiếp. Không waves: các chip chạy song song (selftest).
    gap: {chip: tối thiểu bao nhiêu giây giữa hai lần bắt đầu mẫu} (0: máy rảnh là nhận ngay).
    inetsim: bật mạng giả cho máy trước khi gửi mẫu, tắt + lưu log khi lấy xong log; "silent": mạng giả im lặng.
    realtime: mỗi mẫu 1 bộ đọc realtime (cli/realtime.py), kết quả vào runs/<chip>/<sha>/live/."""
    chips = [c for c in CHIPS if c in plan]
    gap = gap or {}
    pending = {c: [j for j in jobs if j["chip"] == c] for c in chips}
    prov = provenance(chips, conf)
    if prov["repo_dirty_sandbox"]:
        log("LƯU Ý: emu/sandbox có sửa chưa commit, kết quả lần này khó tái lập: "
            + ", ".join(x.split(maxsplit=1)[-1] for x in prov["repo_dirty_sandbox"][:5]))
    fake = None
    if inetsim:
        fake = sim_info(inetsim == "silent")
        if not fake:
            log("LỖI: không đọc được thông tin mạng giả (sandbox_net.sh sim-info). Đã cài inetsim? sandbox check")
            return [("failed", None, {"chip": j["chip"], "sha256": j["sha"], "error": "sim-info lỗi"}) for j in jobs]
    # máy hàng xóm (net/neighbors.py): 1 tiến trình cho mọi máy trong plan, tắt khi xong lệnh
    nb = bool(fake and fake.get("neighbors"))
    if nb:
        okk, out = net_sh_quiet(["nb-up"] + [s for c in chips for s in plan[c]])
        for line in out:
            log(line)
        if not okk:
            return [("failed", None, {"chip": j["chip"], "sha256": j["sha"], "error": "nb-up lỗi"}) for j in jobs]
    disp = {"mode": "waves" if waves else "chips_parallel", "max_parallel": max_parallel, "gap_s": gap,
            "slots": {c: plan[c] for c in chips}, "realtime": realtime,
            "rt_interval": conf.get("RT_INTERVAL", "0.5") if realtime else None}
    active, results = {}, []          # active: máy → job
    ready, started = set(), set()     # chip đã bật worker; máy (k>1) do lệnh này bật, tắt lại khi xong chip
    last_start = [0.0]
    timeout = int(conf["ANALYSIS_DURATION"]) + int(conf["POST_ANALYSIS_WAIT"]) + 600
    os.makedirs(P("run"), exist_ok=True)

    def eligible():
        if not waves:
            return chips
        for c in chips:
            if pending[c] or any(slot_chip(s) == c for s in active):
                return [c]
        return []

    def fail_job(j, why):
        log(f"{j['slot'] if j.get('slot') else j['chip']}: không chạy được {j['sha'][:12]}: {why}")
        results.append(("failed", None, {"chip": j["chip"], "slot": j.get("slot"), "sha256": j["sha"], "error": why}))

    def bring_up(cs):
        """Bật worker cho các máy của chip sắp chạy; máy không bật được thì bỏ khỏi plan."""
        need = [s for c in cs for s in plan[c] if not worker_up(s)]
        if need:
            started.update(s for s in need if slot_idx(s) > 1)
            bad = set(start_workers(need))
            for c in cs:
                plan[c] = [s for s in plan[c] if s not in bad]
        for c in cs:
            ready.add(c)
            if not plan[c]:
                for j in pending[c]:
                    fail_job(j, "không máy nào của chip bật được worker")
                pending[c] = []
            else:
                left = [j for j in pending[c] if j.get("slot") and j["slot"] not in plan[c]]
                for j in left:
                    fail_job(j, f"worker {j['slot']} không bật được")
                    pending[c].remove(j)

    def start_job(s, j):
        c = j["chip"]
        j.update(slot=s, started=datetime.datetime.now().isoformat(timespec="seconds"), t0=time.time(), seen_lock=False,
                 concurrent=sorted(active, key=slot_key), provenance=prov, dispatch=disp, host=host_load())
        if inetsim:
            if not sim_up(s, inetsim == "silent"):
                sim_down(s)
                return fail_job(j, "mạng giả không bật được")
            j["fake_net"] = fake
        if realtime != "agent":
            # cờ forwarder còn sót (lượt trước bị ngắt) thì worker sẽ thêm lệnh tail | nc vào lượt sạch: xoá trước khi gửi
            try:
                os.remove(P("worker", s, "rt_agent"))
            except OSError:
                pass
        if realtime == "agent":
            j["agent_proc"] = agent_up(s, j["sha"])
            if j["agent_proc"] is None:
                agent_down(j)
                if inetsim:
                    sim_down(s)
                return fail_job(j, "không bật được forwarder có sẵn trong máy (cổng / bộ thu)")
            j["rt_agent"] = AGENT_INFO
        okk, resp = submit(s, j["sha"], j["path"])
        if not okk:
            if realtime == "agent":
                agent_down(j)
            if inetsim:
                sim_down(s)
            return fail_job(j, f"worker không nhận mẫu: {resp or 'không trả lời'} (worker có chạy không? sandbox start {s})")
        json.dump({"sha": j["sha"], "kind": j["kind"], "started": j["started"], "status": "running",
                   "fake_net": bool(inetsim)}, open(P("run", s + ".json"), "w"))
        if realtime:
            j["rt_proc"] = start_reader(s, j["sha"], realtime, conf.get("RT_INTERVAL", "0.5"))
        active[s] = j
        last_start[0] = time.time()
        log(f"{s}: bắt đầu {j['sha'][:12]} ({j['kind']}{', mạng giả' if inetsim else ''}), "
            f"còn {len(pending[c])} mẫu {c} chờ" + (f", đang chạy cùng: {', '.join(j['concurrent'])}" if j["concurrent"] else ""))

    def retire_workers():
        for c in chips:
            if pending[c] or any(slot_chip(s) == c for s in active):
                continue
            done_here = sorted((s for s in started if slot_chip(s) == c), key=slot_key)
            if done_here:
                log(f"{c}: xong đợt, tắt worker đã bật thêm: {', '.join(done_here)}")
                stop_workers(done_here, quiet=True)
                started.difference_update(done_here)

    def stop_all(reason):
        for s in active:
            open(P("tmp", s, "sandbox_stop_requested"), "w").close()
        log(f"Đã yêu cầu dừng ({reason}); chờ worker dọn (tối đa 120 s)...")
        end = time.time() + 120
        while time.time() < end and any(lock_held(s) for s in active):
            time.sleep(2)
        for s, j in list(active.items()):
            results.append(collect(j, "cancelled", conf))
            del active[s]

    try:
        while any(pending.values()) or active:
            if deadline and time.time() >= deadline and any(pending.values()):
                # --until: tới giờ thì không bắt đầu mẫu mới, mẫu đang chạy chạy nốt; mẫu thật chưa chạy còn trong hàng đợi
                left = sum(len(v) for v in pending.values())
                log(f"Tới hạn giờ --until: không bắt đầu thêm, {left} mẫu để lại cho lần sau; chờ {len(active)} mẫu đang chạy xong")
                for c in pending:
                    pending[c] = []
                continue
            cs = eligible()
            new = [c for c in cs if c not in ready and pending[c]]
            if new:
                bring_up(new)
            for c in cs:
                for s in plan[c]:
                    if not pending[c] or len(active) >= max_parallel:
                        break
                    if gap.get(c) and time.time() - last_start[0] < gap[c]:
                        break
                    if s in active or lock_held(s):
                        continue
                    # cùng SHA-256 không chạy chồng nhau (worker dùng chung data/<sha256>/)
                    running = {x["sha"] for x in active.values()}
                    j = next((x for x in pending[c] if x.get("slot") in (None, s) and x["sha"] not in running), None)
                    if j is None:
                        continue
                    pending[c].remove(j)
                    start_job(s, j)
            time.sleep(2)
            for s, j in list(active.items()):
                held = lock_held(s)
                j["seen_lock"] |= held
                age = time.time() - j["t0"]
                if held and age < timeout:
                    continue
                if not j["seen_lock"] and age < 20:
                    continue           # worker chưa kịp lấy khoá
                if held:
                    open(P("tmp", s, "sandbox_stop_requested"), "w").close()
                    log(f"{s}: quá {timeout} s, yêu cầu dừng")
                    continue
                st, dst, info = collect(j, "done", conf)
                del active[s]
                results.append((st, dst, info))
                if j["kind"] == "sample" and st == "done":
                    os.makedirs(P("samples", "done", j["chip"]), exist_ok=True)
                    shutil.move(j["path"], P("samples", "done", j["chip"], j["sha"]))
                log(f"{s}: {'XONG' if st == 'done' else 'LỖI'} {j['sha'][:12]} sau {info['seconds']} s"
                    + (f", thiếu {', '.join(info['missing'])}" if info["missing"] else "") + f" → {dst}")
            retire_workers()
    except KeyboardInterrupt:
        stop_all("Ctrl-C")
    finally:
        for s, j in list(active.items()):     # lỗi bất ngờ giữa chừng: không để mạng giả bật
            if j.get("fake_net"):
                sim_down(s)
            if j.get("rt_proc") and j["rt_proc"].poll() is None:
                j["rt_proc"].terminate()
        if started:
            stop_workers(sorted(started, key=slot_key), quiet=True)
        if nb:
            net_sh_quiet(["nb-down"])
    return results


def gate_and_dispatch(jobs, args, conf, waves=True):
    chips = sorted({j["chip"] for j in jobs}, key=CHIPS.index)
    mp = min(int(conf["MAX_PARALLEL"]), args.max_parallel or 99)
    plan = {}
    for c in chips:
        pinned = sorted({j["slot"] for j in jobs if j["chip"] == c and j.get("slot")}, key=slot_key)
        if pinned and all(j.get("slot") for j in jobs if j["chip"] == c):
            plan[c] = pinned
        else:
            plan[c] = sorted(set(slots_of(c, conf)[:min(run_slots(c, conf), mp)]) | set(pinned), key=slot_key)
    slots = [s for c in chips for s in plan[c]]
    if not ensure_net(slots):
        log("LỖI: mạng riêng chưa đúng, không chạy.")
        return None
    busy_now = [s for s in slots if busy(s)]
    if busy_now:
        log(f"LỖI: {', '.join(busy_now)} đang chạy mẫu khác (lệnh run khác?). Chờ xong rồi chạy lại.")
        return None
    # lần trước bị ngắt giữa chừng có thể còn mạng giả bật: tắt trước khi kiểm thật (probe chỉ kiểm lúc cô lập)
    net_sh_quiet(["sim-down"] + slots)
    if not probe(slots):
        log("LỖI: luật cô lập KHÔNG đạt khi kiểm thật → không cho chạy mẫu. Sửa: sandbox check")
        return None
    inetsim = getattr(args, "inetsim", False)
    realtime = getattr(args, "realtime", False)
    # --gap không ghi thì lấy RUN_GAP (sandbox.conf, mặc định 25 s): các máy khởi động cùng lúc thì lần chạy đầu mỗi chip
    # chậm hơn 12–33 s (đo 26/10); CIC bắt đầu 2 mẫu cách nhau trung vị 24–27 s (MIPS / MIPSEL / x86), 60 s (ARM)
    # RUN_GAP_<CHIP> ghi đè theo chip; --gap ghi đè tất cả
    gap = {c: getattr(args, "gap", 0) or run_gap(c, conf) for c in chips}
    log(f"Chạy {len(jobs)} mẫu: {'theo đợt từng chip' if waves else 'các chip song song'}, tối đa {mp} máy IoT cùng lúc"
        f" (MAX_PARALLEL={conf['MAX_PARALLEL']}, SLOTS_PER_CHIP={conf['SLOTS_PER_CHIP']}); máy: "
        + "; ".join(f"{c} {', '.join(plan[c])}" + (f" cách {gap[c]} s" if gap[c] else "") for c in chips)
        + f"; ANALYSIS_DURATION={conf['ANALYSIS_DURATION']} s"
        + ({"silent": "; MẠNG GIẢ IM LẶNG (DNS + dịch vụ INetSim, gói khác DROP) bật lúc chạy mẫu"}.get(inetsim)
           or ("; MẠNG GIẢ (INetSim) bật lúc chạy mẫu" if inetsim else "; cô lập (không mạng giả)"))
        + (f"; đọc realtime ({rt_desc(conf, realtime)})" if realtime else ""))
    return dispatch(jobs, plan, mp, conf, waves=waves, gap=gap, inetsim=inetsim, realtime=realtime,
                    deadline=until_ts(getattr(args, "until", "")))


def rt_desc(conf, mode="ram"):
    how = ("forwarder có sẵn trong máy IoT (busybox tail | nc → bộ thu trên IP worker, cổng "
           + "/".join(map(str, AGENT_PORTS)) + "): thêm 4 tiến trình + lưu lượng TCP trong máy, lượt này KHÔNG trộn với"
           " lượt sạch" if mode == "agent" else "đọc từ RAM máy IoT (trễ < 1 s, không đổi gì trong máy)")
    return how + ", ghi live/events.jsonl" + (f" + luồng NDJSON tới {conf['RT_EDGE']}" if conf.get("RT_EDGE") else "")


def read_only_list(path):
    """--only: file mỗi dòng 1 sha256 (có thể kèm chip phía trước, bỏ dòng # và dòng trống) → set sha256"""
    out = set()
    for line in open(path, encoding="utf-8"):
        for w in line.split("#")[0].split():
            if re.fullmatch(r"[0-9a-fA-F]{64}", w):
                out.add(w.lower())
    return out


def benign_jobs(chips, model=""):
    """Chương trình lành tính tự build (benign/build.sh): chỉ file có trong manifest.tsv và đúng sha256 ghi ở đó.
    Nguồn nằm trong git (benign/src/), không phải mẫu thật → không cần SAMPLE_RUN_APPROVED; vẫn qua kiểm cô lập.
    note "benign <mô hình>/<tên>" vào run.json: convert lấy mô hình làm tập riêng (D7), giữ hash → chương trình."""
    mf = P("benign", "build", "manifest.tsv")
    if not os.path.isfile(mf):
        log(f"Chưa có {mf}: chạy benign/build.sh trước")
        return []
    jobs = []
    for r in csv.DictReader(open(mf), delimiter="\t"):
        if r["chip"] not in chips or (model and r.get("model") != model):
            continue
        path = P("benign", "build", r["chip"], r["name"])
        if not os.path.isfile(path) or sha256(path) != r["sha256"]:
            log(f"bỏ {r['chip']}/{r['name']}: thiếu file hoặc sha256 khác manifest")
            continue
        jobs.append({"chip": r["chip"], "sha": r["sha256"], "path": path, "kind": "benign",
                     "note": f"benign {r.get('model', '')}/{r['name']}"})
    return jobs


def cmd_run(args):
    conf = load_conf()
    only = read_only_list(args.only) if getattr(args, "only", "") else None
    if only is not None:
        log(f"--only {args.only}: {len(only)} hash (bộ chạy cố định: mẫu đã chạy được đưa lại hàng đợi)")
    if getattr(args, "benign", False):
        jobs = benign_jobs(args.chips or CHIPS, args.benign_model)
        return _run_jobs(jobs, args, conf, only)
    if conf["SAMPLE_RUN_APPROVED"].lower() != "yes":
        log("Chưa cho phép chạy mẫu thật: SAMPLE_RUN_APPROVED khác \"yes\" trong " + CONF_PATH + ".\n"
            "Chỉ đổi sau khi lab/GVHD cho phép. Muốn thử môi trường: sandbox selftest")
        return 2
    cmd_queue(args)
    if only is not None:          # mẫu trong bộ cố định đã chạy rồi (samples/done) → đưa lại hàng đợi
        back = 0
        for c in args.chips or CHIPS:
            os.makedirs(P("samples", "queue", c), exist_ok=True)
            for h in sorted(only):
                src, dst = P("samples", "done", c, h), P("samples", "queue", c, h)
                if os.path.isfile(src) and not os.path.exists(dst):
                    shutil.move(src, dst)
                    back += 1
        if back:
            log(f"Đưa lại hàng đợi {back} mẫu đã chạy trước đó (thuộc bộ --only)")
    jobs = []
    for c in args.chips or CHIPS:
        q = P("samples", "queue", c)
        for h in sorted(os.listdir(q)) if os.path.isdir(q) else []:
            jobs.append({"chip": c, "sha": h, "path": os.path.join(q, h), "kind": "sample"})
    if not jobs:
        log("Hàng đợi trống. Bỏ mẫu vào " + inbox_dir(conf) + " (lab push từ laptop).")
    # mẫu ngoài Mirai trước, Mirai sau (đề xuất 2026-10-25, journal/quang.md): họ hiếm ít mẫu (147 so với ~3.400 Mirai)
    # nên --limit / --until nhỏ vẫn chạy hết họ hiếm trước; sort ổn định nên trong mỗi nhóm giữ thứ tự sha
    jobs.sort(key=lambda j: family_of(j["sha"])[0] == "Mirai")
    return _run_jobs(jobs, args, conf, only)


def _run_jobs(jobs, args, conf, only):
    """Lọc --only / --limit rồi chạy; dùng chung cho mẫu thật và lành tính (--benign)."""
    if only is not None:
        jobs = [j for j in jobs if j["sha"].lower() in only]
        miss = len(only) - len({j["sha"].lower() for j in jobs})
        if miss:
            log(f"LƯU Ý: {miss} hash trong --only không có trong hàng đợi / mẫu đã chạy của chip đã chọn")
    if args.limit:          # chạy tượng trưng: tối đa N mẫu mỗi chip (đầu hàng đợi theo thứ tự sha)
        seen = {}
        keep = []
        for j in jobs:
            k = (j["chip"], j["kind"])
            if seen.get(k, 0) < args.limit:
                keep.append(j)
                seen[k] = seen.get(k, 0) + 1
        jobs = keep
    if not jobs:
        return 0
    res = gate_and_dispatch(jobs, args, conf, waves=not args.chips_parallel)
    if res is None:
        return 1
    bad = [r for r in res if r[0] != "done"]
    log(f"Xong: {len(res) - len(bad)} đạt, {len(bad)} lỗi/huỷ. Kết quả: {P('runs')}")
    return 1 if bad else 0


def busybox_of(chip):
    """Chương trình cho selftest: /bin/busybox lấy từ chính image của chip (không phải mẫu của dataset)."""
    out_dir = P("selftest", chip)
    out = os.path.join(out_dir, "busybox")
    if os.path.isfile(out):
        return out
    os.makedirs(out_dir, exist_ok=True)
    tmp = tempfile.mkdtemp(dir=P("tmp"))
    try:
        with ZipFile(os.path.join(IMG_DIR, ARCH[chip], "image.zip")) as z:
            z.extract("image/root.ext4", tmp)
        subprocess.run(["debugfs", "-R", f"dump /bin/busybox {out}", os.path.join(tmp, "image", "root.ext4")],
                       check=True, capture_output=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return out


def cmd_selftest(args):
    conf = load_conf()
    jobs = []
    for s in args.machines or [slot_name(c, 1) for c in CHIPS]:
        c = slot_chip(s)
        p = busybox_of(c)
        jobs.append({"chip": c, "slot": s, "sha": sha256(p), "path": p, "kind": "selftest",
                     "note": "busybox của image, chạy là ./exec nên chỉ in 'applet not found' rồi thoát"})
    log("Selftest: chạy busybox lấy từ image qua analysis.py của CIC, kiểm đủ "
        + ", ".join(LOG_FILES) + (" (máy cùng chip chạy lần lượt: cùng 1 file busybox)" if
                                  len({j["chip"] for j in jobs}) < len(jobs) else ""))
    res = gate_and_dispatch(jobs, args, conf, waves=False)
    if res is None:
        return 1
    fails = 0
    for st, dst, info in res:
        s = info.get("slot") or info.get("chip")
        if st != "done":
            fails += 1
            log(f"  {s}: HỎNG ({info.get('missing') or info.get('error')})")
            continue
        sizes = ", ".join(f"{k} {fmt_size(v)}" for k, v in info["files"].items())
        pk = info.get("pcap_packets") or 0
        if pk == 0:
            fails += 1
        extra = f", mạng giả: log {', '.join(info['fake_net_logs']) or 'KHÔNG CÓ'}" if info.get("fake_net") else ""
        if info.get("realtime"):
            rt = info["realtime"]
            lg = rt.get("lag_s") or {}
            extra += (f", realtime: {rt.get('lines', 0)} dòng strace, {rt.get('pcap_packets', 0)} gói"
                      + (f", trễ trung vị {lg['median']} s" if lg else "") + ("" if rt.get("complete") else " (CHƯA ĐỦ)"))
        log(f"  {s}: {'ĐẠT' if pk else 'HỎNG (pcap không có gói)'}: {sizes}, pcap {pk} gói, {info['seconds']} s{extra}"
            f" → {dst}")
    return 1 if fails else 0


# ---------------------------------------------------------------- realtime (forwarder phía Ubuntu)
def cmd_realtime(args):
    conf = load_conf()
    name = args.machine
    cands = [s for s in known_slots(conf) if not name or s == name or (name in CHIPS and slot_chip(s) == name)]
    if name and not cands:
        cands = [name]
    print(f"Realtime: {rt_desc(conf)}. Ctrl-C thoát.", flush=True)
    said = False
    try:
        while True:
            act = [s for s in cands if busy(s) and current(s).get("sha") and current(s).get("status") == "running"]
            # mẫu đã có bộ đọc của `run --realtime` thì không đọc trùng (2 bộ đọc = ghi đôi sự kiện)
            act = [s for s in act if not os.path.isdir(P("live", s, current(s)["sha"]))]
            if act:
                procs = [subprocess.Popen([sys.executable, RT_PY, "follow", s, "--interval", str(args.interval)])
                         for s in act]
                for pr in procs:
                    pr.wait()
                said = False
                if not args.follow:
                    return 0
                continue
            if not args.follow:
                print(f"{name or 'mọi máy'}: không có mẫu nào đang chạy (hoặc run --realtime đang đọc).")
                return 0
            if not said:
                print(f"{name or 'mọi máy'}: chờ mẫu kế tiếp...", flush=True)
                said = True
            time.sleep(2)
    except KeyboardInterrupt:
        return 0


# Khoá lab được sửa qua `sandbox conf set` (từ laptop qua SSH). sandbox.conf được bash `source` (setup/lib.sh) nên
# giá trị chỉ được chứa ký tự an toàn, kiểm theo mẫu dưới đây.
CONF_SETTABLE = {
    "RT_EDGE": r"((unix:/[A-Za-z0-9._/-]+)|([A-Za-z0-9.-]+:[0-9]{1,5}))?",
    "RT_INTERVAL": r"(0\.[1-9][0-9]?|[1-5](\.[0-9])?)",   # giây quét của bộ đọc realtime, 0.1–5.9
    "RUN_GAP": r"[0-9]{1,3}",                             # giây tối thiểu giữa hai lần bắt đầu mẫu (0 = không chờ)
    **{f"RUN_GAP_{c.upper()}": r"[0-9]{0,3}" for c in CHIPS},   # theo chip; trống = RUN_GAP
    **{f"SLOTS_{c.upper()}": r"([1-9]|10)?" for c in CHIPS},   # số máy chạy theo chip; trống = SLOTS_PER_CHIP
}
CONF_READABLE = set(CONF_SETTABLE) | {"HOSTONLY_IP", "HOSTONLY_IFACE", "MAX_PARALLEL", "SLOTS_PER_CHIP",
                                      "ANALYSIS_DURATION", "SAMPLE_RUN_APPROVED"}


def conf_set(pairs):
    """Sửa hoặc thêm dòng KHOÁ="giá trị" trong sandbox.conf (giữ nguyên chú thích và các dòng khác)."""
    try:
        lines = open(CONF_PATH).read().splitlines()
    except OSError:
        lines = []
    for k, v in pairs:
        new = f'{k}="{v}"'
        for i, line in enumerate(lines):
            if re.match(rf"^{k}=", line):
                lines[i] = new
                break
        else:
            lines.append(new)
    with open(CONF_PATH, "w") as f:
        f.write("\n".join(lines) + "\n")


def cmd_convert(args):
    """Log 1 lượt → bảng cửa sổ giống dataset (convert/runs.py), rồi gộp features/<tập>/<chip>/*.parquet."""
    sys.path.insert(0, os.path.join(SBX_DIR, "convert"))
    import runs as conv
    if args.all:
        targets = conv.latest_runs(VAR)
    else:
        shas = args.sha or [""]               # nhiều hash: convert hết rồi gộp bảng 1 lần (gộp là phần chậm)
        targets = [r for r in conv.latest_runs(VAR) if any(os.path.basename(r).startswith(h) for h in shas)]
        if not targets:
            log(f"Không thấy lượt nào của {' '.join(shas)} trong {P('runs')}")
            return 1
    bad = 0
    for run in sorted(targets):
        try:
            res = conv.convert_run(run, VAR, P("tools"))
        except Exception as e:  # noqa: BLE001  (1 lượt lỗi không dừng cả lô; ghi lại để xem)
            bad += 1
            log(f"  LỖI {os.path.relpath(run, VAR)}: {type(e).__name__}: {e}")
            continue
        if res.get("skipped"):
            log(f"  bỏ {os.path.relpath(run, VAR)}: {res['skipped']}")
        else:
            log(f"  {os.path.relpath(run, VAR)}: {res['label']}, strace {res['strace']['windows']} cửa sổ"
                f" (syscall lạ {sum(res['strace']['unknown'].values())}), "
                + (f"sar HỎNG ({res['sar']['error'][:80]}), giữ strace / pcap," if res['sar'].get('error') else
                   f"sar {res['sar']['rows']} dòng (thiếu {len(res['sar']['missing_cols'])} cột, thừa {len(res['sar']['extra_cols'])}),")
                + f" pcap {res['pcap']['windows']} cửa sổ" + (f" (bỏ {res['pcap']['agent_packets_removed']} gói forwarder)"
                                                           if res['pcap']['agent_packets_removed'] else "")
                + (f" [tập {res['subset']}]" if res["subset"] else ""))
    for d, n in conv.rebuild(VAR):
        log(f"→ {os.path.relpath(d, VAR)}: {n} lượt")
    return 1 if bad else 0


def until_ts(s):
    """--until "08:45" (lần tới của giờ đó) hoặc "2026-10-25T08:45" → epoch; trống → 0 (không hạn)."""
    if not s:
        return 0
    now = datetime.datetime.now()
    if re.fullmatch(r"\d{1,2}:\d{2}", s):
        h, m = map(int, s.split(":"))
        t = now.replace(hour=h, minute=m, second=0, microsecond=0)
        if t <= now:
            t += datetime.timedelta(days=1)
        return t.timestamp()
    return datetime.datetime.fromisoformat(s).timestamp()


def cmd_rtstats(args):
    """Gộp summary realtime của các lượt (runs/<chip>/<sha>/run.json) theo chip × loại × điều kiện, cho pipeline sống của
    Tâm (mục 10.2, RT4–RT8): mỗi nguồn tới sau mốc chạy mẫu bao lâu, trễ strace, lệch đồng hồ máy IoT, tỉ lệ khớp pha 2."""
    groups = {}
    for f in glob.glob(P("runs", "*", "*", "run.json")):
        try:
            r = json.load(open(f))
        except (OSError, ValueError):
            continue
        rt = r.get("realtime")
        if not isinstance(rt, dict) or "error" in rt or r.get("started", "") < args.since:
            continue
        cond = ("inetsim" if r.get("fake_net") else "cô lập") + ("+agent" if r.get("rt_agent") else "+ram")
        g = groups.setdefault((r["chip"], r["kind"], cond), {"n": 0, "verified": 0, "lag": [], "strace": [], "sar": [],
                                                             "pcap": [], "packet": [], "offset": []})
        g["n"] += 1
        g["verified"] += rt.get("verified") is True or rt.get("verified_disk") is True
        g["damaged"] = g.get("damaged", 0) + bool(r.get("guest_damaged"))
        if rt.get("lag_s"):
            g["lag"].append(rt["lag_s"]["median"])
        ed = rt.get("edge") or {}
        after = ed.get("after_exec_s") or {}
        for k, src in (("strace", "strace"), ("sar", "sar"), ("pcap", "pcap_window")):
            if after.get(src) is not None:
                g[k].append(after[src])
        if ed.get("first_packet_after_exec_s") is not None:
            g["packet"].append(ed["first_packet_after_exec_s"])
        if ed.get("t_guest_offset_s") is not None:
            g["offset"].append(ed["t_guest_offset_s"])

    def q(xs, p):
        xs = sorted(xs)
        return round(xs[min(len(xs) - 1, int(p * len(xs)))], 2) if xs else None
    out = [{"chip": c, "kind": k, "cond": cond, "runs": g["n"], "verified": g["verified"], "damaged": g.get("damaged", 0),
            **{f"{m}_s": {"median": q(g[m], 0.5), "p90": q(g[m], 0.9), "n": len(g[m])}
               for m in ("lag", "strace", "sar", "pcap", "packet", "offset")}}
           for (c, k, cond), g in sorted(groups.items(), key=lambda kv: (CHIPS.index(kv[0][0]), kv[0][1], kv[0][2]))]
    if args.json:
        print(json.dumps(out, ensure_ascii=False, indent=1))
        return 0
    if not out:
        log("Chưa có lượt nào có summary realtime" + (f" từ {args.since}" if args.since else "") + ".")
        return 0
    cell = lambda d: "-" if d["median"] is None else f"{d['median']}/{d['p90']}"     # noqa: E731
    print("phá: lượt mẫu làm hỏng máy IoT (pha 2 không gửi được log). Giây, trung vị/p90 qua các lượt. strace/sar/pcap: bản ghi đầu tới máy biên sau mốc chạy mẫu (t_exec_host);"
          " gói: gói đầu trên tap0 sau mốc; trễ: trung vị trễ dòng strace mỗi lượt; lệch: giờ Ubuntu − giờ máy IoT")
    print(f"{'chip':<7}{'loại':<8}{'điều kiện':<15}{'lượt':>5}{'khớp':>6}{'phá':>5}  {'trễ':>11}{'strace':>12}{'sar':>12}"
          f"{'pcap':>12}{'gói':>12}{'lệch':>14}")
    for o in out:
        print(f"{o['chip']:<7}{o['kind']:<8}{o['cond']:<15}{o['runs']:>5}{o['verified']:>6}{o['damaged']:>5}  {cell(o['lag_s']):>11}"
              + "".join(f"{cell(o[m + '_s']):>12}" for m in ("strace", "sar", "pcap", "packet")) + f"{cell(o['offset_s']):>14}")
    return 0


def cmd_conf(args):
    if args.action == "get":
        conf = load_conf()
        for k in args.items:
            if k not in CONF_READABLE:
                print(f"không đọc được khoá {k}", file=sys.stderr)
                return 2
            print(f"{k}={conf.get(k, '')}")
        return 0
    pairs = []
    for it in args.items:
        k, sep, v = it.partition("=")
        if not sep or k not in CONF_SETTABLE or not re.fullmatch(CONF_SETTABLE[k], v):
            print(f"giá trị không hợp lệ: {it}", file=sys.stderr)
            return 2
        pairs.append((k, v))
    conf_set(pairs)
    for k, v in pairs:
        log(f"sandbox.conf: {k}=\"{v}\"")
    return 0


def cmd_net(args):
    os.execvp(sudo(["bash"])[0], sudo(["bash", NET_SH] + args.rest))


# ---------------------------------------------------------------- console
def follow(path, until):
    """In dần nội dung file (như tail -F) tới khi until() đúng."""
    pos = 0
    while True:
        try:
            with open(path, errors="replace") as f:
                f.seek(pos)
                chunk = f.read()
                pos = f.tell()
            if chunk:
                sys.stdout.write(chunk)
                sys.stdout.flush()
        except FileNotFoundError:
            pass
        if until():
            return
        time.sleep(0.5)


def console_targets(name, conf):
    """chip (arm) → mọi máy của chip; máy (arm-2, hoặc arm-1 = máy 1) → đúng máy đó"""
    m = re.fullmatch(r"([a-z0-9]+)-1", name)
    if m and m.group(1) in CHIPS:
        return [m.group(1)], True
    if name in CHIPS:
        return [s for s in known_slots(conf) if slot_chip(s) == name], False
    return [name], True


def cmd_console(args):
    conf = load_conf()
    cands, exact = console_targets(args.machine, conf)
    idle_said = False
    while True:
        act = [s for s in cands if busy(s) and current(s).get("sha")]
        if act:
            s, others = act[0], act[1:]
            cur = current(s)
            print(f"\n==== {s}: console máy IoT, mẫu {cur['sha'][:12]}"
                  f"{' (mạng giả bật)' if cur.get('fake_net') else ''} (chỉ xem, worker CIC đang điều khiển; Ctrl-C thoát)"
                  + (f"; cùng chip còn chạy: {', '.join(others)} (sandbox console <máy>)" if others else "") + " ====\n",
                  flush=True)
            path = P("data", cur["sha"], "qemu.log")
            try:
                follow(path, lambda: not busy(s))
            except KeyboardInterrupt:
                return 0
            print(f"\n==== {s}: máy IoT đã tắt ====", flush=True)
            idle_said = False
            if not args.follow:
                return 0
        elif args.follow:
            if not idle_said:
                print(f"{args.machine}: rảnh, chờ lần chạy kế tiếp (Ctrl-C thoát)", flush=True)
                idle_said = True
            try:
                time.sleep(2)
            except KeyboardInterrupt:
                return 0
        else:
            print(f"{args.machine}: không có mẫu nào đang chạy.")
            if not sys.stdin.isatty():
                return 0
            s = cands[0] if exact else slot_name(args.machine, 1)
            a = input(f"Bật 1 máy IoT trên {s} để thao tác tay (image mới giải nén, cùng lệnh QEMU và mạng như lúc chạy"
                      " mẫu)? [y/N] ")
            if a.strip().lower() not in ("y", "yes", "c", "có", "co"):
                return 0
            if not ensure_net([s]):
                return 1
            return subprocess.call(sudo(["bash", WORKER_SH, s, "--run", sys.executable, os.path.abspath(__file__),
                                         "_console-vm", s]))


def cmd_console_vm(args):
    """Chạy trong netns của máy (qua sandbox_worker.sh --run): bật QEMU bằng đúng lệnh ARCH_CONFIGS, giữ khoá worker."""
    import fcntl
    import shlex
    s = args.machine
    c = slot_chip(s)
    os.environ.setdefault("PORT", str(PORT))
    os.environ.setdefault("APP_BASE_URL", BASE_URL)
    sys.path.insert(0, os.path.join(SBX_DIR, "worker"))
    from service.analysis import ARCH_CONFIGS
    arch = ARCH_CONFIGS[ARCH[c]]
    lock = open("/tmp/sandbox_worker.lock", "w")
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        print(f"{s} đang chạy mẫu, không bật được.")
        return 1
    d = "/tmp/console"
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    with ZipFile(arch.image_zip_path) as z:
        z.extractall(d)
    cmd = arch.qemu_cmd_template.format(kernel=d + arch.image_kernel_path, rootfs=d + arch.image_rootfs_path)
    n = subnet(s)
    json.dump({"sha": "", "kind": "console", "started": datetime.datetime.now().isoformat(timespec="seconds"),
               "status": "running"}, open(P("run", s + ".json"), "w"))
    print(f"Lệnh QEMU (của CIC): {cmd}")
    print(f"Mạng như analysis.py: ip addr add 192.168.{n}.3/24 brd + dev {arch.net_iface}; "
          f"route add default gw 192.168.{n}.1 dev {arch.net_iface}")
    print("Thoát QEMU: Ctrl-A rồi X. Image này bị xoá khi thoát.\n")
    try:
        return subprocess.call(shlex.split(cmd))
    finally:
        shutil.rmtree(d, ignore_errors=True)
        json.dump({"sha": "", "kind": "console", "status": "done"}, open(P("run", s + ".json"), "w"))


def cmd_tmux(args):
    if not shutil.which("tmux"):
        print("Chưa có tmux (sandbox check sẽ cài).")
        return 1
    s = "sandbox"
    me = os.path.abspath(sys.argv[0]) if os.path.basename(sys.argv[0]) == "sandbox" else "sandbox"
    if subprocess.run(["tmux", "has-session", "-t", s], capture_output=True).returncode != 0:
        subprocess.run(["tmux", "new-session", "-d", "-s", s, "-n", "sandbox", f"{me} watch"], check=True)
        for c in CHIPS:
            subprocess.run(["tmux", "split-window", "-t", s, f"{me} console {c} --follow"], check=True)
            subprocess.run(["tmux", "select-layout", "-t", s, "tiled"], check=True)
        subprocess.run(["tmux", "select-layout", "-t", s, "main-horizontal"], check=True)
        subprocess.run(["tmux", "select-pane", "-t", f"{s}:0.0"], check=True)
    if os.environ.get("TMUX"):
        return subprocess.call(["tmux", "switch-client", "-t", s])
    os.execvp("tmux", ["tmux", "attach", "-t", s])


def cmd_check(args):
    os.execvp("bash", ["bash", ENV_SH, "check"] + args.rest)


# ---------------------------------------------------------------- menu
MENU = [("Bảng trạng thái (tự làm mới)", ["watch"]), ("Bật worker (máy 1 của 4 chip)", ["start"]),
        ("Dừng worker", ["stop"]), ("Xếp mẫu trong inbox vào hàng đợi", ["queue"]),
        ("Chạy hàng đợi (cô lập)", ["run"]), ("Chạy hàng đợi với mạng giả (INetSim)", ["run", "--inetsim"]),
        ("Chạy hàng đợi + đọc realtime", ["run", "--realtime"]),
        ("Realtime: theo dõi mọi máy", ["realtime", "--follow"]),
        ("Selftest: busybox / chip", ["selftest"]), ("Console ARM", ["console", "arm"]),
        ("Console MIPS", ["console", "mips"]), ("Console MIPSEL", ["console", "mipsel"]),
        ("Console x86", ["console", "x86"]), ("Kiểm môi trường (sandbox check)", ["check"]),
        ("tmux: bảng + 4 console", ["tmux"])]


def cmd_menu(args):
    while True:
        cmd_status(argparse.Namespace(plain=False))
        print()
        for i, (t, _) in enumerate(MENU, 1):
            print(f"  {i:>2}) {t}")
        print("   0) Thoát")
        try:
            a = input("Chọn: ").strip()
        except (EOFError, KeyboardInterrupt):
            return 0
        if a in ("0", "q", ""):
            return 0
        if a.isdigit() and 1 <= int(a) <= len(MENU):
            subprocess.call([sys.executable, os.path.abspath(__file__)] + MENU[int(a) - 1][1])
            input("\n(Enter để về menu) ")


def main():
    ap = argparse.ArgumentParser(prog="sandbox", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd")
    for n in ("status", "watch"):
        p = sub.add_parser(n)
        p.add_argument("--plain", action="store_true", help="chữ thường, không dùng rich")
    sub.choices["status"].add_argument("--json", action="store_true", help="JSON cho lab_board.py trên laptop")
    p = sub.add_parser("start")
    p.add_argument("machines", nargs="*", default=[], help="máy: arm, arm-2, ... (mặc định máy 1 của 4 chip)")
    p.add_argument("--all", action="store_true", help="mọi máy theo SLOTS_PER_CHIP")
    p = sub.add_parser("stop")
    p.add_argument("machines", nargs="*", default=[])
    p.add_argument("--force", action="store_true")
    p = sub.add_parser("queue")
    p.add_argument("--password", help="mật khẩu zip cho lần này (mặc định SAMPLE_ZIP_PASSWORD trong sandbox.conf)")
    p = sub.add_parser("path")
    p.add_argument("what", choices=["var", "inbox", "conf"])
    p = sub.add_parser("drive")
    p.add_argument("link", nargs="?", default="", help="link thư mục Drive (mặc định GDRIVE_FOLDER trong sandbox.conf)")
    p.add_argument("--limit", type=int, default=0, help="chỉ đưa N zip mới vào inbox")
    p.add_argument("--remote", default="gdrive", help="tên remote Google Drive trong rclone (mặc định gdrive)")
    p = sub.add_parser("run")
    p.add_argument("chips", nargs="*", default=[])
    p.add_argument("--max-parallel", type=int, default=0)
    p.add_argument("--password", help="mật khẩu zip cho lần này")
    p.add_argument("--inetsim", action="store_true", help="bật mạng giả (INetSim + DNS giả) lúc chạy mẫu")
    p.add_argument("--silent", action="store_true", help="mạng giả im lặng: chỉ DNS + dịch vụ INetSim trả lời, gói khác DROP")
    p.add_argument("--gap", type=int, default=0, help="tối thiểu bao nhiêu giây giữa hai lần bắt đầu mẫu (mặc định RUN_GAP trong sandbox.conf)")
    p.add_argument("--chips-parallel", action="store_true", help="các chip chạy song song thay vì theo đợt từng chip")
    p.add_argument("--limit", type=int, default=0, help="tối đa N mẫu mỗi chip (chạy thử)")
    p.add_argument("--benign", action="store_true",
                   help="chạy chương trình lành tính tự build (benign/build.sh → manifest.tsv) thay hàng đợi mẫu thật")
    p.add_argument("--benign-model", default="", help="chỉ lành tính của 1 nguồn (cột model của manifest), vd claude-haiku-5-5")
    p.add_argument("--until", default="", help="sau giờ này không bắt đầu mẫu mới (08:45 hoặc 2026-10-25T08:45)")
    p.add_argument("--only", default="", help="file danh sách sha256: chỉ chạy đúng các hash này (bộ cố định để so điều"
                                             " kiện / phần cứng); đưa mẫu đã chạy lại hàng đợi")
    p.add_argument("--realtime", nargs="?", const="ram", choices=["ram", "agent"],
                   help="đọc realtime mỗi mẫu: ram (mặc định, đọc RAM máy IoT từ ngoài, không đổi gì trong máy) | agent"
                        " (forwarder có sẵn trong máy: busybox tail | nc, thêm 4 tiến trình + lưu lượng TCP)")
    p = sub.add_parser("selftest")
    p.add_argument("machines", nargs="*", default=[], help="máy: arm, arm-2, ... (mặc định máy 1 của 4 chip)")
    p.add_argument("--max-parallel", type=int, default=0)
    p.add_argument("--inetsim", action="store_true", help="bật mạng giả lúc chạy")
    p.add_argument("--silent", action="store_true", help="mạng giả im lặng lúc chạy")
    p.add_argument("--realtime", nargs="?", const="ram", choices=["ram", "agent"],
                   help="đọc realtime: ram (mặc định) | agent (forwarder có sẵn trong máy, tail | nc)")
    p = sub.add_parser("realtime")
    p.add_argument("machine", nargs="?", default="", help="chip hoặc máy (bỏ trống: mọi máy)")
    p.add_argument("--follow", action="store_true", help="đọc tiếp các mẫu sau")
    p.add_argument("--interval", type=float, default=2.0)
    p = sub.add_parser("net")
    p.add_argument("rest", nargs=argparse.REMAINDER)
    p = sub.add_parser("convert", help="log → bảng cửa sổ giống dataset (features/)")
    p.add_argument("sha", nargs="*", help="SHA-256 (hoặc phần đầu) của mẫu, được nhiều hash")
    p.add_argument("--all", action="store_true", help="mọi lượt trong runs/")
    p = sub.add_parser("rtstats", help="gộp summary realtime theo chip × loại × điều kiện (cho pipeline sống)")
    p.add_argument("--since", default="", help="chỉ lượt bắt đầu từ lúc này (vd 2026-10-24T23:40)")
    p.add_argument("--json", action="store_true")
    p = sub.add_parser("conf")
    p.add_argument("action", choices=["get", "set"])
    p.add_argument("items", nargs="+")
    p = sub.add_parser("console")
    p.add_argument("machine", help="chip (máy đang chạy của chip đó) hoặc máy (arm-2; arm-1 = máy 1)")
    p.add_argument("--follow", action="store_true", help="chờ và xem lần chạy kế tiếp (ô tmux dùng)")
    p = sub.add_parser("_console-vm")
    p.add_argument("machine")
    sub.add_parser("tmux")
    for n in ("check", "doctor"):          # doctor: tên cũ trong README
        p = sub.add_parser(n)
        p.add_argument("rest", nargs=argparse.REMAINDER)
    sub.add_parser("menu")
    # parse_known_args: REMAINDER không nhận cờ đứng đầu (check -y báo "unrecognized arguments"); check/net chuyển
    # nguyên cờ cho script bash, lệnh khác vẫn báo lỗi như parse_args
    a, extra = ap.parse_known_args()
    if extra:
        if not hasattr(a, "rest"):
            ap.error("tham số lạ: " + " ".join(extra))
        a.rest = extra + a.rest
    if getattr(a, "silent", False):
        a.inetsim = "silent"
    for c in getattr(a, "chips", []) or []:
        if c not in CHIPS:
            ap.error(f"không có chip '{c}' (chọn trong: {', '.join(CHIPS)})")
    names = list(getattr(a, "machines", []) or [])
    if a.cmd == "_console-vm":
        names.append(a.machine)
    if a.cmd == "console" and not re.fullmatch(r"[a-z0-9]+-1", a.machine):
        names.append(a.machine)
    if a.cmd == "realtime" and a.machine:
        names.append(a.machine)
    for s in names:
        if not is_slot(s):
            ap.error(f"không có máy '{s}' (chip {', '.join(CHIPS)} = máy 1, hoặc <chip>-k với k ≤ {MAX_SLOTS}, vd arm-2)")
    if getattr(a, "gap", 0) < 0 or getattr(a, "max_parallel", 0) < 0:
        ap.error("--gap, --max-parallel phải ≥ 0")
    fn = {"status": cmd_status, "watch": cmd_watch, "start": cmd_start, "stop": cmd_stop, "queue": cmd_queue,
          "run": cmd_run, "path": cmd_path, "drive": cmd_drive, "selftest": cmd_selftest, "console": cmd_console, "_console-vm": cmd_console_vm,
          "realtime": cmd_realtime, "net": cmd_net, "conf": cmd_conf, "rtstats": cmd_rtstats, "convert": cmd_convert, "tmux": cmd_tmux, "check": cmd_check, "doctor": cmd_check, "menu": cmd_menu, None: cmd_menu}[a.cmd]
    return fn(a) or 0


if __name__ == "__main__":
    sys.exit(main())
