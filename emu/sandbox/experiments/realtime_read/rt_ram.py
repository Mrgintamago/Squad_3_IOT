#!/usr/bin/env python3
"""Thí nghiệm: đọc strace realtime từ RAM của máy IoT (bộ nhớ tiến trình QEMU, /proc/<pid>/mem) thay vì từ đĩa ảo.

Không đổi gì trong máy IoT: không thêm lệnh, tiến trình, thiết bị; lệnh QEMU giữ nguyên (chỉ thay -netdev tap bằng
user,restrict=on như rt_measure.py vì thí nghiệm không cần mạng). strace ghi /strace.log vào page cache của kernel máy
IoT ngay; page cache là RAM máy IoT = vùng nhớ ẩn danh lớn nhất của tiến trình QEMU. Quét vùng đó tìm các dòng dạng
"PID  HH:MM:SS.uuuuuu ..." (đúng định dạng strace -f -tt -T).

  python3 rt_ram.py <ARCH> <thư mục làm việc> <out.json> [--seconds 60] [--interval 1]
Cần quyền đọc /proc/<pid QEMU>/mem (root, hoặc cùng user + ptrace_scope cho phép).
"""
import argparse
import json
import os
import re
import statistics
import sys
import time
from zipfile import ZipFile

HERE = os.path.dirname(os.path.abspath(__file__))
SBX = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(SBX, "cli"))
sys.path.insert(0, os.path.join(SBX, "worker"))
os.environ.setdefault("PORT", "8011")
os.environ.setdefault("APP_BASE_URL", "/api/v1/sandbox-worker")
import realtime  # noqa: E402
from service.analysis import ARCH_CONFIGS  # noqa: E402
import pexpect  # noqa: E402

WORKLOAD = "sh -c 'while true; do ls / >/dev/null; sleep 1; done'"
LINE = re.compile(rb"(?m)^(\d{1,7})  (\d\d:\d\d:\d\d\.\d{6}) [^\n\x00]{3,4000}\n")


def ram_region(pid, ram_mb):
    """(start, end) RAM máy IoT: vùng ẩn danh rw (không x) nhỏ nhất mà >= RAM khai báo (-m, mặc định 128 MB).
    Vùng ẩn danh lớn nhất thường là bộ đệm mã dịch của QEMU (TCG), không phải RAM."""
    need, best = ram_mb << 20, None
    for ln in open(f"/proc/{pid}/maps"):
        f = ln.split()
        if len(f) < 5 or not f[1].startswith("rw") or "x" in f[1] or (len(f) >= 6 and f[5].strip()):
            continue
        a, b = (int(x, 16) for x in f[0].split("-"))
        if b - a >= need and (best is None or b - a < best[1] - best[0]):
            best = (a, b)
    return best


PAGE = 4096
HEAD = re.compile(rb"^(\d{1,7})  (\d\d:\d\d:\d\d\.\d{6}) ")
# dòng strace -T hoàn chỉnh kết thúc bằng một trong các dạng này (dùng để kiểm dòng ghép qua 2 trang)
END = re.compile(rb"(<\d+\.\d+>|<unfinished \.\.\.>|\+\+\+|---|= \?)\s*$")


def scan(pid, region, chunk=8 << 20):
    """Dòng strace trọn vẹn trong RAM máy IoT. Các trang 4 KB của 1 file không nằm liền nhau trong RAM, nên:
    - chỉ nhận dòng nằm trọn trong 1 trang (không nối nhầm sang trang bên cạnh);
    - dòng vắt qua 2 trang: ghép đuôi trang A với đầu trang có dòng đầu tiên kế sau theo thời gian, chỉ nhận nếu
      dòng ghép đúng dạng kết thúc của strace. Không chắc thì bỏ (forwarder lấy lại từ đĩa sau)."""
    found, tails, heads, maybe = set(), [], [], []
    with open(f"/proc/{pid}/mem", "rb", buffering=0) as m:
        a, b = region
        for off in range(a, b, chunk):
            m.seek(off)
            try:
                data = m.read(min(chunk, b - off))
            except OSError:
                continue
            for i in range(0, len(data), PAGE):
                pg = data[i:i + PAGE]
                if b"  " not in pg or b"\n" not in pg:
                    continue
                parts = pg.split(b"\n")
                head, mids, tail = parts[0], parts[1:-1], parts[-1]
                first_ts = None
                for ln in mids:
                    mm = HEAD.match(ln)
                    if mm and b"\x00" not in ln:
                        found.add(ln + b"\n")
                        if first_ts is None:
                            first_ts = mm.group(2)
                if b"\x00" not in head and first_ts:
                    # đầu trang: có thể là phần sau của dòng vắt trang (kể cả rỗng: trang bắt đầu bằng \n), hoặc
                    # 1 dòng đủ bắt đầu đúng ở đầu trang. Xét sau khi biết các PID có thật.
                    heads.append((first_ts, head))
                    if HEAD.match(head):
                        maybe.append(head)
                mt = HEAD.match(tail)
                if mt and b"\x00" not in tail:
                    tails.append((mt.group(2), tail))
    pids = {HEAD.match(x).group(1) for x in found}
    for h in maybe:                      # PID bị cắt (vd "1348" còn "48") thì không có trong các dòng chắc chắn
        if HEAD.match(h).group(1) in pids:
            found.add(h + b"\n")
    heads.sort()
    keys = [h[0] for h in heads]
    import bisect
    for ts, tl in tails:
        k = bisect.bisect_left(keys, ts)
        if k < len(heads):
            ln = tl + heads[k][1]
            if END.search(ln) and len(ln) < 8192 and HEAD.match(ln).group(1) in pids:
                found.add(ln + b"\n")
    return found


def qemu_pid(shell_pid):
    """pexpect chạy bash -c '<lệnh QEMU>': bash có thể exec thẳng QEMU hoặc giữ QEMU làm con"""
    for _ in range(50):
        if open(f"/proc/{shell_pid}/comm").read().startswith("qemu"):
            return shell_pid
        for d in os.listdir("/proc"):
            if d.isdigit():
                try:
                    if open(f"/proc/{d}/stat").read().split()[3] == str(shell_pid) and \
                            open(f"/proc/{d}/comm").read().startswith("qemu"):
                        return int(d)
                except OSError:
                    pass
        time.sleep(0.2)
    raise RuntimeError("không thấy tiến trình QEMU")


def run(arch_name, work, out, seconds, interval):
    arch = ARCH_CONFIGS[arch_name]
    os.makedirs(work, exist_ok=True)
    with ZipFile(os.path.join(SBX, "..", "cic_images", arch_name, "image.zip")) as z:
        z.extractall(work)
    kernel, rootfs = work + arch.image_kernel_path, work + arch.image_rootfs_path
    cmd = arch.qemu_cmd_template.format(kernel=kernel, rootfs=rootfs)
    cmd = re.sub(r"-netdev tap,id=(\w+),\S*", r"-netdev user,id=\1,restrict=on", cmd)
    p = pexpect.spawn("/bin/bash", ["-c", cmd], encoding="utf-8", timeout=240, codec_errors="replace")
    p.logfile_read = open(out + ".console.log", "w")
    p.expect("Please press Enter to activate this console.")
    p.sendline("")
    p.expect("# ")
    time.sleep(25)
    for _ in range(2):
        p.sendline("")
        p.expect([pexpect.TIMEOUT, "# "], timeout=10)
    if arch.cd_before_analysis:
        p.sendline("cd /")
        p.expect("# ")
    p.sendline("date +%s")
    p.expect("# ")
    m = re.search(r"^(\d{10})\s*$", p.before, re.M)
    offset = int(m.group(1)) - time.time() if m else 0.0
    pid = qemu_pid(p.pid)
    mm_ = re.search(r"-m (\d+)", cmd)
    region = ram_region(pid, int(mm_.group(1)) if mm_ else 128)
    p.sendline("sar -o sar.out 1 >/dev/null 2>&1 & echo $! > sar_pid")
    p.expect("# ")
    p.sendline(f"strace -f -tt -T -y -yy -s 2048 -o /strace.log {WORKLOAD} & echo $! > strace_pid")
    p.expect("# ")
    t0 = time.time()
    seen, rows = set(), []
    view = realtime.ImageView(rootfs, "replay", f"ram{arch_name}")
    disk_tail = realtime.LineTail()
    while time.time() - t0 < seconds:
        t = time.time()
        lines = scan(pid, region)
        cost = time.time() - t
        new = lines - seen
        seen |= lines
        ts = sorted(LINE.match(x).group(2).decode() for x in seen)
        # đĩa (cách hiện tại, replay journal) cùng lúc để so
        snap = view.snapshot()
        disk_tail.feed(realtime.guest_read(snap, realtime.GUEST_STRACE))
        row = {"t": round(t - t0, 1), "ram_lines": len(seen), "new": len(new), "scan_s": round(cost, 3),
               "disk_bytes": disk_tail.off}
        if ts:
            g = t + offset
            row["lag_ram"] = round(g - (g - realtime.guest_lag(ts[-1], g)), 2)
        rows.append(row)
        time.sleep(max(0, interval - (time.time() - t)))
    view.close()
    # sar.out (nhị phân) lúc đang chạy: các trang 4 KB của file có nằm nguyên trong RAM không. Lấy bản đúng của file
    # bằng sync rồi đọc đĩa; so từng trang với tập băm của mọi trang RAM. Làm TRƯỚC khi dừng sar.
    import hashlib
    p.sendline("sync")
    p.expect("# ")
    time.sleep(1)
    v = realtime.ImageView(rootfs, "replay", f"rams{arch_name}")
    sar_now = realtime.guest_read(v.snapshot(), realtime.GUEST_SAR)
    v.close()
    ram_pages = set()
    with open(f"/proc/{pid}/mem", "rb", buffering=0) as mf:
        for off in range(region[0], region[1], 8 << 20):
            mf.seek(off)
            data = mf.read(min(8 << 20, region[1] - off))
            for i in range(0, len(data), 4096):
                ram_pages.add(hashlib.sha1(data[i:i + 4096]).digest())
    full = [sar_now[i:i + 4096] for i in range(0, len(sar_now) - len(sar_now) % 4096, 4096)]
    sar_in_ram = sum(1 for c in full if hashlib.sha1(c).digest() in ram_pages)
    p.sendline("kill -9 $(cat strace_pid); kill -9 $(cat sar_pid); sync")
    p.expect("# ")
    time.sleep(1)
    v = realtime.ImageView(rootfs, "replay", f"ramf{arch_name}")
    final = realtime.guest_read(v.snapshot(), realtime.GUEST_STRACE)
    v.close()
    p.kill(9)
    final_lines = [x + b"\n" for x in final.split(b"\n") if x]
    got = {x for x in seen}
    present = sum(1 for x in final_lines if x in got)
    # dòng chỉ có trong RAM mà file thật không có (rác / dòng lẫn): phải ~0
    extra = len(got - set(final_lines))
    lags = [r["lag_ram"] for r in rows if "lag_ram" in r]
    res = {"arch": arch_name, "seconds": seconds, "interval": interval, "ram_mb": round((region[1] - region[0]) / 2**20),
           "final_lines": len(final_lines), "found_in_ram": present, "extra_not_in_file": extra,
           "sar_bytes": len(sar_now), "sar_full_pages": len(full), "sar_pages_in_ram": sar_in_ram,
           "lag_ram_median": statistics.median(lags) if lags else None, "lag_ram_max": max(lags) if lags else None,
           "scan_s_median": statistics.median(r["scan_s"] for r in rows), "rows": rows}
    for f in (rootfs, kernel):
        try:
            os.remove(f)
        except OSError:
            pass
    json.dump(res, open(out, "w"), indent=1)
    with open(out + ".diff.txt", "wb") as f:     # để xem: dòng thừa (có trong RAM, không có trong file), dòng thiếu
        f.write(b"=== THUA\n" + b"".join(sorted(got - set(final_lines))[:40]))
        f.write(b"=== THIEU\n" + b"".join([x for x in final_lines if x not in got][:40]))
    print(f"{arch_name}: RAM {res['ram_mb']} MB, quét mỗi lần {res['scan_s_median']} s; thấy trong RAM "
          f"{present}/{len(final_lines)} dòng của strace.log thật, {extra} dòng thừa; trễ trung vị {res['lag_ram_median']} s,"
          f" tối đa {res['lag_ram_max']} s; sar.out {len(sar_now)} B: {sar_in_ram}/{len(full)} trang 4 KB nằm nguyên trong RAM",
          flush=True)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("arch", choices=list(ARCH_CONFIGS))
    ap.add_argument("work")
    ap.add_argument("out")
    ap.add_argument("--seconds", type=int, default=60)
    ap.add_argument("--interval", type=float, default=1.0)
    a = ap.parse_args()
    run(a.arch, a.work, a.out, a.seconds, a.interval)
