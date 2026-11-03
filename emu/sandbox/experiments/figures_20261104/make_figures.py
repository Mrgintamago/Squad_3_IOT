"""Hình sandbox Phần I / chạy sống cho quyển ĐATN, vẽ lại từ số đã có trong repo (không chạy mẫu mới).
Chạy từ gốc repo: python -I -X utf8 emu/sandbox/experiments/figures_20261104/make_figures.py  → outputs/figures/sandbox/

1. dlogit_steps.png      |Δlogit| sandbox ↔ dataset giảm bao nhiêu ở mỗi quyết định D18 / D20 (CI95), theo nguồn
                         (ruler_nosar_20261102/paired_e9.md: sar; paired_nosar.md: strace sau 119 dòng, pcap).
2. hist_vs_dataset.png   histogram chồng sandbox (bộ 300, 20261102, D18 / D20) với dataset cùng hash (train + val),
                         phần E9 nhìn (sar 120 s đầu, pcap 50 cửa sổ đầu), 6 cột E9 dựa nhiều, kèm KS-D.
3. live_time_to_alarm.png  chạy sống 3/11: tỉ lệ lần chạy đã có báo động (any) theo giây, Mirai / lành tính, theo chip.
4. benign_by_hash.png    lành tính bị báo nhầm (any) theo chương trình qua 3 phiên: 29/10 (D17, phát lại của Tâm),
                         2/11 (D18, phát lại `replay_benign_20261102_runs.csv`), 3/11 (D18, sống).
Màu: bảng mặc định của skill dataviz (đã chạy validate_palette.js, 4 ô đầu đạt; vàng / xanh ngọc tương phản thấp →
nhãn trực tiếp ở đầu đường)."""
import csv
import json
import os
import re
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
from scipy.stats import ks_2samp  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
EXP = os.path.join(ROOT, "emu", "sandbox", "experiments")
OUT = os.path.join(ROOT, "outputs", "figures", "sandbox")
sys.path[:0] = [os.path.join(ROOT, "src"), os.path.join(ROOT, "src", "realtime")]
sys.stdout.reconfigure(newline="\n")

CHIPS = ["ARM", "MIPS", "MIPSEL", "x86"]
COL = {"ARM": "#2a78d6", "MIPS": "#eb6834", "MIPSEL": "#1baf7a", "x86": "#eda100"}
DS, SB = "#2a78d6", "#eb6834"
INK, MUTED, GRID = "#0b0b0b", "#52514e", "#e4e3df"
plt.rcParams.update({"font.family": "Times New Roman", "font.size": 10, "axes.edgecolor": MUTED,
                     "axes.labelcolor": INK, "xtick.color": MUTED, "ytick.color": MUTED, "axes.spines.top": False,
                     "axes.spines.right": False, "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.6,
                     "axes.axisbelow": True, "legend.frameon": False, "savefig.dpi": 220, "savefig.bbox": "tight"})


def save(fig, name):
    os.makedirs(OUT, exist_ok=True)
    fig.savefig(os.path.join(OUT, name), facecolor="white")
    plt.close(fig)
    print("ghi", os.path.relpath(os.path.join(OUT, name), ROOT))


def md_rows(path):
    """Các dòng bảng markdown → list dict theo tiêu đề."""
    rows, head = [], None
    for line in open(path, encoding="utf-8"):
        if not line.startswith("|") or line.startswith("|---"):
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if head is None:
            head = cells
        else:
            rows.append(dict(zip(head, cells)))
    return rows


# ---------- 1. |Δlogit| theo quyết định ----------
STEPS = [("D18 DNS6", "D18: DNS AAAA trả NODATA"), ("D18 quảng bá", "D18: chép gói quảng bá (đã bỏ)"),
         ("D18 ARM hàng xóm", "D18: ARM bỏ máy hàng xóm"), ("D18 x86 3 máy", "D18: x86 3 máy thay 1 máy (đã bỏ)"),
         ("D20 NTP_OFF", "D20: x86 tắt sysntpd, lần 1"), ("D20 NTP_OFF r2", "D20: lần 2"), ("D20 NTP_OFF r3", "D20: lần 3"),
         ("nhiễu DNS6 2→3", "Nhiễu chạy lại (x86, cùng cấu hình)"), ("nhiễu off 2→3", "Nhiễu chạy lại (x86, tắt NTP)")]


def fig_dlogit():
    d = os.path.join(EXP, "ruler_nosar_20261102")
    src = {"strace": md_rows(os.path.join(d, "paired_nosar.md")), "sar": md_rows(os.path.join(d, "paired_e9.md")),
           "pcap": md_rows(os.path.join(d, "paired_nosar.md"))}
    title = {"strace": "strace sau 119 dòng (thước 2)", "sar": "sar (E9)", "pcap": "pcap (cả 2 thước)"}
    labels = []
    for key, lab in STEPS:
        for chip in ["arm", "mips", "mipsel", "x86"]:
            if any(r["Quyết định"] == key and r["Chip"] == chip for r in src["pcap"]):
                labels.append((key, chip, f"{lab} · {chip.upper() if chip != 'x86' else 'x86'}"))
    fig, axes = plt.subplots(1, 3, figsize=(7.4, 0.26 * len(labels) + 1.2), sharey=True)
    y = np.arange(len(labels))[::-1]
    for ax, mod in zip(axes, ["strace", "sar", "pcap"]):
        for yi, (key, chip, _) in zip(y, labels):
            r = next((r for r in src[mod] if r["Quyết định"] == key and r["Chip"] == chip and r["Nguồn"] == mod), None)
            if r is None:
                continue
            lo, hi = [float(x) for x in r["CI95"].strip("[]").split(",")]
            g = float(r["Giảm"])
            noise = key.startswith("nhiễu")
            c = MUTED if noise else (DS if lo > 0 else ("#e34948" if hi < 0 else "#9a9893"))
            ax.plot([lo, hi], [yi, yi], color=c, lw=2, solid_capstyle="round")
            ax.plot(g, yi, "o", ms=5, color=c, mec="white", mew=1)
        ax.axvline(0, color=INK, lw=0.8)
        ax.set_title(title[mod], fontsize=10, color=INK)
        ax.grid(axis="y", visible=False)
    axes[0].set_yticks(y, [lab for *_, lab in labels], fontsize=8.5)
    axes[1].set_xlabel("|Δlogit| giảm (mốc − mới), CI95  →  dương = sandbox giống dataset hơn")
    fig.text(0.99, -0.01, "xanh: CI95 > 0 (tốt hơn) · đỏ: CI95 < 0 (kém hơn) · xám nhạt: chưa chắc · xám đậm: nhiễu chạy lại",
             ha="right", fontsize=8, color=MUTED)
    save(fig, "dlogit_steps.png")


# ---------- 2. histogram sandbox vs dataset ----------
FEATS = [("pcap", "Telnet", "pcap: Telnet (tỉ lệ gói)"), ("pcap", "TCP", "pcap: TCP (tỉ lệ gói)"),
         ("pcap", "IAT", "pcap: IAT, log10"), ("sar", "network_net_sock_tcpsck", "sar: số socket TCP"),
         ("sar", "memory_dirty", "sar: memory dirty, log10(1 + kB)"), ("sar", "disk_0_await", "sar: disk await, log10(1 + ms)")]
LOG = {"memory_dirty", "disk_0_await"}          # vẽ log10(1 + x) (IAT: log10); KS-D tính trên giá trị gốc
SHARE, COUNT = {"Telnet", "TCP"}, {"network_net_sock_tcpsck"}
DIRS = {"ARM": "arm_malware", "MIPS": "mips_malware_nb", "MIPSEL": "mipsel_malware_nb", "x86": "x86_malware_1vm"}


def fig_hist():
    import duckdb
    import config as cfg
    import stream_features as SF
    norm = lambda c: re.sub(r"[^0-9A-Za-z]+", "_", c).strip("_")
    split = json.load(open(cfg.OFFLINE_SPLIT_PATH, encoding="utf-8"))
    seen = set(split["train"]) | set(split["val"])
    ds_root, vals = cfg.DATASET_ROOT, {(m, c): {"ds": [], "sb": []} for m, c, _ in FEATS}
    runs = os.path.join(ROOT, "outputs", "results", "sandbox", "20261102", "runs")
    for chip, d in DIRS.items():
        p = os.path.join(runs, d, chip.lower(), "sar.parquet")
        hs = {h for (h,) in duckdb.sql(f"SELECT DISTINCT Hash FROM '{p}'").fetchall()} & seen
        for side, root in (("ds", ds_root), ("sb", os.path.join(runs, d))):
            cfg.DATASET_ROOT = root
            try:
                for m in ("sar", "pcap"):
                    for df in SF.load_runs(m, chip, hs, max_rows=50 if m == "pcap" else None).values():
                        if m == "sar":
                            df = df[df["sec"] < 120]
                        for c in df.columns:
                            if (m, norm(c)) in vals:
                                vals[(m, norm(c))][side].append(df[c].to_numpy(dtype=float))
            finally:
                cfg.DATASET_ROOT = ds_root
    fig, axes = plt.subplots(2, 3, figsize=(7.4, 4.6))
    for ax, (m, c, lab) in zip(axes.flat, FEATS):
        a = {s: np.concatenate(v[s]) for s, v in [(k, vals[(m, c)]) for k in ("ds", "sb")]}
        a = {s: x[np.isfinite(x)] for s, x in a.items()}
        ks = ks_2samp(a["sb"], a["ds"]).statistic
        if c in LOG:
            a = {s: np.log10(1 + np.clip(x, 0, None)) for s, x in a.items()}
        elif c == "IAT":
            a = {s: np.log10(np.clip(x, 1e-6, None)) for s, x in a.items()}
        if c in SHARE:                    # tỉ lệ gói trong cửa sổ 10 gói: bước 0,1
            bins = np.linspace(-0.05, 1.05, 12)
        elif c in COUNT:
            bins = np.arange(-0.5, np.percentile(np.concatenate(list(a.values())), 99) + 1.5, 1)
        else:
            lo, hi = np.percentile(np.concatenate(list(a.values())), [1, 99])
            bins = np.linspace(lo, hi, 40)
        for s, col, name in (("ds", DS, "Dataset CIC"), ("sb", SB, "Sandbox (D18 / D20)")):
            w = np.full(len(a[s]), 1 / len(a[s]))
            ax.hist(np.clip(a[s], bins[0], bins[-1]), bins=bins, weights=w, histtype="step", lw=1.8, color=col, label=name)
        ax.set_title(f"{lab}\nKS-D = {ks:.2f}", fontsize=9.5, color=INK)
        ax.tick_params(labelsize=8)
    axes[0, 0].set_ylabel("tỉ lệ dòng")
    axes[1, 0].set_ylabel("tỉ lệ dòng")
    h, l = axes[0, 0].get_legend_handles_labels()
    fig.legend(h, l, loc="upper center", ncol=2, bbox_to_anchor=(0.5, 1.03))
    fig.tight_layout(rect=(0, 0, 1, 0.97))
    save(fig, "hist_vs_dataset.png")


# ---------- 3. chạy sống: thời gian tới báo động đầu tiên ----------
def fig_live():
    fam = {r["Hash"]: r["MalwareFamily"] for r in csv.DictReader(open(os.path.join(ROOT, "outputs", "results", "hash_list.csv")))}
    path = os.path.join(ROOT, "outputs", "results", "sandbox", "20261103", "live", "live_20261103_111349.jsonl")
    first, meta = {}, {}
    for line in open(path, encoding="utf8"):
        j = json.loads(line)
        kind = "benign" if j["kind"] == "benign" else ("mirai" if fam.get(j["sha256"]) == "Mirai" else "other")
        meta[j["run_id"]] = ({"arm": "ARM", "mips": "MIPS", "mipsel": "MIPSEL", "x86": "x86"}[j["chip"]], kind)
        if "any" in (j.get("alarm") or []):
            first[j["run_id"]] = min(first.get(j["run_id"], j["t_s"]), j["t_s"])
    fig, axes = plt.subplots(1, 2, figsize=(7.4, 3.0), sharey=True)
    tmax = 5 * np.ceil(max(first.values()) / 5) + 5
    t = np.linspace(0, tmax, 1001)
    for ax, kind, name in ((axes[0], "mirai", "Mirai"), (axes[1], "benign", "Lành tính (báo nhầm)")):
        ends = {}
        for chip in CHIPS:
            ids = [i for i, m in meta.items() if m == (chip, kind)]
            ts = np.array([first[i] for i in ids if i in first])
            y = [(ts <= x).sum() / len(ids) for x in t]
            ax.step(t, y, where="post", lw=2, color=COL[chip], label=chip)
            ends.setdefault(round(y[-1], 3), []).append(f"{chip} {len(ts)}/{len(ids)}")
        prev = 9.0
        for yv, labs in sorted(ends.items(), reverse=True):   # đầu đường trùng / sát nhau: gộp và đẩy xuống
            y0 = min(yv, prev - 0.075 * (len(labs) + 1) / 2)
            ax.text(tmax + 2, y0, "\n".join(labs), fontsize=8, color=INK, va="center")
            prev = y0 - 0.075 * (len(labs) - 1) / 2
        ax.axvline(10, color=MUTED, lw=0.8, ls="--")
        ax.text(10.8, 0.03, "10 s", fontsize=8, color=MUTED)
        ax.set_title(name, fontsize=10, color=INK)
        ax.set_xlabel("giây từ lúc gửi lệnh chạy mẫu (giờ Ubuntu)")
        ax.set_xlim(0, tmax)
    axes[0].set_ylabel("tỉ lệ lần chạy đã có báo động")
    axes[0].set_ylim(0, 1.02)
    fig.legend(*axes[0].get_legend_handles_labels(), loc="upper center", ncol=4, bbox_to_anchor=(0.5, 1.07))
    fig.tight_layout(rect=(0, 0, 0.9, 0.98), w_pad=5)
    save(fig, "live_time_to_alarm.png")


# ---------- 4. lành tính bị báo nhầm theo chương trình qua 3 phiên ----------
def fig_benign():
    def replay(path):
        out = {}
        for r in csv.DictReader(open(path, encoding="utf-8")):
            if r["kind"] == "benign":
                out[r["run_id"].split("/")[1][:8]] = (r["chip"], r["alarm_any"] == "True")
        return out
    s1 = replay(os.path.join(ROOT, "outputs", "results", "realtime", "sandbox_live_20261029_runs.csv"))
    s2 = replay(os.path.join(HERE, "replay_benign_20261102_runs.csv"))
    s3 = {}
    for line in open(os.path.join(ROOT, "outputs", "results", "sandbox", "20261103", "live", "live_20261103_111349.jsonl"), encoding="utf8"):
        j = json.loads(line)
        if j["kind"] == "benign":
            h = j["sha256"][:8]
            s3[h] = s3.get(h, False) or "any" in (j.get("alarm") or [])
    sess = [("29/10\nD17, phát lại", s1), ("2/11\nD18, phát lại", s2), ("3/11\nD18, sống", s3)]
    order = {c: i for i, c in enumerate(CHIPS)}
    hs = sorted(s1, key=lambda h: (order[s1[h][0]], h))
    hit = lambda s, h: (s[h][1] if isinstance(s[h], tuple) else s[h]) if h in s else None
    shown = [h for h in hs if any(hit(s, h) for _, s in sess)]
    fig, ax = plt.subplots(figsize=(4.6, 0.3 * len(shown) + 1.1))
    for yi, h in enumerate(shown[::-1]):
        for xi, (_, s) in enumerate(sess):
            v = hit(s, h)
            ax.add_patch(plt.Rectangle((xi + 0.06, yi + 0.08), 0.88, 0.84, color="#1c5cab" if v else "#efeeea", lw=0))
    ax.set_xlim(0, len(sess))
    ax.set_ylim(0, len(shown))
    ax.set_xticks([i + 0.5 for i in range(len(sess))], [n for n, _ in sess], fontsize=9)
    ax.xaxis.tick_top()
    ax.set_yticks([i + 0.5 for i in range(len(shown))], [f"{s1[h][0]} · {h}" for h in shown[::-1]], fontsize=8.5,
                  family="monospace")
    ax.grid(False)
    for sp in ax.spines.values():
        sp.set_visible(False)
    ax.tick_params(length=0)
    tot = " · ".join(f"{n.split(chr(10))[0]}: {sum(bool(hit(s, h)) for h in hs)}/{len(hs)}" for n, s in sess)
    ax.set_xlabel(f"ô đậm = có báo nhầm (luật any). Tổng {tot}.\n{len(hs) - len(shown)} chương trình còn lại không bị báo ở cả 3 phiên.",
                  fontsize=8, color=MUTED)
    save(fig, "benign_by_hash.png")


if __name__ == "__main__":
    fig_dlogit()
    fig_live()
    fig_benign()
    fig_hist()
