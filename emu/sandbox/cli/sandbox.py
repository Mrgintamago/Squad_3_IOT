#!/usr/bin/env python3
"""Lệnh `sandbox` trong Ubuntu: điều khiển 4 máy IoT (worker CIC trong netns sbx-<chip>).

  sandbox                    menu
  sandbox status [--plain]   bảng trạng thái 1 lần
  sandbox watch  [--plain]   bảng trạng thái, tự làm mới (Ctrl-C thoát)
  sandbox start  [chip...]   dựng mạng riêng nếu thiếu, bật worker
  sandbox stop   [chip...] [--force]
  sandbox queue [--password P]  xếp mẫu trong inbox (mặc định ~/sandbox_var/samples/inbox/) vào hàng đợi theo chip;
                             zip/7z giải nén bằng 7z với SAMPLE_ZIP_PASSWORD trong sandbox.conf
  sandbox path var|inbox|conf   in đường dẫn (lab.sh / lab.ps1 dùng)
  sandbox run    [--max-parallel N] [chip...]   chạy hàng đợi (cần SAMPLE_RUN_APPROVED=yes và kiểm thật cô lập đạt)
  sandbox selftest [chip...] chạy 1 chương trình lành tính (busybox lấy từ chính image) qua analysis.py, kiểm đủ 4 log
  sandbox console <chip> [--follow]   xem console máy IoT đang chạy; chip rảnh thì hỏi bật 1 máy để thao tác tay
  sandbox tmux               1 ô bảng trạng thái + 4 ô console (tự mở khi đăng nhập ở cửa sổ VMware)
  sandbox check [...]        = setup/sandbox_env.sh check [...]

Laptop gọi các lệnh này qua SSH (emu/sandbox/host/lab.sh, lab.ps1). Thiết kế: emu/sandbox/README.md.
"""
import argparse
import datetime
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

CHIPS = ["arm", "mips", "mipsel", "x86"]
ARCH = {"arm": "ARM", "mips": "MIPS", "mipsel": "MIPSEL", "x86": "x86"}
CHIP_OF_ARCH = {v: k for k, v in ARCH.items()}
NET = {"arm": 60, "mips": 61, "mipsel": 62, "x86": 63}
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
    conf = {"MAX_PARALLEL": "4", "ANALYSIS_DURATION": "30", "POST_ANALYSIS_WAIT": "30",
            "SAMPLE_RUN_APPROVED": "no", "SAMPLE_ZIP_PASSWORD": "infected", "SAMPLE_INBOX": "", "HOSTONLY_IP": ""}
    try:
        for line in open(CONF_PATH):
            m = re.match(r'^([A-Z_]+)="?([^"\n]*)"?\s*$', line.strip())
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


# ---------------------------------------------------------------- trạng thái (không cần root)
def ns_inode(chip):
    try:
        return os.stat(f"/run/netns/sbx-{chip}").st_ino
    except OSError:
        return None


def procs_in_ns(chip):
    """[(pid, comm, cmdline)] của tiến trình trong netns sbx-<chip> (chỉ thấy được tiến trình của mình hoặc khi là root)"""
    ino = ns_inode(chip)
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


def lock_held(chip):
    """File khoá của worker CIC đang bị giữ? Đọc /proc/locks, KHÔNG thử flock (thử khoá có thể làm worker báo
    'Another analysis is already running' đúng lúc nó vừa nhận mẫu)."""
    try:
        ino = os.stat(P("tmp", chip, "sandbox_worker.lock")).st_ino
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


def worker_up(chip, procs=None):
    procs = procs if procs is not None else procs_in_ns(chip)
    return any("worker/server.py" in c for _, _, c in procs)


def qemu_up(procs):
    return any(comm.startswith("qemu-system") for _, comm, _ in procs)


def current(chip):
    try:
        return json.load(open(P("run", chip + ".json")))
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


def chip_state(chip, conf):
    procs = procs_in_ns(chip)
    st = {"chip": chip, "net": ns_inode(chip) is not None, "worker": worker_up(chip, procs), "busy": lock_held(chip),
          "qemu": qemu_up(procs), "queue": 0, "sample": "", "phase": "", "pcap": None, "strace": None, "sar": None}
    try:
        st["queue"] = len(os.listdir(P("samples", "queue", chip)))
    except OSError:
        pass
    cur = current(chip)
    dur, post = int(conf["ANALYSIS_DURATION"]), int(conf["POST_ANALYSIS_WAIT"])
    if not st["net"]:
        st["phase"] = "chưa có mạng riêng"
    elif not st["busy"] and not st["qemu"]:
        st["phase"] = "rảnh" if st["worker"] else "worker dừng"
        if cur.get("status") in ("failed", "cancelled"):
            st["phase"] += f" (lần trước: {'lỗi' if cur['status'] == 'failed' else 'huỷ'})"
    if (st["busy"] or st["qemu"]) and cur.get("sha"):
        d = P("data", cur["sha"])
        st["sample"] = cur["sha"][:12] + ("  (selftest)" if cur.get("kind") == "selftest" else "")
        pcap, strace, sar = (os.path.join(d, f) for f in ("network.pcap", "strace.log", "sar.out"))
        st["pcap"], st["strace"], st["sar"] = pcap_packets(pcap), fsize(strace), fsize(sar)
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


def render_plain(states, conf):
    lines = [f"{'Chip':<7} {'Worker':<7} {'Trạng thái':<30} {'Mẫu':<26} {'pcap':>6} {'strace':>9} {'sar.out':>9} {'Chờ':>4}"]
    for s in states:
        lines.append(f"{s['chip']:<7} {'chạy' if s['worker'] else 'dừng':<7} {s['phase'][:30]:<30} {s['sample'][:26]:<26}"
                     f" {'-' if s['pcap'] is None else s['pcap']:>6} {fmt_size(s['strace']):>9} {fmt_size(s['sar']):>9}"
                     f" {s['queue']:>4}")
    lines.append(f"{mem_line()}  |  chạy cùng lúc tối đa {conf['MAX_PARALLEL']}  |  ANALYSIS_DURATION {conf['ANALYSIS_DURATION']} s"
                 f"  |  {probe_line()}")
    return "\n".join(lines)


def render_rich(states, conf):
    from rich.table import Table
    t = Table(title=f"IoT sandbox  {datetime.datetime.now():%H:%M:%S}", caption=f"{mem_line()}  ·  tối đa "
              f"{conf['MAX_PARALLEL']} máy cùng lúc  ·  ANALYSIS_DURATION {conf['ANALYSIS_DURATION']} s  ·  {probe_line()}")
    for col, j in (("Chip", "left"), ("Worker", "left"), ("Trạng thái", "left"), ("Mẫu", "left"), ("pcap (gói)", "right"),
                   ("strace.log", "right"), ("sar.out", "right"), ("Chờ", "right")):
        t.add_column(col, justify=j)
    for s in states:
        ph = s["phase"]
        style = "green" if ph.startswith("rảnh") else ("yellow" if ph.startswith("pha") or "console" in ph or "chuẩn" in ph
                                                       else "red")
        t.add_row(s["chip"], "[green]chạy[/]" if s["worker"] else "[dim]dừng[/]", f"[{style}]{ph}[/]", s["sample"],
                  "-" if s["pcap"] is None else str(s["pcap"]), fmt_size(s["strace"]), fmt_size(s["sar"]),
                  str(s["queue"]))
    return t


def use_rich(args):
    if getattr(args, "plain", False) or os.environ.get("SBX_PLAIN") or not sys.stdout.isatty():
        return False
    try:
        import rich  # noqa: F401
        return True
    except ImportError:
        return False


def cmd_status(args):
    conf = load_conf()
    states = [chip_state(c, conf) for c in CHIPS]
    if use_rich(args):
        from rich.console import Console
        Console().print(render_rich(states, conf))
    else:
        print(render_plain(states, conf))
    return 0


def cmd_watch(args):
    conf = load_conf()
    try:
        if use_rich(args):
            from rich.live import Live
            with Live(render_rich([chip_state(c, conf) for c in CHIPS], conf), refresh_per_second=1, screen=False) as live:
                while True:
                    time.sleep(2)
                    conf = load_conf()
                    live.update(render_rich([chip_state(c, conf) for c in CHIPS], conf))
        else:
            while True:
                conf = load_conf()
                print("\033[2J\033[H" + datetime.datetime.now().strftime("%H:%M:%S") + "  IoT sandbox (Ctrl-C thoát)\n"
                      + render_plain([chip_state(c, conf) for c in CHIPS], conf), flush=True)
                time.sleep(2)
    except KeyboardInterrupt:
        return 0


# ---------------------------------------------------------------- start / stop
def net_ok(chips):
    return run(sudo(["bash", NET_SH, "verify", "-q"] + chips), show=False).returncode == 0


def ensure_net(chips):
    if net_ok(chips):
        return True
    log("Mạng riêng / luật cô lập chưa đúng, dựng lại:")
    if has_systemd():
        run(sudo(["systemctl", "restart", "iot-sandbox-net.service"]))
    else:
        run(sudo(["bash", NET_SH, "up"] + chips))
    return net_ok(chips)


def cmd_start(args):
    chips = args.chips or CHIPS
    if not ensure_net(chips):
        log("LỖI: không dựng được mạng riêng. Xem: sandbox check")
        return 1
    for c in chips:
        if worker_up(c):
            log(f"{c}: worker đang chạy")
            continue
        if has_systemd():
            run(sudo(["systemctl", "start", f"iot-sandbox-worker@{c}"]))
        else:
            os.makedirs(P("logs"), exist_ok=True)
            # sudo chạy ở tiền cảnh (hỏi được mật khẩu, dùng lại sudo vừa nhập), setsid -f tự đẩy worker ra nền
            with open(P("logs", f"worker_{c}.log"), "a") as lf:
                subprocess.run(sudo(["setsid", "-f", "bash", WORKER_SH, c]), stdout=lf, stderr=subprocess.STDOUT,
                               stdin=subprocess.DEVNULL)
            log(f"  (không có systemd) đã chạy nền sandbox_worker.sh {c}, nhật ký {P('logs', f'worker_{c}.log')}")
    deadline = time.time() + 20
    while time.time() < deadline and not all(worker_up(c) for c in chips):
        time.sleep(1)
    bad = [c for c in chips if not worker_up(c)]
    for c in chips:
        log(f"{c}: worker {'chạy' if c not in bad else 'KHÔNG chạy (xem ' + P('logs', f'worker_{c}.log') + ')'}")
    return 1 if bad else 0


def cmd_stop(args):
    chips = args.chips or CHIPS
    busy = [c for c in chips if lock_held(c) or qemu_up(procs_in_ns(c))]
    if busy and not args.force:
        log(f"Đang chạy mẫu trên: {', '.join(busy)}. Chờ xong, hoặc thêm --force (huỷ mẫu đang chạy).")
        chips = [c for c in chips if c not in busy]
    for c in chips:
        if c in busy:
            open(P("tmp", c, "sandbox_stop_requested"), "w").close()
        if has_systemd():
            run(sudo(["systemctl", "stop", f"iot-sandbox-worker@{c}"]))
        else:
            pids = [str(p) for p, comm, cmd in procs_in_ns(c)]
            if pids:
                run(sudo(["kill"] + pids))
        end = time.time() + 15
        while time.time() < end and worker_up(c):
            time.sleep(0.5)
        log(f"{c}: {'đã dừng worker' if not worker_up(c) else 'worker CHƯA dừng sau 15 s'}")
    return 1 if busy and not args.force else 0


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


def enqueue_file(path):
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
                    enqueue_file(os.path.join(root, f))
            shutil.rmtree(tmp, ignore_errors=True)
            os.remove(p)
        else:
            enqueue_file(p)
    return 0


def cmd_path(args):
    """In đường dẫn cho lab.sh / lab.ps1 (thư mục dữ liệu có thể đổi lúc cài)."""
    conf = load_conf()
    print({"var": VAR, "inbox": inbox_dir(conf), "conf": CONF_PATH}[args.what])
    return 0


# ---------------------------------------------------------------- chạy mẫu qua worker CIC
def probe(chips):
    """Kiểm thật luật cô lập bằng máy dò (net/sandbox_net.sh probe). Ghi kết quả cho bảng trạng thái."""
    log(f"Kiểm thật luật cô lập ({', '.join(chips)}):")
    r = run(sudo(["bash", NET_SH, "probe"] + chips), capture=True, show=False)
    for line in r.stdout.splitlines():
        if "HỎNG" in line or "LƯU Ý" in line or "LỖI" in line:
            log(line)
    ok = r.returncode == 0
    log("  ĐẠT: máy IoT chỉ tới được cổng worker" if ok else "  KHÔNG ĐẠT")
    try:
        os.makedirs(P("run"), exist_ok=True)
        json.dump({"ok": ok, "time": f"{datetime.datetime.now():%Y-%m-%d %H:%M}", "chips": chips},
                  open(P("run", "probe.json"), "w"))
    except OSError:
        pass
    return ok


def submit(chip, sha, path):
    for f in ("sandbox_stop_requested",):
        try:
            os.remove(P("tmp", chip, f))
        except FileNotFoundError:
            pass
    d = P("data", sha)
    if os.path.exists(d):
        shutil.rmtree(d)        # thư mục làm việc cũ của lần chạy hỏng; server.py cần tạo mới
    url = f"http://192.168.{NET[chip]}.2:{PORT}{BASE_URL}/submit-task/{sha}"
    r = run(sudo(["ip", "netns", "exec", f"sbx-{chip}", "curl", "-s", "-m", "30", "-F", f"file=@{path}", url]),
            capture=True, show=False)
    return "TASK_RECEIVED" in (r.stdout or ""), (r.stdout or "").strip()


def collect(job, status, conf):
    chip, sha = job["chip"], job["sha"]
    d = P("data", sha)
    dst = P("runs", chip, sha)
    if os.path.exists(dst):
        dst += datetime.datetime.now().strftime("_%Y%m%d%H%M%S")
    os.makedirs(dst)
    present = {}
    for f in LOG_FILES:
        src = os.path.join(d, f)
        if os.path.isfile(src):
            shutil.copy2(src, dst)
            present[f] = os.path.getsize(src)
    missing = [f for f in LOG_FILES if not present.get(f)]
    if status == "done" and missing:
        status = "failed"
    info = {"sha256": sha, "chip": chip, "arch": ARCH[chip], "kind": job["kind"], "status": status,
            "started": job["started"], "finished": datetime.datetime.now().isoformat(timespec="seconds"),
            "seconds": round(time.time() - job["t0"]), "files": present, "missing": missing,
            "pcap_packets": pcap_packets(os.path.join(dst, "network.pcap")),
            "analysis_duration": int(conf["ANALYSIS_DURATION"]), "post_analysis_wait": int(conf["POST_ANALYSIS_WAIT"]),
            "worker": "CIC commit 0ce8796 (emu/sandbox/worker)", "note": job.get("note", ""),
            "concurrent_at_start": job.get("concurrent", []), "provenance": job.get("provenance", {})}
    if missing and os.path.isfile(os.path.join(d, "qemu.log")):
        info["qemu_log_tail"] = open(os.path.join(d, "qemu.log"), errors="replace").read()[-1500:]
    json.dump(info, open(os.path.join(dst, "run.json"), "w"), ensure_ascii=False, indent=1)
    shutil.rmtree(d, ignore_errors=True)       # có image đã chạy mẫu + bản sao mẫu: không giữ
    cur = current(chip)
    cur.update(status=status)
    json.dump(cur, open(P("run", chip + ".json"), "w"))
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
    for d, dirs, files in sorted(os.walk(root)):
        dirs[:] = sorted(x for x in dirs if x != "__pycache__")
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
        "worker_code_sha256": _hash_tree(os.path.join(SBX_DIR, "worker")),
        "image_zip_sha256": {ARCH[c]: sha256(os.path.join(IMG_DIR, ARCH[c], "image.zip")) for c in chips},
        "qemu": _out(["qemu-system-arm", "--version"]).splitlines()[:1],
        "tshark": _out(["tshark", "--version"]).splitlines()[:1],
        "python": platform.python_version(),
        "pip_freeze": freeze.splitlines(),
        "os": os_name, "kernel": platform.release(), "virt": _out(["systemd-detect-virt"]),
        "vcpu": os.cpu_count(), "mem_total_mb": mem,
        "conf": {k: conf[k] for k in ("ANALYSIS_DURATION", "POST_ANALYSIS_WAIT", "MAX_PARALLEL")},
    }


def dispatch(jobs, max_parallel, conf):
    """jobs: [{chip, sha, path, kind}] → chạy qua worker CIC, mỗi chip 1 mẫu một lúc, tổng tối đa max_parallel."""
    pending = {c: [j for j in jobs if j["chip"] == c] for c in CHIPS}
    prov = provenance(sorted({j["chip"] for j in jobs}, key=CHIPS.index), conf)
    if prov["repo_dirty_sandbox"]:
        log("LƯU Ý: emu/sandbox có sửa chưa commit, kết quả lần này khó tái lập: "
            + ", ".join(x[3:] for x in prov["repo_dirty_sandbox"][:5]))
    active, results = {}, []
    timeout = int(conf["ANALYSIS_DURATION"]) + int(conf["POST_ANALYSIS_WAIT"]) + 600
    os.makedirs(P("run"), exist_ok=True)

    def stop_all(reason):
        for c in active:
            open(P("tmp", c, "sandbox_stop_requested"), "w").close()
        log(f"Đã yêu cầu dừng ({reason}); chờ worker dọn (tối đa 120 s)...")
        end = time.time() + 120
        while time.time() < end and any(lock_held(c) for c in active):
            time.sleep(2)
        for c, j in list(active.items()):
            results.append(collect(j, "cancelled", conf))

    try:
        while any(pending.values()) or active:
            for c in CHIPS:
                if c in active or not pending[c] or len(active) >= max_parallel:
                    continue
                if lock_held(c):
                    continue
                j = pending[c].pop(0)
                j.update(started=datetime.datetime.now().isoformat(timespec="seconds"), t0=time.time(), seen_lock=False,
                         concurrent=sorted(active), provenance=prov)
                okk, resp = submit(c, j["sha"], j["path"])
                if not okk:
                    log(f"{c}: worker không nhận mẫu {j['sha'][:12]}: {resp or 'không trả lời'} (worker có chạy không? sandbox start)")
                    results.append(("failed", None, {"chip": c, "sha256": j["sha"], "error": resp}))
                    continue
                json.dump({"sha": j["sha"], "kind": j["kind"], "started": j["started"], "status": "running"},
                          open(P("run", c + ".json"), "w"))
                active[c] = j
                log(f"{c}: bắt đầu {j['sha'][:12]} ({j['kind']}), còn {len(pending[c])} mẫu chờ")
            time.sleep(2)
            for c, j in list(active.items()):
                held = lock_held(c)
                j["seen_lock"] |= held
                age = time.time() - j["t0"]
                if held and age < timeout:
                    continue
                if not j["seen_lock"] and age < 20:
                    continue           # worker chưa kịp lấy khoá
                if held:
                    open(P("tmp", c, "sandbox_stop_requested"), "w").close()
                    log(f"{c}: quá {timeout} s, yêu cầu dừng")
                    continue
                st, dst, info = collect(j, "done", conf)
                del active[c]
                results.append((st, dst, info))
                if j["kind"] == "sample" and st == "done":
                    os.makedirs(P("samples", "done", c), exist_ok=True)
                    shutil.move(j["path"], P("samples", "done", c, j["sha"]))
                log(f"{c}: {'XONG' if st == 'done' else 'LỖI'} {j['sha'][:12]} sau {info['seconds']} s"
                    + (f", thiếu {', '.join(info['missing'])}" if info["missing"] else "") + f" → {dst}")
    except KeyboardInterrupt:
        stop_all("Ctrl-C")
    return results


def gate_and_dispatch(jobs, args, conf):
    chips = sorted({j["chip"] for j in jobs}, key=CHIPS.index)
    if not ensure_net(chips):
        log("LỖI: mạng riêng chưa đúng, không chạy.")
        return None
    busy = [c for c in chips if lock_held(c) or qemu_up(procs_in_ns(c))]
    if busy:
        log(f"LỖI: {', '.join(busy)} đang chạy mẫu khác (lệnh run khác?). Chờ xong rồi chạy lại.")
        return None
    if not probe(chips):
        log("LỖI: luật cô lập KHÔNG đạt khi kiểm thật → không cho chạy mẫu. Sửa: sandbox check")
        return None
    if any(not worker_up(c) for c in chips):
        if cmd_start(argparse.Namespace(chips=chips)) != 0:
            return None
    mp = min(int(conf["MAX_PARALLEL"]), args.max_parallel or 99)
    log(f"Chạy {len(jobs)} mẫu trên {', '.join(chips)}, tối đa {mp} máy IoT cùng lúc"
        f" (MAX_PARALLEL={conf['MAX_PARALLEL']} trong sandbox.conf), ANALYSIS_DURATION={conf['ANALYSIS_DURATION']} s")
    return dispatch(jobs, mp, conf)


def cmd_run(args):
    conf = load_conf()
    if conf["SAMPLE_RUN_APPROVED"].lower() != "yes":
        log("Chưa cho phép chạy mẫu thật: SAMPLE_RUN_APPROVED khác \"yes\" trong " + CONF_PATH + ".\n"
            "Chỉ đổi sau khi lab/GVHD cho phép (handoff mục 7). Muốn thử môi trường: sandbox selftest")
        return 2
    cmd_queue(args)
    jobs = []
    for c in args.chips or CHIPS:
        q = P("samples", "queue", c)
        for h in sorted(os.listdir(q)) if os.path.isdir(q) else []:
            jobs.append({"chip": c, "sha": h, "path": os.path.join(q, h), "kind": "sample"})
    if not jobs:
        log("Hàng đợi trống. Bỏ mẫu vào " + inbox_dir(conf) + " (lab push từ laptop).")
        return 0
    res = gate_and_dispatch(jobs, args, conf)
    if res is None:
        return 1
    bad = [r for r in res if r[0] != "done"]
    log(f"Xong: {len(res) - len(bad)} đạt, {len(bad)} lỗi/huỷ. Kết quả: {P('runs')}")
    return 1 if bad else 0


def busybox_of(chip):
    """Chương trình lành tính cho selftest: /bin/busybox lấy từ chính image của chip (không phải mẫu của dataset)."""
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
    for c in args.chips or CHIPS:
        p = busybox_of(c)
        jobs.append({"chip": c, "sha": sha256(p), "path": p, "kind": "selftest",
                     "note": "busybox của image, chạy là ./exec nên chỉ in 'applet not found' rồi thoát"})
    log("Selftest: chạy busybox lấy từ image (lành tính) qua analysis.py của CIC, kiểm đủ "
        + ", ".join(LOG_FILES))
    res = gate_and_dispatch(jobs, args, conf)
    if res is None:
        return 1
    fails = 0
    for st, dst, info in res:
        c = info.get("chip")
        if st != "done":
            fails += 1
            log(f"  {c}: HỎNG ({info.get('missing') or info.get('error')})")
            continue
        sizes = ", ".join(f"{k} {fmt_size(v)}" for k, v in info["files"].items())
        pk = info.get("pcap_packets") or 0
        if pk == 0:
            fails += 1
        log(f"  {c}: {'ĐẠT' if pk else 'HỎNG (pcap không có gói)'}: {sizes}, pcap {pk} gói, {info['seconds']} s → {dst}")
    return 1 if fails else 0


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


def cmd_console(args):
    c = args.chip
    idle_said = False
    while True:
        cur = current(c)
        active = lock_held(c) or qemu_up(procs_in_ns(c))
        if active and cur.get("sha"):
            print(f"\n==== {c}: console máy IoT, mẫu {cur['sha'][:12]} (chỉ xem, worker CIC đang điều khiển; Ctrl-C thoát) ====\n",
                  flush=True)
            path = P("data", cur["sha"], "qemu.log")
            try:
                follow(path, lambda: not (lock_held(c) or qemu_up(procs_in_ns(c))))
            except KeyboardInterrupt:
                return 0
            print(f"\n==== {c}: máy IoT đã tắt ====", flush=True)
            idle_said = False
            if not args.follow:
                return 0
        elif args.follow:
            if not idle_said:
                print(f"{c}: rảnh, chờ lần chạy kế tiếp (Ctrl-C thoát)", flush=True)
                idle_said = True
            try:
                time.sleep(2)
            except KeyboardInterrupt:
                return 0
        else:
            print(f"{c}: không có mẫu nào đang chạy.")
            if not sys.stdin.isatty():
                return 0
            a = input("Bật 1 máy IoT để thao tác tay (image mới giải nén, cùng lệnh QEMU và mạng như lúc chạy mẫu)? [y/N] ")
            if a.strip().lower() not in ("y", "yes", "c", "có", "co"):
                return 0
            if not ensure_net([c]):
                return 1
            return subprocess.call(sudo(["bash", WORKER_SH, c, "--run", sys.executable, os.path.abspath(__file__),
                                         "_console-vm", c]))


def cmd_console_vm(args):
    """Chạy trong netns của chip (qua sandbox_worker.sh --run): bật QEMU bằng đúng lệnh ARCH_CONFIGS, giữ khoá worker."""
    import fcntl
    import shlex
    c = args.chip
    os.environ.setdefault("PORT", str(PORT))
    os.environ.setdefault("APP_BASE_URL", BASE_URL)
    sys.path.insert(0, os.path.join(SBX_DIR, "worker"))
    from service.analysis import ARCH_CONFIGS
    arch = ARCH_CONFIGS[ARCH[c]]
    lock = open("/tmp/sandbox_worker.lock", "w")
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        print("Chip đang chạy mẫu, không bật được.")
        return 1
    d = "/tmp/console"
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    with ZipFile(arch.image_zip_path) as z:
        z.extractall(d)
    cmd = arch.qemu_cmd_template.format(kernel=d + arch.image_kernel_path, rootfs=d + arch.image_rootfs_path)
    n = NET[c]
    json.dump({"sha": "", "kind": "console", "started": datetime.datetime.now().isoformat(timespec="seconds"),
               "status": "running"}, open(P("run", c + ".json"), "w"))
    print(f"Lệnh QEMU (của CIC): {cmd}")
    print(f"Mạng như analysis.py: ip addr add 192.168.{n}.3/24 brd + dev {arch.net_iface}; "
          f"route add default gw 192.168.{n}.1 dev {arch.net_iface}")
    print("Thoát QEMU: Ctrl-A rồi X. Image này bị xoá khi thoát.\n")
    try:
        return subprocess.call(shlex.split(cmd))
    finally:
        shutil.rmtree(d, ignore_errors=True)
        json.dump({"sha": "", "kind": "console", "status": "done"}, open(P("run", c + ".json"), "w"))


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
MENU = [("Bảng trạng thái (tự làm mới)", ["watch"]), ("Bật worker 4 chip", ["start"]), ("Dừng worker", ["stop"]),
        ("Xếp mẫu trong inbox vào hàng đợi", ["queue"]), ("Chạy hàng đợi", ["run"]),
        ("Selftest: 1 chương trình lành tính / chip", ["selftest"]), ("Console ARM", ["console", "arm"]),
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
    p = sub.add_parser("start")
    p.add_argument("chips", nargs="*", default=[])
    p = sub.add_parser("stop")
    p.add_argument("chips", nargs="*", default=[])
    p.add_argument("--force", action="store_true")
    p = sub.add_parser("queue")
    p.add_argument("--password", help="mật khẩu zip cho lần này (mặc định SAMPLE_ZIP_PASSWORD trong sandbox.conf)")
    p = sub.add_parser("path")
    p.add_argument("what", choices=["var", "inbox", "conf"])
    for n in ("run", "selftest"):
        p = sub.add_parser(n)
        p.add_argument("chips", nargs="*", default=[])
        p.add_argument("--max-parallel", type=int, default=0)
        if n == "run":
            p.add_argument("--password", help="mật khẩu zip cho lần này")
    p = sub.add_parser("console")
    p.add_argument("chip", choices=CHIPS)
    p.add_argument("--follow", action="store_true", help="chờ và xem lần chạy kế tiếp (ô tmux dùng)")
    p = sub.add_parser("_console-vm")
    p.add_argument("chip", choices=CHIPS)
    sub.add_parser("tmux")
    for n in ("check", "doctor"):          # doctor: tên cũ trong README
        p = sub.add_parser(n)
        p.add_argument("rest", nargs=argparse.REMAINDER)
    sub.add_parser("menu")
    a = ap.parse_args()
    for c in getattr(a, "chips", []) or []:
        if c not in CHIPS:
            ap.error(f"không có chip '{c}' (chọn trong: {', '.join(CHIPS)})")
    fn = {"status": cmd_status, "watch": cmd_watch, "start": cmd_start, "stop": cmd_stop, "queue": cmd_queue,
          "run": cmd_run, "path": cmd_path, "selftest": cmd_selftest, "console": cmd_console, "_console-vm": cmd_console_vm,
          "tmux": cmd_tmux, "check": cmd_check, "doctor": cmd_check, "menu": cmd_menu, None: cmd_menu}[a.cmd]
    return fn(a) or 0


if __name__ == "__main__":
    sys.exit(main())
