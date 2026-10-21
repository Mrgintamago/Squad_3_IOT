#!/usr/bin/env python3
"""Thí nghiệm: đo 2 cách đọc realtime (handoff mục 5, 8) trên cả 4 chip, bằng chính bộ đọc cli/realtime.py.

  python3 rt_measure.py run <ARCH> <keep|dirty> <thư mục làm việc> <out.json> [--seconds 120]
  python3 rt_measure.py report <out1.json> ... [--dataset <thư mục dataset/>]

run: giải nén image CIC mới, boot bằng đúng lệnh QEMU của ARCH_CONFIGS (chỉ đổi -netdev tap → user,restrict=on vì
không cần mạng; card mạng giữ nguyên), chạy cùng chương trình lành tính như rt_probe.py dưới strace + sar như analysis.py.
'dirty' chạy trước lệnh mà worker gửi khi RT_DIRTY_CENTISECS=100. Mỗi 2 s đọc root.ext4 từ phía host bằng
realtime.ImageView/LineTail (như forwarder), cùng lúc 2 cách: A = direct (đọc thẳng image), B = replay (chép thưa
ra RAM + replay journal). Ghi mỗi cách:
  - lag_true_*: giờ máy IoT bây giờ (đo lệch đồng hồ bằng `date +%s` lúc đầu) − giờ dòng strace mới nhất thấy được
  - lag_est_* : số forwarder báo (giả định đồng hồ máy IoT = giờ UTC của host)
Cuối lượt: `sadf -d` NGAY TRONG MÁY IoT (sysstat của image: ARM 11.6.0, chip khác 12.7.5) lấy số disk (-d) và bộ nhớ
(-r: kbdirty) từng giây.
report: so 'dirty' với 'keep' cùng chip; mức lệch tính theo độ lệch chuẩn của cột đó trong dataset (sar.parquet).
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

DIRTY_CMD = "echo 100 > /proc/sys/vm/dirty_expire_centisecs; echo 100 > /proc/sys/vm/dirty_writeback_centisecs"
WORKLOAD = "sh -c 'while true; do ls / >/dev/null; sleep 1; done'"


def hms_epoch(hms, ref):
    lag = realtime.guest_lag(hms, ref)
    return ref - lag


def sadf_rows(text):
    """sadf -d: dòng '# hostname;interval;timestamp;...' là tiêu đề, sau đó dòng số cách nhau ';'.
    sysstat 12.x tô màu tiêu đề (mã ANSI) nếu không có S_COLORS=never: bỏ mã màu trước."""
    text = re.sub(r"\x1b\[[0-9;]*m", "", text)
    hdr, rows = None, []
    for ln in text.splitlines():
        ln = ln.strip()
        if ln.startswith("# hostname;"):
            hdr = ln[2:].split(";")
        elif hdr and ";" in ln and not ln.startswith("#"):
            v = ln.split(";")
            if len(v) == len(hdr):
                rows.append(dict(zip(hdr, v)))
    return rows


def run(arch_name, variant, work, out, seconds):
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
    time.sleep(25)                       # chờ boot xong hẳn (analysis.py chờ br-lan / forwarding state)
    for _ in range(2):
        p.sendline("")
        p.expect([pexpect.TIMEOUT, "# "], timeout=10)
    if arch.cd_before_analysis:
        p.sendline("cd /")
        p.expect("# ")
    p.sendline("date +%s; cat /proc/sys/vm/dirty_expire_centisecs /proc/sys/vm/dirty_writeback_centisecs; pwd")
    p.expect("# ")
    m = re.search(r"^(\d{10})\s*$", p.before, re.M)
    offset = int(m.group(1)) - time.time() if m else 0.0
    if variant == "dirty":
        p.sendline(DIRTY_CMD)
        p.expect("# ")
    p.sendline("sar -o sar.out 1 >/dev/null 2>&1 & echo $! > sar_pid")
    p.expect("# ")
    p.sendline(f"strace -f -tt -T -y -yy -s 2048 -o /strace.log {WORKLOAD} & echo $! > strace_pid")
    p.expect("# ")
    t0 = time.time()
    views = {"A": realtime.ImageView(rootfs, "direct"), "B": realtime.ImageView(rootfs, "replay", f"m{arch_name}")}
    tails = {k: realtime.LineTail() for k in views}
    last_ts, nlines, rows = {k: None for k in views}, {k: 0 for k in views}, []
    while time.time() - t0 < seconds:
        t = time.time()
        row = {"t": round(t - t0, 1)}
        for k, v in views.items():
            tk = time.time()
            snap = v.snapshot()
            sz = realtime.guest_size(snap, realtime.GUEST_STRACE)
            new = tails[k].feed(realtime.guest_read(snap, realtime.GUEST_STRACE)) if sz else []
            row[f"sar_bytes_{k}"] = realtime.guest_size(snap, realtime.GUEST_SAR) or 0
            row[f"cost_{k}"] = round(time.time() - tk, 3)
            nlines[k] += len(new)
            for ln in new:
                e = realtime.parse_strace(ln)
                if "guest_time" in e:
                    last_ts[k] = e["guest_time"]
            row[f"lines_{k}"], row[f"bytes_{k}"] = nlines[k], tails[k].off
            if last_ts[k]:
                row[f"lag_true_{k}"] = round((t + offset) - hms_epoch(last_ts[k], t + offset), 2)
                row[f"lag_est_{k}"] = realtime.guest_lag(last_ts[k], t)
        rows.append(row)
        time.sleep(max(0, 2 - (time.time() - t)))
    views["B"].close()
    p.sendline("kill -9 $(cat strace_pid); kill -9 $(cat sar_pid)")
    p.expect("# ")
    p.sendline("ls -l /strace.log /sar.out")
    p.expect("# ")
    guest_ls = p.before
    res = {}
    for key, opt in (("disk", "-d"), ("mem", "-r")):
        # @@B""@@: dòng lệnh in lại không chứa đúng chuỗi @@B@@, chỉ output mới có
        p.sendline(f'echo @@B""@@; S_COLORS=never sadf -d /sar.out -- {opt}; echo @@E""@@')
        p.expect("@@B@@", timeout=30)
        p.expect("@@E@@", timeout=120)
        res[key] = sadf_rows(p.before)
        p.expect("# ", timeout=10)
    p.kill(9)
    for f in (rootfs, kernel):
        try:
            os.remove(f)
        except OSError:
            pass
    m = re.search(r"(\d+)\s+\w+\s+\d+\s+[\d:]+\s+\S*/strace\.log", guest_ls)
    final = {"guest_strace_bytes": int(m.group(1)) if m else None}
    info = {"arch": arch_name, "variant": variant, "seconds": seconds, "clock_offset_s": round(offset, 2),
            "guest_ls": guest_ls, "rows": rows, "sadf": res, **final}
    for k in ("A", "B"):
        lagt = [r[f"lag_true_{k}"] for r in rows if f"lag_true_{k}" in r]
        info[f"lag_true_median_{k}"] = statistics.median(lagt) if lagt else None
        info[f"lag_true_max_{k}"] = max(lagt) if lagt else None
        info[f"bytes_seen_{k}"] = rows[-1][f"bytes_{k}"] if rows else 0
    json.dump(info, open(out, "w"), indent=1)
    print(f"{arch_name} {variant}: trễ thật trung vị A {info['lag_true_median_A']} / B {info['lag_true_median_B']} s;"
          f" thấy A {info['bytes_seen_A']} / B {info['bytes_seen_B']} / thật {final['guest_strace_bytes']} B;"
          f" disk {len(res['disk'])} dòng sadf", flush=True)


# ---------------------------------------------------------------- report
# cột sadf -d → cột dataset (sadf -j làm phẳng), theo phiên bản sysstat
DISK_MAP = [("tps", "tps"), ("wr_sec/s", "wr_sec"), ("wkB/s", "wkB"), ("avgqu-sz", "avgqu-sz"), ("aqu-sz", "aqu-sz"),
            ("avgrq-sz", "avgrq-sz"), ("areq-sz", "areq-sz"), ("await", "await"), ("%util", "util")]


def num(x):
    try:
        return float(x.replace(",", "."))
    except (ValueError, AttributeError):
        return None


def disk_means(res):
    rows = [r for r in res["sadf"]["disk"] if r.get("DEV", "").endswith(("vda", "sda", "dev8-0", "dev254-0"))]
    rows = rows or res["sadf"]["disk"]
    out = {}
    for k, _ in DISK_MAP:
        v = [num(r[k]) for r in rows if k in r and num(r[k]) is not None]
        if v:
            out[k] = (statistics.mean(v), len(v))
    v = [num(r["kbdirty"]) for r in res["sadf"]["mem"] if num(r.get("kbdirty")) is not None]
    if v:
        out["kbdirty"] = (statistics.mean(v), len(v))
    return out


def report(files, dataset):
    runs = {}
    for f in files:
        r = json.load(open(f))
        runs[(r["arch"], r["variant"])] = r
    std = {}
    if dataset:
        import pandas as pd
        for a in sorted({k[0] for k in runs}):
            df = pd.read_parquet(os.path.join(dataset, a.lower(), "sar.parquet"))
            for _, c in DISK_MAP:
                col = f"disk[0].{c}"
                if col in df and df[col].notna().any():
                    s = pd.to_numeric(df[col], errors="coerce").dropna()
                    std[(a, c)] = (float(s.std()), float(s.median()))
            for col in ("memory.dirty", "memory.kbdirty"):
                if col in df:
                    s = pd.to_numeric(df[col], errors="coerce").dropna()
                    std[(a, "kbdirty")] = (float(s.std()), float(s.median()))
    print("| Chip | Máy IoT | Đọc | Trễ thật trung vị / tối đa (s) | Thấy được cuối lượt / strace thật (byte) |"
          " Sai số ước lượng trễ (s) | 1 lượt đọc (s) |")
    print("|---|---|---|---|---|---|---|")
    for (a, v), r in sorted(runs.items()):
        for k, name in (("A", "direct"), ("B", "replay")):
            err = [abs(x[f"lag_est_{k}"] - x[f"lag_true_{k}"]) for x in r["rows"] if f"lag_true_{k}" in x]
            cost = [x[f"cost_{k}"] for x in r["rows"]]
            print(f"| {a} | {v} | {name} | {r[f'lag_true_median_{k}']} / {r[f'lag_true_max_{k}']} |"
                  f" {r[f'bytes_seen_{k}']} / {r['guest_strace_bytes']} | {max(err) if err else '-'} |"
                  f" {statistics.median(cost):.3f} |")
    print()
    print("| Chip | Cột sar | keep (trung bình) | dirty (trung bình) | dirty − keep | ÷ độ lệch chuẩn dataset | trung vị dataset |")
    print("|---|---|---|---|---|---|---|")
    for a in sorted({k[0] for k in runs}):
        if (a, "keep") not in runs or (a, "dirty") not in runs:
            continue
        k, d = disk_means(runs[(a, "keep")]), disk_means(runs[(a, "dirty")])
        for key in [x for x, _ in DISK_MAP] + ["kbdirty"]:
            if key not in k or key not in d:
                continue
            col = dict(DISK_MAP).get(key, "kbdirty")
            sd, med = std.get((a, col), (None, None))
            diff = d[key][0] - k[key][0]
            rel = f"{diff / sd:+.3f}" if sd else "-"
            print(f"| {a} | {key} | {k[key][0]:.3f} | {d[key][0]:.3f} | {diff:+.3f} | {rel} | "
                  f"{'-' if med is None else f'{med:.3f}'} |")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("arch", choices=list(ARCH_CONFIGS))
    r.add_argument("variant", choices=["keep", "dirty"])
    r.add_argument("work")
    r.add_argument("out")
    r.add_argument("--seconds", type=int, default=120)
    q = sub.add_parser("report")
    q.add_argument("files", nargs="+")
    q.add_argument("--dataset", default="")
    a = ap.parse_args()
    if a.cmd == "run":
        return run(a.arch, a.variant, a.work, a.out, a.seconds)
    return report(a.files, a.dataset)


if __name__ == "__main__":
    sys.exit(main())
