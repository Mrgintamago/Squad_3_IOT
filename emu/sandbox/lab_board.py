#!/usr/bin/env python3
"""Bảng theo dõi bên phải của lab (Windows Terminal chia đôi, lab.ps1 tự mở): mỗi bước 1 màn riêng.

Pane trái (lab.ps1) ghi bước đang làm vào <TEMP>/lab_board.txt: dòng 1 = màn (VIEWS), dòng 2 (tuỳ) = mô tả, vd bài đang
chạy. Bảng lấy dữ liệu của màn qua SSH (chỉ đọc, 1 lệnh ssh / 1,5 s, ở luồng riêng nên hoạt ảnh không khựng) và vẽ bằng
rich (màn hình phụ, không cuộn, không nháy). Ubuntu chưa SSH được (đang bật / cài / đổi IP) thì hiện hoạt ảnh chờ rồi tự
nối. Cấu hình: lab.conf cạnh file này (đọc lại mỗi lượt: IP đổi là theo). Thoát: Ctrl-C hoặc đóng pane.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

from rich.console import Group
from rich.live import Live
from rich.panel import Panel
from rich.progress_bar import ProgressBar
from rich.spinner import Spinner
from rich.table import Table
from rich.text import Text

HERE = os.path.dirname(os.path.abspath(__file__))
MODE_FILE = os.path.join(tempfile.gettempdir(), "lab_board.txt")
VIEWS = {"home": "SẢNH", "prepare": "CHUẨN BỊ", "plan": "CHỌN BÀI", "push": "GỬI MẪU", "start": "BẬT WORKER",
         "run": "CHẠY", "pull": "KẾT QUẢ"}
CHIPS = ("arm", "mips", "mipsel", "x86")
NO_WIN = 0x08000000 if os.name == "nt" else 0   # CREATE_NO_WINDOW: ssh / vmrun không bật cửa sổ đen
INST = "test -f /etc/iot-sandbox.conf && echo INST=1; "
QUEUE = ". /etc/iot-sandbox.conf; for c in arm mips mipsel x86; do echo Q_$c=$(ls $SBX_VAR/samples/queue/$c 2>/dev/null | wc -l); done; "
RUNS = "echo RUNS=$(ls -d $SBX_VAR/runs/*/* 2>/dev/null | wc -l); "
STATUS = "sandbox status --json 2>/dev/null | sed 's/^/J=/'"
# lệnh chạy trong Ubuntu cho từng màn; in KHOÁ=giá trị (J= là JSON của sandbox status) để Python tách
REMOTE = {
    "home": INST + QUEUE + RUNS + STATUS,
    "prepare": INST + r"""pgrep -f '^bash .*sandbox_env[.]sh' >/dev/null && echo BUSY=1
f=$(ls -t /tmp/sbx_install.log ~/sandbox_var/logs/setup_*.log 2>/dev/null | head -1); echo LOG=$f
[ -n "$f" ] && tac $f | sed '/==== CPU/q' | tac | sed 's/\x1b\[[0-9;]*m//g' | grep -E 'ĐẠT|HỎNG|LƯU Ý|====' | sed 's/^/L=/'""",
    "plan": QUEUE + "sandbox conf get SAMPLE_RUN_APPROVED ANALYSIS_DURATION 2>/dev/null",
    "push": QUEUE + r"""v=$SBX_VAR/samples; echo INBOX=$(ls $v/inbox 2>/dev/null | wc -l); echo REJ=$(ls $v/rejected 2>/dev/null | wc -l)
pgrep -x rclone >/dev/null && echo DRIVE=1; ls -t $v/inbox 2>/dev/null | head -8 | sed 's/^/F=/'""",
    "start": STATUS,
    "run": STATUS,
    "pull": r""". /etc/iot-sandbox.conf; """ + RUNS + r"""echo FEAT=$(du -sh $SBX_VAR/features 2>/dev/null | cut -f1)
ls -td $SBX_VAR/runs/*/* 2>/dev/null | head -6 | sed 's,^.*/runs/,R=,'""",
}


def read_conf():
    c = {}
    try:
        with open(os.path.join(HERE, "lab.conf"), encoding="utf-8-sig") as f:
            for line in f:
                m = re.match(r"\s*([A-Za-z0-9_]+)=([^#]*)", line)
                if m:
                    c[m.group(1)] = m.group(2).strip().strip('"')
    except OSError:
        pass
    return c


def read_mode():
    """(màn, mô tả). Tên cũ machines = run."""
    try:
        with open(MODE_FILE, encoding="utf-8-sig", errors="ignore") as f:
            ls = f.read().splitlines()
    except OSError:
        ls = []
    m = (ls[0].strip() if ls else "home").replace("machines", "run")
    return (m if m in VIEWS else "home"), (ls[1].strip() if len(ls) > 1 else "")


def vmrun_path():
    p = shutil.which("vmrun")
    for d in (os.environ.get("ProgramFiles(x86)", ""), os.environ.get("ProgramFiles", "")):
        q = os.path.join(d, "VMware", "VMware Workstation", "vmrun.exe")
        if not p and d and os.path.isfile(q):
            p = q
    return p


# ---------------------------------------------------------------- lấy dữ liệu (luồng riêng)
STATE = {"vm": None, "ssh": False, "mode": "home", "lines": [], "at": 0.0, "target": "?", "conf": {}}


def fetch_once(vmrun):
    c = read_conf()
    mode = read_mode()[0]
    target = f"{c.get('VM_USER', '')}@{c.get('VM_IP', '')}"
    key = c.get("SSH_KEY") or os.path.join(os.path.expanduser("~"), ".ssh", "id_ed25519")
    vm = None                              # None: không biết (không có vmrun / chưa có VMX_PATH)
    if vmrun and c.get("VMX_PATH"):
        try:
            out = subprocess.run([vmrun, "list"], capture_output=True, text=True, timeout=5, creationflags=NO_WIN).stdout
            vm = c["VMX_PATH"].lower() in out.lower()
        except (OSError, subprocess.SubprocessError):
            pass
    ssh, lines = False, []
    if vm is not False:
        try:
            r = subprocess.run(["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=3", "-o", "StrictHostKeyChecking=accept-new",
                                "-i", key, target, REMOTE[mode]], capture_output=True, timeout=15, creationflags=NO_WIN)
            ssh = r.returncode != 255          # 255 = ssh không kết nối được; mã khác là lệnh trong Ubuntu
            lines = r.stdout.decode("utf-8", "replace").splitlines()
        except (OSError, subprocess.SubprocessError):
            pass
    STATE.update(vm=vm, ssh=ssh, mode=mode, lines=lines, at=time.time(), target=target, conf=c)


def fetch_loop():
    vmrun = vmrun_path()
    while True:
        fetch_once(vmrun)
        time.sleep(1.5)


def kv(lines):
    return dict(m.groups() for m in (re.match(r"([A-Za-z_]+)=(.*)$", x) for x in lines) if m)


def status_json(lines):
    """JSON của `sandbox status --json` (dòng J=...), None nếu Ubuntu chạy code cũ chưa có --json"""
    for x in lines:
        if x.startswith("J="):
            try:
                return json.loads(x[2:])
            except ValueError:
                return None
    return None


def size(n):
    if n is None:
        return "-"
    for u in ("B", "K", "M", "G"):
        if n < 1024:
            return f"{n:.0f}{u}" if u == "B" else f"{n:.1f}{u}"
        n /= 1024
    return f"{n:.1f}T"


# ---------------------------------------------------------------- logo khối kiểu Minecraft: mặt đá xám sáng → tối, bóng đổ
FONT = {
    "I": ["#####", "  #  ", "  #  ", "  #  ", "#####"],
    "o": ["     ", " ### ", "#   #", "#   #", " ### "],
    "T": ["#####", "  #  ", "  #  ", "  #  ", "  #  "],
}
FACE = ["grey93", "grey82", "grey70", "grey58", "grey46"]


def logo_big():
    pix, x = set(), 0
    for ch in "IoT":
        for r, row in enumerate(FONT[ch]):
            pix |= {(r, x + i) for i, b in enumerate(row) if b == "#"}
        x += len(FONT[ch][0]) + 1
    side = {1: ("   S A N D B O X", "bold green"), 2: ("   L A B", "bold green"), 3: ("   CIC IoT · QEMU · 4 chip", "grey50")}
    t = Text()
    for r in range(6):
        for col in range(x + 1):
            if (r, col) in pix:
                t.append("██", style=FACE[r])
            elif (r - 1, col - 1) in pix:
                t.append("▓▓", style="grey23")          # bóng đổ xuống phải 1 khối
            else:
                t.append("  ")
        if r in side:
            t.append(*side[r])
        t.append("\n")
    return t


def logo_small():
    return Text.assemble(("██", "grey82"), ("▓", "grey23"), (" IoT ", "bold grey93"), ("SANDBOX LAB", "bold green"))


# ---------------------------------------------------------------- hoạt ảnh chờ: cuốc đào qua 1 hàng khối cỏ / đất
def waiting(msg):
    w = 24
    pos = int(time.time() * 6) % w
    row = Text("  ")
    for i in range(w):
        if i < pos:
            row.append("░", style="grey30")
        elif i == pos:
            row.append("⛏", style="bold yellow")
        else:
            row.append("█", style="green4" if i % 3 == 0 else "dark_goldenrod")
    return Group(Spinner("dots", text=Text(" " + msg, style="grey70")), Text(), row)


def dot(ok, label):
    return Text.assemble(("  ● " if ok else "  ○ ", "green" if ok else "red"), label)


def queue_bars(k):
    out = []
    for c in CHIPS:
        n = int(k.get(f"Q_{c}", 0) or 0)
        out.append(Text.assemble(f"    {c:<7}", ("█" * min(n, 40), "green4"), (f" {n}", "white")))
    return out


# ---------------------------------------------------------------- các màn
def view_home(lines, s):
    k, st = kv(lines), status_json(lines)
    states = st["states"] if st else []
    workers = sum(x["worker"] for x in states)
    q = sum(int(k.get(f"Q_{c}", 0) or 0) for c in CHIPS)
    ready = bool(k.get("INST")) and st is not None
    return Group(
        logo_big(),
        dot(s["vm"], "Máy ảo Ubuntu đang chạy"), dot(s["ssh"], f"SSH {s['target']}"), dot(k.get("INST"), "Sandbox đã cài"),
        dot(workers, f"Worker đang chạy: {workers}"), Text(f"    Hàng đợi: {q} mẫu · đã chạy: {k.get('RUNS', '?')} lượt", style="grey70"),
        Text(),
        Text("  » " + ("Sẵn sàng: chọn 8 (chạy hết 1 lượt) hoặc đi từng bước 2 → 7" if ready
                       else "Còn ○: chọn 1 (Chuẩn bị) để tự bật / cài / sửa"), style="dark_goldenrod"))


def view_prepare(lines):
    k = kv(lines)
    log = [x[2:] for x in lines if x.startswith("L=")]
    ok, bad = sum("[ĐẠT]" in x for x in log), sum("[HỎNG]" in x for x in log)
    out = [dot(k.get("INST"), "Sandbox đã cài")]
    if k.get("BUSY"):
        out.append(Spinner("dots", text=Text(" sandbox_env.sh đang chạy (cài / kiểm)", style="yellow")))
    out += [Text.assemble("  Lần kiểm gần nhất: ", (f"ĐẠT {ok}", "green"), " · ", (f"HỎNG {bad}", "red" if bad else "green"),
                          (f"   {os.path.basename(k.get('LOG', ''))}", "grey50")), Text()]
    # chỉ chỗ cần sửa: mục HỎNG / LƯU Ý (mục ĐẠT chỉ đếm). "vẫn hỏng sau khi sửa" / "đã sửa" của cùng mục hiện ngay dưới
    todo = [re.sub(r"^\d\d:\d\d:\d\d ", "", x) for x in log if "[HỎNG]" in x or "[LƯU Ý]" in x or "đã sửa" in x]
    if not todo:
        out.append(Text("  Không có mục nào cần sửa", style="green"))
    for x in todo[-30:]:
        stl = "green" if "đã sửa" in x else "red" if "HỎNG" in x else "yellow"
        out.append(Text("  " + x, style=stl, overflow="ellipsis", no_wrap=True))
    return Group(*out)


def view_plan(lines):
    k = kv(lines)
    ok = k.get("SAMPLE_RUN_APPROVED", "").lower() == "yes"
    return Group(
        Text("  Chọn ở pane trái: chạy gì → chip → mạng → realtime", style="white"), Text(),
        Text.assemble("  Mẫu thật (hàng đợi): ", ("ĐƯỢC PHÉP" if ok else "CHƯA ĐƯỢC PHÉP", "bold green" if ok else "bold red"),
                      ("" if ok else "  (SAMPLE_RUN_APPROVED=no: chỉ đổi khi GVHD đồng ý)", "grey50")),
        Text("  Lành tính tự build / selftest: luôn chạy được", style="green"),
        Text(f"  Mỗi mẫu chạy {k.get('ANALYSIS_DURATION', '?')} s / pha", style="grey70"), Text(),
        Text("  Hàng đợi theo chip:", style="cyan"), *queue_bars(k))


def view_machines(lines, conf, mode, detail):
    st = status_json(lines)
    if st is None:
        return waiting("Ubuntu chạy code cũ (chưa có status --json): chạy 1 lệnh lab bên trái để đồng bộ code...")
    on = [x for x in st["states"] if not x["phase"].startswith("tắt")]
    busy = [x for x in on if re.match(r"(pha|chuẩn|console)", x["phase"])]
    idle = [x for x in on if x["phase"].startswith("rảnh")]
    t = Table(box=None, pad_edge=False, header_style="bold cyan", expand=True)
    cols = ["Máy"] + (["Worker"] if mode == "start" else []) + ["Trạng thái", "", "Mẫu", "pcap", "strace", "sar"]
    for col in cols:
        t.add_column(col, justify="right" if col in ("pcap", "strace", "sar") else "left", no_wrap=True)
    now = time.time()
    for x in on:
        ph = x["phase"]
        stl = "green" if ph.startswith("rảnh") else "yellow" if x in busy else "grey50" if "dừng" in ph else "red"
        m = re.search(r"(\d+)/(\d+) s", ph)       # "pha 1: đang chạy 12/30 s" → thanh tiến độ
        bar = ProgressBar(total=int(m.group(2)), completed=int(m.group(1)), width=12) if m else Text("")
        lead = Spinner("dots", style="yellow").render(now) if x in busy else Text("●" if stl == "green" else "○", style=stl)
        row = [Text.assemble(lead, " ", x["slot"])]
        if mode == "start":
            row.append(Text("chạy" if x["worker"] else "dừng", style="green" if x["worker"] else "grey50"))
        row += [Text(ph, style=stl), bar, (x["sample"] or "")[:12], "-" if x["pcap"] is None else str(x["pcap"]),
                size(x["strace"]), size(x["sar"])]
        t.add_row(*row)
    head = Text.assemble(("  Đang chạy mẫu ", "white"), (str(len(busy)), "bold yellow"), " · rảnh ", (str(len(idle)), "bold green"),
                         f" · dừng {len(on) - len(busy) - len(idle)} · tắt {len(st['states']) - len(on)}",
                         (f"   (song song ≤ {conf.get('MAX_PARALLEL', '?')})", "grey50"))
    out = ([Text("  " + detail, style="bold white"), Text()] if detail else []) + [head, Text(), t, Text()]
    return Group(*out, *[Text("  " + f, style="grey50") for f in st["footer"]])


def view_push(lines):
    k = kv(lines)
    out = [Spinner("dots", text=Text(" rclone đang tải từ Google Drive", style="yellow"))] if k.get("DRIVE") else []
    out += [Text(f"  Inbox (chờ xếp hàng): {k.get('INBOX', '?')}     bị loại: {k.get('REJ', '?')}", style="white"), Text(),
            Text("  Hàng đợi theo chip:", style="cyan"), *queue_bars(k), Text(), Text("  Mới vào inbox:", style="cyan")]
    return Group(*out, *[Text("    " + x[2:], style="grey70") for x in lines if x.startswith("F=")])


def view_pull(lines, conf):
    k = kv(lines)
    out = [Text(f"  Trong Ubuntu: {k.get('RUNS', '?')} lượt chạy · features {k.get('FEAT', '?')}", style="white")]
    out += [Text("    " + x[2:], style="grey70") for x in lines if x.startswith("R=")]
    pd = conf.get("PULL_DIR") or "sandbox_pull"
    pd = pd if os.path.isabs(pd) else os.path.join(HERE, pd)
    out += [Text(), Text(f"  Đã kéo về laptop ({pd}):", style="cyan")]
    try:
        ds = sorted((d for d in os.scandir(pd) if d.is_dir()), key=lambda d: d.stat().st_mtime, reverse=True)[:6]
    except OSError:
        ds = []
    out += [Text(f"    {d.name}  {sum(len(f) for _, _, f in os.walk(d.path))} file", style="grey70") for d in ds]
    return Group(*out)


def render():
    s = STATE
    mode, detail = read_mode()               # đổi màn ngay khi pane trái đổi bước, không chờ lượt lấy dữ liệu
    tabs = Text("  ")
    for k, name in VIEWS.items():
        tabs.append(f" {name} ", style="bold black on cyan" if k == mode else "grey50")
    vm = s["vm"]
    status = Text.assemble(
        ("  ● " if vm else "  ○ " if vm is False else "  ? ", "green" if vm else "red" if vm is False else "grey50"), "Máy ảo   ",
        ("● " if s["ssh"] else "○ ", "green" if s["ssh"] else "red"), f"SSH {s['target']}   ", (time.strftime("%H:%M:%S"), "grey50"))
    if not s["at"]:
        body = waiting("Đang đọc trạng thái...")
    elif vm is False:
        body = waiting("Máy ảo Ubuntu đang tắt: chờ pane trái bật máy...")
    elif not s["ssh"]:
        body = waiting("Chờ Ubuntu SSH được (đang bật máy / cài / đổi IP?)...")
    elif s["mode"] != mode:
        body = waiting("Đang chuyển màn...")
    elif mode == "home":
        body = view_home(s["lines"], s)
    elif mode == "prepare":
        body = view_prepare(s["lines"])
    elif mode == "plan":
        body = view_plan(s["lines"])
    elif mode == "push":
        body = view_push(s["lines"])
    elif mode == "pull":
        body = view_pull(s["lines"], s["conf"])
    else:
        body = view_machines(s["lines"], s["conf"], mode, detail)
    head = [] if mode == "home" else [logo_small()]      # logo to chỉ ở sảnh, màn khác 1 dòng cho đủ chỗ
    return Group(*head, Panel(Group(tabs, status, Text(), body), title=f"[bold]▶ {VIEWS[mode]}[/]", title_align="left",
                              border_style="cyan"))


def main():
    if os.name == "nt":
        os.system("title Bảng theo dõi")
    threading.Thread(target=fetch_loop, daemon=True).start()
    try:
        with Live(get_renderable=render, refresh_per_second=8, screen=True, vertical_overflow="crop"):
            while True:
                time.sleep(1)
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main())
