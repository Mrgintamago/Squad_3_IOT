"""
E0 - Kiểm tra chất lượng dữ liệu (data audit): chứng minh BẰNG SỐ các vấn đề
của dataset để mọi thí nghiệm sau diễn giải đúng.

    1. Số Hash theo kiến trúc x nhãn (bảng đủ / aligned); Unknown = không có STRACE?;
       Hash bị loại khi ghép đủ 3 nguồn (theo nguồn thiếu x nhãn x kiến trúc)
    2. Ngày thu thập (sar_t0): khoảng ngày Benign và mã độc có giao nhau không
    3. Bản ghi STRACE giống hệt nhau (strace_sig) và trùng giữa train / test
    4. Độ dài bản ghi (n_strace, n_sar, n_pcap) theo kiến trúc x nhãn
    5. Baseline "lối tắt": chỉ dùng độ dài 3 nguồn cho 4 bài toán
    6. Đầu dò "đợt thu thập": đoán tháng thu thập của MÃ ĐỘC từ từng nguồn
    7. Đầu dò kiến trúc: đoán Arch từ từng nguồn và từ riêng cờ thiếu (NaN) của SAR
    8. Lối tắt độ dài trong strace_sem_*_mean (Spearman với 1/n_strace)
    9. 23 cột syscall bị cắt cụt tên: Hash nào có giá trị > 0
   10. Dấu vân tay khởi động (thêm theo phản biện độc lập 2026-10-21): syscall thứ 2 có phải
       set_thread_area / set_tls (TLS của trình nạp động) không, có gọi TLS ở bất kỳ đâu không; và
       phép thử "bỏ S syscall đầu": Mirai vs Benign còn tách được không khi mô hình không thấy khởi động

Mô hình học chỉ train trên train-split, báo cáo trên test-split của split chính
(không chọn gì trên test). Mục 1-4, 8, 9 là thống kê mô tả trên toàn bộ dữ liệu.

Đầu ra: outputs/results/offline/audit/<mục>_*.csv + summary.json,
        outputs/figures/offline/audit/*.png (5 hình)
"""

import re
import time
import warnings

import matplotlib.dates as mdates
import numpy as np
import pandas as pd
from matplotlib.patches import Patch

import duckdb

import config as cfg
from offline import data, features as F, metrics, report, splits, zoo

EXP = "audit"
MODS = ("sar", "pcap", "strace")
BENIGN, MALWARE, MIRAI, UNKNOWN, ALL = data.BENIGN, data.MALWARE, data.MIRAI, "Unknown", "Tất cả"
MIN_MONTH_HASHES = 30          # đầu dò tháng: chỉ giữ tháng có >= 30 Hash
N_BOOT_PROBE = 300             # bootstrap cho các đầu dò (nhiều cấu hình); baseline length dùng cfg.N_BOOTSTRAP
TOP_RHO = 10                   # số đặc trưng strace_sem_*_mean có |rho| lớn nhất
TOP_IMPORTANCE = 10            # số cột SAR quan trọng nhất của đầu dò tháng / kiến trúc
CUTOFF_2026 = pd.Timestamp("2026-01-01")   # luật mô tả: sar_t0 >= 01/2026 -> Benign
SKIP_S = (21, 100)             # mục 10: bỏ S dòng đầu (dòng 21 = cửa sổ không còn chứa syscall 0-1)
SKIP_N = (10, 50, 200)         # mục 10: số dòng dùng sau khi bỏ
TLS_CALLS = ("Call_set_thread_area", "Call_set_tls")
PROBE_SETS = ("sar", "pcap", "strace", "strace_raw", "sar:common", "sar_isna")
MONTH_SETS = ("majority", "arch", "family", "length", "sar", "pcap", "strace")
# Màu (bảng màu tham chiếu, thứ tự cố định): xanh = Benign, cam = mã độc, xám = tham chiếu
C_BLUE, C_ORANGE, C_GRAY = "#2a78d6", "#eb6834", "#9a9a96"
GROUP_COLORS = {BENIGN: C_BLUE, MALWARE: C_ORANGE, UNKNOWN: C_GRAY}


# ----------------------------------------------------------------------
# Hàm phụ
# ----------------------------------------------------------------------
def _log(msg: str, t0: float):
    print(f"[audit] {msg} ({time.time() - t0:.0f}s)")


def _group(fam: pd.Series) -> np.ndarray:
    """Benign / Malware / Unknown."""
    return np.select([fam == BENIGN, fam.isin(cfg.DROP_LABELS)], [BENIGN, UNKNOWN], MALWARE)


def _month(ts: pd.Series) -> pd.Series:
    return pd.to_datetime(ts).dt.strftime("%Y-%m")


def _crosstab(df: pd.DataFrame, rows: str, cols: str) -> pd.DataFrame:
    return pd.crosstab(df[rows], df[cols], margins=True, margins_name=ALL).reset_index()


def _agg_totals(df: pd.DataFrame, keys: list, **agg) -> pd.DataFrame:
    """groupby(keys).agg(...) kèm các dòng 'Tất cả' (gộp dần từ khóa cuối lên)."""
    parts = [df.assign(**{c: ALL for c in keys[k:]}).groupby(keys).agg(**agg).reset_index()
             for k in range(len(keys), -1, -1)]
    # sắp theo khóa, dòng "Tất cả" xuống cuối mỗi nhóm
    return (pd.concat(parts, ignore_index=True)
            .sort_values(keys, key=lambda s: s.astype(str).replace(ALL, "\uffff"), kind="stable")
            .reset_index(drop=True))


def _label_counts(s: pd.Series) -> str:
    return ", ".join(f"{k}:{v}" for k, v in s.value_counts().items())


def _probe_X(df: pd.DataFrame, fset: str) -> pd.DataFrame:
    """Ma trận đặc trưng cho đầu dò: nhóm đặc trưng của data, one-hot Arch/họ, hoặc cờ NaN của SAR."""
    if fset in ("arch", "family"):
        return pd.get_dummies(df["Arch" if fset == "arch" else "MalwareFamily"]).astype("float32")
    if fset == "sar_isna":
        cols = [c for c in df.columns if re.match(r"sar_.*_mean(_\d+)?$", c)]   # 1 cờ / cột SAR gốc
        return df[cols].isna().astype("float32")
    return df[data.feature_columns(df.columns, "length" if fset == "majority" else fset)].astype("float32")


def _fit_eval(X: pd.DataFrame, y, hashes, split: dict, model: str = "lgbm", n_boot: int = N_BOOT_PROBE):
    """Train trên train-split, đánh giá trên test-split, tính trên tập lớp CHUNG train ∩ test.
    Trả về (dòng tóm tắt, kết quả evaluate, mô hình)."""
    X, y = X.reset_index(drop=True), np.asarray(y, dtype=object)
    tr, _, te = splits.masks(hashes, split)
    common = sorted(set(y[tr]) & set(y[te]))
    dropped = sorted((set(y[tr]) | set(y[te])) - set(common))
    te = te & np.isin(y, common)
    m = zoo.build(model).fit(X[tr], y[tr])
    pred = m.predict(X[te])
    res = metrics.evaluate(y[te], pred, labels=common)
    lo, hi = metrics.bootstrap_ci(y[te], pred, n=n_boot, labels=common)
    row = {**metrics.flat(res), "f1_ci_lo": lo, "f1_ci_hi": hi, "n_train": int(tr.sum()),
           "n_features": X.shape[1], "labels": "|".join(common), "dropped_labels": "|".join(dropped)}
    return row, res, m


def _top_gain(m, columns, probe: str) -> pd.DataFrame:
    gain = m.booster.booster_.feature_importance("gain")
    top = np.argsort(gain)[::-1][:TOP_IMPORTANCE]
    return pd.DataFrame({"probe": probe, "rank": np.arange(1, len(top) + 1),
                         "feature": np.asarray(columns)[top], "gain_share": gain[top] / max(gain.sum(), 1e-12)})


# ----------------------------------------------------------------------
# 1. Số Hash
# ----------------------------------------------------------------------
def counts(full: pd.DataFrame, al: pd.DataFrame) -> dict:
    report.save_csv(_crosstab(full, "Arch", "MalwareFamily"), EXP, "1_counts_full")
    report.save_csv(_crosstab(al, "Arch", "MalwareFamily"), EXP, "1_counts_aligned")
    unknown = full["MalwareFamily"].isin(cfg.DROP_LABELS)
    tab = full.assign(label=np.where(unknown, UNKNOWN, "Có nhãn"),
                      strace=np.where(full["has_strace"], "Có STRACE", "Không có STRACE"))
    report.save_csv(_crosstab(tab, "label", "strace"), EXP, "1_unknown_vs_strace")

    drop = full[~full["Hash"].isin(set(al["Hash"]))]
    lack = drop[[f"has_{m}" for m in MODS]].apply(
        lambda r: "+".join(m for m, h in zip(MODS, r) if not h) or "không thiếu", axis=1)
    dropped = (drop.assign(missing=lack).groupby(["missing", "MalwareFamily", "Arch"]).size()
               .rename("n_hash").reset_index())
    report.save_csv(dropped, EXP, "1_dropped_by_missing")
    return {"n_full": len(full), "n_aligned": len(al), "n_dropped": len(drop),
            "unknown_equals_no_strace": bool((unknown == ~full["has_strace"]).all()),
            "dropped_by_missing": dropped.groupby("missing")["n_hash"].sum().to_dict(),
            "dropped_labeled": int((~drop["MalwareFamily"].isin(cfg.DROP_LABELS)).sum())}


# ----------------------------------------------------------------------
# 2. Ngày thu thập
# ----------------------------------------------------------------------
def _fig_dates(d: pd.DataFrame):
    fig, ax = report.new_fig(10, 4.5)
    rng = np.random.default_rng(cfg.OFFLINE_SEED)
    ypos = {a: i for i, a in enumerate(cfg.ARCHITECTURES)}
    offset = {BENIGN: 0.25, UNKNOWN: 0.0, MALWARE: -0.25}
    names = {BENIGN: "Benign", MALWARE: "Mã độc (mọi họ)", UNKNOWN: "Unknown (không có STRACE)"}
    for grp, color in GROUP_COLORS.items():
        x = d[d["group"] == grp]
        y = x["Arch"].map(ypos) + offset[grp] + rng.uniform(-0.08, 0.08, len(x))
        ax.scatter(x["t0"], y, s=4, alpha=0.35, color=color, label=f"{names[grp]} ({len(x):,})", rasterized=True)
    ax.set_yticks(range(len(ypos)), list(ypos))
    ax.xaxis.set_major_formatter(mdates.DateFormatter("%m/%Y"))
    ax.set_xlabel("Thời điểm bắt đầu ghi SAR (sar_t0)")
    ax.set_ylabel("Kiến trúc")
    ax.set_title("Thời điểm thu thập (sar_t0) theo kiến trúc và nhãn")
    ax.grid(axis="x", alpha=0.3)
    ax.legend(markerscale=4, loc="upper center", bbox_to_anchor=(0.5, -0.14), ncols=3, fontsize=8, frameon=False)
    report.save_fig(fig, EXP, "2_dates_by_arch")


def dates(full: pd.DataFrame, al: pd.DataFrame) -> dict:
    d = full[full["sar_t0"].notna()].assign(t0=lambda x: pd.to_datetime(x["sar_t0"]))
    d = d.assign(month=d["t0"].dt.strftime("%Y-%m"), group=_group(d["MalwareFamily"]))
    rng = (d.groupby(["Arch", "MalwareFamily"])
           .agg(n_hash=("Hash", "size"), t0_min=("t0", "min"), t0_max=("t0", "max"),
                months=("month", lambda s: ", ".join(sorted(s.unique())))).reset_index())
    report.save_csv(rng, EXP, "2_dates_by_arch_label")
    by_month = pd.crosstab(d["month"], [d["Arch"], d["group"]])
    by_month.columns = [f"{a}|{g}" for a, g in by_month.columns]
    report.save_csv(by_month.reset_index(), EXP, "2_month_by_arch_group")

    a = d[d["Hash"].isin(set(al["Hash"]))]          # khoảng ngày tính trên aligned (Unknown đã loại)
    rows = []
    for arch, g in [(ALL, a)] + list(a.groupby("Arch")):
        b, m = g.loc[g["group"] == BENIGN, "t0"], g.loc[g["group"] == MALWARE, "t0"]
        rows.append({"Arch": arch, "benign_min": b.min(), "benign_max": b.max(),
                     "malware_min": m.min(), "malware_max": m.max(),
                     "overlap": bool(b.min() <= m.max() and m.min() <= b.max()),
                     "gap_days": round((b.min() - m.max()).total_seconds() / 86400, 1),
                     "rule_2026_acc": float(((g["t0"] >= CUTOFF_2026) == (g["group"] == BENIGN)).mean())})
    overlap = pd.DataFrame(rows)
    report.save_csv(overlap, EXP, "2_date_overlap")
    _fig_dates(d)
    o = overlap.set_index("Arch")
    return {"overlap_by_arch": o["overlap"].to_dict(), "gap_days_by_arch": o["gap_days"].to_dict(),
            "rule_2026_acc": float(o.loc[ALL, "rule_2026_acc"])}


# ----------------------------------------------------------------------
# 3. Bản ghi STRACE trùng
# ----------------------------------------------------------------------
def _fig_dup(dup: pd.DataFrame, leak: pd.DataFrame):
    archs = list(cfg.ARCHITECTURES)
    v1 = dup[dup["group"] == ALL].set_index("Arch").loc[archs, "pct_dup"] * 100
    v2 = leak[leak["MalwareFamily"] == ALL].set_index("Arch").loc[archs, "pct_sig_in_train"] * 100
    fig, ax = report.new_fig(8, 4.5)
    x, w = np.arange(len(archs)), 0.38
    for off, v, color, lab in [(-w / 2, v1, C_BLUE, "% Hash có bản ghi giống hệt Hash khác (aligned)"),
                               (w / 2, v2, C_ORANGE, "% Hash test có bản ghi đã xuất hiện trong train")]:
        bars = ax.bar(x + off, v, w - 0.02, color=color, label=lab)
        ax.bar_label(bars, fmt="%.1f%%", fontsize=8, padding=2)
    ax.set_xticks(x, archs)
    ax.set_ylim(0, 100)
    ax.set_xlabel("Kiến trúc")
    ax.set_ylabel("Tỉ lệ Hash (%)")
    ax.set_title("Bản ghi STRACE trùng hệt nhau theo kiến trúc")
    ax.legend(fontsize=8, frameon=False, loc="upper right")
    report.save_fig(fig, EXP, "3_strace_duplicates")


def duplicates(al: pd.DataFrame, split: dict) -> dict:
    g = al.groupby("strace_sig")
    a = al.assign(size=g["Hash"].transform("size"), n_lab=g["MalwareFamily"].transform("nunique"),
                  group=_group(al["MalwareFamily"]))
    a["dup"] = a["size"] > 1
    a["sig_dup"] = a["strace_sig"].where(a["dup"])
    a["sig_multi"] = a["strace_sig"].where(a["n_lab"] > 1)
    dup = _agg_totals(a, ["Arch", "group"], n_hash=("Hash", "size"), n_unique_sig=("strace_sig", "nunique"),
                      n_hash_dup=("dup", "sum"), pct_dup=("dup", "mean"), n_dup_groups=("sig_dup", "nunique"),
                      n_multilabel_groups=("sig_multi", "nunique"), n_hash_multilabel=("sig_multi", "count"))
    report.save_csv(dup, EXP, "3_strace_dup_by_arch")
    top = (a[a["dup"]].groupby("strace_sig")
           .agg(Arch=("Arch", "first"), size=("Hash", "size"), n_strace=("n_strace", "first"),
                labels=("MalwareFamily", _label_counts))
           .sort_values("size", ascending=False).head(10).reset_index())
    report.save_csv(top, EXP, "3_strace_dup_top10")

    # Trùng giữa train và test của split chính: Hash test có bản ghi đã gặp ở train
    tr, _, te = splits.apply(a, split)
    maj = (tr.groupby(["strace_sig", "MalwareFamily"]).size().rename("n").reset_index()
           .sort_values("n", ascending=False).drop_duplicates("strace_sig")
           .set_index("strace_sig")["MalwareFamily"])            # nhãn đa số của mỗi bản ghi trong train
    te = te.assign(in_train=te["strace_sig"].isin(maj.index),
                   same_label=te["strace_sig"].map(maj).eq(te["MalwareFamily"]))
    leak = _agg_totals(te, ["Arch", "MalwareFamily"], n_test=("Hash", "size"), n_sig_in_train=("in_train", "sum"),
                       pct_sig_in_train=("in_train", "mean"), n_same_label_in_train=("same_label", "sum"))
    report.save_csv(leak, EXP, "3_test_sig_in_train")
    _fig_dup(dup, leak)
    d_all, l_all = dup[dup["group"] == ALL].set_index("Arch"), leak[leak["MalwareFamily"] == ALL].set_index("Arch")
    return {"pct_dup_by_arch": d_all["pct_dup"].round(4).to_dict(),
            "n_multilabel_groups": int(d_all.loc[ALL, "n_multilabel_groups"]),
            "n_hash_multilabel": int(d_all.loc[ALL, "n_hash_multilabel"]),
            "sig_spans_multiple_arch": int((g["Arch"].nunique() > 1).sum()),
            "test_pct_sig_in_train_by_arch": l_all["pct_sig_in_train"].round(4).to_dict(),
            "test_same_label_in_train": int(l_all.loc[ALL, "n_same_label_in_train"])}


# ----------------------------------------------------------------------
# 4. Độ dài bản ghi
# ----------------------------------------------------------------------
def _fig_lengths(al: pd.DataFrame):
    fig, ax = report.new_fig(8, 4.5)
    for i, arch in enumerate(cfg.ARCHITECTURES):
        for j, (lab, color) in enumerate([(BENIGN, C_BLUE), (MIRAI, C_ORANGE)]):
            v = al.loc[(al["Arch"] == arch) & (al["MalwareFamily"] == lab), "n_strace"].clip(lower=1)
            bp = ax.boxplot(v, positions=[i + (j - 0.5) * 0.36], widths=0.3, patch_artist=True,
                            flierprops={"markersize": 2, "alpha": 0.3}, medianprops={"color": "#0b0b0b"})
            bp["boxes"][0].set(facecolor=color, alpha=0.8)
    ax.set_yscale("log")
    ax.set_xticks(range(len(cfg.ARCHITECTURES)), cfg.ARCHITECTURES)
    ax.set_xlabel("Kiến trúc")
    ax.set_ylabel("Số dòng STRACE / Hash (≈ số syscall, thang log)")
    ax.set_title("Độ dài bản ghi STRACE: Benign vs Mirai theo kiến trúc")
    ax.legend(handles=[Patch(color=C_BLUE, label=BENIGN), Patch(color=C_ORANGE, label=MIRAI)],
              frameon=False, fontsize=8)
    ax.grid(axis="y", alpha=0.3)
    report.save_fig(fig, EXP, "4_n_strace_box")


def lengths(al: pd.DataFrame) -> dict:
    tab = _agg_totals(al, ["Arch", "MalwareFamily"], n_hash=("Hash", "size"),
                      med_n_strace=("n_strace", "median"), med_n_sar=("n_sar", "median"),
                      med_n_pcap=("n_pcap", "median"))
    report.save_csv(tab, EXP, "4_lengths_by_arch_label")
    _fig_lengths(al)
    t = tab.set_index(["Arch", "MalwareFamily"])
    return {"med_n_strace": {f"{a}|{lab}": float(t.loc[(a, lab), "med_n_strace"])
                             for a in cfg.ARCHITECTURES for lab in (BENIGN, MIRAI)}}


# ----------------------------------------------------------------------
# 5. Baseline "lối tắt" độ dài
# ----------------------------------------------------------------------
def _fig_bars(ax, tab: pd.DataFrame, group_col: str, series_col: str, colors: dict, value="macro_f1"):
    """Cột nhóm có thanh sai số CI 95% (f1_ci_lo / f1_ci_hi)."""
    groups = list(dict.fromkeys(tab[group_col]))
    series = list(dict.fromkeys(tab[series_col]))
    w = 0.8 / len(series)
    for k, s in enumerate(series):
        t = tab[tab[series_col] == s].set_index(group_col).reindex(groups)
        x = np.arange(len(groups)) + (k - (len(series) - 1) / 2) * w
        err = None
        if value == "macro_f1":
            err = np.vstack([t[value] - t["f1_ci_lo"], t["f1_ci_hi"] - t[value]]).clip(min=0)
        ax.bar(x, t[value], w - 0.02, yerr=err, capsize=2, color=colors.get(s, C_GRAY), label=s)
    ax.set_xticks(range(len(groups)), groups)
    ax.set_ylim(0, 1.05)
    ax.grid(axis="y", alpha=0.3)


def length_baseline(al: pd.DataFrame, split: dict) -> dict:
    rows, per_class = [], []
    for task in data.TASKS:
        X, y, info = data.get_xy(al, task, "length")
        for model in ("majority", "tree", "lgbm"):
            row, res, _ = _fit_eval(X, y, info["Hash"], split, model, n_boot=cfg.N_BOOTSTRAP)
            rows.append({"task": task, "model": model, **row})
            per_class.append(metrics.per_class_table(res).assign(task=task, model=model))
    tab = pd.DataFrame(rows)
    report.save_csv(tab, EXP, "5_length_baseline")
    report.save_csv(pd.concat(per_class, ignore_index=True), EXP, "5_length_baseline_per_class")
    fig, ax = report.new_fig(8, 4.5)
    _fig_bars(ax, tab, "task", "model", {"majority": C_GRAY, "tree": C_BLUE, "lgbm": C_ORANGE})
    ax.set_xlabel("Bài toán")
    ax.set_ylabel("Macro-F1 trên test (CI 95%)")
    ax.set_title("Baseline 'lối tắt': chỉ dùng số dòng SAR / PCAP / STRACE")
    ax.set_ylim(0, 1.18)
    ax.legend(title="Mô hình", fontsize=8, frameon=False, ncols=3, loc="upper center")
    report.save_fig(fig, EXP, "5_length_baseline")
    return {f"{r.task}|{r.model}": {"macro_f1": round(r.macro_f1, 4), "ci": [round(r.f1_ci_lo, 4),
            round(r.f1_ci_hi, 4)], "mcc": round(r.mcc, 4)} for r in tab.itertuples()}


# ----------------------------------------------------------------------
# 6. Đầu dò "đợt thu thập" (tháng) - chỉ mã độc
# ----------------------------------------------------------------------
def month_probe(al: pd.DataFrame, split: dict) -> tuple:
    mal = al[al["MalwareFamily"] != BENIGN].assign(month=lambda x: _month(x["sar_t0"]))
    desc = (mal.groupby(["month", "Arch", "MalwareFamily"])
            .agg(n_hash=("Hash", "size"), med_n_strace=("n_strace", "median"), med_n_sar=("n_sar", "median"),
                 med_n_pcap=("n_pcap", "median")).reset_index())
    report.save_csv(desc, EXP, "6_month_arch_family")
    report.save_csv(_crosstab(mal, "month", "Arch"), EXP, "6_month_by_arch")

    # Cả 4 kiến trúc: tháng trùng kiến trúc (04/2025 chỉ có ARM) -> so với baseline 'arch'.
    # Chỉ ARM: ARM có mã độc ở cả 2 đợt -> đầu dò sạch hơn (không lẫn kiến trúc).
    scopes = {"Cả 4 kiến trúc": mal, "Chỉ ARM": mal[mal["Arch"] == "ARM"]}
    rows, tops = [], []
    for scope, df in scopes.items():
        n = df["month"].value_counts()
        df = df[df["month"].isin(n[n >= MIN_MONTH_HASHES].index)].reset_index(drop=True)
        for fset in MONTH_SETS:
            if fset == "arch" and df["Arch"].nunique() == 1:
                continue
            X = _probe_X(df, fset)
            row, _, m = _fit_eval(X, df["month"], df["Hash"], split, "majority" if fset == "majority" else "lgbm")
            rows.append({"scope": scope, "fset": fset, "months_kept": "|".join(sorted(df["month"].unique())),
                         "months_dropped": "|".join(sorted(set(n.index) - set(df["month"]))), **row})
            if fset == "sar":
                tops.append(_top_gain(m, X.columns, f"tháng | {scope}"))
    tab = pd.DataFrame(rows)
    report.save_csv(tab, EXP, "6_month_probe")
    return tab, tops


# ----------------------------------------------------------------------
# 7. Đầu dò kiến trúc
# ----------------------------------------------------------------------
def arch_probe(al: pd.DataFrame, split: dict) -> tuple:
    rows, tops, per_class = [], [], []
    for fset in ("majority",) + PROBE_SETS:
        X = _probe_X(al, fset)
        row, res, m = _fit_eval(X, al["Arch"], al["Hash"], split, "majority" if fset == "majority" else "lgbm")
        rows.append({"fset": fset, **row})
        per_class.append(metrics.per_class_table(res).assign(fset=fset))   # xem MIPS <-> MIPSEL có lẫn không
        if fset == "sar":
            tops.append(_top_gain(m, X.columns, "kiến trúc | sar"))
    tab = pd.DataFrame(rows)
    report.save_csv(tab, EXP, "7_arch_probe")
    report.save_csv(pd.concat(per_class, ignore_index=True), EXP, "7_arch_probe_per_class")
    meta = F.feature_meta()["sar_cols"]
    common = set.intersection(*(set(v) for v in meta.values()))
    union = set().union(*(set(v) for v in meta.values()))
    sar_cols = pd.DataFrame([{"Arch": a, "n_sar_cols": len(set(v)), "n_common_4_arch": len(common),
                              "n_union": len(union), "n_missing_vs_union": len(union - set(v)),
                              "n_only_this_arch": len(set(v) - set().union(*(set(w) for b, w in meta.items()
                                                                              if b != a)))}
                             for a, v in meta.items()])
    report.save_csv(sar_cols, EXP, "7_sar_cols_by_arch")
    return tab, tops


def _fig_probes(month: pd.DataFrame, arch: pd.DataFrame):
    fig, (ax1, ax2) = report.new_fig(13, 4.8, ncols=2, gridspec_kw={"width_ratios": [1, 1.4]})
    t = arch.set_index("fset")
    colors = [C_GRAY if f == "majority" else C_BLUE for f in t.index]
    bars = ax1.barh(range(len(t)), t["accuracy"], color=colors)
    ax1.bar_label(bars, fmt="%.3f", fontsize=8, padding=2)
    ax1.set_yticks(range(len(t)), t.index)
    ax1.invert_yaxis()
    ax1.set_xlim(0, 1.12)
    ax1.set_xlabel("Accuracy trên test")
    ax1.set_title("Đoán KIẾN TRÚC từ từng nguồn đặc trưng")
    ax1.grid(axis="x", alpha=0.3)
    palette = {"Cả 4 kiến trúc": C_BLUE, "Chỉ ARM": C_ORANGE}
    _fig_bars(ax2, month, "fset", "scope", palette)
    ax2.set_xlabel("Nhóm đặc trưng (majority / arch / family = baseline tham chiếu)")
    ax2.set_ylabel("Macro-F1 trên test (CI 95%)")
    ax2.set_title("Đoán THÁNG THU THẬP của mã độc (đợt chạy máy ảo)")
    ax2.legend(fontsize=8, frameon=False, loc="upper left")
    fig.tight_layout()
    report.save_fig(fig, EXP, "6_7_probes")


# ----------------------------------------------------------------------
# 8. Lối tắt độ dài trong strace_sem_*_mean
# ----------------------------------------------------------------------
def length_rho(al: pd.DataFrame) -> dict:
    cols = [c for c in al.columns if c.startswith("strace_sem_") and c.endswith("_mean")]
    inv = 1.0 / al["n_strace"].astype("float64")
    with warnings.catch_warnings():      # cột hằng (syscall không xuất hiện) -> rho = NaN, bỏ qua
        warnings.simplefilter("ignore")
        rho = al[cols].corrwith(inv, method="spearman").dropna()
        per_arch = {a: g[cols].corrwith(1.0 / g["n_strace"].astype("float64"), method="spearman")
                    for a, g in al.groupby("Arch")}
    key = "strace_sem_set_tid_address_mean"
    others = rho.drop(key, errors="ignore")
    pick = [key] + list(others.abs().sort_values(ascending=False).index[:TOP_RHO])
    tab = pd.DataFrame({"feature": pick, "rho_all": rho.reindex(pick).to_numpy()})
    for arch, r in per_arch.items():
        tab[f"rho_{arch}"] = r.reindex(pick).to_numpy()
    tab["frac_nonzero"] = (al[pick] > 0).mean().to_numpy()
    # chỉ trên Hash CÓ gọi syscall đó: mean ≈ (số cửa sổ chứa nó) / n_strace -> gần như hàm của độ dài
    tab["rho_when_present"] = [al.loc[al[c] > 0, c].corr(inv[al[c] > 0], method="spearman") for c in pick]
    report.save_csv(tab, EXP, "8_length_rho")
    return {"rho_set_tid_address": round(float(rho.get(key, np.nan)), 4),
            "rho_set_tid_address_when_present": round(float(tab.loc[0, "rho_when_present"]), 4),
            "n_features_abs_rho_gt_0.8": int((rho.abs() > 0.8).sum()), "n_features": int(len(rho)),
            "top_rho": {r.feature: round(r.rho_all, 4) for r in tab.iloc[1:].itertuples()}}


# ----------------------------------------------------------------------
# 9. Cột syscall bị cắt cụt tên
# ----------------------------------------------------------------------
def truncated(al: pd.DataFrame) -> dict:
    calls = F.truncated_calls()
    pos = pd.DataFrame({c: al[f"strace_raw_{F.clean_name(c[5:])}_max"].to_numpy() > 0 for c in calls})
    pos["Arch"], pos["MalwareFamily"] = al["Arch"].to_numpy(), al["MalwareFamily"].to_numpy()
    long = (pos.groupby(["Arch", "MalwareFamily"])[calls].sum().reset_index()
            .melt(id_vars=["Arch", "MalwareFamily"], var_name="call", value_name="n_hash_gt0"))
    long = long[long["n_hash_gt0"] > 0].sort_values(["call", "Arch", "MalwareFamily"])
    report.save_csv(long, EXP, "9_truncated_by_arch_label")
    benign = (al["MalwareFamily"] == BENIGN).to_numpy()
    summ = pd.DataFrame({"call": calls, "n_hash_gt0": [int(pos[c].sum()) for c in calls],
                         "n_benign": [int(pos.loc[benign, c].sum()) for c in calls],
                         "n_malware": [int(pos.loc[~benign, c].sum()) for c in calls],
                         "archs": [", ".join(sorted(pos.loc[pos[c], "Arch"].unique())) for c in calls]})
    report.save_csv(summ, EXP, "9_truncated_summary")
    any_pos = pos[calls].any(axis=1)
    by = pd.crosstab([pos["Arch"], pos["MalwareFamily"]], any_pos).reindex(columns=[True], fill_value=0)
    return {"n_hash_any_truncated": int(any_pos.sum()),
            "n_benign_any_truncated": int((any_pos & benign).sum()),
            "n_calls_never_used": int((summ["n_hash_gt0"] == 0).sum()),
            "any_truncated_by_arch_label": {f"{a}|{lab}": int(v) for (a, lab), v in by[True].items() if v}}


# ----------------------------------------------------------------------
# 10. Dấu vân tay khởi động + phép thử bỏ khởi động (đọc thẳng parquet thô)
# ----------------------------------------------------------------------
def _tls_expr(calls: list) -> str:
    return " + ".join(f'coalesce("{c}", 0)' for c in calls if c in TLS_CALLS) or "0"


def startup_tls(al: pd.DataFrame) -> tuple:
    """Mỗi Hash: syscall 2 có phải TLS (dòng 1 - dòng 0 của cửa sổ trượt), có gọi TLS ở bất kỳ đâu."""
    con, parts = duckdb.connect(), []
    con.sql(f"SET threads={cfg.N_JOBS}")
    for arch in cfg.ARCHITECTURES:
        p = cfg.get_arch_paths(arch)["strace"]
        tls = _tls_expr([c for c in F._schema(p) if c.startswith(cfg.STRACE_CALL_PREFIX)])
        parts.append(con.sql(f"""
            WITH r AS (SELECT Hash, file_row_number rn, {tls} AS t FROM {F._src(p)}),
                 s AS (SELECT Hash, min(rn) s FROM r GROUP BY Hash)
            SELECT r.Hash, max(CASE WHEN rn - s = 1 THEN t END) - max(CASE WHEN rn - s = 0 THEN t END) > 0 AS tls_2,
                   max(t) > 0 AS tls_any
            FROM r JOIN s USING (Hash) GROUP BY r.Hash""").df())
    d = al[["Hash", "Arch", "MalwareFamily"]].merge(pd.concat(parts), on="Hash", how="left")
    d["tls_2"] = d["tls_2"].fillna(False).astype(bool)
    tab = (d.groupby(["Arch", "MalwareFamily"])
           .agg(n_hash=("Hash", "size"), n_tls_syscall_2=("tls_2", "sum"), frac_tls_syscall_2=("tls_2", "mean"),
                frac_tls_any=("tls_any", "mean")).reset_index())
    report.save_csv(tab, EXP, "10_startup_tls")
    by = d.groupby("MalwareFamily")["tls_2"].mean()
    return tab, {"frac_tls_syscall_2": {k: round(float(v), 4) for k, v in by.items()}}


def _skip_features(S: int) -> dict:
    """{N: bảng Hash + mean/std/max số đếm syscall (tên gộp) trên dòng [S, S+N)}."""
    con, trunc, out = duckdb.connect(), set(F.truncated_calls()), {n: [] for n in SKIP_N}
    con.sql(f"SET threads={cfg.N_JOBS}")
    for arch in cfg.ARCHITECTURES:
        p = cfg.get_arch_paths(arch)["strace"]
        groups = F._sem_groups([c for c in F._schema(p) if c.startswith(cfg.STRACE_CALL_PREFIX)], trunc)
        expr = {F.clean_name(n): F._sem_expr(m) for n, m in groups.items()}
        con.sql(f"""CREATE OR REPLACE TEMP TABLE pre AS
            WITH st AS (SELECT Hash, min(file_row_number) s FROM {F._src(p)} GROUP BY Hash)
            SELECT r.Hash, r.file_row_number - st.s AS k, {", ".join(f'{e} AS "{n}"' for n, e in expr.items())}
            FROM {F._src(p)} r JOIN st USING (Hash)
            WHERE r.file_row_number - st.s >= {S} AND r.file_row_number - st.s < {S + max(SKIP_N)}""")
        for n in SKIP_N:
            aggs = [a for name in expr for a in F._aggs(f'"{name}"', f"strace_sem_{name}")]
            out[n].append(con.sql(f"SELECT Hash, {', '.join(aggs)} FROM pre WHERE k < {S + n} GROUP BY Hash").df())
    return {n: pd.concat(v, ignore_index=True, sort=False).fillna(0) for n, v in out.items()}


def skip_startup(al: pd.DataFrame, split: dict) -> pd.DataFrame:
    """Mirai vs Benign chỉ từ đoạn SAU khởi động: lgbm trên train, τ trên val (FPR lành tính <= 1%), chấm test.
    Chỉ chấm Hash còn dữ liệu sau dòng S. Biến thể khong_tls bỏ thêm cột set_thread_area (gộp cả set_tls)."""
    rows = []
    for S in SKIP_S:
        for n, feat in _skip_features(S).items():
            df = al[["Hash", "MalwareFamily"]].merge(feat, on="Hash")
            df = df[df["MalwareFamily"].isin([BENIGN, MIRAI])].reset_index(drop=True)
            y = df["MalwareFamily"].to_numpy()
            tr, va, te = splits.masks(df["Hash"], split)
            for variant in ("bo_khoi_dong", "bo_khoi_dong_khong_tls"):
                cols = [c for c in df.columns if c.startswith("strace_sem_")
                        and not (variant.endswith("tls") and "set_thread_area" in c)]
                X = df[cols].astype("float32")
                m = zoo.build("lgbm", n_estimators=150, learning_rate=0.2).fit(X[tr], y[tr])
                s_va, s_te = m.proba(X[va], MIRAI), m.proba(X[te], MIRAI)
                alert = s_te > metrics.threshold_at_fpr(s_va[y[va] == BENIGN], cfg.TARGET_FPR)
                rows.append({"S": S, "N": n, "variant": variant, "n_test_mirai": int((y[te] == MIRAI).sum()),
                             "n_test_benign": int((y[te] == BENIGN).sum()),
                             "tpr": float(alert[y[te] == MIRAI].mean()), "fpr": float(alert[y[te] == BENIGN].mean())})
    tab = pd.DataFrame(rows)
    report.save_csv(tab, EXP, "10_skip_startup")
    return tab


# ----------------------------------------------------------------------
def run() -> dict:
    t0 = time.time()
    full = F.load_full()
    al = data.aligned(full)
    split = splits.get_split(al)
    out = {"split_id": split["split_id"]}
    out["counts"] = counts(full, al)
    out["dates"] = dates(full, al)
    out["duplicates"] = duplicates(al, split)
    out["lengths"] = lengths(al)
    _log("xong mục 1-4", t0)
    out["length_baseline"] = length_baseline(al, split)
    _log("xong mục 5 (baseline độ dài)", t0)
    month, tops_m = month_probe(al, split)
    _log("xong mục 6 (đầu dò tháng)", t0)
    arch, tops_a = arch_probe(al, split)
    _log("xong mục 7 (đầu dò kiến trúc)", t0)
    report.save_csv(pd.concat(tops_m + tops_a, ignore_index=True), EXP, "6_7_probe_top_sar_features")
    _fig_probes(month, arch)
    out["month_probe"] = {f"{r.scope}|{r.fset}": {"macro_f1": round(r.macro_f1, 4),
                                                   "ci": [round(r.f1_ci_lo, 4), round(r.f1_ci_hi, 4)],
                                                   "accuracy": round(r.accuracy, 4)} for r in month.itertuples()}
    out["arch_probe_acc"] = {r.fset: round(r.accuracy, 4) for r in arch.itertuples()}
    out["length_rho"] = length_rho(al)
    out["truncated"] = truncated(al)
    out["startup_tls"] = startup_tls(al)[1]
    skip = skip_startup(al, split)
    out["skip_startup_tpr_fpr"] = {f"S{r.S}|N{r.N}|{r.variant}": [round(r.tpr, 4), round(r.fpr, 4)]
                                   for r in skip.itertuples()}
    _log("xong mục 10 (dấu vân tay khởi động)", t0)
    out["seconds"] = round(time.time() - t0, 1)
    report.save_json(out, EXP, "summary")
    _log("xong", t0)
    return out


if __name__ == "__main__":
    import json
    print(json.dumps(run(), ensure_ascii=False, indent=1, default=str))
