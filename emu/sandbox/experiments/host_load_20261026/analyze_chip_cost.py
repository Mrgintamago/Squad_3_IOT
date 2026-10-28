"""Chi phí CPU mỗi máy IoT theo từng chip, từ pidstat (10 s / mẫu): trung bình %CPU của MỖI tiến trình QEMU và MỖI bộ đọc
realtime (`realtime.py follow <máy>`) trong các lúc nó đang chạy. Chạy trong Ubuntu: python3 analyze_chip_cost.py [file pidstat ...]
(mặc định mọi ~/sandbox_var/logs/pidstat_*.log)."""
import glob, os, re, statistics as st, sys
from collections import defaultdict

row = re.compile(r"^\d\d:\d\d:\d\d [AP]M\s+\d+\s+(\d+)\s+[\d.]+\s+[\d.]+\s+[\d.]+\s+[\d.]+\s+([\d.]+)\s+\d+\s+(.*)$")
QEMU = {"qemu-system-arm": "arm", "qemu-system-mips": "mips", "qemu-system-mipsel": "mipsel", "qemu-system-i386": "x86"}
files = sys.argv[1:] or sorted(glob.glob(os.path.expanduser("~/sandbox_var/logs/pidstat_*.log")))
cpu = defaultdict(lambda: defaultdict(list))       # chip -> loại -> [%CPU mỗi mẫu 10 s của 1 tiến trình]
for f in files:
    for line in open(f, errors="replace"):
        m = row.match(line.rstrip("\n"))
        if not m:
            continue
        pct, cmd = float(m.group(2)), m.group(3)
        exe = os.path.basename(cmd.split()[0])
        if exe in QEMU:
            cpu[QEMU[exe]]["qemu"].append(pct)
        else:
            f2 = re.search(r"realtime\.py follow (\S+)", cmd)
            if f2 and not cmd.startswith("sudo"):
                cpu[f2.group(1).split("-")[0]]["reader"].append(pct)
print("chip | QEMU trung vị / TB (% 1 vCPU) | bộ đọc trung vị / TB | số mẫu QEMU / bộ đọc")
for c in ("arm", "mips", "mipsel", "x86"):
    q, r = cpu[c]["qemu"], cpu[c]["reader"]
    if q:
        print(c, "|", round(st.median(q)), "/", round(st.mean(q)), "|", round(st.median(r)) if r else "-", "/",
              round(st.mean(r)) if r else "-", "|", len(q), "/", len(r))
