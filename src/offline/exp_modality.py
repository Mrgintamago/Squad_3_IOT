"""
E3 - So sánh nguồn dữ liệu: mỗi nguồn (PCAP / SAR / STRACE) đóng góp bao nhiêu, và
gateway thụ động (chỉ thấy PCAP) mất bao nhiêu so với cách có tác tử trên thiết bị.

Cách làm:
  - Split chính theo Hash, 4 bài toán (family, binary, mirai, malfam) x 8 nhóm đặc trưng:
    length (chỉ số dòng - baseline lối tắt), pcap, sar, strace, pcap+sar, pcap+strace,
    sar+strace, all. Mô hình lgbm cấu hình mặc định của zoo (300 cây, không tinh chỉnh,
    giống benchmark). Thêm logreg (đối chứng tuyến tính) cho 'pcap' và 'all'.
  - "Ghép nguồn" = nối đặc trưng tổng hợp 1 dòng/Hash (early fusion). Ba nguồn không đồng
    bộ thời gian nên KHÔNG có ghép theo thời gian.
  - Chỉ số test: macro-F1 + CI 95% bootstrap theo Hash, MCC, detection (mọi họ != Benign là
    dương tính) với ngưỡng mặc định (argmax) và ngưỡng chọn trên VALIDATION để FPR lành tính
    <= cfg.TARGET_FPR; tách báo nhầm Mirai. TPR/FPR kèm CI Wilson 95%.
  - Đóng góp nguồn: hiệu macro-F1 giữa 2 nhóm đặc trưng trên CÙNG tập test, CI 95% bootstrap
    GHÉP CẶP (cùng mẫu lấy lại cho 2 mô hình). VD all - pcap = gateway thụ động mất bao nhiêu;
    all - (pcap+sar) = đóng góp biên của STRACE.
  - Bảng chi phí thu thập: số đặc trưng, cần cài gì, gateway thụ động có làm được không,
    lượng dữ liệu thô mỗi Hash (trung vị), kèm macro-F1 test để đọc chi phí - lợi ích.
  - Test chỉ để báo cáo; validation dùng cho ngưỡng FPR và ghi lại để đối chiếu.

Đầu ra outputs/results/offline/modality/:
  summary.csv        1 dòng / (bài toán, mô hình, nhóm đặc trưng): test (+CI), val, detection,
                     ngưỡng FPR, tách báo nhầm Mirai, thời gian fit
  macro_f1_table.csv bảng rút gọn: bài toán x nhóm đặc trưng (lgbm), "0.795 [0.74-0.85]"
  contrib.csv        hiệu macro-F1 giữa các nhóm đặc trưng (CI ghép cặp) - đóng góp từng nguồn
  cost.csv           chi phí thu thập / triển khai từng nhóm đặc trưng + macro-F1 lgbm
  per_class.csv      precision / recall / F1 / support từng lớp (test)
  per_arch.csv       chỉ số theo kiến trúc trên test (lgbm), CI bootstrap n=N_BOOT_ARCH
  summary.json       tóm tắt (= giá trị run() trả về) + ghi chú diễn giải
Hình outputs/figures/offline/modality/: heatmap_macro_f1, mirai_tpr_fpr, contrib, lgbm_vs_logreg,
per_arch_mirai.
"""

import time
import warnings

import numpy as np
import pandas as pd
from sklearn.exceptions import ConvergenceWarning
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo

EXP = "modality"
MODEL = "lgbm"                       # cấu hình mặc định zoo (300 cây, lr 0.1) - không tinh chỉnh
LINEAR = "logreg"                    # đối chứng tuyến tính
LINEAR_FSETS = ("pcap", "all")
FSETS = ["length", "pcap", "sar", "strace", "pcap+sar", "pcap+strace", "sar+strace", "all"]
SOURCES = ("pcap", "sar", "strace")
N_BOOT_ARCH = 300                    # bootstrap cho bảng theo kiến trúc (nhiều ô nhỏ)
BENIGN, MALWARE, MIRAI = data.BENIGN, data.MALWARE, data.MIRAI

# (nhóm A, nhóm B, ý nghĩa của hiệu macro-F1 A - B, nhãn ngắn cho hình)
COMPARISONS = [
    ("all", "pcap", "Gateway thụ động mất bao nhiêu (all - pcap)", "gateway thụ động mất"),
    ("pcap+sar", "pcap", "Thêm tác tử nhẹ /proc vào gateway (pcap+sar - pcap)", "thêm tác tử /proc"),
    ("all", "pcap+sar", "Đóng góp biên STRACE / thêm ptrace (all - pcap+sar)", "biên STRACE (ptrace)"),
    ("all", "pcap+strace", "Đóng góp biên SAR (all - pcap+strace)", "biên SAR"),
    ("all", "sar+strace", "Đóng góp biên PCAP (all - sar+strace)", "biên PCAP"),
]

# Chi phí thu thập của từng nguồn (mức 0 = không đụng thiết bị, 2 = nặng nhất)
SOURCE_COST = {
    "pcap": (0, "gateway/switch bắt gói (cổng mirror) rồi tính thống kê luồng - không cài gì lên thiết bị"),
    "sar": (1, "tác tử nhẹ trên thiết bị đọc /proc (sysstat/sar) mỗi giây"),
    "strace": (2, "theo dõi syscall bằng ptrace (strace) trên thiết bị: cần root, làm chậm tiến trình, "
                  "mã độc có thể phát hiện và né (anti-tracing)"),
}
LEVEL_NAME = {0: "gateway thụ động", 1: "tác tử nhẹ trên thiết bị", 2: "ptrace trên thiết bị (nặng)"}
TASK_TITLE = {"family": "family\n(Lành tính + 4 họ)", "binary": "binary\n(Lành tính vs Mã độc)",
              "mirai": "mirai\n(Mirai vs Lành tính)", "malfam": "malfam\n(chỉ mã độc, phân họ)"}
COLOR = {"bar": "#2a78d6", "alt": "#eb6834", "third": "#1baf7a", "ink": "#52514e"}
TEST_COLS = ["accuracy", "macro_f1", "mcc", "balanced_accuracy"]
RARE = ("Gafgyt", "Generic")

NOTES = {
    "lop_lon": "test_macro_f1_lop_lon = macro-F1 bỏ Gafgyt, Generic (~10 Hash test mỗi lớp): hiệu nhỏ giữa các nhóm "
               "đặc trưng ở macro-F1 đầy đủ thường chỉ do vài Hash của 2 lớp này (phản biện độc lập 2026-10-21).",
    "shortcut_ngay_thu_thap": "Benign thu 01/2026, mã độc thu 2025 (mọi kiến trúc) -> binary và mirai có thể "
                              "học 'đợt thu thập' (trạng thái hệ thống, độ dài bản ghi) thay vì hành vi; điểm gần "
                              "1.0 ở các bài toán này, kể cả với 'length', KHÔNG chứng minh nguồn đó phát hiện "
                              "được mã độc. malfam (chỉ mã độc, cùng năm 2025) là bài toán sạch hơn để so nguồn.",
    "length": "'length' = chỉ số dòng n_sar/n_pcap/n_strace: baseline lối tắt, cần cả 3 nguồn để đếm, "
              "không phải bộ phát hiện triển khai được.",
    "fusion": "Ghép nguồn = nối đặc trưng tổng hợp mỗi Hash (mean/std/max); 3 nguồn không đồng bộ thời gian.",
    "pcap": "PCAP ở đây là thống kê gói/luồng từ sandbox - gateway thật thấy được loại đặc trưng này, nhưng "
            "lưu lượng thật lẫn nhiều thiết bị, có NAT/mã hóa, nên kết quả gateway ngoài đời có thể thấp hơn.",
    "arm": "ARM: 69% Hash có bản ghi STRACE trùng Hash khác; Mirai ARM trung vị 34 syscall và gần như không "
           "có Telnet -> xem per_arch.csv khi diễn giải PCAP/STRACE trên ARM.",
    "strace": "strace = tên syscall đã gộp giữa kiến trúc ('sem'), bỏ 23 cột tên bị cắt cụt.",
    "model": "lgbm cấu hình mặc định zoo (300 cây), không tinh chỉnh; logreg chỉ chạy cho pcap và all.",
    "threshold": f"thr_* = ngưỡng trên điểm 1 - P(Benign) chọn trên validation để FPR lành tính <= {cfg.TARGET_FPR}; "
                 "det_* = ngưỡng mặc định (argmax). Ngưỡng FPR dùng HẾT ngân sách báo nhầm trên val: khi mô "
                 "hình đã tách gần hoàn hảo, ngưỡng này thấp hơn argmax nên FPR test có thể tăng mà TPR không tăng.",
}


# ----------------------------------------------------------------------
# Chỉ số
# ----------------------------------------------------------------------
def _common_labels(y_train, y_eval):
    """Tập lớp chung train/đánh giá và các lớp bị bỏ (chỉ có ở 1 phía)."""
    tr, ev = set(y_train), set(y_eval)
    return sorted(tr & ev), sorted(tr ^ ev)


def _codes(ys, labels) -> np.ndarray:
    """Nhãn chuỗi -> số 0..k-1; nhãn ngoài tập lớp -> k."""
    idx = {lab: i for i, lab in enumerate(labels)}
    return np.array([idx.get(v, len(labels)) for v in ys], dtype=np.int64)


def _f1_codes(a, b, k: int) -> float:
    """macro-F1 trên k lớp từ nhãn đã mã hóa (bằng sklearn f1_score(labels, 'macro', zero_division=0))."""
    c = np.bincount(a * (k + 1) + b, minlength=(k + 1) ** 2).reshape(k + 1, k + 1)
    tp = np.diag(c)[:k]
    den = c[:k, :].sum(1) + c[:, :k].sum(0)
    return float(np.mean(np.where(den > 0, 2 * tp / np.maximum(den, 1), 0.0)))


def _macro_f1_ci(y_true, y_pred, labels, n=cfg.N_BOOTSTRAP):
    k = len(labels)

    def fn(a, b):
        return _f1_codes(a.astype(np.int64), b.astype(np.int64), k)
    return metrics.bootstrap_ci(_codes(y_true, labels), _codes(y_pred, labels), fn=fn, n=n)


def _diff_ci(y_true, pred_a, pred_b, labels, n=cfg.N_BOOTSTRAP):
    """CI 95% của macro-F1(a) - macro-F1(b), ghép cặp: 2 dự đoán chấm trên CÙNG mẫu lấy lại.
    Mã hóa cặp (a, b) thành 1 số để dùng lại metrics.bootstrap_ci."""
    k, m = len(labels), len(labels) + 1
    pair = _codes(pred_a, labels) * m + _codes(pred_b, labels)

    def fn(t, p):
        t, p = t.astype(np.int64), p.astype(np.int64)
        return _f1_codes(t, p // m, k) - _f1_codes(t, p % m, k)
    return metrics.bootstrap_ci(_codes(y_true, labels), pair, fn=fn, n=n)


def _major_f1(y_true, y_pred, labels) -> float:
    """macro-F1 'lớp lớn': bỏ Gafgyt, Generic (mỗi lớp ~10 Hash test, 1 Hash đổi ~0,02 macro-F1).
    Thêm theo phản biện độc lập 2026-10-21. Chỉ tính trên Hash có nhãn thật thuộc các lớp còn lại."""
    major = [c for c in labels if c not in RARE]
    keep = np.isin(np.asarray(y_true, dtype=object), major)
    if len(major) == len(labels) or not keep.any():
        return np.nan
    return metrics.evaluate(np.asarray(y_true, dtype=object)[keep], np.asarray(y_pred, dtype=object)[keep],
                            major)["macro_f1"]


def _score(y_true, y_pred, labels, n_boot=cfg.N_BOOTSTRAP) -> dict:
    """evaluate() trên các Hash có nhãn thật thuộc tập lớp (+ CI macro-F1 nếu n_boot > 0)."""
    y_true, y_pred = np.asarray(y_true, dtype=object), np.asarray(y_pred, dtype=object)
    keep = np.isin(y_true, labels)
    res = metrics.evaluate(y_true[keep], y_pred[keep], labels)
    if n_boot:
        res["macro_f1_lo"], res["macro_f1_hi"] = _macro_f1_ci(y_true[keep], y_pred[keep], labels, n_boot)
    return res


def _wilson(k: int, n: int, z: float = 1.96):
    """CI 95% Wilson cho tỉ lệ k/n (TPR, FPR)."""
    if n == 0:
        return np.nan, np.nan
    p, d = k / n, 1 + z * z / n
    c = (p + z * z / (2 * n)) / d
    h = z * np.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / d
    return (0.0 if k == 0 else c - h), (1.0 if k == n else c + h)


def _det(prefix: str, y_true, y_alert) -> dict:
    """metrics.detection (Malware dương tính) + CI Wilson của TPR/FPR."""
    d = metrics.detection(y_true, y_alert)
    out = {f"{prefix}{k}": v for k, v in d.items()}
    out[f"{prefix}tpr_lo"], out[f"{prefix}tpr_hi"] = _wilson(d["tp"], d["tp"] + d["fn"])
    out[f"{prefix}fpr_lo"], out[f"{prefix}fpr_hi"] = _wilson(d["fp"], d["fp"] + d["tn"])
    return out


def _detection_cols(model, X, y, va, te, pred_te) -> dict:
    """Detection test ở ngưỡng mặc định và ở ngưỡng chọn trên val (FPR lành tính <= TARGET_FPR)."""
    s_va, s_te = 1 - model.proba(X[va], BENIGN), 1 - model.proba(X[te], BENIGN)
    tau = metrics.threshold_at_fpr(s_va[y[va] == BENIGN], cfg.TARGET_FPR)
    alert = np.where(s_te > tau, MALWARE, BENIGN)
    return {**_det("det_", y[te], pred_te), "thr_tau": tau, **_det("thr_", y[te], alert)}


def _mirai_cols(y_true, y_pred) -> dict:
    return {f"mirai_{k}": v for k, v in metrics.mirai_breakdown(y_true, y_pred).items() if k != "target"}


# ----------------------------------------------------------------------
# Huấn luyện + đánh giá 1 cấu hình
# ----------------------------------------------------------------------
def _fit(name, X, y):
    with warnings.catch_warnings(record=True) as w:
        warnings.simplefilter("always", ConvergenceWarning)
        t0 = time.perf_counter()
        model = zoo.build(name).fit(X, y)
        fit_s = time.perf_counter() - t0
    converged = not any(issubclass(x.category, ConvergenceWarning) for x in w)
    return model, fit_s, converged


def _run_config(task, name, fset, xy, split):
    """Fit train, chấm val + test. Trả về (dòng tóm tắt, bảng từng lớp, dự đoán test)."""
    X, y, info = xy
    tr, va, te = splits.masks(info["Hash"], split)
    model, fit_s, converged = _fit(name, X[tr], y[tr])
    pred_va, pred_te = model.predict(X[va]), model.predict(X[te])
    labels, dropped = _common_labels(y[tr], y[te])
    res_te = _score(y[te], pred_te, labels)
    res_va = _score(y[va], pred_va, _common_labels(y[tr], y[va])[0], n_boot=0)
    row = {"task": task, "model": name, "fset": fset, "n_features": X.shape[1],
           "n_train": int(tr.sum()), "n_val": int(va.sum()), "n_test": int(te.sum()),
           "labels": "|".join(labels), "dropped_labels": "|".join(dropped),
           "fit_s": fit_s, "converged": converged,
           **{f"test_{k}": res_te[k] for k in TEST_COLS + ["macro_f1_lo", "macro_f1_hi"]},
           "test_macro_f1_lop_lon": _major_f1(y[te], pred_te, labels),
           **{f"val_{k}": res_va[k] for k in TEST_COLS}}
    if BENIGN in labels:
        row.update(_detection_cols(model, X, y, va, te, pred_te))
    if MIRAI in labels:
        row.update(_mirai_cols(y[te], pred_te))
    pc = metrics.per_class_table(res_te).assign(task=task, model=name, fset=fset)
    print(f"[modality] {task:7s} {name:6s} {fset:12s} ({X.shape[1]:4d} cột) fit {fit_s:5.1f}s  "
          f"test macro-F1 {res_te['macro_f1']:.3f}  MCC {res_te['mcc']:.3f}")
    return row, pc, pred_te


def _per_arch(task, fset, y_train, y_test, pred_test, arch_test) -> list:
    """Chỉ số test theo kiến trúc (tập lớp = lớp chung giữa train và phần test của kiến trúc)."""
    rows = []
    for arch in sorted(set(arch_test)):
        m = arch_test == arch
        labels, dropped = _common_labels(y_train, y_test[m])
        res = _score(y_test[m], pred_test[m], labels, n_boot=N_BOOT_ARCH)
        row = {"task": task, "model": MODEL, "fset": fset, "arch": arch, "n": int(m.sum()),
               "labels": "|".join(labels), "missing_labels": "|".join(sorted(set(labels) ^ set(y_train))),
               **{k: res[k] for k in ("macro_f1", "macro_f1_lo", "macro_f1_hi", "mcc")}}
        if BENIGN in labels and len(labels) > 1:
            row.update({k: v for k, v in _det("det_", y_test[m], pred_test[m]).items()
                        if k.split("_", 1)[1] in ("tpr", "fpr", "tpr_lo", "tpr_hi", "fpr_lo", "fpr_hi")})
        if MIRAI in labels:
            mb = metrics.mirai_breakdown(y_test[m], pred_test[m])
            row.update({"mirai_recall": mb["recall"], "mirai_precision": mb["precision"],
                        "mirai_fp_benign": mb["fp_benign"], "mirai_fp_other_family": mb["fp_other_family"]})
        rows.append(row)
    return rows


# ----------------------------------------------------------------------
# Bảng tổng hợp
# ----------------------------------------------------------------------
def _contrib(preds, ys, summary) -> pd.DataFrame:
    """Hiệu macro-F1 test giữa 2 nhóm đặc trưng (lgbm), CI ghép cặp."""
    f1 = summary[summary["model"] == MODEL].set_index(["task", "fset"])["test_macro_f1"]
    rows = []
    for task in data.TASKS:
        y_te, labels = ys[task]["y_te"], ys[task]["labels"]
        for a, b, meaning, short in COMPARISONS:
            lo, hi = _diff_ci(y_te, preds[(task, MODEL, a)], preds[(task, MODEL, b)], labels)
            diff = f1[(task, a)] - f1[(task, b)]
            rows.append({"task": task, "fset_a": a, "fset_b": b, "meaning": meaning, "short": short,
                         "macro_f1_a": f1[(task, a)], "macro_f1_b": f1[(task, b)],
                         "diff": diff, "diff_lo": lo, "diff_hi": hi,
                         "significant": bool(lo > 0 or hi < 0)})
    return pd.DataFrame(rows)


def _cost_table(df, summary) -> pd.DataFrame:
    """Chi phí thu thập / triển khai của từng nhóm đặc trưng + macro-F1 test của lgbm."""
    f1 = summary[summary["model"] == MODEL].pivot(index="fset", columns="task", values="test_macro_f1")
    median_rows = {s: float(df[f"n_{s}"].median()) for s in SOURCES}
    rows = []
    for fset in FSETS:
        srcs = list(SOURCES) if fset == "length" else fset.replace("all", "pcap+sar+strace").split("+")
        level = max(SOURCE_COST[s][0] for s in srcs)
        cols = data.feature_columns(df.columns, fset)
        row = {"fset": fset, "sources": "+".join(srcs), "n_features": len(cols),
               "n_features_common_4arch": len(data.feature_columns(df.columns, f"{fset}:common")),
               **{f"n_features_{s}": sum(c.startswith(f"{s}_") for c in cols) for s in SOURCES},
               **{f"median_rows_{s}": (median_rows[s] if s in srcs else np.nan) for s in SOURCES},
               "deploy_level": level, "deploy_name": LEVEL_NAME[level],
               "passive_gateway_ok": srcs == ["pcap"], "needs_device_agent": level >= 1,
               "needs_ptrace": "strace" in srcs,
               "install": " + ".join(SOURCE_COST[s][1] for s in srcs),
               **{f"lgbm_macro_f1_{t}": f1.loc[fset, t] for t in data.TASKS}}
        if fset == "length":
            row["install"] = "baseline lối tắt: đếm số dòng của cả 3 nguồn - không phải bộ phát hiện triển khai được"
        rows.append(row)
    return pd.DataFrame(rows)


def _f1_table(summary) -> pd.DataFrame:
    """Bảng rút gọn bài toán x nhóm đặc trưng: 'macro-F1 [CI]' (lgbm) + MCC."""
    s = summary[summary["model"] == MODEL]
    rows = []
    for task in data.TASKS:
        r = s[s["task"] == task].set_index("fset")
        rows.append({"task": task, "metric": "macro_f1 [CI 95%]",
                     **{f: f"{r.at[f, 'test_macro_f1']:.3f} [{r.at[f, 'test_macro_f1_lo']:.3f}-"
                           f"{r.at[f, 'test_macro_f1_hi']:.3f}]" for f in FSETS}})
        rows.append({"task": task, "metric": "mcc", **{f: f"{r.at[f, 'test_mcc']:.3f}" for f in FSETS}})
        if r["test_macro_f1_lop_lon"].notna().any():
            rows.append({"task": task, "metric": "macro_f1 lớp lớn (bỏ Gafgyt, Generic)",
                         **{f: f"{r.at[f, 'test_macro_f1_lop_lon']:.3f}" for f in FSETS}})
    return pd.DataFrame(rows)


# ----------------------------------------------------------------------
# Hình
# ----------------------------------------------------------------------
def _fset_label(fset, n=None):
    return fset if n is None else f"{fset}\n({n} cột)"


def _fig_heatmap(summary):
    s = summary[summary["model"] == MODEL]
    piv = {k: s.pivot(index="task", columns="fset", values=k).loc[list(data.TASKS), FSETS]
           for k in ("test_macro_f1", "test_macro_f1_lo", "test_macro_f1_hi")}
    nfeat = s.drop_duplicates("fset").set_index("fset")["n_features"]
    v = piv["test_macro_f1"].to_numpy()
    fig, ax = report.new_fig(13, 5.2)
    im = ax.imshow(v, cmap="Blues", vmin=0, vmax=1, aspect="auto")
    for i in range(v.shape[0]):
        for j in range(v.shape[1]):
            ax.text(j, i, f"{v[i, j]:.3f}\n[{piv['test_macro_f1_lo'].iat[i, j]:.2f}-"
                          f"{piv['test_macro_f1_hi'].iat[i, j]:.2f}]",
                    ha="center", va="center", fontsize=9, color="white" if v[i, j] > 0.6 else "#0b0b0b")
    ax.set_xticks(range(len(FSETS)), [_fset_label(f, nfeat[f]) for f in FSETS], fontsize=9)
    ax.set_yticks(range(len(data.TASKS)), [TASK_TITLE[t] for t in data.TASKS], fontsize=9)
    ax.set_xlabel("Nhóm đặc trưng (nguồn dữ liệu)")
    ax.set_title("macro-F1 trên tập test theo bài toán và nguồn dữ liệu - LightGBM, split chính\n"
                 "(trong ngoặc: CI 95% bootstrap theo Hash; binary/mirai có lối tắt ngày thu thập)")
    fig.colorbar(im, ax=ax, fraction=0.03, label="macro-F1 (test)")
    return report.save_fig(fig, EXP, "heatmap_macro_f1")


def _err(val, lo, hi):
    """Độ dài thanh lỗi (>= 0; CI percentile có thể không chứa đúng giá trị điểm)."""
    val, lo, hi = (np.asarray(a, dtype=float) for a in (val, lo, hi))
    return np.clip(np.vstack([val - lo, hi - val]), 0, None)


def _bars_ci(ax, x, val, lo, hi, color, label, width, scale=1.0):
    val, lo, hi = (np.asarray(a, dtype=float) * scale for a in (val, lo, hi))
    ax.bar(x, val, width, color=color, label=label,
           yerr=_err(val, lo, hi), ecolor=COLOR["ink"], capsize=2)
    for xi, v, h in zip(x, val, hi):
        ax.text(xi, h, f"{v:.3f}" if scale == 1 else f"{v:.2f}", ha="center", va="bottom",
                fontsize=7, color=COLOR["ink"], rotation=90)


def _fig_mirai(summary):
    s = summary[(summary["model"] == MODEL) & (summary["task"] == "mirai")].set_index("fset").loc[FSETS]
    x = np.arange(len(FSETS))
    fig, axes = report.new_fig(15, 5, ncols=2)
    for ax, rate, scale, ylab in [(axes[0], "tpr", 1.0, "TPR = tỉ lệ Mirai bị phát hiện"),
                                  (axes[1], "fpr", 100.0, "FPR = % Hash lành tính bị báo động")]:
        for k, (p, col, lab) in enumerate([("det_", COLOR["bar"], "Ngưỡng mặc định (argmax)"),
                                           ("thr_", COLOR["alt"], f"Ngưỡng chọn trên val: FPR ≤ {cfg.TARGET_FPR:.0%}")]):
            _bars_ci(ax, x + (k - 0.5) * 0.38, s[f"{p}{rate}"], s[f"{p}{rate}_lo"], s[f"{p}{rate}_hi"],
                     col, lab, 0.36, scale)
        ax.set_xticks(x, FSETS, rotation=25, ha="right")
        ax.set_ylabel(ylab)
        ax.grid(axis="y", alpha=0.3)
        ax.set_xlabel("Nhóm đặc trưng")
    axes[0].set_ylim(0, 1.15)
    axes[1].set_ylim(0, max(1.0, float(s[["det_fpr_hi", "thr_fpr_hi"]].max().max()) * 100 * 1.35))
    axes[0].set_title("Tỉ lệ phát hiện Mirai (TPR) trên test")
    axes[1].set_title("Tỉ lệ báo động nhầm lành tính (FPR, %) trên test")
    axes[0].legend(fontsize=9, loc="lower right")
    n_pos, n_neg = int(s["det_tp"].iloc[0] + s["det_fn"].iloc[0]), int(s["det_fp"].iloc[0] + s["det_tn"].iloc[0])
    fig.suptitle(f"Bài toán mirai (Mirai vs Lành tính) - LightGBM, test {n_pos} Mirai / {n_neg} lành tính; "
                 "thanh lỗi = CI 95% Wilson (lưu ý lối tắt ngày thu thập)", fontsize=11)
    fig.tight_layout()
    return report.save_fig(fig, EXP, "mirai_tpr_fpr")


def _fig_contrib(contrib):
    fig, axes = report.new_fig(13, 7, nrows=2, ncols=2, sharex=True)
    for ax, task in zip(axes.ravel(), data.TASKS):
        c = contrib[contrib["task"] == task].iloc[::-1]
        y = np.arange(len(c))
        err = _err(c["diff"], c["diff_lo"], c["diff_hi"])
        ax.barh(y, c["diff"], 0.6, color=[COLOR["bar"] if s else "#a9b8c9" for s in c["significant"]],
                xerr=err, ecolor=COLOR["ink"], capsize=3)
        for yi, d, hi in zip(y, c["diff"], c["diff_hi"]):
            ax.text(max(hi, 0) + 0.005, yi, f"{d:+.3f}", va="center", fontsize=8, color=COLOR["ink"])
        ax.axvline(0, color=COLOR["ink"], lw=1)
        ax.set_yticks(y, [f"{a} - {b}\n({t})" for a, b, t in zip(c["fset_a"], c["fset_b"], c["short"])],
                      fontsize=8)
        ax.set_title(TASK_TITLE[task].replace("\n", " "), fontsize=10)
        ax.grid(axis="x", alpha=0.3)
    axes[0, 0].set_xlim(min(-0.1, contrib["diff_lo"].min() - 0.02), contrib["diff_hi"].max() + 0.12)
    for ax in axes[1]:
        ax.set_xlabel("Hiệu macro-F1 trên test (A - B), thanh lỗi = CI 95% bootstrap ghép cặp")
    fig.suptitle("Đóng góp từng nguồn dữ liệu - LightGBM (xanh đậm: CI không chứa 0; xám: chưa đủ bằng chứng)",
                 fontsize=12)
    fig.tight_layout()
    return report.save_fig(fig, EXP, "contrib")


def _fig_linear(summary):
    s = summary[summary["fset"].isin(LINEAR_FSETS)]
    groups = [(t, f) for t in data.TASKS for f in LINEAR_FSETS]
    x = np.arange(len(groups))
    fig, ax = report.new_fig(12, 4.8)
    for k, (name, col) in enumerate([(MODEL, COLOR["bar"]), (LINEAR, COLOR["alt"])]):
        r = s[s["model"] == name].set_index(["task", "fset"]).loc[groups]
        _bars_ci(ax, x + (k - 0.5) * 0.38, r["test_macro_f1"], r["test_macro_f1_lo"], r["test_macro_f1_hi"],
                 col, {"lgbm": "LightGBM", "logreg": "Hồi quy logistic (tuyến tính)"}[name], 0.36)
    ax.set_xticks(x, [f"{t}\n{f}" for t, f in groups], fontsize=9)
    ax.set_ylim(0, 1.18)
    ax.set_ylabel("macro-F1 trên test (CI 95%)")
    ax.set_title("Mô hình cây vs tuyến tính trên PCAP (gateway thụ động) và cả 3 nguồn")
    ax.legend(fontsize=9, loc="lower left")
    ax.grid(axis="y", alpha=0.3)
    return report.save_fig(fig, EXP, "lgbm_vs_logreg")


def _fig_per_arch(per_arch):
    """TPR Mirai và FPR lành tính theo kiến trúc (bài toán mirai) - nguồn nào hụt ở kiến trúc nào."""
    s = per_arch[per_arch["task"] == "mirai"]
    archs = sorted(s["arch"].unique())
    fig, axes = report.new_fig(14, 4.6, ncols=2)
    for ax, col, title, scale, fmt in [(axes[0], "det_tpr", "TPR Mirai", 1.0, "{:.3f}"),
                                       (axes[1], "det_fpr", "FPR lành tính (%)", 100.0, "{:.2f}")]:
        v = s.pivot(index="arch", columns="fset", values=col).loc[archs, FSETS].to_numpy() * scale
        im = ax.imshow(v, cmap="Blues" if col == "det_tpr" else "Oranges", aspect="auto",
                       vmin=0, vmax=scale if col == "det_tpr" else max(np.nanmax(v), 1e-9))
        for i in range(v.shape[0]):
            for j in range(v.shape[1]):
                dark = v[i, j] > (0.6 * (scale if col == "det_tpr" else np.nanmax(v)))
                ax.text(j, i, fmt.format(v[i, j]), ha="center", va="center", fontsize=8,
                        color="white" if dark else "#0b0b0b")
        ax.set_xticks(range(len(FSETS)), FSETS, rotation=25, ha="right", fontsize=9)
        ax.set_yticks(range(len(archs)), archs)
        ax.set_title(f"{title} theo kiến trúc")
        ax.set_xlabel("Nhóm đặc trưng")
        fig.colorbar(im, ax=ax, fraction=0.04)
    axes[0].set_ylabel("Kiến trúc (Hash test)")
    fig.suptitle("Bài toán mirai trên test, tách theo kiến trúc - LightGBM, ngưỡng mặc định", fontsize=11)
    fig.tight_layout()
    return report.save_fig(fig, EXP, "per_arch_mirai")


# ----------------------------------------------------------------------
def run() -> dict:
    # giới hạn cả luồng BLAS/OpenMP (logreg) theo cfg.N_JOBS - máy dùng chung
    with threadpool_limits(limits=cfg.N_JOBS):
        return _run()


def _run() -> dict:
    t_start = time.time()
    df = data.aligned()
    split = splits.get_split(df)
    rows, per_class, per_arch, preds, ys = [], [], [], {}, {}
    for task in data.TASKS:
        for fset in FSETS:
            xy = data.get_xy(df, task, fset)
            _, y, info = xy
            tr, _, te = splits.masks(info["Hash"], split)
            ys[task] = {"y_te": y[te], "labels": _common_labels(y[tr], y[te])[0]}
            for name in [MODEL] + ([LINEAR] if fset in LINEAR_FSETS else []):
                row, pc, pred_te = _run_config(task, name, fset, xy, split)
                rows.append(row)
                per_class.append(pc)
                preds[(task, name, fset)] = pred_te
                if name == MODEL:
                    per_arch += _per_arch(task, fset, y[tr], y[te], pred_te, info["Arch"].to_numpy()[te])
    summary = pd.DataFrame(rows)
    per_class = pd.concat(per_class, ignore_index=True)[
        ["task", "model", "fset", "label", "precision", "recall", "f1", "support"]]
    per_arch = pd.DataFrame(per_arch)
    contrib = _contrib(preds, ys, summary)
    cost = _cost_table(df, summary)

    report.save_csv(summary, EXP, "summary")
    report.save_csv(_f1_table(summary), EXP, "macro_f1_table")
    report.save_csv(contrib, EXP, "contrib")
    report.save_csv(cost, EXP, "cost")
    report.save_csv(per_class, EXP, "per_class")
    report.save_csv(per_arch, EXP, "per_arch")
    figs = [_fig_heatmap(summary), _fig_mirai(summary), _fig_contrib(contrib),
            _fig_linear(summary), _fig_per_arch(per_arch)]

    main = summary[summary["model"] == MODEL]
    lin = summary[summary["model"] == LINEAR]
    gw = contrib[contrib["fset_b"] == "pcap"].query("fset_a == 'all'").set_index("task")
    mir = main[main["task"] == "mirai"].set_index("fset")
    fam = main[main["task"] == "family"].set_index("fset")
    out = {
        "split_id": split["split_id"], "model": MODEL,
        "macro_f1": {t: {f: round(v, 4) for f, v in g.set_index("fset")["test_macro_f1"].items()}
                     for t, g in main.groupby("task", sort=False)},
        "macro_f1_lop_lon": {t: {f: round(v, 4) for f, v in g.set_index("fset")["test_macro_f1_lop_lon"].items()}
                             for t, g in main.groupby("task", sort=False) if g["test_macro_f1_lop_lon"].notna().any()},
        "logreg_macro_f1": {t: {f: round(v, 4) for f, v in g.set_index("fset")["test_macro_f1"].items()}
                            for t, g in lin.groupby("task", sort=False)},
        "gateway_loss_all_minus_pcap": {t: [round(r["diff"], 4), round(r["diff_lo"], 4), round(r["diff_hi"], 4)]
                                        for t, r in gw.iterrows()},
        "mirai_task": {f: {"tpr": round(r["det_tpr"], 4), "fpr": round(r["det_fpr"], 4),
                           "thr_tpr": round(r["thr_tpr"], 4), "thr_fpr": round(r["thr_fpr"], 4)}
                       for f, r in mir.loc[FSETS].iterrows()},
        "family_mirai_breakdown": {f: {"fp_benign": int(r["mirai_fp_benign"]),
                                       "fp_other_family": int(r["mirai_fp_other_family"])}
                                   for f, r in fam.loc[FSETS].iterrows()},
        "logreg_not_converged": lin.loc[~lin["converged"], ["task", "fset"]].values.tolist(),
        "seconds": round(time.time() - t_start, 1),
    }
    report.save_json({**out, "figures": figs, "notes": NOTES}, EXP, "summary")
    return out
