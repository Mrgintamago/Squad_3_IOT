"""
E4 - Tổng quát hóa giữa kiến trúc (giữ lại 1 kiến trúc = leave-one-architecture-out, LOAO):
mô hình học trên 3 kiến trúc có dùng được cho kiến trúc thứ 4 chưa từng thấy không, vì sao
ARM sụp đổ, và cần thêm bao nhiêu mẫu của kiến trúc mới.

Cách làm:
  - Mỗi kiến trúc giữ lại (splits.loao: test = toàn bộ Hash của kiến trúc đó, 3 kiến trúc còn
    lại chia train/val): bài toán family, malfam, mirai x 5 nhóm đặc trưng (repo = tên syscall
    gốc như pipeline cũ, all, all:common, strace:common, pcap); thêm binary với all:common và
    family với sar:common (để tách SAR khỏi PCAP khi tìm nguyên nhân sụp đổ ở ARM).
    Mô hình lgbm NHANH (LGBM_KW) - cùng 1 cấu hình ở mọi ô để so được với nhau.
  - Lớp chỉ có ở kiến trúc test (không có trong train) bị bỏ khỏi đánh giá và ghi lại
    (n_dropped, dropped_labels); macro-F1 tính trên tập lớp chung train/test.
  - Chỉ số test: macro-F1 + CI 95% bootstrap theo Hash (N_BOOT lần), MCC, detection (mọi họ
    != Benign là dương tính) với argmax (det_*) và với ngưỡng chọn trên VALIDATION của 3 kiến
    trúc nguồn để FPR lành tính <= TARGET_FPR (thr_*: điểm giữa khoảng ngưỡng cho cùng FPR/TPR
    trên val; thrmin_*: ngưỡng thấp nhất = metrics.threshold_at_fpr), tách báo nhầm Mirai (mirai_*).
  - Bản ghi duy nhất (uniq_*): trong test của kiến trúc giữ lại, giữ 1 Hash cho mỗi strace_sig,
    bỏ cả nhóm trùng mang nhiều nhãn và Hash có strace_sig đã gặp trong train -> macro-F1 lại.
  - Tham chiếu cùng phân phối: cùng cấu hình lgbm học trên split chính (đủ 4 kiến trúc), chấm
    riêng Hash test của từng kiến trúc -> "chưa thấy kiến trúc" mất bao nhiêu = tham chiếu - LOAO.
  - Học thêm ít mẫu (splits.few_shot): FEW_SHOT_FRACS x FEW_SEEDS, nhóm all:common, bài toán
    family và mirai, mọi kiến trúc giữ lại -> trung bình ± độ lệch; điểm 0% = ô LOAO tương ứng.
  - Chẩn đoán: cột "chết" ở kiến trúc test (toàn NaN trong khi train có giá trị, hoặc luôn 0
    trong khi train khác 0) cho từng nhóm đặc trưng + tỉ lệ độ quan trọng (gain) lgbm đặt vào chúng.
  - Không dùng test để chọn gì: cấu hình lgbm cố định, ngưỡng chọn trên validation.

Đầu ra outputs/results/offline/crossarch/:
  class_by_arch.csv       số Hash từng họ theo kiến trúc (+ họ có vào bài toán family không)
  class_stats_by_arch.csv trung vị số syscall / bản ghi PCAP / giây SAR, số bản ghi STRACE khác nhau
  loao.csv                1 dòng / (kiến trúc giữ lại, bài toán, nhóm đặc trưng): test (+CI), lớp bị
                          bỏ, val (3 kiến trúc nguồn), detection argmax + ngưỡng val, tách báo nhầm
                          Mirai, bản ghi duy nhất, cột chết và tỉ lệ gain trên cột chết
  per_class.csv           precision / recall / F1 / support từng lớp (test LOAO)
  macro_f1_table.csv      bảng gọn: bài toán x kiến trúc giữ lại x nhóm đặc trưng, "0.80 [0.74-0.85]"
  reference.csv           tham chiếu cùng phân phối (split chính) theo kiến trúc
  few_shot_runs.csv       1 dòng / (kiến trúc, bài toán, tỉ lệ, seed)
  few_shot.csv            trung bình ± độ lệch theo (kiến trúc, bài toán, tỉ lệ), gồm điểm 0%
  diag_columns.csv        cột toàn NaN / cột chết theo kiến trúc giữ lại x nhóm đặc trưng
  vs_literature.csv       đối chiếu pipeline cũ, Zhang et al. 2026, CAMRA
  summary.json            tóm tắt (= giá trị run() trả về) + ghi chú diễn giải
Hình outputs/figures/offline/crossarch/: family_by_arch, heatmap_tasks, few_shot, dedup,
dead_columns, mirai_fp.
"""

import os
import time

import numpy as np
import pandas as pd
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo

EXP = "crossarch"
MODEL = "lgbm"
# lgbm NHANH cho lưới lớn (64 ô LOAO + 72 lần học thêm ít mẫu); mặc định zoo là 300 cây, lr 0.1
LGBM_KW = {"n_estimators": 150, "learning_rate": 0.2}
ARCHS = list(cfg.ARCHITECTURES)
TASKS = ("family", "malfam", "mirai")
FSETS = ["repo", "all", "all:common", "strace:common", "pcap"]
DIAG_FSET = "sar:common"              # chỉ cho family: tách SAR khỏi PCAP khi tìm nguyên nhân
FAMILY_FSETS = FSETS + [DIAG_FSET]
EXTRA_CONFIGS = [("family", DIAG_FSET), ("binary", "all:common")]
FEW_FSET = "all:common"
FEW_TASKS = ("family", "mirai")
FEW_SEEDS = (42, 43, 44)
REF_TASKS = ("family", "mirai")
REF_FSETS = ("repo", "all:common")
N_BOOT = 300                          # bootstrap cho ô LOAO / tham chiếu (nhiều cấu hình)
N_BOOT_FEW = 200                      # bootstrap cho từng lần học thêm ít mẫu
BENIGN, MALWARE, MIRAI = data.BENIGN, data.MALWARE, data.MIRAI
ALL = "Tất cả"

OLD_CSV = os.path.join(cfg.RESULTS_DIR, "cross_architecture_overall.csv")
OLD_MIRAI_CSV = os.path.join(cfg.RESULTS_DIR, "cross_architecture_mirai.csv")
OLD_PREFIX = "LightGBM_CW_test_on_"
ZHANG = {"held": (0.576, 0.149), "plus_0.5%": 0.995}       # Zhang et al. (preprint 2026), giữ ARM
CAMRA_MACRO_F1 = 0.752                                    # CAMRA (GitHub), 17.023 Hash, không giữ kiến trúc

FSET_LABEL = {"repo": "repo (tên syscall gốc, mọi cột)", "all": "all (tên syscall đã gộp)",
              "all:common": "all:common (chỉ cột có ở cả 4 kiến trúc)",
              "strace:common": "strace:common (chỉ syscall chung)", "pcap": "pcap (chỉ mạng)",
              "sar:common": "sar:common (chỉ SAR, cột chung)"}
TASK_TITLE = {"family": "family\n(Lành tính + 4 họ)", "malfam": "malfam\n(chỉ mã độc, phân họ)",
              "mirai": "mirai\n(Mirai vs Lành tính)", "binary": "binary\n(Lành tính vs Mã độc)"}
PALETTE = ["#2a78d6", "#eb6834", "#1baf7a", "#eda100", "#e87ba4", "#008300"]   # thứ tự cố định theo nhóm / KT
INK, RED = "#52514e", "#e34948"
SUMMARY_COLS = ["macro_f1", "macro_f1_lo", "macro_f1_hi", "mcc", "uniq_macro_f1", "det_tpr", "det_fpr",
                "thr_tpr", "thr_fpr", "thrmin_tpr", "thrmin_fpr"]

NOTES = {
    "model": f"lgbm nhanh {LGBM_KW} (mặc định zoo: 300 cây, lr 0.1) ở MỌI ô, kể cả tham chiếu và học thêm "
             "ít mẫu; không tinh chỉnh. Con số tuyệt đối có thể thấp hơn lgbm mặc định một chút.",
    "labels": "macro-F1 trên tập lớp chung train/test; Hash thuộc lớp chỉ có ở test bị bỏ (n_dropped). "
              "family/malfam dùng họ có >= MIN_CLASS_HASHES Hash trên toàn bộ dữ liệu.",
    "threshold": f"Điểm mã độc = 1 - P(Benign). thrmin_* = ngưỡng THẤP NHẤT đạt FPR <= {cfg.TARGET_FPR} trên "
                 "validation của 3 kiến trúc NGUỒN (metrics.threshold_at_fpr); vì val gần như tách hoàn hảo, "
                 "ngưỡng này rất nhỏ (xem thrmin_log10_tau) nên gần như mọi Hash của kiến trúc mới vượt ngưỡng. "
                 "thr_* = điểm giữa khoảng ngưỡng cho CÙNG FPR/TPR trên val (lề lớn nhất) - vẫn chỉ chọn trên "
                 "val. det_* = argmax.",
    "uniq": "uniq_* = 1 Hash / strace_sig trong test, bỏ nhóm trùng nhiều nhãn và Hash có strace_sig đã gặp "
            "trong train; Hash giữ lại là Hash đầu tiên theo thứ tự bảng (SAR/PCAP vẫn khác nhau trong nhóm).",
    "dead_columns": "cột chết = toàn NaN ở kiến trúc test nhưng train có giá trị, hoặc luôn 0 ở test trong khi "
                    "train khác 0 (VD syscall chỉ có tên ở kiến trúc khác); gain_share_dead = tỉ lệ gain lgbm "
                    "đặt vào các cột đó.",
    "shortcut_ngay_thu_thap": "Benign thu 01/2026, mã độc thu 2025 -> mirai/binary có thể học 'đợt thu thập'; "
                              "malfam (chỉ mã độc) sạch hơn.",
    "arm": "ARM: 69% Hash có bản ghi STRACE trùng Hash khác (1.687 Benign chung 1 bản ghi 16 dòng; 559 Mirai "
           "chung 1 bản ghi 4 dòng), Mirai ARM trung vị 34 syscall (MIPS 4.580) và gần như không có Telnet.",
    "few_shot": "Hash chuyển sang train lấy từ kiến trúc giữ lại (splits.few_shot, phân tầng theo họ nếu được); "
                "test = phần còn lại. Có thể chuyển trúng Hash mang bản ghi trùng rất nhiều Hash test (ARM) -> "
                "xem cột uniq_* (bỏ Hash test có strace_sig đã gặp trong train) khi diễn giải.",
    "literature": "Zhang et al. (preprint 2026) và CAMRA dùng thiết lập/tiền xử lý khác -> chỉ đối chiếu định "
                  "tính. Pipeline cũ điền mean trước khi chia, giữ cả họ hiếm trong macro-F1.",
}


# ----------------------------------------------------------------------
# Chỉ số
# ----------------------------------------------------------------------
def _label_sets(y_train, y_eval):
    """(lớp chung, lớp chỉ có ở tập đánh giá, lớp chỉ có ở train)."""
    tr, ev = set(y_train), set(y_eval)
    return sorted(tr & ev), sorted(ev - tr), sorted(tr - ev)


def _codes(ys, labels) -> np.ndarray:
    """Nhãn chuỗi -> số 0..k-1; nhãn ngoài tập lớp -> k."""
    idx = {lab: i for i, lab in enumerate(labels)}
    return np.array([idx.get(v, len(labels)) for v in ys], dtype=np.int64)


def _macro_f1_ci(y_true, y_pred, labels, n):
    """CI 95% macro-F1 (metrics.bootstrap_ci), F1 đếm bằng bincount cho nhanh -
    cùng kết quả với sklearn f1_score(labels=..., average='macro', zero_division=0)."""
    k = len(labels)

    def fn(a, b):
        c = np.bincount(a.astype(np.int64) * (k + 1) + b.astype(np.int64),
                        minlength=(k + 1) ** 2).reshape(k + 1, k + 1)
        tp, den = np.diag(c)[:k], c[:k, :].sum(1) + c[:, :k].sum(0)
        return float(np.mean(np.where(den > 0, 2 * tp / np.maximum(den, 1), 0.0)))
    return metrics.bootstrap_ci(_codes(y_true, labels), _codes(y_pred, labels), fn=fn, n=n)


def _extra(y_true, y_pred) -> dict:
    """Detection (Malware dương tính) và tách báo nhầm Mirai, khi có nghĩa."""
    out = {}
    if BENIGN in set(y_true):
        d = metrics.detection(y_true, y_pred)
        out.update({f"det_{k}": d[k] for k in ("tpr", "fpr", "precision", "fp", "fn")})
    if MIRAI in set(y_true):
        out.update({f"mirai_{k}": v for k, v in metrics.mirai_breakdown(y_true, y_pred).items() if k != "target"})
    return out


def _evaluate(y_true, y_pred, y_train, n_boot):
    """Chấm trên Hash có nhãn thuộc tập lớp chung train/test. Trả về (dòng tóm tắt, kết quả evaluate)."""
    y_true, y_pred = np.asarray(y_true, dtype=object), np.asarray(y_pred, dtype=object)
    labels, test_only, train_only = _label_sets(y_train, y_true)
    keep = np.isin(y_true, labels)
    row = {"n_eval": int(keep.sum()), "n_dropped": int((~keep).sum()), "labels": "|".join(labels),
           "dropped_labels": "|".join(test_only), "train_only_labels": "|".join(train_only)}
    if not keep.any():
        return row, None
    yt, yp = y_true[keep], y_pred[keep]
    res = metrics.evaluate(yt, yp, labels)
    lo, hi = _macro_f1_ci(yt, yp, labels, n_boot)
    row.update({k: res[k] for k in ("accuracy", "macro_f1", "mcc", "balanced_accuracy")},
               macro_f1_lo=lo, macro_f1_hi=hi, **_extra(yt, yp))
    return row, res


def _val_thresholds(neg, pos):
    """(ngưỡng thấp nhất đạt FPR mục tiêu trên val, điểm giữa khoảng ngưỡng cho cùng FPR/TPR trên val)."""
    lo = metrics.threshold_at_fpr(neg)
    caught = pos[pos > lo]
    return lo, (lo + caught.min()) / 2 if len(caught) else lo


def _thr_detection(model, X_va, y_va, X_te, y_te) -> dict:
    """Ngưỡng trên điểm mã độc 1 - P(Benign) chọn trên val (kiến trúc nguồn) để FPR <= TARGET_FPR,
    áp nguyên sang test (kiến trúc giữ lại)."""
    s_va, s_te = 1 - model.proba(X_va, BENIGN), 1 - model.proba(X_te, BENIGN)
    is_neg = np.asarray(y_va, dtype=object) == BENIGN
    out = {}
    for name, tau in zip(("thrmin", "thr"), _val_thresholds(s_va[is_neg], s_va[~is_neg])):
        d = metrics.detection(y_te, np.where(s_te > tau, MALWARE, BENIGN))
        out.update({f"{name}_log10_tau": float(np.log10(max(tau, 1e-300))),
                    f"{name}_val_fpr": float((s_va[is_neg] > tau).mean()),
                    f"{name}_tpr": d["tpr"], f"{name}_fpr": d["fpr"]})
    return out


def _unique_mask(sig_te, y_te, sig_tr):
    """Mask test: 1 Hash / strace_sig, bỏ nhóm trùng mang nhiều nhãn và strace_sig đã có trong train."""
    d = pd.DataFrame({"sig": sig_te, "y": y_te})
    single = d.groupby("sig")["y"].transform("nunique").eq(1)
    unseen = ~d["sig"].isin(set(sig_tr))
    keep = (single & unseen & ~d.duplicated("sig")).to_numpy()
    return keep, {"n_hash_multilabel_sig": int((~single).sum()), "n_hash_sig_in_train": int((~unseen).sum())}


def _dead_columns(X_tr: pd.DataFrame, X_te: pd.DataFrame) -> dict:
    """Cột không mang thông tin ở kiến trúc test trong khi train có (mảng bool theo thứ tự cột)."""
    nan_te, nan_tr = X_te.isna().all().to_numpy(), X_tr.isna().all().to_numpy()
    zero_te = (X_te.fillna(0) == 0).all().to_numpy()
    nz_tr = (X_tr.fillna(0) != 0).any().to_numpy()
    dead_nan, dead_zero = nan_te & ~nan_tr, zero_te & ~nan_te & nz_tr
    return {"nan_te": nan_te, "nan_tr": nan_tr, "dead_nan": dead_nan, "dead_zero": dead_zero,
            "dead": dead_nan | dead_zero,
            "nan_rate_te": float(X_te.isna().to_numpy().mean()), "nan_rate_tr": float(X_tr.isna().to_numpy().mean())}


def _gain_share(model, mask) -> float:
    g = model.booster.booster_.feature_importance(importance_type="gain")
    return float(g[mask].sum() / g.sum()) if g.sum() > 0 else float("nan")


# ----------------------------------------------------------------------
# Huấn luyện + đánh giá 1 ô
# ----------------------------------------------------------------------
def _fit(X, y, mask):
    t0 = time.perf_counter()
    model = zoo.build(MODEL, **LGBM_KW).fit(X[mask], y[mask])
    return model, time.perf_counter() - t0


def _cell(X, y, sig, info, split, n_boot):
    """Fit trên train của split, chấm test (+ bản ghi duy nhất, ngưỡng val, cột chết).
    Trả về (dòng tóm tắt, kết quả evaluate test, các mask cột chết)."""
    tr, va, te = splits.masks(info["Hash"], split)
    model, fit_s = _fit(X, y, tr)
    pred_te = model.predict(X[te])
    row, res = _evaluate(y[te], pred_te, y[tr], n_boot)
    labels = row["labels"].split("|")
    keep = np.isin(y[te], labels)
    if BENIGN in labels:
        row.update(_thr_detection(model, X[va], y[va], X[te][keep], y[te][keep]))
    uniq, uinfo = _unique_mask(sig[te], y[te], sig[tr])
    urow, _ = _evaluate(y[te][uniq], pred_te[uniq], y[tr], n_boot)
    row.update({f"uniq_{k}": urow.get(k, np.nan)
                for k in ("n_eval", "n_dropped", "macro_f1", "macro_f1_lo", "macro_f1_hi", "mcc")}, **uinfo)
    val_labels = _label_sets(y[tr], y[va])[0]
    rv = metrics.evaluate(*_restrict(y[va], model.predict(X[va]), val_labels), val_labels)
    dead = _dead_columns(X[tr], X[te])
    row.update({"n_features": X.shape[1], "n_train": int(tr.sum()), "n_val": int(va.sum()),
                "n_test": int(te.sum()), "fit_s": fit_s, "val_macro_f1": rv["macro_f1"], "val_mcc": rv["mcc"],
                "n_dead_cols": int(dead["dead"].sum()), "gain_share_dead": _gain_share(model, dead["dead"])})
    return row, res, dead


def _restrict(y_true, y_pred, labels):
    keep = np.isin(np.asarray(y_true, dtype=object), labels)
    return np.asarray(y_true, dtype=object)[keep], np.asarray(y_pred, dtype=object)[keep]


def _sig(df, info) -> np.ndarray:
    return info["Hash"].map(df.set_index("Hash")["strace_sig"]).to_numpy()


# ----------------------------------------------------------------------
# 1-4, 6. Lưới LOAO + chẩn đoán cột
# ----------------------------------------------------------------------
def _loao_grid(df, loaos):
    rows, per_class, diag = [], [], []
    for task, fset in [(t, f) for t in TASKS for f in FSETS] + EXTRA_CONFIGS:
        X, y, info = data.get_xy(df, task, fset)
        sig = _sig(df, info)
        msg = []
        for arch in ARCHS:
            row, res, dead = _cell(X, y, sig, info, loaos[arch], N_BOOT)
            rows.append({"held_arch": arch, "task": task, "fset": fset, **row})
            if res is not None:
                per_class.append(metrics.per_class_table(res).assign(held_arch=arch, task=task, fset=fset))
            if task == "family":
                diag.append({"held_arch": arch, "fset": fset, "n_cols": X.shape[1],
                             "n_allnan_test": int(dead["nan_te"].sum()), "n_allnan_train": int(dead["nan_tr"].sum()),
                             "n_dead_nan": int(dead["dead_nan"].sum()), "n_dead_zero": int(dead["dead_zero"].sum()),
                             "n_dead": int(dead["dead"].sum()), "nan_rate_test": dead["nan_rate_te"],
                             "nan_rate_train": dead["nan_rate_tr"], "gain_share_dead": row["gain_share_dead"]})
            msg.append(f"{arch} {row.get('macro_f1', np.nan):.3f}")
        print(f"[crossarch] {task:7s} {fset:13s} macro-F1 test: {', '.join(msg)}")
    per_class = pd.concat(per_class, ignore_index=True)[
        ["held_arch", "task", "fset", "label", "precision", "recall", "f1", "support"]]
    return pd.DataFrame(rows), per_class, pd.DataFrame(diag)


def _macro_f1_table(loao: pd.DataFrame) -> pd.DataFrame:
    cell = loao.apply(lambda r: f"{r['macro_f1']:.3f} [{r['macro_f1_lo']:.3f}-{r['macro_f1_hi']:.3f}]", axis=1)
    t = loao.assign(cell=cell).pivot_table(index=["task", "held_arch"], columns="fset", values="cell",
                                           aggfunc="first")
    return t[[f for f in FAMILY_FSETS if f in t.columns]].reset_index()


def _class_tables(df):
    fam = data.frequent_families(df)
    wide = pd.crosstab(df["MalwareFamily"], df["Arch"], margins=True, margins_name=ALL).reset_index()
    wide["in_family_task"] = wide["MalwareFamily"].isin(fam)
    g = df.groupby(["Arch", "MalwareFamily"])
    stats = pd.DataFrame({"n_hash": g.size(), "n_unique_strace_sig": g["strace_sig"].nunique(),
                          "med_n_strace": g["n_strace"].median(), "med_n_pcap": g["n_pcap"].median(),
                          "med_n_sar": g["n_sar"].median()}).reset_index()
    return wide, stats


# ----------------------------------------------------------------------
# Tham chiếu cùng phân phối (split chính)
# ----------------------------------------------------------------------
def _reference(df, split):
    rows = []
    for task in REF_TASKS:
        for fset in REF_FSETS:
            X, y, info = data.get_xy(df, task, fset)
            sig = _sig(df, info)
            tr, _, te = splits.masks(info["Hash"], split)
            model, fit_s = _fit(X, y, tr)
            pred, yt, arch_te = model.predict(X[te]), y[te], info["Arch"].to_numpy()[te]
            for arch in ARCHS + [ALL]:
                m = np.ones(len(yt), bool) if arch == ALL else arch_te == arch
                row, _ = _evaluate(yt[m], pred[m], y[tr], N_BOOT)
                uniq, uinfo = _unique_mask(sig[te][m], yt[m], sig[tr])
                urow, _ = _evaluate(yt[m][uniq], pred[m][uniq], y[tr], N_BOOT)
                rows.append({"arch": arch, "task": task, "fset": fset, "split_id": split["split_id"],
                             "fit_s": fit_s, **row, "uniq_n_eval": urow["n_eval"],
                             "uniq_macro_f1": urow.get("macro_f1", np.nan), **uinfo})
    return pd.DataFrame(rows)


# ----------------------------------------------------------------------
# 5. Học thêm ít mẫu
# ----------------------------------------------------------------------
def _few_shot(df, loaos):
    rows = []
    for task in FEW_TASKS:
        X, y, info = data.get_xy(df, task, FEW_FSET)
        sig, arch_arr = _sig(df, info), info["Arch"].to_numpy()
        for arch in ARCHS:
            msg = []
            for frac in cfg.FEW_SHOT_FRACS:
                f1 = []
                for seed in FEW_SEEDS:
                    sp = splits.few_shot(df, loaos[arch], frac, seed)
                    row, _, _ = _cell(X, y, sig, info, sp, N_BOOT_FEW)
                    n_task = int((splits.masks(info["Hash"], sp)[0] & (arch_arr == arch)).sum())
                    rows.append({"held_arch": arch, "task": task, "fset": FEW_FSET, "frac": frac, "seed": seed,
                                 "n_moved": sp["n_moved"], "n_moved_task": n_task, **row})
                    f1.append(row.get("macro_f1", np.nan))
                msg.append(f"{frac:.1%} {np.mean(f1):.3f}")
            print(f"[crossarch] học thêm {task:6s} {arch:6s}: {', '.join(msg)}")
    return pd.DataFrame(rows)


def _few_shot_summary(runs: pd.DataFrame, loao: pd.DataFrame) -> pd.DataFrame:
    """Trung bình ± độ lệch theo seed; thêm điểm 0% (= ô LOAO cùng bài toán, cùng nhóm đặc trưng)."""
    base = loao[loao["task"].isin(FEW_TASKS) & (loao["fset"] == FEW_FSET)].assign(frac=0.0, seed=-1,
                                                                                  n_moved=0, n_moved_task=0)
    both = pd.concat([base, runs], ignore_index=True)
    cols = SUMMARY_COLS + ["n_moved", "n_moved_task", "n_eval", "uniq_n_eval"]
    g = both.groupby(["held_arch", "task", "frac"])
    out = g[cols].mean().add_suffix("_mean").join(g[["macro_f1", "uniq_macro_f1", "det_tpr", "det_fpr",
                                                     "thr_tpr", "thr_fpr"]].std(ddof=1).add_suffix("_std"))
    out["n_seeds"] = g.size()
    return out.reset_index()


# ----------------------------------------------------------------------
# Đối chiếu tài liệu / pipeline cũ
# ----------------------------------------------------------------------
def _old_results():
    """Kết quả pipeline cũ theo kiến trúc giữ lại (None nếu không có file)."""
    if not os.path.exists(OLD_CSV):
        return None
    old = pd.read_csv(OLD_CSV)
    old["held_arch"] = old["model"].str.replace(OLD_PREFIX, "", regex=False)
    old = old.set_index("held_arch")
    if os.path.exists(OLD_MIRAI_CSV):
        mir = pd.read_csv(OLD_MIRAI_CSV)
        mir["held_arch"] = mir["model"].str.replace(OLD_PREFIX, "", regex=False)
        old = old.join(mir.set_index("held_arch")[["precision", "fp"]].add_prefix("mirai_"))
    return old


def _vs_literature(loao, few, ref, old) -> pd.DataFrame:
    fam = loao[loao["task"] == "family"].set_index(["held_arch", "fset"])
    rows = []
    if old is not None:
        for arch in ARCHS:
            if arch not in old.index:
                continue
            for fset in ("repo", "all:common"):
                r = fam.loc[(arch, fset)]
                rows.append({"source": "Pipeline cũ (LightGBM_CW, cross_architecture_overall.csv)",
                             "setting": f"giữ lại {arch}", "frac": 0.0, "ref_macro_f1": old.loc[arch, "f1_macro"],
                             "ref_std": np.nan, "ref_mirai_precision": old.loc[arch].get("mirai_precision", np.nan),
                             "ours_fset": fset, "ours_macro_f1": r["macro_f1"], "ours_lo": r["macro_f1_lo"],
                             "ours_hi": r["macro_f1_hi"], "ours_mirai_precision": r["mirai_precision"]})
    fs = few[(few["task"] == "family") & (few["held_arch"] == "ARM")].set_index("frac")
    for frac, (m, s) in [(0.0, ZHANG["held"]), (0.005, (ZHANG["plus_0.5%"], np.nan))]:
        if frac in fs.index:
            r = fs.loc[frac]
            setting = "giữ ARM" if frac == 0 else f"giữ ARM, thêm {frac:.1%} mẫu ARM vào train"
            rows.append({"source": "Zhang et al. (preprint 2026)", "setting": setting,
                         "frac": frac, "ref_macro_f1": m, "ref_std": s, "ours_fset": FEW_FSET,
                         "ours_macro_f1": r["macro_f1_mean"], "ours_std": r["macro_f1_std"],
                         "ours_uniq_macro_f1": r["uniq_macro_f1_mean"]})
    r = ref[(ref["task"] == "family") & (ref["fset"] == "all:common") & (ref["arch"] == ALL)].iloc[0]
    rows.append({"source": "CAMRA (GitHub)", "setting": "17.023 Hash, không giữ kiến trúc", "frac": np.nan,
                 "ref_macro_f1": CAMRA_MACRO_F1, "ours_fset": "all:common (split chính, lgbm nhanh)",
                 "ours_macro_f1": r["macro_f1"], "ours_lo": r["macro_f1_lo"], "ours_hi": r["macro_f1_hi"]})
    return pd.DataFrame(rows)


# ----------------------------------------------------------------------
# Hình
# ----------------------------------------------------------------------
def _n(x) -> str:
    """Số nguyên kiểu Việt Nam: 3.405"""
    return f"{int(x):,}".replace(",", ".")


def _grouped_bars(ax, table, value, groups, series, colors, labels, err=None, w=None):
    """Cột nhóm: trục x = groups, mỗi series 1 màu. table có index (group, series)."""
    x = np.arange(len(groups))
    w = w or 0.8 / len(series)
    for k, s in enumerate(series):
        v = np.array([table.loc[(g, s), value] for g in groups], dtype=float)
        e = None
        if err:
            lo = np.array([table.loc[(g, s), err[0]] for g in groups], dtype=float)
            hi = np.array([table.loc[(g, s), err[1]] for g in groups], dtype=float)
            e = np.vstack([v - lo, hi - v])
        ax.bar(x + (k - (len(series) - 1) / 2) * w, v, w * 0.92, color=colors[k], label=labels[k],
               yerr=e, ecolor=INK, capsize=2, error_kw={"lw": 0.8})
    return x


def _bottom_legend(fig, ax):
    """Chú giải chung đặt dưới hình (sau tight_layout để không bóp nhỏ các ô)."""
    fig.tight_layout()
    handles, labels = ax.get_legend_handles_labels()
    fig.legend(handles, labels, loc="upper center", bbox_to_anchor=(0.5, 0.0), ncol=3, fontsize=8)


def _fig_family(loao, ref, old):
    fam = loao[loao["task"] == "family"].set_index(["held_arch", "fset"])
    fig, ax = report.new_fig(12, 5.4)
    x = _grouped_bars(ax, fam, "macro_f1", ARCHS, FAMILY_FSETS, PALETTE, [FSET_LABEL[f] for f in FAMILY_FSETS],
                      err=("macro_f1_lo", "macro_f1_hi"))
    rr = ref[(ref["task"] == "family") & (ref["fset"] == "all:common")].set_index("arch")
    ax.scatter(x, rr.loc[ARCHS, "macro_f1"], marker="D", s=45, color=INK, zorder=5,
               label="Tham chiếu: học trên cả 4 kiến trúc (split chính, all:common)")
    if old is not None:
        ax.scatter(x, [old.loc[a, "f1_macro"] if a in old.index else np.nan for a in ARCHS], marker="x", s=70,
                   color=RED, zorder=5, label="Pipeline cũ (LightGBM_CW, giữ 7 lớp)")
    n_te = fam.xs("all:common", level="fset").loc[ARCHS, "n_eval"]
    ax.set_xticks(x, [f"Giữ lại {a}\n(test {_n(n)} Hash)" for a, n in zip(ARCHS, n_te)])
    ax.set_ylim(0, 1.05)
    ax.set_ylabel("macro-F1 trên kiến trúc giữ lại (CI 95%)")
    ax.set_title("Giữ lại 1 kiến trúc - bài toán family (Lành tính + 4 họ), lgbm nhanh")
    ax.legend(fontsize=8, ncol=3, loc="upper center", bbox_to_anchor=(0.5, -0.17))
    ax.grid(axis="y", alpha=0.3)
    return report.save_fig(fig, EXP, "family_by_arch")


def _fig_heatmap(loao):
    tasks = list(dict.fromkeys(list(TASKS) + [c[0] for c in EXTRA_CONFIGS]))
    widths = [loao.loc[loao["task"] == t, "fset"].nunique() for t in tasks]
    fig, axes = report.new_fig(17, 4.4, ncols=len(tasks), gridspec_kw={"width_ratios": widths})
    for ax, task in zip(axes, tasks):
        t = loao[loao["task"] == task].pivot(index="held_arch", columns="fset", values="macro_f1")
        t = t.loc[ARCHS, [f for f in FAMILY_FSETS if f in t.columns]]
        im = ax.imshow(t.to_numpy(), cmap="Blues", vmin=0, vmax=1, aspect="auto")
        for i in range(t.shape[0]):
            for j in range(t.shape[1]):
                v = t.iat[i, j]
                ax.text(j, i, f"{v:.2f}", ha="center", va="center", fontsize=9,
                        color="white" if v > 0.6 else "#0b0b0b")
        ax.set_xticks(range(t.shape[1]), t.columns, rotation=30, ha="right")
        ax.set_yticks(range(len(ARCHS)), [f"giữ {a}" for a in ARCHS] if ax is axes[0] else [])
        ax.set_title(TASK_TITLE[task], fontsize=10)
    fig.subplots_adjust(wspace=0.08, top=0.8)
    fig.colorbar(im, ax=axes, fraction=0.02, label="macro-F1 trên kiến trúc giữ lại")
    fig.suptitle("macro-F1 khi giữ lại 1 kiến trúc: bài toán x nhóm đặc trưng (lgbm nhanh)", fontsize=12, y=1.0)
    return report.save_fig(fig, EXP, "heatmap_tasks")


def _fig_few_shot(few):
    fracs = [0.0] + list(cfg.FEW_SHOT_FRACS)
    xlab = [f"{f:.1%}".replace(".", ",").replace(",0%", "%") for f in fracs]
    fig, axes = report.new_fig(13, 8, nrows=2, ncols=len(FEW_TASKS), sharex=True)
    for j, task in enumerate(FEW_TASKS):
        for i, (val, title) in enumerate([("macro_f1", "toàn bộ Hash test"),
                                          ("uniq_macro_f1", "bản ghi STRACE duy nhất, chưa gặp trong train")]):
            ax = axes[i, j]
            for k, arch in enumerate(ARCHS):
                s = few[(few["task"] == task) & (few["held_arch"] == arch)].set_index("frac").reindex(fracs)
                ax.errorbar(range(len(fracs)), s[f"{val}_mean"], yerr=s[f"{val}_std"].fillna(0), color=PALETTE[k],
                            marker="o", ms=6, lw=2, capsize=3, label=f"giữ {arch}")
            if task == "family" and i == 0:
                ax.errorbar([0], [ZHANG["held"][0]], yerr=[ZHANG["held"][1]], fmt="*", ms=13, color=RED,
                            capsize=3, label="Zhang et al. 2026 (giữ ARM)")
                ax.plot([1], [ZHANG["plus_0.5%"]], "*", ms=13, color=RED)
            ax.set_title(f"{task} - {title}", fontsize=10)
            low = (few.loc[few["task"] == task, f"{val}_mean"] - few[f"{val}_std"].fillna(0)).min()
            ax.set_ylim(0 if task == "family" else max(0, low - 0.05), 1.02)
            ax.grid(alpha=0.3)
            ax.set_ylabel("macro-F1 (trung bình ± độ lệch, 3 seed)")
            ax.set_xticks(range(len(fracs)), xlab)
        axes[1, j].set_xlabel("Tỉ lệ Hash của kiến trúc giữ lại được đưa vào train")
    axes[0, 0].legend(fontsize=8, loc="lower right")
    fig.suptitle(f"Học thêm ít mẫu của kiến trúc mới (nhóm {FEW_FSET}, lgbm nhanh)", fontsize=12)
    fig.tight_layout()
    return report.save_fig(fig, EXP, "few_shot")


def _fig_dedup(loao):
    fig, axes = report.new_fig(13, 4.8, ncols=2)
    for ax, task in zip(axes, ("family", "mirai")):
        s = loao[(loao["task"] == task) & (loao["fset"] == "all:common")].set_index("held_arch").loc[ARCHS]
        x = np.arange(len(ARCHS))
        for k, (v, lo, hi, n, lab) in enumerate([
                ("macro_f1", "macro_f1_lo", "macro_f1_hi", "n_eval", "Toàn bộ Hash test"),
                ("uniq_macro_f1", "uniq_macro_f1_lo", "uniq_macro_f1_hi", "uniq_n_eval",
                 "1 Hash / bản ghi STRACE duy nhất")]):
            pos = x + (k - 0.5) * 0.38
            err = np.vstack([s[v] - s[lo], s[hi] - s[v]])
            ax.bar(pos, s[v], 0.36, color=PALETTE[k], yerr=err, ecolor=INK, capsize=3, label=lab)
            for p, val, nn in zip(pos, s[v], s[n]):
                ax.text(p, 0.02, f"n={_n(nn)}", ha="center", va="bottom", fontsize=8, rotation=90, color="white")
        ax.set_xticks(x, [f"giữ {a}" for a in ARCHS])
        ax.set_ylim(0, 1.1)
        ax.set_ylabel("macro-F1 (CI 95%)")
        ax.set_title(f"{TASK_TITLE[task].replace(chr(10), ' ')} - all:common", fontsize=10)
        ax.grid(axis="y", alpha=0.3)
    axes[0].legend(fontsize=9, loc="upper left")
    fig.suptitle("Bản ghi STRACE trùng trong kiến trúc giữ lại: chấm lại trên bản ghi duy nhất", fontsize=12)
    fig.tight_layout()
    return report.save_fig(fig, EXP, "dedup")


def _fig_dead(diag):
    d = diag.set_index(["held_arch", "fset"])
    fig, axes = report.new_fig(14, 4.8, ncols=2)
    labels = [FSET_LABEL[f] for f in FAMILY_FSETS]
    x = _grouped_bars(axes[0], d, "n_dead", ARCHS, FAMILY_FSETS, PALETTE, labels)
    axes[0].set_ylabel("Số cột chết ở kiến trúc giữ lại")
    axes[0].set_title("Cột toàn NaN / luôn 0 ở kiến trúc test nhưng train có giá trị", fontsize=10)
    _grouped_bars(axes[1], d, "gain_share_dead", ARCHS, FAMILY_FSETS, PALETTE, labels)
    axes[1].set_ylabel("Tỉ lệ gain lgbm đặt vào cột chết")
    axes[1].set_title("Mô hình family dựa bao nhiêu vào cột không tồn tại ở kiến trúc mới", fontsize=10)
    for ax in axes:
        ax.set_xticks(x, [f"giữ {a}" for a in ARCHS])
        ax.grid(axis="y", alpha=0.3)
    fig.suptitle("Chẩn đoán lệch cột giữa kiến trúc (bài toán family)", fontsize=12)
    _bottom_legend(fig, axes[0])
    return report.save_fig(fig, EXP, "dead_columns")


def _fig_mirai_fp(loao, per_class):
    fsets = FAMILY_FSETS
    s = loao[(loao["task"] == "family") & loao["fset"].isin(fsets)].set_index(["held_arch", "fset"]).copy()
    sup = per_class[per_class["task"] == "family"].pivot_table(index=["held_arch", "fset"], columns="label",
                                                               values="support", aggfunc="first")
    n_benign = sup[BENIGN].reindex(s.index)
    n_other = sup.drop(columns=[BENIGN, MIRAI]).sum(1).reindex(s.index)
    s["rate_benign"] = s["mirai_fp_benign"] / n_benign
    s["rate_other"] = s["mirai_fp_other_family"] / n_other
    fig, axes = report.new_fig(15, 5, ncols=2)
    for ax, (col, cnt, title) in zip(axes, [("rate_benign", "mirai_fp_benign", "Lành tính bị đoán là Mirai"),
                                            ("rate_other", "mirai_fp_other_family",
                                             "Họ khác (DarkNexus, Gafgyt, Generic) bị đoán là Mirai")]):
        x = _grouped_bars(ax, s, col, ARCHS, fsets, PALETTE, [FSET_LABEL[f] for f in fsets])
        w = 0.8 / len(fsets)
        for k, f in enumerate(fsets):
            for i, a in enumerate(ARCHS):
                ax.text(x[i] + (k - (len(fsets) - 1) / 2) * w, s.loc[(a, f), col] + 0.01,
                        _n(s.loc[(a, f), cnt]), ha="center", fontsize=6, color=INK, rotation=90)
        ax.set_xticks(x, [f"giữ {a}" for a in ARCHS])
        ax.set_ylim(0, 1.15)
        ax.set_ylabel("Tỉ lệ (số trên cột = số Hash)")
        ax.set_title(title, fontsize=10)
        ax.grid(axis="y", alpha=0.3)
    fig.suptitle("Báo nhầm Mirai khi giữ lại 1 kiến trúc - bài toán family", fontsize=12)
    _bottom_legend(fig, axes[0])
    return report.save_fig(fig, EXP, "mirai_fp")


# ----------------------------------------------------------------------
def _r(v, nd=4):
    return None if pd.isna(v) else round(float(v), nd)


def _summary(loao, few, ref, diag, wide) -> dict:
    lo = loao.set_index(["task", "fset", "held_arch"]).sort_index()
    pick = (lambda task, fset, col: {a: _r(lo.loc[(task, fset, a), col]) for a in ARCHS})
    rf = ref.set_index(["task", "fset", "arch"]).sort_index()
    fs = few.set_index(["task", "held_arch", "frac"]).sort_index()
    dropped = loao.loc[loao["n_dropped"] > 0, ["held_arch", "task", "fset", "n_dropped", "dropped_labels"]]
    return {
        "model": {"name": MODEL, **LGBM_KW},
        "loao_macro_f1": {t: {f: pick(t, f, "macro_f1") for f in ("repo", "all:common")} for t in ("family", "mirai")},
        "loao_macro_f1_ci_family": {f: {a: [_r(lo.loc[("family", f, a), "macro_f1_lo"]),
                                           _r(lo.loc[("family", f, a), "macro_f1_hi"])] for a in ARCHS}
                                    for f in ("repo", "all:common")},
        "loao_mcc": {t: {f: pick(t, f, "mcc") for f in ("repo", "all:common")} for t in ("family", "mirai")},
        "loao_family_all_fsets": {f: pick("family", f, "macro_f1") for f in FAMILY_FSETS},
        "loao_family_det_fpr_argmax": {f: pick("family", f, "det_fpr") for f in FAMILY_FSETS},
        "loao_malfam_all_common": pick("malfam", "all:common", "macro_f1"),
        "loao_binary_all_common": pick("binary", "all:common", "macro_f1"),
        "loao_family_uniq": {f: pick("family", f, "uniq_macro_f1") for f in ("repo", "all:common")},
        "loao_mirai_tpr_fpr_all_common": {
            rule: {a: [_r(lo.loc[("mirai", "all:common", a), f"{rule}_tpr"]),
                       _r(lo.loc[("mirai", "all:common", a), f"{rule}_fpr"])] for a in ARCHS}
            for rule in ("det", "thr", "thrmin")},
        "mirai_fp_family": {f: {a: {"fp_benign": int(lo.loc[("family", f, a), "mirai_fp_benign"]),
                                    "fp_other_family": int(lo.loc[("family", f, a), "mirai_fp_other_family"])}
                                for a in ARCHS} for f in ("repo", "all:common")},
        "reference_family": {f: {a: _r(rf.loc[("family", f, a), "macro_f1"]) for a in ARCHS + [ALL]}
                             for f in REF_FSETS},
        "few_shot": {t: {a: {f"{fr:.3f}": {"macro_f1": _r(r["macro_f1_mean"]), "std": _r(r["macro_f1_std"]),
                                           "uniq_macro_f1": _r(r["uniq_macro_f1_mean"]),
                                           "tpr": _r(r["det_tpr_mean"]), "fpr": _r(r["det_fpr_mean"])}
                             for fr, r in fs.loc[(t, a)].iterrows()} for a in ARCHS} for t in FEW_TASKS},
        "dead_cols_family": {a: {f: int(r["n_dead"]) for f, r in g.set_index("fset").iterrows()}
                             for a, g in diag.groupby("held_arch")},
        "dropped": dropped.to_dict("records") or "không có lớp nào chỉ có ở kiến trúc test",
        "rare_excluded_by_min_class": {r["MalwareFamily"]: {a: int(r[a]) for a in ARCHS if r[a] > 0}
                                       for _, r in wide[~wide["in_family_task"]].iterrows()
                                       if r["MalwareFamily"] != ALL},
        "zhang_et_al": {"held_ARM": ZHANG["held"][0], "held_ARM_std": ZHANG["held"][1],
                        "plus_0.5pct_ARM": ZHANG["plus_0.5%"]},
    }


def run() -> dict:
    with threadpool_limits(limits=cfg.N_JOBS):
        return _run()


def _run() -> dict:
    t0 = time.time()
    df = data.aligned()
    loaos = {a: splits.loao(df, a) for a in ARCHS}
    wide, stats = _class_tables(df)
    loao, per_class, diag = _loao_grid(df, loaos)
    ref = _reference(df, splits.get_split(df))
    runs = _few_shot(df, loaos)
    few = _few_shot_summary(runs, loao)
    old = _old_results()
    lit = _vs_literature(loao, few, ref, old)

    report.save_csv(wide, EXP, "class_by_arch")
    report.save_csv(stats, EXP, "class_stats_by_arch")
    report.save_csv(loao, EXP, "loao")
    report.save_csv(per_class, EXP, "per_class")
    report.save_csv(_macro_f1_table(loao), EXP, "macro_f1_table")
    report.save_csv(ref, EXP, "reference")
    report.save_csv(runs, EXP, "few_shot_runs")
    report.save_csv(few, EXP, "few_shot")
    report.save_csv(diag, EXP, "diag_columns")
    report.save_csv(lit, EXP, "vs_literature")
    figs = [_fig_family(loao, ref, old), _fig_heatmap(loao), _fig_few_shot(few), _fig_dedup(loao),
            _fig_dead(diag), _fig_mirai_fp(loao, per_class)]

    out = {**_summary(loao, few, ref, diag, wide),
           "split_ids": {a: s["split_id"] for a, s in loaos.items()}, "seconds": round(time.time() - t0, 1)}
    report.save_json({**out, "figures": figs, "notes": NOTES}, EXP, "summary")
    return out
