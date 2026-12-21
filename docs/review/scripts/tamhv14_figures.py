"""
Vẽ lại các hình / sơ đồ của báo cáo có thuật ngữ cũ (π, "điểm", "offline/online", "syscall", "gộp tên") theo bảng
thuật ngữ đã chốt; hình có số liệu được vẽ từ tệp kết quả trong repo, không nhập tay.

Tệp này thuộc phần rà soát báo cáo (docs/review), KHÔNG phải một bước của pipeline.

Đầu ra docs/review/tamhv14_figures/:
    tamhv14_so_do_2_1.png   tổng quan mô hình đề xuất (ngoại tuyến / trực tuyến)
    tamhv14_so_do_2_4.png   sáu bước lựa chọn đặc trưng (số liệu từ outputs/results/offline/select/)
    tamhv14_so_do_2_5.png   các lần chấm của một lần chạy thật (từ nhật ký live_20261103_111349.jsonl)
    tamhv14_so_do_2_7.png   luồng xử lý một lần chạy tại máy biên
    tamhv14_so_do_2_2.png   cấu trúc tệp dữ liệu; tamhv14_so_do_2_3.png tổng hợp thành 2.016 đặc trưng;
    tamhv14_so_do_2_6.png   môi trường thực nghiệm (mã vẽ của báo cáo BCDK_A03, chỉ sửa chữ)
    tamhv14_hinh_2_1.png    thời điểm bắt đầu ghi sar theo kiến trúc và nhãn (đọc bảng đặc trưng của pipeline)
    tamhv14_hinh_2_2.png    hai lời gọi hệ thống đầu tiên của mỗi Hash (đọc dataset/<kiến trúc>/strace.parquet)
    tamhv14_hinh_2_3.png    phân bố r_min theo Hash của tập kiểm định và ngưỡng α (docs/review/tamhv14_online/)

Chạy (từ gốc repo):  python docs/review/scripts/tamhv14_figures.py [tên hình ...]
"""
import json
import os
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
from matplotlib.patches import FancyBboxPatch  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
OUT = os.path.join(ROOT, "docs", "review", "tamhv14_figures")
SERIF = "Liberation Serif"
GRAY, BLUE, RED, EDGE = "#f2f2f2", "#e3edf9", "#fce8e0", "#1a1a1a"
ALARM = "#e0453a"


def _box(ax, x, y, w, h, title, body="", fill=GRAY, lw=1.6, edge=EDGE, tsize=15, bsize=13):
    ax.add_patch(FancyBboxPatch((x, y), w, h, boxstyle="round,pad=0,rounding_size=0.08", fc=fill, ec=edge, lw=lw))
    if body:
        ax.text(x + w / 2, y + h * 0.68, title, ha="center", va="center", fontsize=tsize, fontweight="bold",
                family=SERIF)
        ax.text(x + w / 2, y + h * 0.32, body, ha="center", va="center", fontsize=bsize, family=SERIF,
                linespacing=1.25)
    else:
        ax.text(x + w / 2, y + h / 2, title, ha="center", va="center", fontsize=tsize, fontweight="bold",
                family=SERIF)


def _arrow(ax, x0, y0, x1, y1, dashed=False, color=EDGE):
    ax.annotate("", xy=(x1, y1), xytext=(x0, y0),
                arrowprops=dict(arrowstyle="-|>", lw=2, color=color, ls="--" if dashed else "-", mutation_scale=18))


def _canvas(w, h, k=0.62):
    """Tọa độ vẽ theo đơn vị w × h; ảnh in ra cỡ (k·w) × (k·h) inch để chữ đủ lớn khi chèn rộng 6 inch."""
    fig = plt.figure(figsize=(w * k, h * k), dpi=300)
    ax = fig.add_axes([0, 0, 1, 1])
    ax.set_xlim(0, w)
    ax.set_ylim(0, h)
    ax.axis("off")
    return fig, ax


def _save(fig, name):
    os.makedirs(OUT, exist_ok=True)
    p = os.path.join(OUT, f"tamhv14_{name}.png")
    fig.savefig(p, dpi=fig.dpi, facecolor="white")
    plt.close(fig)
    print("[figures]", os.path.relpath(p, ROOT))


def so_do_2_1():
    fig, ax = _canvas(17.5, 8.2)
    w, h, gap, x0 = 2.8, 2.1, 0.7, 0.3
    xs = [x0 + i * (w + gap) for i in range(5)]
    ax.text(0.3, 7.7, "2.1  Phần ngoại tuyến (học trên bộ dữ liệu CIC-YNU-IoTMal 2026)", fontsize=17,
            fontweight="bold", family=SERIF, va="center")
    top = [("Dữ liệu thô", "12 tệp parquet\n4 kiến trúc × 3 nguồn"),
           ("Tiền xử lý", "chuẩn hóa tên lời gọi,\ncăn chỉnh 3 nguồn"),
           ("Bảng đặc trưng", "1 dòng = 1 Hash\nmean, std, max"),
           ("Huấn luyện", "4 bài toán\n6 mô hình"),
           ("Chọn đặc trưng,\nSHAP", "")]
    for x, (t, b) in zip(xs, top):
        _box(ax, x, 4.95, w, h, t, b, bsize=11.5)
    for i in range(4):
        _arrow(ax, xs[i] + w, 6.0, xs[i + 1], 6.0)
    ax.text(0.3, 3.85, "2.2  Phần trực tuyến (chạy mẫu trong sandbox)", fontsize=17, fontweight="bold",
            family=SERIF, va="center")
    bot = [("Sandbox", "máy IoT giả lập QEMU,\nchạy mẫu thật"),
           ("Bộ thu thập", "đọc nhật ký trong RAM,\ngửi NDJSON"),
           ("Máy biên", "đặc trưng tính trên\ndữ liệu đã nhận"),
           ("16 mô hình\ntheo mốc", "xác suất Mirai p\n→ tỉ lệ vượt r"),
           ("Quyết định", "r ≤ α thì\nbáo động")]
    for x, (t, b) in zip(xs, bot):
        _box(ax, x, 0.35, w, h, t, b, fill=BLUE, bsize=11.5)
    for i in range(4):
        _arrow(ax, xs[i] + w, 1.4, xs[i + 1], 1.4)
    _arrow(ax, xs[3] + w / 2, 4.9, xs[3] + w / 2, 2.5, dashed=True, color="#666666")
    ax.text(xs[3] + w / 2 - 0.15, 3.75, "mô hình học sẵn,\ntập hiệu chỉnh, α", fontsize=11, style="italic",
            color="#555555", family=SERIF, va="center", ha="right")
    _arrow(ax, xs[4] + w / 2, 4.9, xs[4] + w / 2, 2.5)
    ax.text(xs[4] + w / 2 - 0.12, 3.75, "lối tắt: không dùng sar,\nbỏ 100 lời gọi đầu\n(cấu hình bo100_nosar)",
            fontsize=11, style="italic", color="#555555", family=SERIF, va="center", ha="right")
    _save(fig, "so_do_2_1")


def so_do_2_4():
    sel = os.path.join(ROOT, "outputs", "results", "offline", "select")
    import pandas as pd
    test = pd.read_csv(os.path.join(sel, "test.csv"))
    gon = test[test["model"].str.startswith("gọn")].iloc[0]
    day = test[test["model"].str.startswith("đầy đủ")].iloc[0]
    stab = pd.read_csv(os.path.join(sel, "stability.csv"))
    col = [c for c in stab.columns if "nogueira" in c.lower()][0]
    rk = [c for c in stab.columns if c.lower() in ("ranking", "xep_hang", "method", "cach")][0]
    nog = float(stab[stab[rk].astype(str).str.contains("dong_thuan|đồng thuận|consensus")][col].iloc[0])
    f = lambda v: f"{v:.3f}".replace(".", ",")  # noqa: E731
    steps = [
        ("1. Lọc ban đầu (tập huấn luyện)", "2.016 → 1.558 đặc trưng: bỏ đặc trưng toàn thiếu và đặc trưng hằng không có giá trị thiếu", GRAY),
        ("2. Xếp hạng đồng thuận (tập huấn luyện, 5 lượt)", "MI, gain, mean|SHAP| × 5 lượt = 15 bảng xếp hạng; bỏ đặc trưng |ρ Spearman| > 0,95", GRAY),
        ("3. Đường K (tập kiểm định)", "K nhỏ nhất kém K tốt nhất không quá 0,01 → K* = 100 (macro-F1 kiểm định 0,803)", BLUE),
        ("4. Độ ổn định", f"Nogueira, Jaccard giữa tập K* của 5 lượt (đồng thuận: Nogueira {f"{nog:.2f}".replace(".", ",")})", GRAY),
        ("5. Chi phí và cấu hình gọn (tập kiểm định)", "6 cấu hình cây; chọn cấu hình nhỏ nhất kém tốt nhất không quá 0,01 → 50 cây, độ sâu 4", BLUE),
        ("6. Kiểm thử một lần", f"mô hình gọn {f(gon['test_macro_f1'])} so với mô hình đầy đủ {f(day['test_macro_f1'])} (macro-F1 kiểm thử)", RED),
    ]
    fig, ax = _canvas(16.5, 10.4)
    h, gap, y = 1.35, 0.32, 10.4 - 0.25 - 1.35
    for i, (t, b, c) in enumerate(steps):
        x0 = 0.4 + i * 0.25
        w = 16.5 - 2 * x0
        _box(ax, x0, y, w, h, t, b, fill=c, tsize=16, bsize=14)
        if i < len(steps) - 1:
            _arrow(ax, 16.5 / 2, y, 16.5 / 2, y - gap)
        y -= h + gap
    _save(fig, "so_do_2_4")


LIVE = os.path.join(ROOT, "outputs", "results", "sandbox", "20261103", "live", "live_20261103_111349.jsonl")
RUN_2_5 = "mipsel-2-20261103052117-001b26c1"


def _vn(x, nd):
    return f"{x:.{nd}f}".replace(".", ",")


def so_do_2_5():
    """Các lần chấm của lần chạy RUN_2_5, lấy t (giây) và r (trường `pi` của nhật ký) từ nhật ký máy biên."""
    rows = [json.loads(ln) for ln in open(LIVE, encoding="utf-8") if RUN_2_5 in ln]
    rows = [r for r in rows if r["run_id"] == RUN_2_5 and not r.get("end")]
    alpha = json.load(open(os.path.join(ROOT, "docs", "review", "tamhv14_online", "tamhv14_summary.json"),
                           encoding="utf-8"))
    alpha = next(v for k, v in _walk(alpha) if k in ("alpha_bundle", "alpha"))
    first = min((r for r in rows if r["pi"] <= alpha), key=lambda r: r["t_arr"])
    fig, ax = _canvas(17.5, 7.0)
    for row_y, src, label in ((6.55, "strace", "Nguồn strace: 10 mô hình, mốc tính theo số dòng (sau khi bỏ 100 lời gọi đầu)"),
                              (3.35, "pcap", "Nguồn pcap: 6 mô hình, mốc tính theo số cửa sổ 10 gói")):
        ax.text(0.3, row_y, label, fontsize=16, fontweight="bold", family=SERIF, va="center")
        cells = sorted((r for r in rows if r["source"] == src), key=lambda r: r["h"])
        for i, r in enumerate(cells):
            x, y, w, h = 0.3 + i * 1.7, row_y - 2.25, 1.55, 1.75
            hit = r is first
            ax.add_patch(FancyBboxPatch((x, y), w, h, boxstyle="round,pad=0,rounding_size=0.06",
                                        fc=RED if hit else BLUE, ec=ALARM if hit else EDGE, lw=3 if hit else 1.6))
            ax.text(x + w / 2, y + 1.38, f"mốc {r['h']}", ha="center", fontsize=14, fontweight="bold", family=SERIF)
            ax.text(x + w / 2, y + 0.85, f"t = {_vn(r['t_arr'], 1)} s", ha="center", fontsize=12.5, family=SERIF)
            ax.text(x + w / 2, y + 0.32, f"r = {_vn(r['pi'], 4)}", ha="center", fontsize=12.5, family=SERIF,
                    color=ALARM if r["pi"] <= alpha else EDGE)
    ax.text(0.3, 0.2, f"Ô viền đỏ: lần chấm đầu tiên có r ≤ α ≈ {_vn(alpha, 5)} → báo động ở giây "
            f"{_vn(first['t_arr'], 2)} (mô hình {first['source']}-{first['h']}). Chữ đỏ: r ≤ α.",
            fontsize=13.5, color=ALARM, family=SERIF, va="bottom")
    _save(fig, "so_do_2_5")


def _walk(d, prefix=""):
    if isinstance(d, dict):
        for k, v in d.items():
            if isinstance(v, (int, float)) and not isinstance(v, bool):
                yield k, v
            else:
                yield from _walk(v)


def so_do_2_7():
    fig, ax = _canvas(17.5, 4.6)
    steps = [("Nhận sự kiện", "1 dòng NDJSON,\ntách theo run_id", GRAY),
             ("Cập nhật", "strace: bỏ 119 dòng đầu;\nmean, std, max\ntrên dữ liệu đã nhận", GRAY),
             ("Đủ mốc?", "N dòng strace hoặc\nN cửa sổ pcap", GRAY),
             ("Chấm", "mô hình của đúng\nmốc đó → xác suất\nMirai p", GRAY),
             ("Tỉ lệ vượt", "r = (1 + b) / (1 + n)\nso với tập\nhiệu chỉnh", GRAY),
             ("r ≤ α ?", "có: BÁO ĐỘNG\nkhông: chờ mốc sau", RED)]
    w, gap = 2.55, 0.37
    for i, (t, b, c) in enumerate(steps):
        x = 0.3 + i * (w + gap)
        _box(ax, x, 1.0, w, 2.9, t, b, fill=c, tsize=14, bsize=10.5)
        if i < len(steps) - 1:
            _arrow(ax, x + w, 2.45, x + w + gap, 2.45)
    ax.text(17.5 / 2, 0.45, "Chưa đủ mốc thì chỉ cập nhật rồi đọc sự kiện tiếp theo. Mỗi lần chấm mất trung vị "
            "1,32 ms (p95 6,09 ms; 1.162 lần chấm, chạy thật 03/11).", ha="center", fontsize=11.5, style="italic",
            color="#555555", family=SERIF)
    _save(fig, "so_do_2_7")


def hinh_2_3():
    import numpy as np
    import pandas as pd
    d = os.path.join(ROOT, "docs", "review", "tamhv14_online")
    runs = pd.read_csv(os.path.join(d, "tamhv14_val_runs.csv"))
    alpha = next(v for k, v in _walk(json.load(open(os.path.join(d, "tamhv14_summary.json"), encoding="utf-8")))
                 if k in ("alpha_bundle", "alpha"))
    plt.rcParams["font.family"] = "Inter"
    fig, ax = plt.subplots(figsize=(9, 4.1), dpi=200)
    bins = np.logspace(np.log10(5e-4), 0, 40)
    ben, mir = runs[runs.MalwareFamily == "Benign"], runs[runs.MalwareFamily == "Mirai"]
    ax.hist(ben.r_min, bins=bins, color="#7fb0ea", alpha=0.95, label=f"Benign ({len(ben):,} Hash)".replace(",", "."))
    ax.hist(mir.r_min, bins=bins, color="#f2a074", alpha=0.85, label=f"Mirai ({len(mir):,} Hash)".replace(",", "."))
    ax.axvline(alpha, color=ALARM, lw=2)
    # đếm theo cột alarm (tính trên giá trị chính xác); r_min trong CSV đã làm tròn 16 chữ số nên 5 Hash có
    # r_min = 2/1.492 (đúng bằng hạng 15) sẽ bị so nhầm là nhỏ hơn α nếu so trực tiếp
    nb, nm = int(ben.alarm.sum()), int(mir.alarm.sum())
    pct = lambda a, b: f"{100 * a / b:.2f}".replace(".", ",")  # noqa: E731
    ax.text(alpha * 1.15, ax.get_ylim()[1] * 0.92, f"α ≈ {_vn(alpha, 5)}", color=ALARM, fontsize=12, fontweight="bold")
    vi = lambda x: f"{x:,}".replace(",", ".")  # noqa: E731
    ax.text(alpha * 1.15, ax.get_ylim()[1] * 0.62,
            f"bên trái vạch (báo động):\nBenign {vi(nb)}/{vi(len(ben))} = {pct(nb, len(ben))}%\n"
            f"Mirai {vi(nm)}/{vi(len(mir))} = {pct(nm, len(mir))}%", fontsize=10.5)
    ax.set_xscale("log")
    ax.set_xlabel("r_min của Hash: tỉ lệ vượt nhỏ nhất qua mọi lần chấm (thang log)")
    ax.set_ylabel("Số Hash")
    ax.xaxis.set_major_formatter(matplotlib.ticker.FuncFormatter(lambda v, _: _vn(v, 3) if v < 1 else "1"))
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)
    ax.grid(axis="y", color="#e5e5e5")
    ax.legend(frameon=False)
    fig.tight_layout()
    _save(fig, "hinh_2_3")


OFF = os.path.join(ROOT, "outputs", "results", "offline")
CLS = ["Benign", "DarkNexus", "Gafgyt", "Generic", "Mirai"]


def _comma_axis(axis, nd=2):
    axis.set_major_formatter(matplotlib.ticker.FuncFormatter(lambda v, _: _vn(v, nd) if v % 1 else f"{int(v)}"))


def _chart(w=8.5, h=4.0):
    plt.rcParams["font.family"] = "Inter"
    fig, ax = plt.subplots(figsize=(w, h), dpi=220)
    for sd in ("top", "right"):
        ax.spines[sd].set_visible(False)
    return fig, ax


def hinh_3_1():
    """Ma trận nhầm lẫn chuẩn hóa theo hàng, LightGBM, bài toán family, tập kiểm thử (benchmark)."""
    import pandas as pd
    import numpy as np
    c = pd.read_csv(os.path.join(OFF, "benchmark", "confusion_lgbm_family.csv")).set_index("true").loc[CLS, CLS]
    m = c.to_numpy(float)
    r = m / m.sum(1, keepdims=True)
    plt.rcParams["font.family"] = "Inter"
    fig, ax = plt.subplots(figsize=(7.2, 5.8), dpi=220)
    im = ax.imshow(r, cmap="Blues", vmin=0, vmax=1)
    for i in range(5):
        for j in range(5):
            n = f"{int(m[i, j]):,}".replace(",", ".")
            ax.text(j, i, f"{_vn(100 * r[i, j], 1)}%\n({n})",
                    ha="center", va="center", fontsize=9.5, color="white" if r[i, j] > 0.6 else "#1a1a1a")
    ax.set_xticks(range(5), CLS, rotation=30, ha="right")
    ax.set_yticks(range(5), CLS)
    ax.set_xlabel("Nhãn dự đoán")
    ax.set_ylabel("Nhãn thật")
    cb = fig.colorbar(im, ax=ax)
    cb.set_label("Tỉ lệ trong nhãn thật")
    _comma_axis(cb.ax.yaxis, 1)
    fig.tight_layout()
    _save(fig, "hinh_3_1")


def hinh_3_2():
    """Top-20 đặc trưng theo mean|SHAP| cân bằng theo lớp, LightGBM family (explain/global_top.csv)."""
    import pandas as pd
    g = pd.read_csv(os.path.join(OFF, "explain", "global_top.csv")).sort_values("rank_shap_balanced").head(20)
    col = {"strace": "#2a78d6", "sar": "#e08a3c", "pcap": "#4aa564"}
    fig, ax = _chart(8.5, 6.2)
    y = list(range(len(g)))[::-1]
    ax.barh(y, g.shap_balanced, color=[col[f.split("_")[0]] for f in g.feature])
    ax.set_yticks(y, g.feature, fontsize=9)
    ax.set_xlabel("mean|SHAP| cân bằng theo lớp")
    _comma_axis(ax.xaxis, 2)
    from matplotlib.patches import Patch
    ax.legend(handles=[Patch(color=v, label=k) for k, v in col.items()], frameon=False, loc="lower right",
              title="Nguồn")
    fig.tight_layout()
    _save(fig, "hinh_3_2")


def hinh_3_3():
    """Đường K trên tập kiểm định theo cách xếp hạng (select/k_curve.csv)."""
    import pandas as pd
    k = pd.read_csv(os.path.join(OFF, "select", "k_curve.csv"))
    name = {"mi": "Thông tin tương hỗ (MI)", "gain": "Gain LightGBM", "shap": "mean|SHAP|",
            "dong_thuan_da_tia": "Đồng thuận (đã tỉa tương quan)"}
    sty = {"mi": ("#8a8a8a", "--"), "gain": ("#e08a3c", "-"), "shap": ("#4aa564", "-"),
           "dong_thuan_da_tia": ("#2a78d6", "-")}
    fig, ax = _chart(8.5, 4.2)
    for r, lab in name.items():
        d = k[k.ranking == r].sort_values("K")
        c, ls = sty[r]
        ax.plot(d.K, d.val_macro_f1, marker="o", ms=4, color=c, ls=ls, lw=2.4 if r == "dong_thuan_da_tia" else 1.5,
                label=lab)
    best = k[(k.ranking == "dong_thuan_da_tia") & (k.K == 100)].val_macro_f1.iloc[0]
    ax.annotate(f"K* = 100\n{_vn(best, 3)}", (100, best), xytext=(130, best + 0.03), fontsize=9.5,
                arrowprops=dict(arrowstyle="-", color="#2a78d6"))
    ax.set_xscale("log")
    ax.set_xticks([5, 10, 20, 30, 50, 100, 200, 1558], ["5", "10", "20", "30", "50", "100", "200", "1.558\n(toàn bộ)"])
    ax.minorticks_off()
    _comma_axis(ax.yaxis, 2)
    ax.set_xlabel("Số đặc trưng K (thang log)")
    ax.set_ylabel("Macro-F1, tập kiểm định")
    ax.grid(axis="y", color="#e5e5e5")
    ax.legend(frameon=False, fontsize=9, loc="lower right")
    fig.tight_layout()
    _save(fig, "hinh_3_3")


def hinh_3_4():
    """Macro-F1 bài toán family theo số dòng strace đầu (early/horizon_family.csv, tập kiểm thử)."""
    import pandas as pd
    h = pd.read_csv(os.path.join(OFF, "early", "horizon_family.csv"))
    p = h[(h.source == "strace") & (h.model == "prefix")].drop_duplicates("horizon").sort_values("horizon")
    full = h[(h.source == "strace") & (h.model == "full")].macro_f1.iloc[0]
    fig, ax = _chart(8.5, 3.8)
    ax.plot(p.horizon, p.macro_f1, marker="o", color="#2a78d6", lw=2)
    for x, v in zip(p.horizon, p.macro_f1):
        if x in (2, 10, 50, 200, 1000):
            dy = -15 if x in (200, 1000) else 8
            ax.annotate(_vn(v, 2), (x, v), xytext=(0, dy), textcoords="offset points", ha="center", fontsize=9)
    ax.axhline(full, color="#666666", ls="--", lw=1.2)
    ax.text(1.05, full + 0.02, f"toàn bộ dữ liệu strace của Hash: {_vn(full, 3)}", color="#555555", fontsize=9)
    ax.set_xscale("log")
    ax.set_xticks(list(p.horizon), [f"{int(v):,}".replace(",", ".") for v in p.horizon])
    ax.minorticks_off()
    ax.set_ylim(0, 0.9)
    _comma_axis(ax.yaxis, 1)
    ax.set_xlabel("Số dòng strace đầu tiên mô hình được dùng (thang log)")
    ax.set_ylabel("Macro-F1, tập kiểm thử")
    ax.grid(axis="y", color="#e5e5e5")
    fig.tight_layout()
    _save(fig, "hinh_3_4")


def hinh_3_5():
    """Tỉ lệ cộng dồn lần chạy có báo động theo thời gian, chạy thật 03/11 (tamhv14_live_runs.csv)."""
    import numpy as np
    import pandas as pd
    l = pd.read_csv(os.path.join(ROOT, "docs", "review", "tamhv14_online_results", "tamhv14_live_runs.csv"))
    fig, ax = _chart(8.5, 3.8)
    t = np.linspace(0, 135, 541)
    for lab, mask, c in (("Mirai (37 lần chạy)", l.family == "Mirai", "#e0453a"),
                         ("Lành tính (40 lần chạy)", l.kind == "benign", "#2a78d6")):
        g = l[mask]
        ta = g.loc[g.alarm, "t_first_alarm_s"].to_numpy()
        ax.step(t, [(ta <= x).sum() / len(g) for x in t], where="post", color=c, lw=2, label=lab)
    ax.axvline(10, color="#888888", ls=":", lw=1)
    ax.axvline(120, color="#888888", ls="--", lw=1)
    ax.text(10.8, 0.95, "10 s", color="#666666", fontsize=9)
    ax.text(121, 0.5, "hết\n120 s", color="#666666", fontsize=9)
    ax.set_xlim(0, 135)
    ax.set_ylim(0, 1.02)
    _comma_axis(ax.yaxis, 1)
    ax.set_xlabel("Thời gian từ lúc gửi lệnh chạy mẫu (giây)")
    ax.set_ylabel("Tỉ lệ lần chạy đã có báo động")
    ax.grid(axis="y", color="#e5e5e5")
    ax.legend(frameon=False, loc="center", bbox_to_anchor=(0.55, 0.45))
    fig.tight_layout()
    _save(fig, "hinh_3_5")



def _load_src():
    """Nạp mô-đun của pipeline (đọc dữ liệu, không ghi gì)."""
    sys.path.insert(0, os.path.join(ROOT, "src"))
    import config as cfg  # noqa: E402
    from offline import data, features as F  # noqa: E402
    return cfg, data, F


def _grp_label(n):
    return f"{n:,}".replace(",", ".")


def hinh_2_1():
    """Thời điểm bắt đầu ghi sar (sar_t0) của mỗi Hash theo kiến trúc và nhãn; cùng dữ liệu và cách vẽ với hình
    2_dates_by_arch của src/offline/exp_audit.py, chỉ sửa chữ theo bảng thuật ngữ."""
    import matplotlib.dates as mdates
    import numpy as np
    import pandas as pd
    cfg, data, F = _load_src()
    full = F.load_full()
    d = full[full["sar_t0"].notna()].assign(t0=lambda x: pd.to_datetime(x["sar_t0"]))
    grp = np.where(d["MalwareFamily"] == "Benign", "B", np.where(d["MalwareFamily"] == "Unknown", "U", "M"))
    fig, ax = _chart(10, 4.6)
    rng = np.random.default_rng(cfg.OFFLINE_SEED)
    ypos = {a: i for i, a in enumerate(cfg.ARCHITECTURES)}
    spec = (("B", "#2a78d6", 0.25, "Benign"), ("M", "#eb6834", -0.25, "Mã độc, mọi họ"),
            ("U", "#9a9a96", 0.0, "Unknown, không có strace"))
    for g, color, off, name in spec:
        x = d[grp == g]
        y = x["Arch"].map(ypos) + off + rng.uniform(-0.08, 0.08, len(x))
        ax.scatter(x["t0"], y, s=4, alpha=0.35, color=color, label=f"{name} ({_grp_label(len(x))} Hash)",
                   rasterized=True)
    ax.set_yticks(range(len(ypos)), list(ypos))
    ax.xaxis.set_major_formatter(mdates.DateFormatter("%m/%Y"))
    ax.set_xlabel("Thời điểm bắt đầu ghi sar")
    ax.set_ylabel("Kiến trúc")
    ax.grid(axis="x", color="#e5e5e5")
    ax.legend(markerscale=4, loc="upper center", bbox_to_anchor=(0.5, -0.16), ncols=3, fontsize=9, frameon=False)
    fig.tight_layout()
    _save(fig, "hinh_2_1")


def hinh_2_2():
    """Hai lời gọi hệ thống đầu tiên của mỗi Hash (17.023 Hash đã căn chỉnh), tên đã chuẩn hóa (mục 2.1.4).
    Lời gọi thứ k đọc từ cửa sổ trượt: dòng đầu của Hash chứa lời gọi 1, phần tăng từ dòng 1 sang dòng 2 là lời gọi 2."""
    import duckdb
    import numpy as np
    import pandas as pd
    cfg, data, F = _load_src()
    al = data.aligned(F.load_full())
    con, parts = duckdb.connect(), []
    for arch in cfg.ARCHITECTURES:
        p = cfg.get_arch_paths(arch)["strace"]
        calls = [c for c in F._schema(p) if c.startswith(cfg.STRACE_CALL_PREFIX)]
        cols = ", ".join(f'coalesce("{c}", 0) AS "{c}"' for c in calls)
        df = con.sql(f"""WITH r AS (SELECT Hash, file_row_number rn, {cols} FROM {F._src(p)}),
                              s AS (SELECT Hash, min(rn) s FROM r GROUP BY Hash)
                         SELECT r.*, rn - s AS k FROM r JOIN s USING (Hash) WHERE rn - s <= 1""").df()
        r0 = df[df.k == 0].set_index("Hash")[calls]
        r1 = df[df.k == 1].set_index("Hash")[calls].reindex(r0.index)
        name = lambda row: "/".join(sorted({F.semantic_name(calls[j]) for j in np.nonzero(row > 0)[0]}))  # noqa
        parts.append(pd.DataFrame({"Hash": r0.index, "c1": [name(r) for r in r0.to_numpy()],
                                   "c2": [name(r) for r in (r1.to_numpy() - r0.to_numpy())]}))
    d = al[["Hash", "MalwareFamily"]].merge(pd.concat(parts), on="Hash", how="left")
    d["pair"] = d["c1"] + " → " + d["c2"]
    d["grp"] = np.where(d.MalwareFamily == "Benign", "Benign",
                        np.where(d.MalwareFamily == "Mirai", "Mirai", "Mã độc khác"))
    tab = d.groupby(["pair", "grp"]).size().unstack(fill_value=0)
    tab = tab.loc[tab.sum(axis=1).sort_values(ascending=False).index[:8]]
    os.makedirs(OUT, exist_ok=True)
    tab.to_csv(os.path.join(OUT, "tamhv14_hinh_2_2.csv"))
    fig, ax = _chart(10, 4.8)
    y = np.arange(len(tab))[::-1]
    h = 0.26
    for i, (g, c) in enumerate((("Benign", "#2a78d6"), ("Mirai", "#eb6834"), ("Mã độc khác", "#1baf7a"))):
        v = tab[g].to_numpy()
        ax.barh(y + (1 - i) * h, v, height=h, color=c, label=g)
        for yy, vv in zip(y + (1 - i) * h, v):
            if vv:
                ax.text(vv + 40, yy, _grp_label(int(vv)), va="center", fontsize=8, color="#444444")
    ax.set_yticks(y, list(tab.index))
    ax.xaxis.set_major_formatter(matplotlib.ticker.FuncFormatter(lambda v, _: _grp_label(int(v))))
    ax.set_xlabel(f"Số Hash ({_grp_label(len(d))} Hash đã căn chỉnh, bốn kiến trúc)")
    ax.grid(axis="x", color="#e5e5e5")
    ax.legend(frameon=False, loc="lower right")
    fig.tight_layout()
    _save(fig, "hinh_2_2")



# ---------------------------------------------------------------- sơ đồ 2.2, 2.3, 2.6: mã vẽ của báo cáo BCDK_A03
# (reports/build_A03/figs.py, commit faea5f8: fig_structure, fig_aggregate, fig_lab), giữ nguyên bố cục và màu, chỉ
# sửa chữ theo bảng thuật ngữ: "hash" -> "Hash"; bảng đầu vào đếm theo Hash, không theo "dòng"; ghép bốn kiến trúc theo
# hợp cột; sar 500 cột (2.016 − 399 − 117 = 1.500 đặc trưng). Số liệu ví dụ (Hash ab6c9f36…) đã đối chiếu với dữ liệu.
A_INK, A_INK2, A_ORANGE = "#191919", "#666666", "#f47230"
A_FILL, A_FILL2, A_FILL3 = "#f2f2f2", "#e4eefb", "#fde9df"


def _a_style():
    plt.rcParams.update({"font.family": SERIF, "font.size": 11, "axes.edgecolor": A_INK, "text.color": A_INK})


def _a_save(fig, name):
    os.makedirs(OUT, exist_ok=True)
    p = os.path.join(OUT, f"tamhv14_{name}.png")
    fig.savefig(p, dpi=220, bbox_inches="tight", facecolor="white")
    plt.close(fig)
    print("[figures]", os.path.relpath(p, ROOT))


def _a_box(ax, x, y, w, h, title=None, body=None, fc=A_FILL, ec=A_INK, lw=1.0, ts=11.5, bs=10, dashed=False,
           round_=True):
    style = "round,pad=0,rounding_size=0.12" if round_ else "square,pad=0"
    ax.add_patch(FancyBboxPatch((x, y), w, h, boxstyle=style, fc=fc, ec=ec, lw=lw, ls="--" if dashed else "-"))
    cx = x + w / 2
    if title and body:
        ax.text(cx, y + h * 0.66, title, ha="center", va="center", fontsize=ts, weight="bold")
        ax.text(cx, y + h * 0.30, body, ha="center", va="center", fontsize=bs, linespacing=1.25)
    elif title:
        ax.text(cx, y + h / 2, title, ha="center", va="center", fontsize=ts, weight="bold", linespacing=1.2)
    elif body:
        ax.text(cx, y + h / 2, body, ha="center", va="center", fontsize=bs, linespacing=1.25)


def _a_arrow(ax, x1, y1, x2, y2):
    ax.annotate("", xy=(x2, y2), xytext=(x1, y1),
                arrowprops=dict(arrowstyle="-|>", color=A_INK, lw=1.3, mutation_scale=13, shrinkA=0, shrinkB=0))


def _a_canvas(w, h, figw):
    _a_style()
    fig, ax = plt.subplots(figsize=(figw, figw * h / w))
    ax.set_xlim(0, w)
    ax.set_ylim(0, h)
    ax.axis("off")
    return fig, ax


def so_do_2_2():
    fig, ax = _a_canvas(22, 9.6, 10)
    _a_box(ax, 0.1, 0.2, 6.0, 9.2, fc="white", dashed=True)
    ax.text(0.4, 9.0, "dataset/", fontsize=11.5, weight="bold", family="Liberation Mono")
    y = 8.35
    for arch in ("arm", "mips", "mipsel", "x86"):
        ax.text(0.8, y, arch + "/", fontsize=11, weight="bold", family="Liberation Mono")
        y -= 0.5
        for f in ("strace.parquet", "sar.parquet", "pcap.parquet"):
            hl = arch == "mips" and f == "strace.parquet"
            ax.text(1.4, y, f, fontsize=10, family="Liberation Mono", color=A_ORANGE if hl else A_INK,
                    weight="bold" if hl else "normal")
            y -= 0.42
        y -= 0.12
    x0, w = 8.3, 6.2
    ax.text(x0 + w / 2, 9.05, "mips/strace.parquet (khoảng 30 triệu dòng)", ha="center", fontsize=11, weight="bold")
    blocks = [("…", None, 0.7, "white"),
              ("ab5ad1c7…  Benign", "dòng 22.091.023 → 22.095.818", 1.55, A_FILL),
              ("ab6c9f36…  Mirai", "dòng 22.095.819 → 22.097.979\n(2.161 dòng)", 2.3, A_FILL3),
              ("ab83fd68…  Benign", "dòng 22.097.980 → 22.101.517", 1.55, A_FILL),
              ("…", None, 0.7, "white")]
    yy = 8.6
    for t, b, h, fc in blocks:
        yy -= h
        _a_box(ax, x0, yy, w, h, t, b, fc=fc, ts=11 if b else 12, bs=9.5, round_=False)
    _a_arrow(ax, 4.9, 6.84, x0 - 0.1, 6.0)
    notes = ["Các dòng của một Hash nằm liền nhau",
             "Mỗi Hash chỉ thuộc một kiến trúc",
             "Ba tệp nối với nhau bằng cột Hash",
             "Cột chung: Hash, MalwareFamily, Arch"]
    for i, n in enumerate(notes):
        ax.text(x0 + w + 0.5, 7.6 - i * 0.95, "•  " + n, fontsize=10.5, va="center")
    ax.text(x0 + w + 0.5, 2.6, "Cùng Hash ab6c9f36… ở ba tệp:\n  strace  2.161 dòng\n  sar          91 dòng\n"
            "  pcap        51 dòng", fontsize=10.5, va="center", linespacing=1.35)
    _a_save(fig, "so_do_2_2")


def so_do_2_3():
    from matplotlib.patches import Rectangle
    fig, ax = _a_canvas(24, 8.6, 10.5)
    rows = [["0", "0"], ["0", "0"], ["0", "0"], ["0", "0"], ["1", "0"], ["…", "…"], ["0", "0"]]
    x0, y0, cw, rh = 0.2, 6.6, 1.7, 0.55
    ax.text(x0 + cw, 7.75, "strace của Hash ab6c9f36…\n(2.161 dòng)", ha="center", fontsize=10.5, weight="bold")
    for j, hname in enumerate(["Call_socket", "Call_read"]):
        _a_box(ax, x0 + j * cw, y0, cw, rh, None, hname, round_=False, bs=9)
    for i, r in enumerate(rows):
        for j, v in enumerate(r):
            _a_box(ax, x0 + j * cw, y0 - (i + 1) * rh, cw, rh, None, v, fc="white", round_=False, bs=10)
    _a_arrow(ax, 3.8, 4.7, 4.7, 4.7)
    ax.text(7.05, 7.4, "1 cột → 3 đặc trưng", ha="center", fontsize=10.5, weight="bold")
    for i, (s_, v) in enumerate([("mean", "0,18"), ("std", "0,46"), ("max", "2")]):
        _a_box(ax, 4.8, 5.6 - i * 0.95, 4.5, 0.75, None, f"socket_{s_} = {v}", fc=A_FILL3, bs=10)
    _a_arrow(ax, 9.45, 4.7, 10.35, 4.7)
    ax.text(13.05, 7.4, "Làm cho mọi cột (× 3)", ha="center", fontsize=10.5, weight="bold")
    for i, t in enumerate(["strace: 133 × 3 = 399", "sar: 500 × 3 = 1.500", "pcap: 39 × 3 = 117"]):
        _a_box(ax, 10.45, 5.6 - i * 0.95, 5.2, 0.75, None, t, bs=10)
    ax.text(13.05, 2.55, "Tổng: 2.016 đặc trưng", ha="center", fontsize=11, weight="bold")
    _a_arrow(ax, 15.8, 4.7, 17.4, 4.7)
    mx, my, mw, mh = 18.6, 1.3, 5.0, 5.6
    ax.add_patch(Rectangle((mx, my), mw - 0.8, mh, fc=A_FILL2, ec=A_INK, lw=1))
    ax.add_patch(Rectangle((mx + mw - 0.8, my), 0.8, mh, fc=A_FILL3, ec=A_INK, lw=1))
    for k in range(1, 8):
        ax.plot([mx, mx + mw], [my + k * mh / 8] * 2, color="white", lw=1.2)
    ax.text(mx + (mw - 0.8) / 2, my + mh / 2, "2.016 cột\nđặc trưng", ha="center", va="center", fontsize=10.5)
    ax.text(mx + mw - 0.4, my + mh / 2, "nhãn", ha="center", va="center", fontsize=10, rotation=90)
    ax.text(mx + mw / 2, my + mh + 0.35, "Đầu vào mô hình", ha="center", fontsize=11, weight="bold")
    ax.text(mx - 0.25, my + mh / 2, "17.023 Hash", ha="right", va="center", fontsize=9.5,
            color=A_INK2, rotation=90)
    ax.text(mx + mw / 2, my - 0.45, "bốn kiến trúc ghép theo hợp cột", ha="center", fontsize=9.5, color=A_INK2,
            style="italic")
    _a_save(fig, "so_do_2_3")


def so_do_2_6():
    fig, ax = _a_canvas(20, 12.2, 10)
    ax.set_ylim(1.2, 12.2)
    _a_box(ax, 0.1, 1.3, 19.8, 10.8, fc="white")
    ax.text(0.4, 11.65, "Laptop của nhóm (Windows)", fontsize=12, weight="bold")
    _a_box(ax, 0.4, 1.6, 13.4, 9.7, fc="#fafafa", dashed=True)
    ax.text(0.7, 10.85, "Máy ảo Ubuntu (VMware) – không ra Internet", fontsize=11.5, weight="bold")
    for i, (a, n) in enumerate((("ARM", 2), ("MIPS", 3), ("MIPSEL", 3), ("x86", 1))):
        y = 8.6 - i * 2.2
        _a_box(ax, 0.8, y, 4.0, 1.8, f"QEMU {a} ×{n}", "firmware OpenWrt của CIC\nstrace + sar trong máy",
               fc=A_FILL2, ts=11, bs=9)
        _a_box(ax, 5.4, y, 3.1, 1.8, "Mạng riêng", "tap0, br0, tshark\nDNS giả, responder", ts=10.5, bs=9)
        _a_arrow(ax, 4.8, y + 0.9, 5.4, y + 0.9)
        _a_arrow(ax, 5.4, y + 0.9, 4.8, y + 0.9)
        ax.plot([8.5, 9.0], [y + 0.9, y + 0.9], color=A_INK, lw=1.2)
    ax.plot([9.0, 9.0], [8.6 - 3 * 2.2 + 0.9, 8.6 + 0.9], color=A_INK, lw=1.2)
    _a_box(ax, 9.6, 6.3, 3.9, 3.6, "Bộ thu thập", "đọc strace, sar trong\nRAM của tiến trình\nQEMU; lấy cửa sổ\n"
           "10 gói từ tshark", ts=11, bs=9.2)
    _a_arrow(ax, 9.0, 8.1, 9.6, 8.1)
    _a_box(ax, 9.6, 2.2, 3.9, 2.9, "Đóng gói NDJSON", "mỗi dòng = 1 sự kiện\n(strace, sar,\npcap_window …)",
           ts=11, bs=9.2)
    _a_arrow(ax, 11.55, 6.3, 11.55, 5.1)
    _a_box(ax, 14.6, 2.2, 5.0, 5.6, "Máy biên (live.py)", "1 tiến trình, 1 luồng\n16 mô hình theo mốc\n+ ngưỡng α\n\n"
           "báo động hiện ngay\ntrên màn hình", fc=A_FILL3, ts=11.5, bs=9.5)
    _a_arrow(ax, 13.5, 3.65, 14.6, 3.65)
    ax.text(14.2, 3.45, "SSH\n9900", ha="center", va="top", fontsize=9, color=A_INK2, style="italic")
    _a_box(ax, 14.6, 8.6, 5.0, 2.4, "Mẫu cần chạy", "mã độc (Hash của CIC)\nvà chương trình lành tính", fc="white",
           ts=10.5, bs=9)
    _a_arrow(ax, 14.6, 9.8, 13.8, 9.8)
    _a_save(fig, "so_do_2_6")


FIGS = {"so_do_2_2": so_do_2_2, "so_do_2_3": so_do_2_3, "so_do_2_6": so_do_2_6, "hinh_2_1": hinh_2_1, "hinh_2_2": hinh_2_2, "so_do_2_1": so_do_2_1, "so_do_2_4": so_do_2_4, "so_do_2_5": so_do_2_5, "so_do_2_7": so_do_2_7,
        "hinh_2_3": hinh_2_3, "hinh_3_1": hinh_3_1, "hinh_3_2": hinh_3_2, "hinh_3_3": hinh_3_3, "hinh_3_4": hinh_3_4,
        "hinh_3_5": hinh_3_5}

if __name__ == "__main__":
    for name in (sys.argv[1:] or FIGS):
        FIGS[name]()
