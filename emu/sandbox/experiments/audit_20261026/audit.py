"""Audit toàn bộ lượt chạy sandbox (chạy trong Ubuntu, chỉ đọc): python3 audit.py <hash_list.csv> > audit.md
Đọc ~/sandbox_var/runs/*/*/run.json (+ features/ của convert). In bảng markdown: tồn kho theo điều kiện, độ đủ, cấu hình,
phần cứng, lượt hỏng, độ khớp dataset, realtime, nhãn, trùng lặp."""
import csv, glob, json, os, sys
from collections import Counter, defaultdict
from datetime import datetime

V = os.path.expanduser("~/sandbox_var")
CHIPS = ("arm", "mips", "mipsel", "x86")
fam = {}
if len(sys.argv) > 1:
    for r in csv.DictReader(open(sys.argv[1])):
        fam[r["Hash"].lower()] = (r["MalwareFamily"], r.get("in_sar"), r.get("in_pcap"), r.get("in_strace"))

runs = []
for f in glob.glob(f"{V}/runs/*/*/run.json"):
    try:
        r = json.load(open(f))
    except ValueError:
        continue
    r["_dir"] = os.path.dirname(f)
    runs.append(r)


def cond(r):
    """Điều kiện chạy = tập dữ liệu (D7: mỗi điều kiện 1 tập, không trộn)"""
    net = "INetSim" if r.get("fake_net") else "cô lập"
    rt = "forwarder" if r.get("rt_agent") else ("realtime RAM" if r.get("realtime") else "không realtime")
    return f"{net} · {rt}"


def src(r):
    if r.get("kind") == "sample":
        return "mẫu thật"
    if r.get("kind") == "benign":
        sub = ((r.get("convert") or {}).get("subset") or "")
        m = [x for x in sub.split("+") if x.startswith("model-")]
        return "lành · " + (m[0][6:] if m else "?")
    return r.get("kind") or "?"


def pct(a, b):
    return f"{100 * a / b:.0f} %" if b else "-"


def table(head, rows):
    print("| " + " | ".join(head) + " |")
    print("|" + "---|" * len(head))
    for row in rows:
        print("| " + " | ".join(str(x) for x in row) + " |")
    print()


print(f"# Audit dữ liệu sandbox ({datetime.now():%Y-%m-%d %H:%M})\n")
print(f"Tổng {len(runs)} thư mục lượt chạy trong `~/sandbox_var/runs`.\n")

# 1. tồn kho
print("## 1. Tồn kho theo điều kiện chạy × loại × trạng thái\n")
c = Counter((cond(r), src(r), r.get("status")) for r in runs)
rows = []
for (cd, s, st), n in sorted(c.items()):
    byc = Counter(r["chip"] for r in runs if cond(r) == cd and src(r) == s and r.get("status") == st)
    rows.append([cd, s, st, n] + [byc.get(ch, 0) for ch in CHIPS])
table(["điều kiện", "loại", "trạng thái", "tổng", *CHIPS], rows)

done = [r for r in runs if r.get("status") == "done" and r.get("kind") in ("sample", "benign")]

# 2. độ đủ (chỉ tiêu 45 lành + 45 thật mỗi chip mỗi điều kiện, tính hash KHÁC NHAU)
print("## 2. Độ đủ: số hash khác nhau đã chạy đạt, theo điều kiện × chip (chỉ tiêu ≥ 45 lành + 45 thật / chip)\n")
rows = []
for cd in sorted({cond(r) for r in done}):
    for k in ("benign", "sample"):
        hs = {ch: {r["sha256"] for r in done if cond(r) == cd and r["kind"] == k and r["chip"] == ch} for ch in CHIPS}
        if any(hs.values()):
            rows.append([cd, "lành" if k == "benign" else "thật"] + [f"{len(hs[ch])}{'' if len(hs[ch]) >= 45 else ' ⚠'}" for ch in CHIPS])
table(["điều kiện", "loại", *CHIPS], rows)

# 3. cấu hình
print("## 3. Cấu hình chạy (lượt đạt)\n")
rows = []
for cd in sorted({cond(r) for r in done}):
    rs = [r for r in done if cond(r) == cd]
    ad = Counter(r.get("analysis_duration") for r in rs)
    pw = Counter(r.get("post_analysis_wait") for r in rs)
    dm = Counter(((r.get("dispatch") or {}).get("mode"), (r.get("dispatch") or {}).get("max_parallel")) for r in rs)
    iv = Counter((r.get("dispatch") or {}).get("rt_interval") for r in rs)
    gp = Counter((r.get("dispatch") or {}).get("gap_s") for r in rs)
    wk = Counter(r.get("worker") for r in rs)
    rows.append([cd, len(rs), dict(ad), dict(pw), dict(dm), dict(iv), dict(gp), len(wk)])
table(["điều kiện", "lượt", "ANALYSIS_DURATION", "POST_WAIT", "(chế độ, số máy)", "RT_INTERVAL", "gap", "số bản worker"], rows)

# 4. phần cứng (run.json provenance: vcpu, mem_total_mb; host_at_start: tải lúc mẫu bắt đầu, có từ 26/10 tối)
print("## 4. Phần cứng máy ảo lúc chạy (`provenance.vcpu` / `mem_total_mb`, số máy cùng lúc `dispatch.max_parallel`)\n")
hw = Counter((cond(r), (r.get("provenance") or {}).get("vcpu"), (r.get("provenance") or {}).get("mem_total_mb"),
              (r.get("dispatch") or {}).get("max_parallel")) for r in done)
table(["điều kiện", "vCPU", "MemTotal MB", "máy cùng lúc", "lượt"], [list(k) + [n] for k, n in sorted(hw.items(), key=str)])
la = [r["host_at_start"]["load1"] / r["host_at_start"]["vcpu"] for r in done if r.get("host_at_start")]
print(f"Lượt có `host_at_start` (tải lúc bắt đầu): {len(la)}" + (f", load1 / vCPU trung vị {sorted(la)[len(la) // 2]:.2f}" if la else "") + "\n")

# 5. hỏng / suy giảm
print("## 5. Lượt hỏng / suy giảm (trong lượt đạt)\n")
flags = {
    "thiếu file (missing)": lambda r: bool(r.get("missing")),
    "mất đuôi strace (byte 0)": lambda r: bool(r.get("strace_nul_tail_bytes")),
    "máy IoT bị phá": lambda r: bool(r.get("guest_damaged")),
    "lỗi pha 2": lambda r: bool(r.get("phase2_errors")),
    "khôi phục từ đĩa": lambda r: bool(r.get("recovered_from_disk")),
    "chưa convert (bản trùng: convert giữ lượt MỚI NHẤT mỗi hash / điều kiện)": lambda r: not r.get("convert"),
    "sar hỏng (giữ strace / pcap)": lambda r: bool(((r.get("convert") or {}).get("sar") or {}).get("error")),
    "sar < 100 dòng (120 s)": lambda r: r.get("analysis_duration") == 120 and r.get("convert")
                                        and not (r["convert"].get("sar") or {}).get("error")
                                        and ((r["convert"].get("sar") or {}).get("rows") or 0) < 100,
    "strace 0 syscall": lambda r: r.get("convert") and ((r["convert"].get("strace") or {}).get("syscalls") or 0) == 0,
    "pcap 0 cửa sổ": lambda r: r.get("convert") and ((r["convert"].get("pcap") or {}).get("windows") or 0) == 0,
}
rows = []
for name, fn in flags.items():
    bad = [r for r in done if fn(r)]
    byc = Counter(cond(r) for r in bad)
    rows.append([name, len(bad), pct(len(bad), len(done)), "; ".join(f"{k}: {v}" for k, v in byc.most_common())])
table(["vấn đề", "lượt", "tỉ lệ", "theo điều kiện"], rows)
nc = [r for r in done if not r.get("convert")]
if nc:
    print("Lượt chưa vào bảng đặc trưng: " + ", ".join(f"{r['chip']}/{os.path.basename(r['_dir'])[:12]}" for r in nc[:20]) + "\n")

# 6. khớp dataset: phân bố sar / strace / pcap theo điều kiện × loại
print("## 6. Số liệu mỗi lượt (trung vị), để đối chiếu dataset\n")
def med(x):
    x = sorted(x); return x[len(x) // 2] if x else "-"
rows = []
for cd in sorted({cond(r) for r in done}):
    for k in ("benign", "sample"):
        for ch in CHIPS:
            rs = [r for r in done if cond(r) == cd and r["kind"] == k and r["chip"] == ch and r.get("convert")]
            if rs:
                cv = [r["convert"] for r in rs]
                rows.append([cd, "lành" if k == "benign" else "thật", ch, len(rs), med([(x.get("sar") or {}).get("rows", 0) for x in cv]),
                             med([(x.get("strace") or {}).get("syscalls", 0) for x in cv]), med([(x.get("pcap") or {}).get("windows", 0) for x in cv]),
                             Counter((x.get("sar") or {}).get("sysstat") for x in cv).most_common(1)[0][0]])
table(["điều kiện", "loại", "chip", "lượt", "sar dòng", "syscall", "pcap cửa sổ", "sysstat"], rows)

# 7. realtime
print("## 7. Realtime (lượt có đọc realtime)\n")
rows = []
for cd in sorted({cond(r) for r in done}):
    rs = [r for r in done if cond(r) == cd and r.get("realtime")]
    if not rs:
        continue
    rt = [r["realtime"] for r in rs]
    edge = [x.get("edge") or {} for x in rt]
    rows.append([cd, len(rs), pct(sum(1 for x in rt if x.get("complete")), len(rs)), pct(sum(1 for x in rt if x.get("verified")), len(rs)),
                 sum(1 for e in edge if e), sum(e.get("dropped") or 0 for e in edge), sum(1 for e in edge if e.get("error")),
                 med([(x.get("lag_s") or {}).get("median", 0) for x in rt]), med([(x.get("lag_s") or {}).get("p99", 0) for x in rt])])
table(["điều kiện", "lượt", "đủ (complete)", "khớp strace.log (verified)", "có luồng gửi laptop", "bản tin rớt", "lỗi luồng", "trễ trung vị (s)", "trễ p99 (s)"], rows)

# 8. nhãn
print("## 8. Nhãn mẫu thật (theo hash_list.csv)\n")
smp = [r for r in done if r["kind"] == "sample"]
rows = []
for cd in sorted({cond(r) for r in smp}):
    hs = {r["sha256"] for r in smp if cond(r) == cd}
    fc = Counter(fam.get(h, ("không có trong hash_list",))[0] for h in hs)
    rows.append([cd, len(hs), ", ".join(f"{k} {v}" for k, v in fc.most_common())])
table(["điều kiện", "hash", "họ"], rows)
ins = Counter((fam.get(r["sha256"], (None, "?", "?", "?"))[1:]) for r in smp)
print("Hash mẫu thật thiếu nguồn trong dataset gốc (in_sar, in_pcap, in_strace = 0): "
      + ", ".join(f"{k}: {v}" for k, v in ins.items() if "0" in k) + "\n")

# 9. trùng lặp
print("## 9. Trùng lặp: cùng hash chạy đạt nhiều lần trong CÙNG điều kiện\n")
dup = defaultdict(list)
for r in done:
    dup[(cond(r), r["kind"], r["chip"], r["sha256"])].append(r)
d2 = {k: v for k, v in dup.items() if len(v) > 1}
by = Counter((k[0], k[1]) for k in d2)
table(["điều kiện", "loại", "số hash chạy > 1 lần"], [[a, b, n] for (a, b), n in sorted(by.items())])
print("Khi gộp dữ liệu cần chọn 1 lượt mỗi hash mỗi điều kiện (vd lượt đầu, hoặc lượt có realtime đủ).\n")
