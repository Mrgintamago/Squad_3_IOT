"""Vẽ các hình mới cho báo cáo BCDK_A03 (sơ đồ + biểu đồ từ số liệu thật của repo)."""
import csv
import json
import os
import sys
from collections import defaultdict

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import FancyBboxPatch, Rectangle

REPO = "/home/user/Squad_3_IOT"
OUT = sys.argv[1] if len(sys.argv) > 1 else "figs"
os.makedirs(OUT, exist_ok=True)

SERIF = "Liberation Serif"
SANS = "Inter"
INK = "#191919"
INK2 = "#666666"
GRID = "#e6e6e6"
BLUE = "#257de0"      # lành tính / chuỗi 1
ORANGE = "#f47230"    # Mirai / chuỗi 2
AQUA = "#00b894"
RED = "#ec4647"
FILL = "#f2f2f2"
FILL2 = "#e4eefb"
FILL3 = "#fde9df"

plt.rcParams.update({"font.family": SERIF, "font.size": 11, "axes.edgecolor": INK, "text.color": INK,
                     "axes.labelcolor": INK, "xtick.color": INK, "ytick.color": INK, "svg.fonttype": "none"})


def save(fig, name):
    fig.savefig(os.path.join(OUT, name), dpi=220, bbox_inches="tight", facecolor="white")
    plt.close(fig)
    print("saved", name)


def box(ax, x, y, w, h, title=None, body=None, fc=FILL, ec=INK, lw=1.0, ts=11.5, bs=10, dashed=False,
        align="center", round_=True):
    style = "round,pad=0,rounding_size=0.12" if round_ else "square,pad=0"
    ax.add_patch(FancyBboxPatch((x, y), w, h, boxstyle=style, fc=fc, ec=ec, lw=lw,
                                ls="--" if dashed else "-"))
    cx = x + w / 2 if align == "center" else x + 0.15
    if title and body:
        ax.text(cx, y + h * 0.66, title, ha=align, va="center", fontsize=ts, weight="bold")
        ax.text(cx, y + h * 0.30, body, ha=align, va="center", fontsize=bs, color=INK, linespacing=1.25)
    elif title:
        ax.text(cx, y + h / 2, title, ha=align, va="center", fontsize=ts, weight="bold", linespacing=1.2)
    elif body:
        ax.text(cx, y + h / 2, body, ha=align, va="center", fontsize=bs, linespacing=1.25)


def arrow(ax, x1, y1, x2, y2, text=None, color=INK, ts=9.5, off=(0, 0.12), lw=1.3):
    ax.annotate("", xy=(x2, y2), xytext=(x1, y1),
                arrowprops=dict(arrowstyle="-|>", color=color, lw=lw, mutation_scale=13, shrinkA=0, shrinkB=0))
    if text:
        ax.text((x1 + x2) / 2 + off[0], (y1 + y2) / 2 + off[1], text, ha="center", va="bottom", fontsize=ts,
                color=INK2, style="italic")


def canvas(w, h, figw):
    fig, ax = plt.subplots(figsize=(figw, figw * h / w))
    ax.set_xlim(0, w)
    ax.set_ylim(0, h)
    ax.axis("off")
    return fig, ax


# ---------------------------------------------------------------- Hình 2.1: tổng quan hai luồng
def fig_overview():
    fig, ax = canvas(20, 9.2, 10)
    ax.text(0.1, 8.85, "2.1  Mô hình offline (học trên bộ dữ liệu CIC)", fontsize=12, weight="bold", va="center")
    ax.text(0.1, 4.25, "2.2  Mô hình online (chạy trong phòng lab)", fontsize=12, weight="bold", va="center")
    top = [("Dữ liệu CIC", "12 tệp parquet\n4 kiến trúc × 3 nguồn"),
           ("Làm sạch", "bỏ hash thiếu nguồn,\ngộp tên syscall"),
           ("Bảng đặc trưng", "1 dòng = 1 hash\nmean, std, max"),
           ("Huấn luyện", "4 bài toán\n6 mô hình"),
           ("SHAP và chọn\nđặc trưng", "")]
    bot = [("Lab giả lập", "máy IoT QEMU\nchạy mẫu thật"),
           ("Bộ thu thập", "đọc log trong RAM,\ngửi NDJSON"),
           ("Máy biên", "đặc trưng\ncộng dồn"),
           ("16 mô hình\ntheo mốc", "điểm → π"),
           ("Quyết định", "π ≤ α thì\nbáo động")]
    w, h, gap = 3.3, 2.5, 0.8
    for row, items, y, fc in ((0, top, 5.6, FILL), (1, bot, 1.0, FILL2)):
        for i, (t, b) in enumerate(items):
            x = 0.1 + i * (w + gap)
            if b:
                box(ax, x, y, w, h, t, b, fc=fc)
            else:
                box(ax, x, y, w, h, t, None, fc=fc)
            if i < len(items) - 1:
                arrow(ax, x + w, y + h / 2, x + w + gap, y + h / 2)
    # bài học đi xuống
    xl = 0.1 + 4 * (w + gap) + w / 2
    arrow(ax, xl, 5.6, xl, 3.5)
    ax.text(xl - 0.15, 4.55, "bài học: bỏ sar,\nbỏ 100 syscall đầu\n(bộ bo100_nosar)", ha="right", va="center",
            fontsize=9.5, color=INK2, style="italic")
    xm = 0.1 + 3 * (w + gap) + w / 2
    ax.annotate("", xy=(xm, 3.5), xytext=(0.1 + 3 * (w + gap) + w / 2, 5.6),
                arrowprops=dict(arrowstyle="-|>", color=INK2, lw=1.1, ls="--", mutation_scale=12))
    ax.text(xm + 0.15, 4.55, "mô hình\nhọc sẵn", ha="left", va="center", fontsize=9.5, color=INK2, style="italic")
    save(fig, "h_overview.png")


# ---------------------------------------------------------------- Hình 2.2: cấu trúc dữ liệu thô
def fig_structure():
    fig, ax = canvas(22, 9.6, 10)
    # cây thư mục
    box(ax, 0.1, 0.2, 6.0, 9.2, None, None, fc="white", dashed=True)
    ax.text(0.4, 9.0, "dataset/", fontsize=11.5, weight="bold", family="Liberation Mono")
    y = 8.35
    for arch in ("arm", "mips", "mipsel", "x86"):
        ax.text(0.8, y, arch + "/", fontsize=11, weight="bold", family="Liberation Mono")
        y -= 0.5
        for f in ("strace.parquet", "sar.parquet", "pcap.parquet"):
            hl = arch == "mips" and f == "strace.parquet"
            ax.text(1.4, y, f, fontsize=10, family="Liberation Mono", color=ORANGE if hl else INK,
                    weight="bold" if hl else "normal")
            y -= 0.42
        y -= 0.12
    # khối hash
    x0, w = 8.3, 6.2
    ax.text(x0 + w / 2, 9.05, "mips/strace.parquet (khoảng 30 triệu dòng)", ha="center", fontsize=11, weight="bold")
    blocks = [("…", None, 0.7, "white"),
              ("ab5ad1c7…  Benign", "dòng 22.091.023 → 22.095.818", 1.55, FILL),
              ("ab6c9f36…  Mirai", "dòng 22.095.819 → 22.097.979\n(2.161 dòng)", 2.3, FILL3),
              ("ab83fd68…  Benign", "dòng 22.097.980 → 22.101.517", 1.55, FILL),
              ("…", None, 0.7, "white")]
    yy = 8.6
    for t, b, h, fc in blocks:
        yy -= h
        box(ax, x0, yy, w, h, t, b, fc=fc, ts=11 if b else 12, bs=9.5, round_=False)
    arrow(ax, 4.9, 6.84, x0 - 0.1, 6.0)
    # chú thích bên phải
    notes = ["Dòng của một hash nằm liền nhau",
             "Mỗi hash chỉ thuộc 1 kiến trúc",
             "3 tệp nối với nhau bằng cột Hash",
             "Cột chung: Hash, MalwareFamily, Arch"]
    for i, n in enumerate(notes):
        ax.text(x0 + w + 0.5, 7.6 - i * 0.95, "•  " + n, fontsize=10.5, va="center")
    ax.text(x0 + w + 0.5, 2.6, "Cùng hash ab6c9f36… ở 3 tệp:\n  strace  2.161 dòng\n  sar          91 dòng\n"
            "  pcap        51 dòng", fontsize=10.5, va="center", family=SERIF, linespacing=1.35)
    save(fig, "h_structure.png")


# ---------------------------------------------------------------- Hình 2.3: nhiều dòng thành 1 dòng
def fig_aggregate():
    fig, ax = canvas(24, 8.6, 10.5)
    rows = [["0", "0"], ["0", "0"], ["0", "0"], ["0", "0"], ["1", "0"], ["…", "…"], ["0", "0"]]
    x0, y0, cw, rh = 0.2, 6.6, 1.7, 0.55
    ax.text(x0 + cw, 7.75, "strace của hash ab6c9f36…\n(2.161 dòng)", ha="center", fontsize=10.5, weight="bold")
    for j, hname in enumerate(["Call_socket", "Call_read"]):
        box(ax, x0 + j * cw, y0, cw, rh, None, hname, fc=FILL, round_=False, bs=9)
    for i, r in enumerate(rows):
        for j, v in enumerate(r):
            box(ax, x0 + j * cw, y0 - (i + 1) * rh, cw, rh, None, v, fc="white", round_=False, bs=10)
    arrow(ax, 3.8, 4.7, 4.7, 4.7)
    ax.text(7.05, 7.4, "1 cột → 3 đặc trưng", ha="center", fontsize=10.5, weight="bold")
    for i, (s_, v) in enumerate([("mean", "0,18"), ("std", "0,46"), ("max", "2")]):
        box(ax, 4.8, 5.6 - i * 0.95, 4.5, 0.75, None, f"socket_{s_} = {v}", fc=FILL3, bs=10)
    arrow(ax, 9.45, 4.7, 10.35, 4.7)
    ax.text(13.05, 7.4, "Làm cho mọi cột (× 3)", ha="center", fontsize=10.5, weight="bold")
    for i, t in enumerate(["strace: 133 × 3 = 399", "sar: khoảng 500 × 3 = 1.500", "pcap: 39 × 3 = 117"]):
        box(ax, 10.45, 5.6 - i * 0.95, 5.2, 0.75, None, t, fc=FILL, bs=10)
    ax.text(13.05, 2.55, "Tổng: 2.016 đặc trưng", ha="center", fontsize=11, weight="bold")
    arrow(ax, 15.8, 4.7, 17.4, 4.7)
    mx, my, mw, mh = 18.6, 1.3, 5.0, 5.6
    ax.add_patch(Rectangle((mx, my), mw - 0.8, mh, fc=FILL2, ec=INK, lw=1))
    ax.add_patch(Rectangle((mx + mw - 0.8, my), 0.8, mh, fc=FILL3, ec=INK, lw=1))
    for k in range(1, 8):
        ax.plot([mx, mx + mw], [my + k * mh / 8] * 2, color="white", lw=1.2)
    ax.text(mx + (mw - 0.8) / 2, my + mh / 2, "2.016 cột\nđặc trưng", ha="center", va="center", fontsize=10.5)
    ax.text(mx + mw - 0.4, my + mh / 2, "nhãn", ha="center", va="center", fontsize=10, rotation=90)
    ax.text(mx + mw / 2, my + mh + 0.35, "Đầu vào mô hình", ha="center", fontsize=11, weight="bold")
    ax.text(mx - 0.25, my + mh / 2, "17.023 dòng = 17.023 hash", ha="right", va="center", fontsize=9.5,
            color=INK2, rotation=90)
    ax.text(mx + mw / 2, my - 0.45, "4 kiến trúc xếp chồng theo dòng", ha="center", fontsize=9.5, color=INK2,
            style="italic")
    save(fig, "h_aggregate.png")


def fig_funnel():
    fig, ax = canvas(20, 11.4, 9.5)
    steps = [("2.016 cột", ["toàn bộ đặc trưng (strace + sar + pcap)"], 19.4, FILL),
             ("1.558 cột", ["bỏ cột hằng và cột toàn giá trị thiếu (chỉ xét tập huấn luyện)"], 18.0, FILL),
             ("Xếp hạng đồng thuận", ["3 cách xếp hạng × 5 phần dữ liệu → lấy thứ hạng trung bình;",
                                      "bỏ cột gần trùng nhau (tương quan > 0,95)"], 16.6, FILL),
             ("K* = 100 cột", ["thử K = 5, 10, 20 … trên tập kiểm định;",
                               "lấy K nhỏ nhất kém K tốt nhất không quá 0,01"], 15.2, FILL2),
             ("Kiểm tra trên kiến trúc chưa thấy", ["giữ ARM làm test: macro-F1 chỉ 0,276, báo nhầm 89% lành tính",
                                                    "→ bộ cột dựa vào dấu vết môi trường"], 13.8, FILL3)]
    y = 11.3
    for i, (t, body, w, fc) in enumerate(steps):
        h = 1.25 + 0.42 * len(body)
        y -= h
        x = (20 - w) / 2
        ax.add_patch(FancyBboxPatch((x, y), w, h, boxstyle="round,pad=0,rounding_size=0.12", fc=fc, ec=INK, lw=1))
        ax.text(10, y + h - 0.42, t, ha="center", va="center", fontsize=11.5, weight="bold")
        for k, line in enumerate(body):
            ax.text(10, y + h - 0.95 - 0.42 * k, line, ha="center", va="center", fontsize=10)
        if i < len(steps) - 1:
            arrow(ax, 10, y, 10, y - 0.3)
            y -= 0.3
    save(fig, "h_funnel.png")


# ---------------------------------------------------------------- Hình 2.7: mốc + 1 lần chạy sống
def load_live():
    path = os.path.join(REPO, "outputs/results/sandbox/20261103/live/live_20261103_111349.jsonl")
    return [json.loads(l) for l in open(path, encoding="utf8")]


def fig_horizon(live):
    rid = "mipsel-2-20261103052117-001b26c1"
    v = {(j["source"], j["h"]): j for j in live if j["run_id"] == rid}
    fig, ax = canvas(20, 6.0, 10)
    ax.set_ylim(-0.1, 6.0)
    lanes = [("strace", [1, 2, 5, 10, 20, 50, 100, 200, 500, 1000], 3.7, "syscall (sau 100 syscall đầu)"),
             ("pcap", [1, 2, 5, 10, 20, 50], 0.9, "bản ghi pcap (10 gói)")]
    for src, grid, y, lab in lanes:
        ax.text(0.1, y + 1.65, f"Nguồn {src}: {len(grid)} mô hình, mốc tính theo {lab}", fontsize=10.5,
                weight="bold")
        bw = 1.62 if src == "strace" else 1.62
        for i, h in enumerate(grid):
            j = v.get((src, h))
            alarm = j is not None and "any" in (j.get("alarm") or [])
            fc = FILL3 if alarm else (FILL2 if j else "white")
            ec = RED if alarm else INK
            x = 0.1 + i * (bw + 0.33)
            ax.add_patch(FancyBboxPatch((x, y), bw, 1.25, boxstyle="round,pad=0,rounding_size=0.1", fc=fc, ec=ec,
                                        lw=1.8 if alarm else 0.9))
            ax.text(x + bw / 2, y + 0.92, f"mốc {h}", ha="center", fontsize=10, weight="bold")
            if j:
                ax.text(x + bw / 2, y + 0.52, f"t = {j['t_s']:.1f} s", ha="center", fontsize=9)
                pi = j["pi"]
                ax.text(x + bw / 2, y + 0.18, f"π = {pi:.4f}".replace(".", ","), ha="center", fontsize=9,
                        color=RED if pi <= 0.0013404825737265414 else INK)
    ax.text(0.1, 0.35, "Ô viền đỏ: lần chấm đầu tiên có π ≤ α = 0,0013 → báo động ở giây 4,4 (mốc pcap 2). "
            "Chữ đỏ: π ≤ α.", fontsize=10, color=RED, va="center")
    save(fig, "h_horizon.png")


# ---------------------------------------------------------------- Hình 2.8: π nhỏ nhất mỗi lần chạy + α
def fig_pi():
    import numpy as np
    rows = list(csv.DictReader(open(os.path.join(REPO, "outputs/results/offline/persist/val_runs.csv"))))
    alpha = 0.0013404825737265414
    cut = 0.00125   # min_pi lưu 4 chữ số: 0,0013 là đúng bậc 2/1.492 nên không báo
    data = {y: np.array([float(r["min_pi"]) for r in rows if r["y"] == y]) for y in ("Benign", "Mirai")}
    fig, ax = plt.subplots(figsize=(9.5, 3.9))
    bins = np.logspace(np.log10(5e-4), 0, 34)
    for y, c, lab in (("Benign", BLUE, "Lành tính"), ("Mirai", ORANGE, "Mirai")):
        d = data[y]
        n = len(d)
        k = int((d < cut).sum())
        ax.hist(d, bins=bins, color=c, alpha=0.55 if y == "Benign" else 0.65, label=f"{lab} ({n:,} lần chạy)"
                .replace(",", "."), edgecolor="white", lw=0.6)
        print(y, n, k)
    ax.set_xscale("log")
    ax.axvline(alpha, color=RED, lw=1.8)
    ax.text(alpha * 1.12, ax.get_ylim()[1] * 0.93, "α = 0,0013", color=RED, fontsize=11, weight="bold",
            va="top", family=SANS)
    kb = int((data["Benign"] < cut).sum())
    km = int((data["Mirai"] < cut).sum())
    ax.text(alpha * 1.12, ax.get_ylim()[1] * 0.80,
            f"Bên trái vạch (báo động):\nlành tính {kb}/{len(data['Benign']):,} = {kb/len(data['Benign'])*100:.2f}%\n"
            f"Mirai {km:,}/{len(data['Mirai']):,} = {km/len(data['Mirai'])*100:.1f}%".replace(",", "X")
            .replace(".", ",").replace("X", "."), fontsize=9.5, va="top", family=SANS, color=INK)
    ax.set_xlabel("π nhỏ nhất của lần chạy (thang log)", family=SANS)
    ax.set_ylabel("Số lần chạy", family=SANS)
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)
    ax.grid(axis="y", color=GRID, lw=0.8)
    ax.set_axisbelow(True)
    ax.tick_params(labelsize=9.5)
    for t in ax.get_xticklabels() + ax.get_yticklabels():
        t.set_family(SANS)
    ax.legend(frameon=False, prop={"family": SANS, "size": 9.5}, loc="upper right")
    save(fig, "h_pi_alpha.png")


# ---------------------------------------------------------------- Hình 2.9: lab
def fig_lab():
    fig, ax = canvas(20, 12.2, 10)
    # laptop
    ax.set_ylim(1.2, 12.2)
    box(ax, 0.1, 1.3, 19.8, 10.8, None, None, fc="white", round_=True)
    ax.text(0.4, 11.65, "Laptop của nhóm (Windows)", fontsize=12, weight="bold")
    # ubuntu
    box(ax, 0.4, 1.6, 13.4, 9.7, None, None, fc="#fafafa", dashed=True)
    ax.text(0.7, 10.85, "Máy ảo Ubuntu (VMware) – không ra Internet", fontsize=11.5, weight="bold")
    archs = ["ARM", "MIPS", "MIPSEL", "x86"]
    for i, a in enumerate(archs):
        y = 8.6 - i * 2.2
        box(ax, 0.8, y, 4.0, 1.8, f"QEMU {a}", "firmware OpenWrt của CIC\nstrace + sar trong máy", fc=FILL2,
            ts=11, bs=9)
        box(ax, 5.4, y, 3.1, 1.8, "Mạng riêng", "tap0, br0, tshark\nDNS giả, INetSim", fc=FILL, ts=10.5, bs=9)
        arrow(ax, 4.8, y + 0.9, 5.4, y + 0.9)
        ax.annotate("", xy=(4.8, y + 0.9), xytext=(5.4, y + 0.9),
                    arrowprops=dict(arrowstyle="-|>", color=INK, lw=1.3, mutation_scale=13))
        ax.plot([8.5, 9.0], [y + 0.9, y + 0.9], color=INK, lw=1.2)
    ax.plot([9.0, 9.0], [8.6 - 3 * 2.2 + 0.9, 8.6 + 0.9], color=INK, lw=1.2)
    box(ax, 9.6, 6.3, 3.9, 3.6, "Bộ thu thập", "đọc strace, sar trong\nRAM của tiến trình\nQEMU; lấy cửa sổ\n"
        "10 gói từ tshark", fc=FILL, ts=11, bs=9.2)
    arrow(ax, 9.0, 8.1, 9.6, 8.1)
    box(ax, 9.6, 2.2, 3.9, 2.9, "Đóng gói NDJSON", "mỗi dòng = 1 sự kiện\n(strace, sar,\npcap_window …)", fc=FILL,
        ts=11, bs=9.2)
    arrow(ax, 11.55, 6.3, 11.55, 5.1)
    # máy biên trên laptop
    box(ax, 14.6, 2.2, 5.0, 5.6, "Máy biên (live.py)", "1 tiến trình, 1 luồng\n16 mô hình theo mốc\n+ ngưỡng α\n\n"
        "báo động hiện ngay\ntrên màn hình", fc=FILL3, ts=11.5, bs=9.5)
    arrow(ax, 13.5, 3.65, 14.6, 3.65)
    ax.text(14.05, 3.45, "SSH\ncổng\n9900", ha="center", va="top", fontsize=9, color=INK2,
            style="italic")
    box(ax, 14.6, 8.6, 5.0, 2.4, "Mẫu cần chạy", "mã độc (hash của CIC)\nvà chương trình lành tính", fc="white",
        ts=10.5, bs=9)
    ax.annotate("", xy=(13.8, 9.8), xytext=(14.6, 9.8),
                arrowprops=dict(arrowstyle="-|>", color=INK, lw=1.3, mutation_scale=13))
    save(fig, "h_lab.png")


# ---------------------------------------------------------------- Hình 2.10: luồng xử lý máy biên
def fig_edge():
    fig, ax = canvas(20, 5.2, 10)
    steps = [("Nhận sự kiện", "1 dòng NDJSON\ncó run_id"),
             ("Cập nhật", "mean, std, max\ncộng dồn của\nlần chạy đó"),
             ("Chạm mốc?", "đủ N syscall\nhoặc N bản ghi\npcap"),
             ("Gọi mô hình", "mô hình của\nđúng mốc đó\n→ điểm"),
             ("Đổi ra π", "so với điểm lành\ntính kiểm định\ncùng mốc"),
             ("π ≤ α ?", "có: BÁO ĐỘNG\nkhông: chờ\nmốc sau")]
    w, gap = 2.75, 0.6
    for i, (t, b) in enumerate(steps):
        x = 0.1 + i * (w + gap)
        box(ax, x, 1.2, w, 3.0, t, b, fc=FILL3 if i == 5 else FILL, ts=11, bs=9.3)
        if i < len(steps) - 1:
            arrow(ax, x + w, 2.7, x + w + gap, 2.7)
    ax.text(10, 0.45, "Không chạm mốc thì chỉ cập nhật rồi đọc sự kiện tiếp theo. Mỗi lần chấm mất khoảng 1 ms.",
            ha="center", fontsize=10, color=INK2, style="italic")
    save(fig, "h_edge.png")


# ---------------------------------------------------------------- Hình 3.4: macro-F1 theo mốc strace
def fig_early():
    rows = list(csv.DictReader(open(os.path.join(REPO, "outputs/results/offline/early/horizon_family.csv"))))
    pts = [(float(r["horizon"]), float(r["macro_f1"])) for r in rows if r["source"] == "strace"
           and r["model"] == "prefix"]
    full = next(float(r["macro_f1"]) for r in rows if r["source"] == "strace" and r["model"] == "full")
    fig, ax = plt.subplots(figsize=(8.5, 3.4))
    xs, ys = zip(*pts)
    ax.plot(xs, ys, color=BLUE, lw=2, marker="o", ms=6, mec="white", mew=1.5)
    ax.axhline(full, color=INK2, lw=1.2, ls="--")
    ax.text(1.05, full + 0.02, f"cả lần chạy: {full:.3f}".replace(".", ","), color=INK2, fontsize=9.5, family=SANS)
    for x, y in pts:
        if x in (2, 10, 50, 200, 1000):
            dy = -0.075 if x == 1000 else 0.035
            ax.text(x, y + dy, f"{y:.2f}".replace(".", ","), ha="center", fontsize=9, family=SANS)
    ax.set_xscale("log")
    ax.set_xticks(xs)
    ax.set_xticklabels([f"{int(x):,}".replace(",", ".") for x in xs])
    ax.set_ylim(0, 0.9)
    ax.set_xlabel("Số syscall đầu tiên mô hình được nhìn thấy (thang log)", family=SANS)
    ax.set_ylabel("Macro-F1 (bài toán 5 lớp, test)", family=SANS)
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)
    ax.grid(axis="y", color=GRID, lw=0.8)
    ax.set_axisbelow(True)
    for t in ax.get_xticklabels() + ax.get_yticklabels():
        t.set_family(SANS)
        t.set_fontsize(9.5)
    save(fig, "h_early.png")


# ---------------------------------------------------------------- Hình 3.5: % Mirai bị phát hiện theo thời gian
def fig_ttd(live):
    import numpy as np
    fam = {r["Hash"]: r["MalwareFamily"] for r in csv.DictReader(open(os.path.join(REPO, "outputs/results/hash_list.csv")))}
    first, runs = {}, {}
    for j in live:
        if j["kind"] == "benign" or fam.get(j["sha256"]) != "Mirai":
            continue
        runs[j["run_id"]] = 1
        if "any" in (j.get("alarm") or []):
            first[j["run_id"]] = min(first.get(j["run_id"], 1e9), j["t_s"])
    n = len(runs)
    t = np.sort(np.array(list(first.values())))
    # phát lại tập kiểm định (bo100_nosar, luật any)
    val = None
    for r in csv.DictReader(open(os.path.join(REPO, "outputs/results/offline/shortcut/alarm_val.csv"))):
        if r["fset"] == "bo100_nosar" and r["rule"] == "any" and r["group"] == "tat_ca" and r["time_model"] == "U":
            val = r
    secs = [1, 2, 5, 10, 20, 30, 60, 120]
    vy = [float(val[f"caught_by_{s}s"]) * 100 for s in secs]
    fig, ax = plt.subplots(figsize=(8.5, 3.6))
    ax.plot(secs, vy, color=BLUE, lw=2, marker="o", ms=6, mec="white", mew=1.5,
            label="Phát lại tập kiểm định CIC (1.179 lần chạy Mirai)")
    xs = np.concatenate([[0.5], t, [130]])
    ys = np.concatenate([[0], np.arange(1, len(t) + 1) / n * 100, [len(t) / n * 100]])
    ax.step(xs, ys, where="post", color=ORANGE, lw=2, label=f"Chạy thật trong lab 03/11 ({n} lần chạy Mirai)")
    ax.set_xscale("log")
    ax.set_xticks(secs)
    ax.set_xticklabels([str(s) for s in secs])
    ax.set_xlim(0.8, 130)
    ax.set_ylim(0, 100)
    ax.axvline(10, color=GRID, lw=1.2, zorder=0)
    ax.set_xlabel("Thời gian từ lúc chạy mẫu (giây, thang log)", family=SANS)
    ax.set_ylabel("% lần chạy Mirai đã bị báo động", family=SANS)
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)
    ax.grid(axis="y", color=GRID, lw=0.8)
    ax.set_axisbelow(True)
    for tt in ax.get_xticklabels() + ax.get_yticklabels():
        tt.set_family(SANS)
        tt.set_fontsize(9.5)
    ax.legend(frameon=False, prop={"family": SANS, "size": 9.5}, loc="lower right")
    print("live", n, len(t), float(np.median(t)), sum(t <= 10))
    save(fig, "h_ttd.png")


if __name__ == "__main__":
    live = load_live()
    fig_overview()
    fig_structure()
    fig_aggregate()
    fig_funnel()
    fig_horizon(live)
    fig_pi()
    fig_lab()
    fig_edge()
    fig_early()
    fig_ttd(live)
