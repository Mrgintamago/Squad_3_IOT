"""
Vẽ lại / bổ sung hình cho phần đặc trưng và SHAP của báo cáo, từ các file kết quả trong outputs/results/offline.
Chỉ đọc CSV/JSON đã có (không huấn luyện lại). Bảng màu: 5 slot đầu của bảng màu tham chiếu (xanh dương, cam, xanh ngọc, vàng, hồng),
thứ tự cố định theo thực thể; mỗi hình có chú giải và nhãn trực tiếp, không dùng màu làm kênh duy nhất.

Chạy: python src/offline/fig_thesis.py   (từ thư mục gốc của repo)
Kết quả: outputs/figures/thesis/*.png
"""

import json
import os
import re

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
import pandas as pd  # noqa: E402
from matplotlib.patches import Patch  # noqa: E402
from matplotlib.ticker import FuncFormatter  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
R = os.path.join(ROOT, "outputs", "results", "offline")
OUT = os.path.join(ROOT, "outputs", "figures", "thesis")
os.makedirs(OUT, exist_ok=True)

BLUE, ORANGE, AQUA, YELLOW, MAGENTA = "#2a78d6", "#eb6834", "#1baf7a", "#eda100", "#e87ba4"
INK, INK2, GRID = "#1a1a1a", "#555555", "#e3e3e3"
ENV_RE = re.compile(r"^sar_(disk|serial|memory_pgtbl|kernel_file_nr|filesystems|tty|inode)")

plt.rcParams.update({"font.family": "DejaVu Sans", "font.size": 9, "axes.edgecolor": "#888888", "axes.labelcolor": INK2,
                     "axes.titlesize": 10.5, "axes.titleweight": "bold", "axes.titlecolor": INK, "xtick.color": INK2, "ytick.color": INK2,
                     "axes.spines.top": False, "axes.spines.right": False, "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.7,
                     "axes.axisbelow": True, "figure.facecolor": "white", "axes.facecolor": "white", "legend.frameon": False,
                     "legend.fontsize": 8.5, "savefig.dpi": 200})
VN = FuncFormatter(lambda x, p: f"{x:.2f}".replace(".", ","))


def vn(x, d=3):
    return f"{x:.{d}f}".replace(".", ",")


def rd(*p):
    return pd.read_csv(os.path.join(R, *p))


def save(fig, name):
    fig.savefig(os.path.join(OUT, name), bbox_inches="tight", facecolor="white")
    plt.close(fig)
    print("[fig_thesis]", name)


def source(c):
    return "strace" if c.startswith("strace_") else "pcap" if c.startswith("pcap_") else "sar"


SRC_COL = {"strace": BLUE, "sar": ORANGE, "pcap": AQUA}
SRC_NAME = {"strace": "strace", "sar": "SAR", "pcap": "PCAP"}


# ---------------------------------------------------------------- cập nhật các hình có sẵn
def f_k_curve():
    d = rd("select", "k_curve.csv")
    names = {"dong_thuan_da_tia": "Đồng thuận (đã tỉa)", "gain": "Gain", "mi": "Thông tin tương hỗ", "shap": "SHAP"}
    sty = {"dong_thuan_da_tia": (BLUE, "o", 2.4), "gain": (ORANGE, "s", 1.4), "mi": (AQUA, "^", 1.4), "shap": (MAGENTA, "D", 1.4)}
    fig, ax = plt.subplots(figsize=(7.6, 4.6))
    c = d[d["ranking"] == "dong_thuan_da_tia"].sort_values("K")
    ax.fill_between(c["K"], c["val_macro_f1"] - 0.04, c["val_macro_f1"] + 0.04, color=BLUE, alpha=0.10, lw=0, label="Đồng thuận ± 1 SE (≈ 0,04)")
    for k in ["gain", "mi", "shap", "dong_thuan_da_tia"]:
        s = d[d["ranking"] == k].sort_values("K")
        col, mk, lw = sty[k]
        ax.plot(s["K"], s["val_macro_f1"], color=col, marker=mk, lw=lw, ms=5.5, label=names[k], zorder=3 if k == "dong_thuan_da_tia" else 2)
    ax.axvline(100, color=INK2, ls="--", lw=1)
    ax.text(105, ax.get_ylim()[0] + 0.01, "K* = 100", color=INK2, fontsize=8.5)
    ax.set_xscale("log")
    ax.set_xlabel("Số đặc trưng giữ lại K (thang log; điểm cuối là toàn bộ 1.558 cột)")
    ax.set_ylabel("macro-F1 trên tập kiểm định")
    ax.yaxis.set_major_formatter(VN)
    ax.set_title("Đường K: chất lượng theo số đặc trưng và cách xếp hạng (bài toán family)")
    ax.legend(loc="lower right")
    save(fig, "k_curve.png")


def f_pareto():
    d = rd("compactf", "compact_grid.csv")
    chosen = "50 cây, sâu 8"
    fig, ax = plt.subplots(figsize=(7.4, 4.5))
    for _, r in d.iterrows():
        mk, col = ("o", BLUE) if int(r["max_depth"]) == 4 else ("s", ORANGE)
        ax.scatter(r["size_kb"], r["val_macro_f1"], marker=mk, s=75, color=col, zorder=3)
        ax.annotate(f"{int(r['n_estimators'])} cây", (r["size_kb"], r["val_macro_f1"]), textcoords="offset points", xytext=(6, 5), fontsize=8, color=INK2)
        if r["config"] == chosen:
            ax.scatter(r["size_kb"], r["val_macro_f1"], s=260, facecolors="none", edgecolors=INK, linewidths=1.6, zorder=4)
    ax.scatter([2142.3], [0.766], marker="*", s=170, color=MAGENTA, zorder=3)
    ax.annotate("mô hình đầy đủ: 300 cây, sâu 8, 1.558 cột", xy=(2142.3, 0.766), xytext=(1000, 0.7685), fontsize=8, color=INK2,
                arrowprops=dict(arrowstyle="-", color=INK2, lw=0.8), va="center")
    ax.set_ylim(0.695, 0.7725)
    ax.legend(handles=[plt.Line2D([], [], marker="o", color=BLUE, ls="", label="bộ F, sâu 4"), plt.Line2D([], [], marker="s", color=ORANGE, ls="", label="bộ F, sâu 8"),
                       plt.Line2D([], [], marker="*", color=MAGENTA, ls="", ms=11, label="mô hình đầy đủ (1.558 cột)"),
                       plt.Line2D([], [], marker="o", mfc="none", mec=INK, ls="", ms=11, label="cấu hình gọn đã chọn")], loc="lower right", fontsize=8)
    ax.set_xlabel("Kích thước mô hình (KB)")
    ax.set_ylabel("macro-F1 trên tập kiểm định")
    ax.yaxis.set_major_formatter(VN)
    ax.set_title("Bộ F: kích thước mô hình và chất lượng (kiểm định; sai số chuẩn ≈ 0,04)")
    save(fig, "pareto.png")


def f_compactf():
    d = rd("compactf", "test_2x2.csv")
    sel = [("Bộ F (276 cột)", "50 cây, sâu 8 (gọn đã chọn)", "F gọn\n50×8", BLUE), ("Bộ F (276 cột)", "300 cây, sâu 8", "F\n300×8", AQUA),
           ("Đầy đủ (1558 cột)", "300 cây, sâu 8", "Đầy đủ\n300×8", ORANGE), ("Đầy đủ (1558 cột)", "50 cây, sâu 4", "Đầy đủ\n50×4", MAGENTA)]
    rows = [d[(d["bo_cot"] == a) & (d["cau_hinh"] == b)].iloc[0] for a, b, _, _ in sel]
    labs = [c for _, _, c, _ in sel]
    cols = [c for _, _, _, c in sel]
    fig, axes = plt.subplots(1, 4, figsize=(12.6, 3.9))
    x = np.arange(len(rows))
    ax = axes[0]
    v = [float(r["macro_f1"]) for r in rows]
    ax.bar(x, v, color=cols, width=0.65)
    ax.errorbar(x, v, yerr=[[a - float(r["cl_lo5"]) for a, r in zip(v, rows)], [float(r["cl_hi5"]) - a for a, r in zip(v, rows)]], fmt="none", ecolor=INK2, capsize=3, lw=1)
    for xi, a in zip(x, v):
        ax.text(xi, 0.02, vn(a, 3), ha="center", va="bottom", fontsize=8, color="white", fontweight="bold", rotation=90)
    ax.set_ylim(0, 1)
    ax.set_title("macro-F1 5 lớp\n(vạch: CI theo cụm)", fontsize=9)
    for ax, key, ttl, dig in ((axes[1], "mcc", "MCC", 3), (axes[2], "ece_mirai", "ECE của Mirai\n(thấp hơn là tốt)", 3), (axes[3], "lat_p50_ms", "Độ trễ p50 (ms)", 2)):
        v = [float(r[key]) for r in rows]
        ax.bar(x, v, color=cols, width=0.65)
        top = max(v)
        lo, hi = (0.94, 1.0) if key == "mcc" else (0, top * 1.18)
        ax.set_ylim(lo, hi)
        for xi, a in zip(x, v):
            ax.text(xi, a + (hi - lo) * 0.015, vn(a, dig), ha="center", va="bottom", fontsize=8, color=INK)
        ax.set_title(ttl, fontsize=9)
    for ax in axes:
        ax.set_xticks(x)
        ax.set_xticklabels(labs, fontsize=8)
        ax.grid(axis="x", visible=False)
    fig.suptitle("Bộ F gọn so với mô hình đầy đủ (tập kiểm thử, chia theo Hash; nhãn trục: số cây × độ sâu)", fontsize=10.5, fontweight="bold", y=1.02)
    fig.tight_layout()
    save(fig, "compact_f_vs_full.png")


def f_global_top20():
    d = rd("explain", "global_top.csv").sort_values("shap_balanced", ascending=False).head(20).iloc[::-1]
    fig, ax = plt.subplots(figsize=(8.4, 6.2))
    for i, (_, r) in enumerate(d.iterrows()):
        c = r["feature"]
        env = bool(ENV_RE.match(c))
        ax.barh(i, r["shap_balanced"], color=SRC_COL[source(c)], hatch="//" if env else None, edgecolor="white" if not env else "#ffffff", lw=0.6, height=0.7)
        ax.text(r["shap_balanced"] + 0.02, i, vn(r["shap_balanced"], 2), va="center", fontsize=7.5, color=INK2)
    ax.set_yticks(range(len(d)))
    ax.set_yticklabels(d["feature"], fontsize=8)
    ax.set_xlabel("mean|SHAP| cân bằng theo lớp (logit thô)")
    ax.xaxis.set_major_formatter(VN)
    ax.grid(axis="y", visible=False)
    ax.set_title("Top-20 đặc trưng theo độ quan trọng SHAP cân bằng (bài toán family)")
    ax.legend(handles=[Patch(color=BLUE, label="strace"), Patch(color=ORANGE, label="SAR"), Patch(color=AQUA, label="PCAP"),
                       Patch(facecolor=ORANGE, hatch="//", edgecolor="white", label="SAR môi trường (đĩa, cổng nối tiếp,...)")], loc="lower right")
    save(fig, "global_top20.png")


def f_per_family():
    d = rd("explain", "per_family_top.csv")
    labs = ["Benign", "Mirai", "DarkNexus", "Gafgyt", "Generic"]
    fig, axes = plt.subplots(2, 3, figsize=(12.6, 7.2))
    for ax, lab in zip(axes.ravel(), labs):
        s = d[d["label"] == lab].sort_values("rank").iloc[::-1]
        for i, (_, r) in enumerate(s.iterrows()):
            c = r["feature"]
            ax.barh(i, r["mean_abs_shap"], color=SRC_COL[source(c)], hatch="//" if ENV_RE.match(c) else None, edgecolor="white", lw=0.5, height=0.7)
        ax.set_yticks(range(len(s)))
        ax.set_yticklabels([f.replace("strace_sem_", "strace: ").replace("sar_", "SAR: ").replace("pcap_", "PCAP: ") for f in s["feature"]], fontsize=7)
        ax.set_title(lab, fontsize=10)
        ax.grid(axis="y", visible=False)
        ax.set_xlabel("mean|SHAP| trên Hash của họ", fontsize=8)
    ax = axes.ravel()[-1]
    ax.axis("off")
    ax.legend(handles=[Patch(color=BLUE, label="strace"), Patch(color=ORANGE, label="SAR"), Patch(color=AQUA, label="PCAP"),
                       Patch(facecolor=ORANGE, hatch="//", edgecolor="white", label="SAR môi trường")], loc="center", fontsize=9)
    fig.suptitle("Mười đặc trưng đầu theo SHAP của từng họ (đầu ra của chính họ đó)", fontsize=11, fontweight="bold", y=0.995)
    fig.tight_layout()
    save(fig, "per_family_top10.png")


# ---------------------------------------------------------------- hình mới
def f_k_criteria():
    d = rd("validity", "k_criteria.csv").sort_values("K")
    se = rd("validity3", "k_standardized.csv").set_index("thuoc_do")["SE_bootstrap"].to_dict()
    panels = [("macro_f1_5", "macro-F1 5 lớp", "macro_f1_5", True), ("macro_f1_lop_lon", "macro-F1 3 lớp lớn", "macro_f1_lop_lon", True),
              ("mcc", "MCC", "mcc", True), ("log_loss", "log-loss (thấp hơn là tốt)", "log_loss", False)]
    fig, axes = plt.subplots(2, 2, figsize=(9.2, 6.2))
    for ax, (col, title, key, higher) in zip(axes.ravel(), panels):
        ax.plot(d["K"], d[col], color=BLUE, marker="o", lw=2, ms=5)
        best = d[col].max() if higher else d[col].min()
        s = se[key]
        lo, hi = (best - s, best) if higher else (best, best + s)
        ax.axhspan(lo, hi, color=BLUE, alpha=0.12, lw=0)
        ax.axvline(100, color=INK2, ls="--", lw=1)
        ax.set_xscale("log")
        ax.set_title(title, fontsize=9.5)
        ax.yaxis.set_major_formatter(FuncFormatter(lambda x, p: f"{x:.3f}".replace(".", ",")))
        ax.set_xlabel("K (thang log; cuối = toàn bộ cột)", fontsize=8)
    fig.suptitle("Đường K theo bốn thước đo trên tập kiểm định (vùng xanh nhạt: trong một sai số chuẩn của giá trị tốt nhất; nét đứt: K = 100)",
                 fontsize=9.5, color=INK, y=1.0)
    fig.tight_layout()
    save(fig, "k_criteria.png")


def f_presence():
    d = rd("validity3", "presence_top10.csv")
    d = d[d["nhom_kien_truc"] == "tất cả"]
    order = ["Benign", "Mirai", "DarkNexus", "Gafgyt", "Generic"]
    p = d.pivot_table(index="feature", columns="label", values="frac_gt0")[order]
    feats = list(dict.fromkeys(d["feature"]))
    p = p.loc[feats] * 100
    fig, ax = plt.subplots(figsize=(7.6, 4.8))
    im = ax.imshow(p.values, cmap="Blues", vmin=0, vmax=100, aspect="auto")
    ax.set_xticks(range(len(order)))
    ax.set_xticklabels(order)
    ax.set_yticks(range(len(feats)))
    ax.set_yticklabels([f.replace("strace_sem_", "strace: ").replace("sar_network_", "SAR: ").replace("pcap_", "PCAP: ") for f in feats], fontsize=8)
    for i in range(p.shape[0]):
        for j in range(p.shape[1]):
            v = p.values[i, j]
            ax.text(j, i, f"{v:.0f}%", ha="center", va="center", fontsize=8, color="white" if v > 55 else INK)
    ax.grid(False)
    ax.set_title("Tỉ lệ Hash có giá trị khác 0 của các đặc trưng top-10 theo họ")
    cb = fig.colorbar(im, ax=ax, fraction=0.04)
    cb.set_label("% Hash khác 0")
    save(fig, "presence_top10.png")


def f_shap_by_var():
    d = rd("validity", "shap_by_syscall.csv").head(10).iloc[::-1]
    fig, ax = plt.subplots(figsize=(7.8, 4.6))
    for i, (_, r) in enumerate(d.iterrows()):
        ax.barh(i, r["shap_sum_stats"], color=SRC_COL[source(r["variable"])], height=0.68)
        ax.text(r["shap_sum_stats"] + 0.03, i, f"{vn(r['shap_sum_stats'], 2)}  (cột lớn nhất: {r['top_column'].rsplit('_', 1)[1]})", va="center", fontsize=7.8, color=INK2)
    ax.set_yticks(range(len(d)))
    ax.set_yticklabels(d["variable"], fontsize=8)
    ax.set_xlim(0, d["shap_sum_stats"].max() * 1.45)
    ax.grid(axis="y", visible=False)
    ax.xaxis.set_major_formatter(VN)
    ax.set_xlabel("Tổng mean|SHAP| cân bằng của ba thống kê (mean, std, max)")
    ax.set_title("Độ quan trọng SHAP gộp theo biến (mười biến đầu)")
    ax.legend(handles=[Patch(color=BLUE, label="strace"), Patch(color=ORANGE, label="SAR"), Patch(color=AQUA, label="PCAP")], loc="lower right")
    save(fig, "shap_by_variable.png")


def f_shap_stability():
    d = rd("validity", "shap_per_class_stability.csv").sort_values("n_train", ascending=False)
    fig, ax = plt.subplots(figsize=(7.0, 4.2))
    x = np.arange(len(d))
    ax.bar(x, d["jaccard_top10_mean"], color=BLUE, width=0.55)
    ax.scatter(x, d["jaccard_top10_min"], color=ORANGE, marker="D", s=40, zorder=3, label="giá trị nhỏ nhất giữa các cặp")
    for i, (_, r) in enumerate(d.iterrows()):
        ax.text(i, r["jaccard_top10_mean"] + 0.015, vn(r["jaccard_top10_mean"], 2), ha="center", fontsize=8.5, color=INK)
    ax.set_xticks(x)
    ax.set_xticklabels([f"{r['label']}\n({int(r['n_train']):,} Hash huấn luyện)".replace(",", ".") for _, r in d.iterrows()], fontsize=8)
    ax.set_ylim(0, 0.6)
    ax.yaxis.set_major_formatter(VN)
    ax.set_ylabel("Jaccard top-10 SHAP (trung bình các cặp)")
    ax.set_title("Độ ổn định top-10 SHAP của từng họ giữa các bản huấn luyện bootstrap")
    ax.legend(loc="upper right")
    ax.grid(axis="x", visible=False)
    save(fig, "shap_stability_family.png")


def f_disk():
    d = rd("loaosets2", "disk_cols_by_arch_label.csv")
    d = d[(d["cot"] == "sar_disk_0_avgqu_sz_mean") & (d["nhan"].isin(["Benign", "Mirai"]))]
    auc = rd("diskproxy", "auc_by_arch.csv").set_index("kien_truc")["auc_avgqu"].to_dict()
    archs = ["ARM", "MIPS", "MIPSEL", "x86"]
    fig, ax = plt.subplots(figsize=(7.6, 4.4))
    w = 0.34
    for k, (lab, col) in enumerate((("Benign", BLUE), ("Mirai", ORANGE))):
        s = d[d["nhan"] == lab].set_index("kien_truc").loc[archs]
        x = np.arange(len(archs)) + (k - 0.5) * w
        ax.bar(x, s["trung_vi"], width=w * 0.92, color=col, label=f"{lab} (trung vị, vạch: phân vị 10–90)")
        ax.errorbar(x, s["trung_vi"], yerr=[s["trung_vi"] - s["p10"], s["p90"] - s["trung_vi"]], fmt="none", ecolor=INK2, capsize=3, lw=1)
        for xi, v in zip(x, s["trung_vi"]):
            ax.text(xi, v + 0.0008, vn(v, 4) if v > 0 else "0", ha="center", fontsize=7.5, color=INK2)
    ax.set_xticks(np.arange(len(archs)))
    ax.set_xticklabels([f"{a}\nAUC cột = {vn(auc[a], 3)}" for a in archs])
    ax.set_ylabel("sar_disk_0_avgqu_sz_mean (hàng đợi đĩa trung bình)")
    ax.yaxis.set_major_formatter(FuncFormatter(lambda x, p: f"{x:.3f}".replace(".", ",")))
    ax.set_title("Cột đĩa tách lành tính khỏi Mirai ở ba kiến trúc, và bằng 0 ở ARM")
    ax.set_ylim(0, 0.033)
    ax.legend(loc="upper left", fontsize=8)
    ax.grid(axis="x", visible=False)
    save(fig, "disk_avgqu.png")


def f_sar_ablation():
    d = rd("loaosets2", "drop_clean.csv")
    order = ["không bỏ", "chỉ bỏ serial", "chỉ bỏ bảng trang (sar_memory_pgtbl)", "chỉ bỏ file_nr (sar_kernel_file_nr)", "chỉ bỏ filesystems",
             "bỏ mọi nhóm môi trường trừ đĩa", "chỉ bỏ disk", "bỏ mọi nhóm môi trường"]
    lab = {"không bỏ": "không bỏ (2.016 cột)", "chỉ bỏ serial": "bỏ cổng nối tiếp (63)", "chỉ bỏ bảng trang (sar_memory_pgtbl)": "bỏ bảng trang (3)",
           "chỉ bỏ file_nr (sar_kernel_file_nr)": "bỏ file_nr (3)", "chỉ bỏ filesystems": "bỏ hệ thống tệp (21)",
           "bỏ mọi nhóm môi trường trừ đĩa": "bỏ mọi nhóm môi trường trừ đĩa (90)", "chỉ bỏ disk": "chỉ bỏ nhóm đĩa (39)", "bỏ mọi nhóm môi trường": "bỏ mọi nhóm môi trường (129)"}
    a = d[d["giu_lai"] == "ARM"].set_index("bien_the").loc[order]
    fig, ax = plt.subplots(figsize=(8.2, 4.6))
    for i, (nm, r) in enumerate(a.iterrows()):
        col = AQUA if "disk" in nm or nm == "bỏ mọi nhóm môi trường" else BLUE
        ax.barh(i, r["macro_f1"], color=col, height=0.62)
        ax.errorbar(r["macro_f1"], i, xerr=[[r["macro_f1"] - r["ci_lo"]], [r["ci_hi"] - r["macro_f1"]]], fmt="none", ecolor=INK2, capsize=3, lw=1)
        ax.text(r["ci_hi"] + 0.012, i, f"{vn(r['macro_f1'], 3)}; lành tính báo nhầm {r['benign_bao_nham'] * 100:.1f}%".replace(".", ",", 1) if False else
                f"{vn(r['macro_f1'], 3)}  |  lành tính báo nhầm {str(round(r['benign_bao_nham'] * 100, 1)).replace('.', ',')}%", va="center", fontsize=7.8, color=INK2)
    ax.set_yticks(range(len(a)))
    ax.set_yticklabels([lab[n] for n in a.index], fontsize=8.3)
    ax.set_xlim(0, 1.0)
    ax.xaxis.set_major_formatter(VN)
    ax.grid(axis="y", visible=False)
    ax.set_xlabel("macro-F1 khi giữ lại ARM (vạch: khoảng tin cậy 95% theo Hash)")
    ax.set_title("Bỏ từng nhóm SAR môi trường: chỉ nhóm đĩa quyết định kết quả ở ARM")
    ax.legend(handles=[Patch(color=AQUA, label="có bỏ nhóm đĩa"), Patch(color=BLUE, label="không bỏ nhóm đĩa")], loc="lower right")
    save(fig, "sar_ablation_arm.png")


def f_loao_sets():
    c = rd("final_features", "comparison.csv")
    e = rd("final_features", "extra_sets.csv")
    sel = [("A: K* gốc (100)", c, "A: K* gốc (100 cột)", BLUE), ("C: K* gốc bỏ SAR", c, "C: K* gốc bỏ SAR (62)", ORANGE),
           ("D: top-100 gain trên strace + pcap, chọn lại", c, "D: chọn lại trong từng lần (100)", AQUA),
           ("F strace dùng chung (276)", e, "F: strace dùng chung (276)", YELLOW), ("G1 strace dùng chung + pcap (276+117)", e, "G1: F + PCAP (393)", MAGENTA)]
    evs = ["split chính", "LOAO ARM", "LOAO MIPS", "LOAO MIPSEL", "LOAO x86"]
    fig, ax = plt.subplots(figsize=(11.2, 5.0))
    n = len(sel)
    w = 0.16
    for k, (key, df_, lab, col) in enumerate(sel):
        if key.startswith("F") or key.startswith("G1"):
            s = df_[df_["bo"] == key]
        else:
            s = df_[df_["bo"] == key]
        s = s.set_index("eval").loc[evs]
        x = np.arange(len(evs)) + (k - (n - 1) / 2) * w
        ax.bar(x, s["macro_f1"], width=w * 0.9, color=col, label=lab, hatch="//" if key.startswith("F") else None, edgecolor="white", lw=0.5)
        ax.errorbar(x, s["macro_f1"], yerr=[s["macro_f1"] - s["cl_lo5"], s["cl_hi5"] - s["macro_f1"]], fmt="none", ecolor=INK2, capsize=2, lw=0.9)
        for xi, v in zip(x, s["macro_f1"]):
            ax.text(xi, 0.012, vn(v, 2), ha="center", va="bottom", fontsize=6.8, color="white" if col in (BLUE, ORANGE, AQUA) else INK, rotation=90)
    ax.set_xticks(np.arange(len(evs)))
    ax.set_xticklabels(["Split chính", "Giữ lại ARM", "Giữ lại MIPS", "Giữ lại MIPSEL", "Giữ lại x86"])
    ax.set_ylim(0, 1.0)
    ax.yaxis.set_major_formatter(VN)
    ax.set_ylabel("macro-F1 5 lớp (vạch: khoảng tin cậy 95% theo cụm strace_sig)")
    ax.set_title("Các bộ đặc trưng ứng viên: split chính và giữ lại từng kiến trúc")
    ax.legend(ncol=3, loc="upper center", bbox_to_anchor=(0.5, -0.09), fontsize=8)
    ax.grid(axis="x", visible=False)
    save(fig, "loao_feature_sets.png")


def f_zero_fill():
    d = rd("noenvk", "loao_noenv_k.csv")
    z = d[d["bo_cot"].str.startswith("strace mọi cột")].set_index("danh_gia")
    c = d[d["bo_cot"] == "strace dùng chung"].set_index("danh_gia")
    evs = ["split chính", "LOAO ARM", "LOAO MIPS", "LOAO MIPSEL", "LOAO x86"]
    fig, ax = plt.subplots(figsize=(8.0, 4.4))
    w = 0.34
    for k, (s, lab, col) in enumerate(((z, "399 cột strace (lời gọi thiếu theo kiến trúc điền 0)", ORANGE), (c, "276 cột strace dùng chung", BLUE))):
        s = s.loc[evs]
        x = np.arange(len(evs)) + (k - 0.5) * w
        ax.bar(x, s["macro_f1_5"], width=w * 0.92, color=col, label=lab)
        ax.errorbar(x, s["macro_f1_5"], yerr=[s["macro_f1_5"] - s["ci5_lo"], s["ci5_hi"] - s["macro_f1_5"]], fmt="none", ecolor=INK2, capsize=2.5, lw=1)
        for xi, v, hi, fp, ev in zip(x, s["macro_f1_5"], s["ci5_hi"], s["benign_bao_nham"], evs):
            ax.text(xi, hi + 0.015, vn(v, 2), ha="center", fontsize=7.8, color=INK)
            if ev == "LOAO ARM":
                ax.text(xi, 0.04, f"{fp * 100:.0f}%", ha="center", va="bottom", fontsize=10, color="white", fontweight="bold")
    ax.set_xticks(np.arange(len(evs)))
    ax.set_xticklabels(["Split chính", "Giữ lại ARM", "Giữ lại MIPS", "Giữ lại MIPSEL", "Giữ lại x86"])
    ax.set_ylim(0, 1.0)
    ax.yaxis.set_major_formatter(VN)
    ax.set_ylabel("macro-F1 5 lớp (vạch: khoảng tin cậy 95% theo Hash)")
    ax.set_title("Điền 0 cho lời gọi hệ thống không có ở một kiến trúc làm hỏng phép giữ lại ARM")
    ax.text(0.01, 0.995, "Chữ trắng trong cột: tỉ lệ Hash lành tính ARM bị báo nhầm", transform=ax.transAxes, va="top", fontsize=7.8, color=INK2)
    ax.legend(loc="upper right", fontsize=8, bbox_to_anchor=(1.0, 0.95))
    ax.grid(axis="x", visible=False)
    save(fig, "zero_fill_strace.png")


def f_temporal():
    d = rd("temporal", "results.csv")
    prot = [("T1 04/2025 -> 06+09/2025", "T1\n04/2025 → 06+09/2025\n(train chỉ ARM)"), ("T2 64% đầu -> 20% cuối theo thời gian", "T2\n64% đầu → 20% cuối"),
            ("R2 đối chứng ngẫu nhiên cùng cỡ T2", "R2\nngẫu nhiên\ncùng cỡ T2"), ("T3 chỉ ARM: 04/2025 -> 06/2025", "T3\nchỉ ARM\n04 → 06/2025"),
            ("R3 đối chứng ngẫu nhiên cùng cỡ T3 (chỉ ARM)", "R3\nchỉ ARM\nngẫu nhiên")]
    fs = [("all", "ba nguồn", BLUE), ("strace", "strace", ORANGE), ("sar", "SAR", AQUA), ("pcap", "PCAP", YELLOW)]
    fig, ax = plt.subplots(figsize=(9.6, 4.6))
    w = 0.2
    for k, (f, lab, col) in enumerate(fs):
        s = d[d["fset"] == f].set_index("protocol").loc[[p for p, _ in prot]]
        x = np.arange(len(prot)) + (k - 1.5) * w
        ax.bar(x, s["macro_f1"], width=w * 0.9, color=col, label=lab)
        ax.errorbar(x, s["macro_f1"], yerr=[s["macro_f1"] - s["ci_lo"], s["ci_hi"] - s["macro_f1"]], fmt="none", ecolor=INK2, capsize=2, lw=0.9)
    ax.set_xticks(np.arange(len(prot)))
    ax.set_xticklabels([l for _, l in prot], fontsize=8)
    ax.set_ylim(0, 1.0)
    ax.yaxis.set_major_formatter(VN)
    ax.set_ylabel("macro-F1 malfam (4 họ mã độc)")
    ax.set_title("Chia theo thời gian so với chia ngẫu nhiên cùng cỡ, theo nguồn dữ liệu")
    ax.legend(ncol=4, loc="upper right")
    ax.grid(axis="x", visible=False)
    save(fig, "temporal_protocols.png")


def f_prefix():
    d = rd("loaosets2", "prefix_loao.csv")
    fig, ax = plt.subplots(figsize=(7.4, 4.4))
    for a, col, mk in (("ARM", BLUE, "o"), ("x86", ORANGE, "s")):
        s = d[d["giu_lai"] == a].sort_values("N")
        ax.fill_between(s["N"], s["ci_lo"], s["ci_hi"], color=col, alpha=0.15, lw=0)
        ax.plot(s["N"], s["macro_f1"], color=col, marker=mk, lw=2, ms=6, label=f"giữ lại {a}")
    arm = d[d["giu_lai"] == "ARM"]
    ax.text(0.98, 0.06, "ARM: 100% Hash lành tính bị báo nhầm ở mọi N", transform=ax.transAxes, ha="right", fontsize=8.5, color=INK2)
    ax.set_xscale("log")
    ax.set_xticks(sorted(arm["N"].unique()))
    ax.set_xticklabels([str(int(n)) for n in sorted(arm["N"].unique())])
    ax.yaxis.set_major_formatter(VN)
    ax.set_xlabel("N lời gọi hệ thống đầu tiên (đặc trưng tiền tố, nhân quả)")
    ax.set_ylabel("macro-F1 5 lớp")
    ax.set_ylim(0, 0.75)
    ax.set_title("Phát hiện sớm khi giữ lại một kiến trúc")
    ax.legend(loc="upper right")
    save(fig, "prefix_loao.png")


if __name__ == "__main__":
    for fn in (f_k_curve, f_pareto, f_global_top20, f_per_family, f_k_criteria, f_presence, f_shap_by_var, f_shap_stability, f_disk, f_sar_ablation, f_loao_sets,
               f_zero_fill, f_temporal, f_prefix, f_compactf):
        try:
            fn()
        except Exception as ex:  # noqa: BLE001
            print("[fig_thesis] LỖI", fn.__name__, repr(ex))
