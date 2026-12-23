#!/usr/bin/env python3
"""Dashboard web của lab (laptop, 127.0.0.1): giao diện dashboard/index.html, dữ liệu lấy động mỗi 2 s.

  python emu/sandbox/dashboard/app.py [--port 8765] [--no-browser] [--local]
  --local: chạy ngay trong Ubuntu (lab.sh dashboard tại chỗ): lệnh chạy tại máy, không ssh; xem từ máy khác bằng
           ssh -L 8765:127.0.0.1:8765 <user>@<Ubuntu> (dashboard vẫn chỉ nghe 127.0.0.1)

Nguồn dữ liệu (chỉ đọc, giống lab_board.py):
  - Ubuntu qua 1 lệnh ssh / vòng: `sandbox status --json` (máy IoT, hàng đợi, kiểm cô lập), sandbox.conf, CPU / RAM / ổ,
    route mặc định (card NAT cắm hay rút), cổng 9900 (đường hầm realtime), tmux sbxrun, đuôi log sandbox.
  - Laptop: vmrun list (máy ảo bật?), outputs/results/realtime/live_status.json (bộ nhận realtime + mô hình E9).
Nút điều khiển: POST /api/run (soạn lệnh sandbox từ danh sách trắng, chạy trong tmux sbxrun như lab.ps1 SbRun) và
POST /api/stop (Ctrl+C vào tmux sbxrun). Mỗi POST phải có token sinh lúc khởi động (nhúng vào trang) + Origin đúng
http://127.0.0.1:<cổng>; máy chủ chỉ nghe 127.0.0.1 và từ chối Host lạ (chống DNS rebinding / trang web lạ gọi lén).
Không chạy khi Ubuntu còn route ra Internet hoặc kiểm cô lập chưa ĐẠT, hoặc đang có lượt khác. Mọi chuỗi từ sandbox
(có thể do mã độc tạo) được trình duyệt hiện bằng chữ thuần.
"""
import argparse
import base64
import glob
import json
import os
import re
import secrets
import shutil
import subprocess
import threading
import time
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
HOST_DIR = os.path.dirname(HERE)
LIVE_STATUS = os.path.join(HOST_DIR, "..", "..", "outputs", "results", "realtime", "live_status.json")
NO_WIN = 0x08000000 if os.name == "nt" else 0
# Hỏi Ubuntu mỗi UBUNTU_S (đo 26/10: 1 lần hỏi tốn ~0,35 s CPU Ubuntu, hỏi 2 s/lần ≈ 17 % 1 vCPU, giành CPU của máy IoT);
# phần realtime / cảnh báo đọc file trên laptop (không tốn gì của Ubuntu) mỗi POLL_S
POLL_S = 1.5
UBUNTU_S = 5.0

# 1 lệnh trong Ubuntu, mỗi phần in 1 dòng KHOÁ=giá trị (J= là JSON của sandbox status)
REMOTE = r""". /etc/iot-sandbox.conf 2>/dev/null
echo J=$(sandbox status --json 2>/dev/null)
for c in arm mips mipsel x86; do echo Q_$c=$(ls $SBX_VAR/samples/queue/$c 2>/dev/null | wc -l); done
sed -n 's/^\(RT_INTERVAL\|SLOTS_[A-Z0-9_]*\|MAX_PARALLEL\|ANALYSIS_DURATION\|RUN_GAP[A-Z0-9_]*\)="\{0,1\}\([^"]*\)"\{0,1\}.*/C_\1=\2/p' $SBX_VAR/sandbox.conf
f=$(ls -t $SBX_VAR/logs/setup_check_*.log 2>/dev/null | head -1)
[ -n "$f" ] && { echo CHKT=$(date -r "$f" '+%d/%m %H:%M'); awk '/==== Hệ điều hành/{n="";b=""} /\[HỎNG\]/{sub(/^.*\[HỎNG\] */,"");b=b "CHKX=" $0 "\n"} /mục còn hỏng/{match($0,/[0-9]+ mục/);n=substr($0,RSTART,RLENGTH-4)} /Đạt hết/{n=0} END{if(n!="")print "CHKN=" n; printf "%s",b}' "$f"; }
echo CPU=$(vmstat 1 2 | tail -1 | awk '{print $13+$14}')
echo NCPU=$(nproc)
echo MEM=$(free -m | awk '/^Mem:/{print $2" "$3}')
echo DISK=$(df -Pm ~ | awk 'NR==2{print $2" "$3}')
echo ROUTE=$(ip route show default 2>/dev/null | head -1)
echo TUN=$(ss -ltn 2>/dev/null | grep -c '127.0.0.1:9900')
tmux has-session -t sbxrun 2>/dev/null && echo RUN=1
tmux has-session -t sbxfix 2>/dev/null && echo FIX=1
tail -n 40 $SBX_VAR/logs/sandbox_$(date +%Y%m%d).log 2>/dev/null | sed 's/^/L=/'
# console máy IoT đang chạy (spec 003 US3, chỉ đọc): đuôi data/<sha>/qemu.log ghi trong 5 phút gần nhất, base64 1 dòng
now=$(date +%s); for f in $SBX_VAR/data/*/qemu.log; do [ -f "$f" ] && [ $((now - $(stat -c %Y "$f"))) -lt 300 ]   && echo "K=$(basename "$(dirname "$f")") $(tail -c 6000 "$f" | base64 -w0)"; done"""

# Phần I: tiến độ + chất lượng lượt chạy (part1_feed.py), gửi kèm lệnh ssh (thư mục dashboard/ không đồng bộ sang Ubuntu)
REMOTE += "\necho P=$(python3 - <<'PYEOF'\n" + open(os.path.join(HERE, "part1_feed.py"), encoding="utf-8").read() + "\nPYEOF\n)"

STATE = {"at": 0, "vm": None, "ssh": False}
TOKEN = secrets.token_urlsafe(24)
LOCAL = False                     # --local: đang chạy trong chính Ubuntu sandbox
CHIPS = ("arm", "mips", "mipsel", "x86")
LOCK = threading.Lock()


def read_conf():
    c = {}
    try:
        with open(os.path.join(HOST_DIR, "lab.conf"), encoding="utf-8-sig") as f:
            for line in f:
                m = re.match(r"\s*([A-Za-z0-9_]+)=([^#]*)", line)
                if m:
                    c[m.group(1)] = m.group(2).strip().strip('"')
    except OSError:
        pass
    return c


def vmrun_path():
    p = shutil.which("vmrun")
    for d in (os.environ.get("ProgramFiles(x86)", ""), os.environ.get("ProgramFiles", "")):
        q = os.path.join(d, "VMware", "VMware Workstation", "vmrun.exe")
        if not p and d and os.path.isfile(q):
            p = q
    return p


def live_status():
    """Bộ nhận realtime trên laptop: các lượt gần nhất + cảnh báo; 'fresh' nếu file mới ghi < 10 s"""
    try:
        st = os.stat(LIVE_STATUS)
        d = json.load(open(LIVE_STATUS, encoding="utf-8"))
    except (OSError, ValueError):
        return {"fresh": False, "runs": []}
    runs = []
    for r in d.get("runs", [])[-40:]:
        runs.append({k: r.get(k) for k in ("run_id", "chip", "sha", "kind", "truth", "web", "t", "ended", "alarms", "n", "gaps", "last", "events")})
    return {"fresh": time.time() - st.st_mtime < 10, "runs": runs, "skew_ms": d.get("clock_skew_ms_est"),
            "summary": d.get("summary")}


def ssh_cmd(cmd, timeout=20):
    if LOCAL:
        return subprocess.run(["bash", "-c", cmd], capture_output=True, timeout=timeout)
    c = read_conf()
    key = c.get("SSH_KEY") or os.path.join(os.path.expanduser("~"), ".ssh", "id_ed25519")
    # -n + stdin DEVNULL: ssh.exe của Windows kế thừa stdin (console ẩn của dashboard) thì có lúc không thoát dù lệnh
    # bên Ubuntu đã xong (23/12: bấm Chạy, `ss` treo 20 s → lỗi, không mở đường hầm 9900). Hết giờ thì trả mã 124
    # thay vì ném lỗi làm hỏng cả yêu cầu
    a = ["ssh", "-n", "-o", "BatchMode=yes", "-o", "ConnectTimeout=3", "-o", "ServerAliveInterval=5",
         "-o", "ServerAliveCountMax=2", "-o", "StrictHostKeyChecking=accept-new",
         "-i", key, f"{c.get('VM_USER', '')}@{c.get('VM_IP', '')}", cmd]
    try:
        return subprocess.run(a, stdin=subprocess.DEVNULL, capture_output=True, timeout=timeout, creationflags=NO_WIN)
    except subprocess.TimeoutExpired as e:
        return subprocess.CompletedProcess(a, 124, e.stdout or b"", (e.stderr or b"") + f"ssh hết giờ sau {timeout} s".encode())


def hash_sets():
    """Bộ hash cố định (experiments/<thư mục>/hashes*.txt, phải git add để lab đồng bộ sang Ubuntu): tên → số hash / chip.
    Danh sách trắng cho --only: dashboard chỉ nhận đúng các tên này."""
    out = {}
    for p in sorted(glob.glob(os.path.join(HOST_DIR, "experiments", "*", "hashes*.txt"))):
        n = {}
        for line in open(p, encoding="utf-8"):
            w = line.split("#")[0].split()
            if w and re.fullmatch(r"[0-9a-fA-F]{64}", w[-1]):
                c = w[0] if len(w) > 1 and w[0] in CHIPS else "?"
                n[c] = n.get(c, 0) + 1
        out[os.path.basename(os.path.dirname(p)) + "/" + os.path.basename(p)] = n
    return out


NETS = {"silent": " --silent", "inetsim": " --inetsim", "isolated": ""}   # im lặng (chuẩn): DNS + HTTP + responder (net/responder.conf), gói khác DROP


def run_command(body):
    """Soạn lệnh từ danh sách trắng (không ghép chuỗi người dùng gõ). Trả (lệnh, lỗi)."""
    kind = body.get("kind")
    chips = [c for c in CHIPS if c in (body.get("chips") or [])]
    hs = body.get("set") or ""
    try:
        n = int(body.get("limit", 0))
    except (TypeError, ValueError):
        n = 0
    # chỉ mẫu thật (Phần I) hoặc chạy thử; mẫu thật: N mẫu đầu hàng đợi hoặc 1 bộ hash cố định
    if kind not in ("real", "selftest") or not chips or body.get("net", "silent") not in NETS \
            or (hs and hs not in hash_sets()) or (not hs and not 1 <= n <= 5000):
        return None, "tham số không hợp lệ"
    with LOCK:
        mp = int((STATE.get("conf") or {}).get("MAX_PARALLEL") or 1)
    ch = " ".join(chips)                                   # tên chip đứng TRƯỚC cờ (--realtime nhận 1 giá trị tuỳ chọn)
    # Phần I (mặc định): thu dữ liệu như dataset, KHÔNG realtime (bộ đọc ăn CPU, làm máy IoT chậm); Phần II: realtime.
    flags = NETS[body.get("net", "silent")] + (" --realtime" if str(body.get("part")) == "2" else "")
    if kind == "selftest":
        return f"sandbox selftest {ch}{flags}", None
    pick = f'--only "$SBX_REPO/emu/sandbox/experiments/{hs}"' if hs else f"--limit {n}"
    return f". /etc/iot-sandbox.conf; sandbox run {ch} --max-parallel {mp} {pick}{flags}", None


def act_run(body):
    with LOCK:
        s = dict(STATE)
    if not s.get("ssh"):
        return 409, "chưa SSH được Ubuntu"
    if s.get("internet_route") is not False:
        return 409, "Ubuntu đang có route ra Internet (card NAT cắm): không chạy"
    if not any("cô lập: ĐẠT" in x for x in s.get("footer") or []):
        return 409, "kiểm thật cô lập chưa ĐẠT"
    if s.get("running"):
        return 409, "đang có lượt khác trong tmux sbxrun"
    cmd, err = run_command(body)
    if err:
        return 400, err
    if "--realtime" in cmd:
        err = ensure_receiver()
        if err:
            return 409, err
    tm =(f"rm -f ~/.sbx_run.rc; tmux new-session -d -s sbxrun '{cmd}; rc=$?; echo $rc > ~/.sbx_run.rc; echo; "
          f"echo [lượt chạy xong, mã $rc]; sleep 5' \\; set status off \\; set mouse on")
    r = ssh_cmd(tm)
    return (200, cmd) if r.returncode == 0 else (500, r.stderr.decode("utf-8", "replace")[-300:])


def act_check(fix):
    """Nút Kiểm lại / Sửa: `sandbox check` (chỉ kiểm) hoặc `sandbox check -y` (tự sửa mục hỏng) trong tmux sbxfix của
    Ubuntu; kết quả đọc lại từ logs/setup_check_*.log (ô "sandbox check"). Sửa có thể dựng lại mạng / worker nên không
    cho sửa khi đang có lượt chạy. Việc phía laptop (máy ảo, SSH, card NAT) vẫn phải .\\lab.ps1 doctor."""
    with LOCK:
        s = dict(STATE)
    if not s.get("ssh"):
        return 409, "chưa SSH được Ubuntu (sửa phía laptop: .\\lab.ps1 doctor)"
    if s.get("fixing"):
        return 409, "đang kiểm / sửa (tmux sbxfix)"
    if fix and s.get("running"):
        return 409, "đang có lượt chạy trong tmux sbxrun: chờ xong rồi mới sửa"
    cmd = "sandbox check -y" if fix else "sandbox check"
    r = ssh_cmd(f"tmux new-session -d -s sbxfix '{cmd} </dev/null; sleep 3'")
    return (200, cmd + ": đang chạy, ô sandbox check tự cập nhật khi xong") if r.returncode == 0 \
        else (500, r.stderr.decode("utf-8", "replace")[-300:])


REPO = os.path.normpath(os.path.join(HOST_DIR, "..", ".."))
RX = {}                           # Phần II trên laptop: "tun" (vòng lặp đường hầm), "live" (Popen live.py)


def port_open(port):
    import socket
    with socket.socket() as k:
        k.settimeout(0.5)
        return k.connect_ex(("127.0.0.1", port)) == 0


def ubuntu_tun():
    for _ in range(2):                # chỉ đọc: hết giờ thì hỏi lại 1 lần
        r = ssh_cmd("ss -ltn 2>/dev/null | grep -c '127.0.0.1:9900'", timeout=10)
        if r.returncode != 124:
            return b"1" in r.stdout
    return False


def tunnel_loop():
    """ssh -R 9900 (Ubuntu → laptop) như lab.ps1 TunnelUp: rớt thì 2 s sau mở lại; dừng khi dashboard tắt"""
    c = read_conf()
    key = c.get("SSH_KEY") or os.path.join(os.path.expanduser("~"), ".ssh", "id_ed25519")
    while not RX.get("stop"):
        RX["tun_p"] = subprocess.Popen(
            ["ssh", "-o", "BatchMode=yes", "-o", "ExitOnForwardFailure=yes", "-o", "ServerAliveInterval=15",
             "-o", "ServerAliveCountMax=40", "-o", "StrictHostKeyChecking=accept-new", "-i", key, "-N",
             "-R", "9900:127.0.0.1:9900", f"{c.get('VM_USER', '')}@{c.get('VM_IP', '')}"],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=NO_WIN)
        RX["tun_p"].wait()
        time.sleep(2)


def ensure_receiver():
    """Phần II: bộ nhận trên laptop phải chạy TRƯỚC khi gửi mẫu (lượt bắt đầu trước khi mở thì live.py bỏ).
    Tự làm như lab.ps1 Theo dõi → 4 (mô hình 1): RT_EDGE, live.py luật không sar (D19) trong cửa sổ riêng để xem báo động,
    đường hầm ssh -R 9900. Đã có (mở từ menu) thì dùng lại. Trả lỗi hoặc None."""
    if LOCAL:
        return None                   # dashboard chạy trong Ubuntu: bộ nhận vẫn mở từ laptop bằng lab
    if b"=127.0.0.1:9900" not in ssh_cmd(". /etc/iot-sandbox.conf; sandbox conf get RT_EDGE").stdout:
        ssh_cmd(". /etc/iot-sandbox.conf; sandbox conf set RT_EDGE=127.0.0.1:9900")
    if not port_open(9900):
        RX["live"] = subprocess.Popen(
            [shutil.which("python") or "python", os.path.join(REPO, "src", "realtime", "live.py"), "--listen", "127.0.0.1:9900",
             "--task", "mirai", "--model-dir", os.path.join(REPO, "outputs", "models", "shortcut", "bo100_nosar")],
            cwd=REPO, env=dict(os.environ, PYTHONIOENCODING="utf-8"),
            creationflags=0x10 if os.name == "nt" else 0)          # CREATE_NEW_CONSOLE: cửa sổ báo động cho demo
    if not ubuntu_tun() and not (RX.get("tun") and RX["tun"].is_alive()):
        RX["stop"] = False
        RX["tun"] = threading.Thread(target=tunnel_loop, daemon=True)
        RX["tun"].start()
    for _ in range(40):               # nạp mô hình vài giây, đường hầm ~1–3 s
        if port_open(9900) and ubuntu_tun():
            return None
        if RX.get("live") and RX["live"].poll() is not None:
            return "live.py thoát ngay (thiếu lightgbm / mô hình?): chạy thử .\\lab.ps1 → 5 → 4 để xem lỗi"
        time.sleep(1)
    return "chưa mở được đường hầm 9900 hoặc bộ nhận trong 40 s"


def stop_receiver():
    RX["stop"] = True                 # vòng lặp đường hầm không mở lại sau khi tắt
    for p in (RX.get("tun_p"), RX.get("live")):
        if p and p.poll() is None:
            p.terminate()


RAW_FILES = ("qemu.log", "strace.log", "network.pcap", "run.json")     # đủ cho trang hồ sơ (behavior_report.py)
SHOWCASE = os.path.join(REPO, "outputs", "results", "showcase")


def act_report(body):
    """Nút "Hồ sơ hành vi" (spec 003): lượt đã XONG gần nhất của mẫu (sha đầu, từ khu Hành vi) trên Ubuntu → kéo 4 file thô
    về outputs/results/showcase/runs/<chip>/<thư mục lượt>/ (1 lệnh ssh, tar ra stdout) → sinh trang → mở trên laptop.
    Chỉ đọc phía Ubuntu. Không gửi sha thì lấy lượt xong mới nhất."""
    import io
    import tarfile
    sha = str(body.get("sha") or "")
    if not re.fullmatch(r"[0-9a-f]{0,64}", sha):
        return 400, "sha không hợp lệ"
    r = ssh_cmd(f". /etc/iot-sandbox.conf; d=$(ls -td $SBX_VAR/runs/*/{sha}*_*/ 2>/dev/null | head -1); "
                f'[ -n "$d" ] || exit 3; echo "$d" >&2; cd "$d" && tar -cf - --ignore-failed-read {" ".join(RAW_FILES)} 2>/dev/null',
                timeout=120)
    if r.returncode == 3:
        return 404, "chưa có lượt nào xong của mẫu này trên Ubuntu (lượt đang chạy thì chờ xong)"
    m = re.search(r"/runs/(arm|mips|mipsel|x86)/([0-9a-f]{64}_\d{14})/", r.stderr.decode("utf-8", "replace"))
    if not m or not r.stdout:
        return 500, "không kéo được log thô: " + r.stderr.decode("utf-8", "replace")[-200:]
    dst = os.path.join(SHOWCASE, "runs", m.group(1), m.group(2))
    os.makedirs(dst, exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(r.stdout)) as t:
        for x in t.getmembers():
            if x.isfile() and x.name in RAW_FILES:           # chỉ đúng 4 tên đã xin, không đường dẫn lạ
                with open(os.path.join(dst, x.name), "wb") as f:
                    f.write(t.extractfile(x).read())
    out = os.path.join(SHOWCASE, f"{m.group(1)}_{m.group(2)[:8]}_{m.group(2)[-14:]}.html")
    p = subprocess.run([shutil.which("python") or "python", os.path.join(HOST_DIR, "showcase", "behavior_report.py"), dst,
                        "-o", out], capture_output=True, timeout=180, creationflags=NO_WIN,
                       env=dict(os.environ, PYTHONIOENCODING="utf-8"))
    if p.returncode != 0:
        return 500, "sinh trang lỗi: " + p.stderr.decode("utf-8", "replace")[-300:]
    if not LOCAL:
        webbrowser.open("file:///" + out.replace(os.sep, "/"))
    return 200, f"đã mở {os.path.relpath(out, REPO)}"


def act_stop():
    r = ssh_cmd("tmux has-session -t sbxrun 2>/dev/null && tmux send-keys -t sbxrun C-c && echo SENT")
    return (200, "đã gửi Ctrl+C: worker dọn mẫu dở (tối đa 120 s)") if b"SENT" in r.stdout else (409, "không có lượt nào đang chạy")


SSH_MISS_MAX = 3


def fetch_once(vmrun, ubuntu=True):
    """ubuntu=False: chỉ làm mới phần realtime (file trên laptop), giữ nguyên số liệu Ubuntu lần trước"""
    if not ubuntu:
        lv = live_status()
        with LOCK:
            STATE["live"] = lv
            STATE["at"] = time.time()
        return
    c = read_conf()
    target = f"{c.get('VM_USER', '')}@{c.get('VM_IP', '')}"
    key = c.get("SSH_KEY") or os.path.join(os.path.expanduser("~"), ".ssh", "id_ed25519")
    vm = None
    if LOCAL:
        r = ssh_cmd(REMOTE)
        s = {"at": time.time(), "vm": True, "ssh": True, "target": "(chạy tại chỗ)", "lab_max_parallel": None, "sets": hash_sets()}
        parse(r.stdout.decode("utf-8", "replace").splitlines(), s)
        s["live"] = live_status()
        with LOCK:
            STATE.clear()
            STATE.update(s)
        return
    if vmrun and c.get("VMX_PATH"):
        try:
            out = subprocess.run([vmrun, "list"], capture_output=True, text=True, timeout=5, creationflags=NO_WIN).stdout
            vm = c["VMX_PATH"].lower() in out.lower()
        except (OSError, subprocess.SubprocessError):
            pass
    s = {"at": time.time(), "vm": vm, "ssh": False, "target": target, "lab_max_parallel": c.get("MAX_PARALLEL"), "sets": hash_sets()}
    if vm is not False:
        try:
            r = subprocess.run(["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=3", "-o", "StrictHostKeyChecking=accept-new",
                                "-i", key, target, REMOTE], capture_output=True, timeout=20, creationflags=NO_WIN)
            s["ssh"] = r.returncode != 255
            parse(r.stdout.decode("utf-8", "replace").splitlines(), s)
        except (OSError, subprocess.SubprocessError):
            pass
    s["live"] = live_status()
    with LOCK:
        # Ubuntu bận (vừa bật, unattended-upgrades) làm 1 lần hỏi quá hạn: chưa coi là mất SSH, giữ số liệu lần trước
        # tới khi trượt SSH_MISS_MAX lần liền (không thì giao diện báo "Chưa SSH được" và chặn nút Chạy vô cớ)
        miss = 0 if s["ssh"] else STATE.get("ssh_miss", 0) + 1
        if not s["ssh"] and vm is not False and STATE.get("ssh") and miss < SSH_MISS_MAX:
            STATE.update(at=s["at"], live=s["live"], ssh_miss=miss)
            return
        STATE.clear()
        STATE.update(s, ssh_miss=miss)


ANSI = re.compile(r"\x1b(\[[0-9;?]*[ -/]*[@-~]|[@-Z\\-_])|[\x00-\x08\x0b-\x1f\x7f]")


def console_text(b64):
    """base64 đuôi qemu.log → chữ thuần (bỏ mã điều khiển terminal; chữ do mã độc in ra vẫn là dữ liệu, trang gán textContent)."""
    try:
        raw = base64.b64decode(b64)
    except ValueError:
        return ""
    return ANSI.sub("", raw.decode("utf-8", "replace").replace("\r\n", "\n"))


def parse(lines, s):
    s["log"], s["queue"], s["conf"], s["console"] = [], {}, {}, {}
    s["check"] = {"n": None, "at": None, "bad": []}       # sandbox check gần nhất (logs/setup_check_*.log)
    for x in lines:
        k, _, v = x.partition("=")
        if k == "J":
            try:
                j = json.loads(v)
                s["machines"], s["footer"] = j.get("states", []), j.get("footer", [])
            except ValueError:
                pass
        elif k.startswith("Q_"):
            s["queue"][k[2:]] = int(v or 0)
        elif k.startswith("C_"):
            s["conf"][k[2:]] = v
        elif k == "CPU":
            s["cpu_pct"] = int(v or 0)
        elif k == "NCPU":
            s["ncpu"] = int(v or 0)
        elif k == "MEM" and v:
            s["mem_total"], s["mem_used"] = map(int, v.split())
        elif k == "DISK" and v:
            s["disk_total"], s["disk_used"] = map(int, v.split())
        elif k == "ROUTE":
            s["internet_route"] = bool(v.strip())     # có route mặc định = card NAT đang cắm
        elif k == "TUN":
            s["tunnel"] = (v or "0") != "0"
        elif k == "RUN":
            s["running"] = True
        elif k == "FIX":
            s["fixing"] = True
        elif k == "CHKT":
            s["check"]["at"] = v
        elif k == "CHKN":
            s["check"]["n"] = int(v.split()[0] or 0)
        elif k == "CHKX":
            s["check"]["bad"].append(v)
        elif k == "L":
            s["log"].append(v)
        elif k == "K" and " " in v:
            sha, _, b = v.partition(" ")
            s["console"][sha[:12]] = console_text(b)
        elif k == "P":
            try:
                s["part1"] = json.loads(v)
            except ValueError:
                pass


def fetch_loop():
    vmrun = vmrun_path()
    last = 0.0
    while True:
        try:
            now = time.time()
            fetch_once(vmrun, ubuntu=now - last >= UBUNTU_S)
            if now - last >= UBUNTU_S:
                last = now
        except Exception as e:          # vòng lấy dữ liệu không được chết
            with LOCK:
                STATE["error"] = f"{type(e).__name__}: {e}"[:200]
        time.sleep(POLL_S)


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _host_ok(self):
        port = self.server.server_address[1]
        return self.headers.get("Host", "") in (f"127.0.0.1:{port}", f"localhost:{port}")

    def do_GET(self):
        if not self._host_ok():
            self.send_error(403, "Forbidden host"); return
        if self.path in ("/", "/index.html"):
            body = open(os.path.join(HERE, "index.html"), "rb").read().replace(b"__LAB_TOKEN__", TOKEN.encode())
            self._send(200, "text/html; charset=utf-8", body)
        elif self.path == "/api/state":
            with LOCK:
                body = json.dumps(STATE, ensure_ascii=False).encode()
            self._send(200, "application/json; charset=utf-8", body)
        elif self.path == "/api/events":            # SSE: đẩy trạng thái mỗi POLL_S
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            try:
                last = 0
                while True:
                    with LOCK:
                        at, body = STATE.get("at", 0), json.dumps(STATE, ensure_ascii=False)
                    if at != last:
                        self.wfile.write(f"data: {body}\n\n".encode()); self.wfile.flush(); last = at
                    time.sleep(0.5)
            except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
                return
        else:
            self.send_error(404)

    def do_POST(self):
        port = self.server.server_address[1]
        if not self._host_ok() or self.headers.get("Origin") != f"http://127.0.0.1:{port}"                 or not secrets.compare_digest(self.headers.get("X-Lab-Token", ""), TOKEN):
            self.send_error(403, "Forbidden"); return
        try:
            body = json.loads(self.rfile.read(min(int(self.headers.get("Content-Length") or 0), 4096)) or b"{}")
        except ValueError:
            body = {}
        if self.path == "/api/run":
            code, msg = act_run(body)
        elif self.path == "/api/stop":
            code, msg = act_stop()
        elif self.path == "/api/report":
            code, msg = act_report(body)
        elif self.path in ("/api/check", "/api/fix"):
            code, msg = act_check(self.path == "/api/fix")
        else:
            self.send_error(404); return
        self._send(code, "application/json; charset=utf-8", json.dumps({"ok": code == 200, "msg": msg}, ensure_ascii=False).encode())

    def _send(self, code, ctype, body):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Frame-Options", "DENY")
        self.end_headers()
        self.wfile.write(body)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--no-browser", action="store_true")
    ap.add_argument("--local", action="store_true", help="chạy trong Ubuntu sandbox: lệnh tại chỗ, không ssh")
    a = ap.parse_args()
    global LOCAL
    LOCAL = a.local
    # Windows: SO_REUSEADDR (mặc định của http.server) cho bind chồng lên cổng chương trình khác đang nghe, trình duyệt
    # vẫn vào chương trình cũ (gặp 8/11: bot cá nhân giữ 8765, 8766) → tắt, cổng bận thì thử cổng kế tiếp
    ThreadingHTTPServer.allow_reuse_address = os.name != "nt"
    for port in range(a.port, a.port + 20):
        try:
            srv = ThreadingHTTPServer(("127.0.0.1", port), H)
            break
        except OSError:
            print(f"Cổng {port} đang bị chương trình khác dùng, thử {port + 1}", flush=True)
    else:
        raise SystemExit(f"Không có cổng trống trong {a.port}–{a.port + 19}")
    threading.Thread(target=fetch_loop, daemon=True).start()
    srv.daemon_threads = True
    url = f"http://127.0.0.1:{port}/"
    print(f"Dashboard: {url}  (Ctrl+C để tắt)", flush=True)
    if not a.no_browser:
        threading.Timer(1.0, lambda: webbrowser.open(url)).start()
    try:
        srv.serve_forever()
    finally:
        stop_receiver()


if __name__ == "__main__":
    main()
