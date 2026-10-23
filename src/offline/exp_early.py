"""
E1 - Phát hiện sớm (nhân quả): chất lượng phát hiện theo lượng dữ liệu ĐÃ quan sát được
(N syscall đầu / T giây SAR đầu / N bản ghi PCAP đầu), cho T7 (Mirai vs Lành tính) và family.

Cách làm:
  - Bảng tiền tố (features.load_prefix qua data.with_prefix): đặc trưng chỉ tính trên phần ĐẦU
    của lần chạy -> mô hình ở tầm N chỉ thấy những gì đã xảy ra trước lúc quyết định (nhân quả).
    Mỗi nguồn 1 đường riêng: STRACE theo N syscall, SAR theo T giây, PCAP theo N bản ghi. Ba nguồn
    KHÔNG đồng bộ thời gian (STRACE/PCAP không có timestamp) nên không có trục thời gian chung.
    Thêm 'pcap+strace' với cùng chỉ số N (N trong lưới PCAP) chỉ để THAM KHẢO: N bản ghi PCAP và
    N syscall không phải cùng một thời điểm.
  - Mỗi tầm: lgbm (cấu hình nhanh LGBM_KW) học trên tiền tố của train (split chính).
    mirai: ngưỡng τ_N trên P(Mirai) chọn trên VALIDATION để FPR lành tính <= cfg.TARGET_FPR;
    test: TPR Mirai, FPR lành tính (CI Wilson 95%), AUC. family: argmax, macro-F1 (CI bootstrap), MCC.
    n_avail_* và n_sar/n_pcap/n_strace KHÔNG dùng làm đặc trưng (chỉ để phân tích/phân nhóm).
  - Đối chứng: mô hình cả-lần-chạy (cùng nguồn, đặc trưng của TOÀN BỘ bản ghi, học trên train)
    áp lên tiền tố, (a) giữ ngưỡng chọn trên val cả-lần-chạy (như khi đem đi triển khai) và
    (b) chọn lại ngưỡng trên val tiền tố -> cho thấy lệch phân phối "cả lần chạy" vs "đang chạy".
  - Thời gian đến khi phát hiện (TTD) theo N syscall, trên Hash test: kiểm tra ở mỗi mốc N khi
    tiến trình còn chạy + 1 lần khi bản ghi kết thúc giữa 2 mốc (dùng mô hình của mốc kế tiếp,
    lúc đó đã biết tiến trình dừng). TTD = mốc đầu tiên có P(Mirai) > τ. Ba biến thể ngưỡng:
      moc_1pct      τ_N của từng mốc (FPR lành tính trên val <= 1% Ở MỖI mốc)
      tich_luy_1pct cùng mức α cho mọi mốc, α chọn trên val để FPR TÍCH LŨY (cảnh báo ở bất kỳ
                    mốc nào) trên lành tính <= 1%
      moi_moc       τ_N như moc_1pct nhưng áp MỌI mốc kể cả khi bản ghi đã hết (cùng dữ liệu
                    bị chấm lại nhiều lần -> lạc quan cho TPR, bi quan cho FPR; chỉ để tham khảo)
    Tách Mirai 'ngắn' (n_strace < 50) / 'dài' và theo kiến trúc; n_strace chỉ để PHÂN NHÓM.
    Làm thêm TTD theo N bản ghi PCAP (tham khảo: nguồn gateway thụ động, 'ngắn' = n_pcap < 50).
  - Dấu vân tay khởi động: tập 2 syscall đầu của mỗi Hash theo nhãn/kiến trúc, và 1 luật không học
    máy (học trên train: cảnh báo khi 2 syscall đầu khác tập phổ biến nhất của lành tính) - để biết
    phát hiện "rất sớm" đến từ hành vi hay từ mã khởi động (libc / trình nạp) của tập dữ liệu.

Đầu ra outputs/results/offline/early/:
  horizon_mirai.csv     1 dòng / (nguồn, tầm, mô hình): τ, TPR, FPR (+CI Wilson), AUC, thời gian fit
                        model = prefix | full (cả lần chạy, mốc tham chiếu) |
                                full_on_prefix (đối chứng, ngưỡng cả lần chạy) |
                                full_on_prefix_rethr (đối chứng, ngưỡng chọn lại trên val tiền tố) |
                                rule_startup (luật 1 dòng theo 2 syscall đầu, N=2) |
                                prefix_strict / full_strict (ngưỡng nghiêm: FPR lành tính trên val = 0)
  horizon_family.csv    1 dòng / (nguồn, tầm, mô hình): macro-F1 (+CI), MCC, tách báo nhầm Mirai
  horizon_malfam.csv    như trên cho malfam (chỉ mã độc) - đường phát hiện sớm KHÔNG dính lối tắt Benign/Mirai
  per_class_family.csv  F1 / support từng lớp theo tầm (mô hình tiền tố)
  horizon_arch.csv      TPR / FPR mirai theo kiến trúc ở từng tầm (mô hình tiền tố)
  reach.csv             tỉ lệ Hash test đã đạt đủ tầm, theo nhãn
  ttd_summary.csv       1 dòng / (nguồn strace|pcap, biến thể ngưỡng, nhóm): TTD trung vị / p90 (mốc N và
                        số dòng thực đã thấy - obs), % chưa phát hiện tới mốc cuối, FPR tích lũy lành tính
  ttd_hash.csv          mốc phát hiện đầu tiên của từng Hash test (Mirai + lành tính), theo nguồn
  startup_signature.csv số Hash theo (tập 2 syscall đầu, nhãn, kiến trúc)
  summary.json          = giá trị run() trả về + ghi chú diễn giải
Hình outputs/figures/offline/early/: tpr_at_fpr1, family_macro_f1, malfam_macro_f1, ttd, reach, startup_signature.
"""

import time

import numpy as np
import pandas as pd
from sklearn.metrics import roc_auc_score
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo

EXP = "early"
MODEL = "lgbm"
LGBM_KW = {"n_estimators": 150, "learning_rate": 0.2}   # nhanh hơn mặc định zoo (300 cây, lr 0.1): lưới 30 tầm
N_BOOT = 300                     # bootstrap CI macro-F1 (lặp ~34 cấu hình)
SHORT = {"strace": 50, "pcap": 50}   # Hash 'ngắn' = n_<nguồn> cả lần chạy < ngưỡng (CHỈ để phân nhóm báo cáo)
TTD_SOURCES = ("strace", "pcap")   # strace = TTD chính; pcap = tham khảo (gateway thụ động)
COMBO = "pcap+strace"
SOURCES = ("strace", "sar", "pcap")
GRIDS = {"strace": list(cfg.PREFIX_STRACE_N), "sar": list(cfg.PREFIX_SAR_T),
         "pcap": list(cfg.PREFIX_PCAP_N), COMBO: list(cfg.PREFIX_PCAP_N)}
XLABEL = {"strace": "N syscall đầu tiên", "sar": "T giây SAR đầu tiên", "pcap": "N bản ghi PCAP đầu tiên"}
TITLE = {"strace": "STRACE (syscall)", "sar": "SAR (tài nguyên hệ thống)", "pcap": "PCAP (mạng)"}
REPORT_AT = {"strace": [10, 50, 200, 1000], "sar": [10, 60], "pcap": [10]}
ALPHAS = [0.01, 0.005, 0.003, 0.002, 0.001, 0.0005, 0.0]   # mức α thử cho biến thể tich_luy_1pct
TASKS = ("mirai", "family", "malfam")   # malfam: chỉ mã độc, không dính lối tắt Benign/Mirai (phản biện)
STRICT = 0.0                     # ngưỡng "nghiêm": FPR lành tính trên val = 0 (điểm lành tính cao nhất)
BENIGN, MIRAI = data.BENIGN, data.MIRAI
OTHER = "Mã độc khác"
C = {"s1": "#2a78d6", "s2": "#eb6834", "s3": "#1baf7a", "s4": "#eda100", "s5": "#e87ba4",
     "ink": "#52514e", "ref": "#9a9893"}

NOTES = {
    "nhan_qua": "Đặc trưng ở tầm N chỉ tính trên N syscall / T giây / N bản ghi đầu; Hash ngắn hơn tầm dùng phần "
                "đã có. n_avail_* và n_sar/n_pcap/n_strace không dùng làm đặc trưng. STRACE: dòng k = cửa sổ "
                "20 syscall KẾT THÚC ở syscall k (đã kiểm: tổng dòng k = k+1 khi k < 19) -> N dòng đầu = đúng "
                "N syscall đầu, không nhìn trước. N=1 chỉ có 1 syscall (execve) nên gần như không có thông tin.",
    "khong_dong_bo": "3 nguồn không đồng bộ thời gian: N syscall, T giây SAR, N bản ghi PCAP là 3 trục khác nhau, "
                     "không so 'cùng thời điểm' được. Đường pcap+strace (cùng chỉ số N) chỉ để tham khảo.",
    "nguong": f"τ chọn trên validation (split chính) để FPR lành tính <= {cfg.TARGET_FPR}; test chỉ để báo cáo.",
    "doi_chung": "full_on_prefix = mô hình học trên đặc trưng cả lần chạy áp lên tiền tố, giữ ngưỡng của cả lần "
                 "chạy (như khi triển khai nguyên mô hình offline). _rethr: chọn lại ngưỡng trên val tiền tố.",
    "ttd": "TTD tính trên mốc N (lưới PREFIX_*_N) và số dòng thực đã thấy lúc cảnh báo (obs: syscall / bản "
           "ghi PCAP). Kiểm tra ở mỗi mốc khi bản ghi còn tiếp + 1 lần khi bản ghi kết thúc. None = chưa phát "
           "hiện tới mốc cuối (N=1000 syscall / N=50 bản ghi PCAP).",
    "fpr_tich_luy": "moc_1pct giữ FPR <= 1% ở TỪNG mốc nên FPR tích lũy (cảnh báo ở bất kỳ mốc nào) có thể "
                    "cao hơn nhiều; tich_luy_1pct mới là ngưỡng dùng được khi giám sát liên tục.",
    "shortcut": "Benign thu 01/2026, mã độc thu 2025 -> bài toán mirai có thể học 'đợt thu thập'. SAR: 34% Hash "
                "lành tính có < 10 dòng trong 10 giây đầu (khuyết giây) so với 4% Mirai - một dấu vết đợt thu "
                "thập nữa (không dùng n_avail_sar làm đặc trưng, nhưng thống kê có thể vẫn mang dấu vết này).",
    "arm": "ARM: 69% Hash có bản ghi STRACE trùng Hash khác; Mirai ARM trung vị 34 syscall -> phần lớn Mirai "
           "ARM là 'ngắn', bản ghi kết thúc trước N=50.",
    "khoi_dong": "Toàn bộ lành tính có 2 syscall đầu = execve + set_thread_area (set_tls trên ARM), gần như "
                 "không Mirai nào như vậy -> TPR ~1 từ N=2 và TTD trung vị 2 syscall là dấu vân tay mã khởi "
                 "động (libc / trình nạp / cách biên dịch của tập lành tính), KHÔNG chứng minh phát hiện hành "
                 "vi độc hại sớm. Xem startup_signature.csv và dòng rule_startup.",
    "pcap": "PCAP là nguồn duy nhất có đường tăng dần theo tầm (không có dấu vân tay khởi động); nhưng Mirai "
            "MIPS/MIPSEL/x86 đã bị tách từ 1-2 bản ghi đầu - có thể vẫn là dấu vết đợt thu thập (lưu lượng nền "
            "sandbox 2025 vs 2026). ARM khó hơn nhiều (Mirai ARM gần như không có Telnet). Ngưỡng chọn chung mọi "
            "kiến trúc nên FPR theo từng kiến trúc KHÔNG được khống chế (xem horizon_arch.csv, ttd_summary.csv).",
    "phan_bien": "Phản biện độc lập 2026-10-21 (docs/review/phan_bien_doc_lap_offline.md): bỏ hẳn 100 syscall đầu "
                 "vẫn tách Mirai/Benign với TPR 0,996 -> TPR ~1 ở mọi tầm là lối tắt dataset, không phải phát hiện "
                 "sớm. Kết quả phát hiện sớm nên đọc ở đường malfam (horizon_malfam.csv, malfam_macro_f1.png).",
    "nguong_nghiem": "prefix_strict / full_strict: τ = điểm lành tính cao nhất trên val (FPR val = 0). Ngưỡng 1% "
                     "(threshold_at_fpr) dùng HẾT ngân sách báo nhầm kể cả khi đã tách hoàn hảo, nên FPR test ~1% "
                     "chủ yếu do quy tắc ngưỡng; so 2 dòng để thấy.",
    "mo_hinh": f"lgbm {LGBM_KW} (nhanh hơn mặc định 300 cây/lr 0.1) cho mọi tầm VÀ mô hình cả lần chạy.",
}


# ----------------------------------------------------------------------
# Chỉ số
# ----------------------------------------------------------------------
def _wilson(k: int, n: int, z: float = 1.96):
    """CI 95% Wilson cho tỉ lệ k/n."""
    if n == 0:
        return np.nan, np.nan
    p, d = k / n, 1 + z * z / n
    c = (p + z * z / (2 * n)) / d
    h = z * np.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / d
    return (0.0 if k == 0 else c - h), (1.0 if k == n else c + h)


def _rate(name: str, alert, mask) -> dict:
    """Tỉ lệ cảnh báo trong 1 nhóm (TPR trên Mirai, FPR trên lành tính) + CI Wilson."""
    k, n = int(alert[mask].sum()), int(mask.sum())
    lo, hi = _wilson(k, n)
    return {name: k / n if n else np.nan, f"{name}_lo": lo, f"{name}_hi": hi}


def _tau(scores, y, alpha: float = cfg.TARGET_FPR) -> float:
    return metrics.threshold_at_fpr(scores[y == BENIGN], alpha)


def _mirai_row(s_te, y_te, tau: float) -> dict:
    alert, pos, neg = s_te > tau, y_te == MIRAI, y_te == BENIGN
    return {"tau": tau, **_rate("tpr", alert, pos), **_rate("fpr", alert, neg),
            "auc": float(roc_auc_score(pos, s_te)), "n_mirai": int(pos.sum()), "n_benign": int(neg.sum())}


def _family_row(y_tr, y_te, pred, n_boot: int = N_BOOT):
    """macro-F1 trên tập lớp chung train/test (+CI), MCC, tách báo nhầm Mirai; kèm bảng từng lớp."""
    labels, dropped = sorted(set(y_tr) & set(y_te)), sorted(set(y_tr) ^ set(y_te))
    keep = np.isin(y_te, labels)
    res = metrics.evaluate(y_te[keep], pred[keep], labels)
    mb = metrics.mirai_breakdown(y_te[keep], pred[keep])
    row = {"macro_f1": res["macro_f1"], "mcc": res["mcc"], "accuracy": res["accuracy"],
           "mirai_recall": mb["recall"], "mirai_fp_benign": mb["fp_benign"],
           "mirai_fp_other_family": mb["fp_other_family"],
           "labels": "|".join(labels), "dropped_labels": "|".join(dropped)}
    if n_boot:
        row["macro_f1_lo"], row["macro_f1_hi"] = metrics.bootstrap_ci(y_te[keep], pred[keep], n=n_boot,
                                                                      labels=labels)
    return row, metrics.per_class_table(res)


def _q(x, q: float) -> float:
    """Phân vị lấy đúng 1 giá trị mẫu (chịu được inf = chưa phát hiện)."""
    return float(np.quantile(x, q, method="inverted_cdf")) if len(x) else np.nan


def _fin(v, nd: int = 4):
    """Làm tròn; inf/NaN -> None để JSON hợp lệ."""
    return round(float(v), nd) if v is not None and np.isfinite(v) else None


# ----------------------------------------------------------------------
# Dữ liệu + huấn luyện
# ----------------------------------------------------------------------
def _frame(base: pd.DataFrame, mod: str, h: int) -> pd.DataFrame:
    parts = {"pcap": h, "strace": h} if mod == COMBO else {mod: h}
    return data.with_prefix(base, parts)


def _fit_tasks(df: pd.DataFrame, fset: str, split: dict) -> dict:
    """lgbm cho 2 bài toán trên 1 bảng đặc trưng: {task: {model, X, y, info, m=(tr,va,te), fit_s}}."""
    out = {}
    for task in TASKS:
        X, y, info = data.get_xy(df, task, fset)
        m = splits.masks(info["Hash"], split)
        t0 = time.perf_counter()
        model = zoo.build(MODEL, **LGBM_KW).fit(X[m[0]], y[m[0]])
        out[task] = {"model": model, "X": X, "y": y, "info": info, "m": m, "fit_s": time.perf_counter() - t0}
    return out


def _mirai_scores(model, d: dict, cols=None):
    """P(Mirai) trên val và test của bảng d (cols: thứ tự cột của mô hình khác, dùng cho đối chứng)."""
    X = d["X"] if cols is None else d["X"][cols]
    _, va, te = d["m"]
    return model.proba(X[va], MIRAI), model.proba(X[te], MIRAI)


def _family_pred(model, d: dict, cols=None):
    X = d["X"] if cols is None else d["X"][cols]
    return model.predict(X[d["m"][2]])


def _arch_rows(d: dict, s_te, tau: float) -> list:
    te = d["m"][2]
    y, arch, alert = d["y"][te], d["info"]["Arch"].to_numpy()[te], s_te > tau
    rows = []
    for a in sorted(set(arch)):
        k = arch == a
        rows.append({"arch": a, **_rate("tpr", alert[k], y[k] == MIRAI), **_rate("fpr", alert[k], y[k] == BENIGN),
                     "n_mirai": int((y[k] == MIRAI).sum()), "n_benign": int((y[k] == BENIGN).sum())})
    return rows


def _reach_rows(df: pd.DataFrame, mod: str, h: int, test: set, sar_dur: pd.Series, labels: list) -> list:
    """Tỉ lệ Hash test đạt đủ tầm. STRACE/PCAP: n_avail == tầm. SAR: lần chạy kéo dài >= T giây
    (theo timestamp; số dòng có thể < T vì khuyết giây - ghi riêng ở frac_rows_full)."""
    te = df[df["Hash"].isin(test)]
    rows_full = (te[f"n_avail_{mod}"] >= h).to_numpy()
    reached = (sar_dur.reindex(te["Hash"]).to_numpy() >= h - 1) if mod == "sar" else rows_full
    lab = te["MalwareFamily"].to_numpy()
    rows = []
    for g in labels + ["Tất cả"]:
        k = np.ones(len(te), bool) if g == "Tất cả" else lab == g
        rows.append({"source": mod, "horizon": h, "label": g, "n": int(k.sum()),
                     "frac_reached": float(reached[k].mean()), "frac_rows_full": float(rows_full[k].mean())})
    return rows


# ----------------------------------------------------------------------
# 1 nguồn: mô hình cả lần chạy + mọi tầm
# ----------------------------------------------------------------------
def _run_source(base: pd.DataFrame, split: dict, mod: str, acc: dict, ctx: dict):
    full = _fit_tasks(base, mod, split)
    cols = {t: list(full[t]["X"].columns) for t in TASKS}
    fm, ff = full["mirai"], full["family"]
    y_va, y_te = fm["y"][fm["m"][1]], fm["y"][fm["m"][2]]
    s_va, s_te = _mirai_scores(fm["model"], fm)
    tau_full = _tau(s_va, y_va)
    key = {"source": mod, "horizon": np.nan}
    acc["mirai"].append({**key, "model": "full", "n_features": len(cols["mirai"]), "fit_s": fm["fit_s"],
                         **_mirai_row(s_te, y_te, tau_full)})
    acc["mirai"].append({**key, "model": "full_strict", **_mirai_row(s_te, y_te, _tau(s_va, y_va, STRICT))})
    for task in ("family", "malfam"):
        d = full[task]
        row, _ = _family_row(d["y"][d["m"][0]], d["y"][d["m"][2]], _family_pred(d["model"], d))
        acc[task].append({**key, "model": "full", "fit_s": d["fit_s"], **row})

    for h in GRIDS[mod]:
        df = _frame(base, mod, h)
        pre = _fit_tasks(df, mod, split)
        key = {"source": mod, "horizon": h}
        # mirai: mô hình tiền tố + đối chứng cả lần chạy
        d = pre["mirai"]
        assert (d["info"]["Hash"] == fm["info"]["Hash"]).all()   # cùng thứ tự Hash với bảng cả lần chạy
        s_va, s_te = _mirai_scores(d["model"], d)
        tau = _tau(s_va, y_va)
        acc["mirai"].append({**key, "model": "prefix", "n_features": d["X"].shape[1], "fit_s": d["fit_s"],
                             **_mirai_row(s_te, y_te, tau)})
        acc["mirai"].append({**key, "model": "prefix_strict", **_mirai_row(s_te, y_te, _tau(s_va, y_va, STRICT))})
        c_va, c_te = _mirai_scores(fm["model"], d, cols["mirai"])
        acc["mirai"].append({**key, "model": "full_on_prefix", **_mirai_row(c_te, y_te, tau_full)})
        acc["mirai"].append({**key, "model": "full_on_prefix_rethr", **_mirai_row(c_te, y_te, _tau(c_va, y_va))})
        acc["arch"] += [{**key, **r} for r in _arch_rows(d, s_te, tau)]
        if mod in TTD_SOURCES:
            acc["ttd"].setdefault(mod, {})[h] = _ttd_input(df, d, s_va, s_te, mod)
        # family
        f = pre["family"]
        y_tr_f, y_te_f = f["y"][f["m"][0]], f["y"][f["m"][2]]
        row, pc = _family_row(y_tr_f, y_te_f, _family_pred(f["model"], f))
        acc["family"].append({**key, "model": "prefix", "fit_s": f["fit_s"], **row})
        acc["per_class"].append(pc.assign(**key))
        row, _ = _family_row(y_tr_f, y_te_f, _family_pred(ff["model"], f, cols["family"]), n_boot=0)
        acc["family"].append({**key, "model": "full_on_prefix", **row})
        g = pre["malfam"]
        row, _ = _family_row(g["y"][g["m"][0]], g["y"][g["m"][2]], _family_pred(g["model"], g))
        acc["malfam"].append({**key, "model": "prefix", "fit_s": g["fit_s"], **row})
        if mod != COMBO:
            acc["reach"] += _reach_rows(df, mod, h, ctx["test"], ctx["sar_dur"], ctx["labels"])
        r = acc["mirai"][-4]
        print(f"[early] {mod:11s} tầm {h:5d}: mirai TPR@FPR1% {r['tpr']:.3f} (FPR {r['fpr']:.3f}) | "
              f"family macro-F1 {acc['family'][-2]['macro_f1']:.3f} | fit {d['fit_s'] + f['fit_s']:.0f}s")


# ----------------------------------------------------------------------
# Thời gian đến khi phát hiện (TTD) theo N syscall (chính) và N bản ghi PCAP (tham khảo)
# ----------------------------------------------------------------------
def _ttd_input(df: pd.DataFrame, d: dict, s_va, s_te, mod: str) -> pd.DataFrame:
    """Điểm P(Mirai) + số dòng thực có ở 1 tầm, cho Hash val/test của bài toán mirai."""
    _, va, te = d["m"]
    meta = df.set_index("Hash")
    parts = []
    for name, m, s in (("val", va, s_va), ("test", te, s_te)):
        h = d["info"]["Hash"].to_numpy()[m]
        parts.append(pd.DataFrame({"Hash": h, "part": name, "y": d["y"][m], "Arch": d["info"]["Arch"].to_numpy()[m],
                                   "n_len": meta.loc[h, f"n_{mod}"].to_numpy(),
                                   "n_avail": meta.loc[h, f"n_avail_{mod}"].to_numpy(), "score": s}))
    return pd.concat(parts, ignore_index=True)


def _first_alert(S, A, taus, chk, grid):
    """Mốc đầu tiên có cảnh báo: (đã phát hiện?, mốc N, số dòng thực đã thấy); inf = chưa."""
    alert = (S > taus[None, :]) & chk
    hit, idx = alert.any(1), alert.argmax(1)
    n_at = np.where(hit, np.asarray(grid, float)[idx], np.inf)
    obs_at = np.where(hit, A[np.arange(len(A)), idx], np.inf)
    return hit, n_at, obs_at


def _ttd_groups(info: pd.DataFrame, short_n: int) -> dict:
    short = info["n_len"].to_numpy() < short_n
    arch = info["Arch"].to_numpy()
    g = {"tat_ca": np.ones(len(info), bool), f"ngan_<{short_n}": short, f"dai_>={short_n}": ~short,
         "ARM": arch == "ARM", "khong_ARM": arch != "ARM"}
    g.update({a: arch == a for a in sorted(set(arch)) if a != "ARM"})
    return g


def _ttd_stats(hit, n_at, obs_at, mir, ben) -> dict:
    if not mir.any():
        return {"n_mirai": 0, "n_benign": int(ben.sum()), **_rate("cum_fpr", hit, ben)}
    return {"n_mirai": int(mir.sum()), "pct_detected": float(hit[mir].mean()), "pct_never": float(1 - hit[mir].mean()),
            "median_N": _q(n_at[mir], 0.5), "p90_N": _q(n_at[mir], 0.9),
            "median_obs": _q(obs_at[mir], 0.5), "p90_obs": _q(obs_at[mir], 0.9),
            "det_by_N2": float((n_at[mir] <= 2).mean()), "det_by_N10": float((n_at[mir] <= 10).mean()),
            "n_benign": int(ben.sum()), **_rate("cum_fpr", hit, ben)}


def _ttd(acc_ttd: dict, mod: str):
    """TTD cho 1 nguồn: bảng tóm tắt theo (biến thể ngưỡng, nhóm), bảng từng Hash test, α đã chọn."""
    grid = GRIDS[mod]
    first = acc_ttd[grid[0]].set_index("Hash")
    tabs = [acc_ttd[n].set_index("Hash").loc[first.index] for n in grid]
    S = np.column_stack([t["score"].to_numpy() for t in tabs])
    A = np.column_stack([t["n_avail"].to_numpy() for t in tabs]).astype(float)
    info = first[["part", "y", "Arch", "n_len"]].reset_index()
    val_neg = ((info["part"] == "val") & (info["y"] == BENIGN)).to_numpy()
    # kiểm tra ở mốc i nếu bản ghi còn tiếp ở mốc i-1 (đã đủ grid[i-1] dòng)
    chk = np.ones_like(S, bool)
    chk[:, 1:] = A[:, :-1] >= np.asarray(grid[:-1])[None, :]

    def taus(alpha):
        return np.array([metrics.threshold_at_fpr(S[val_neg, i], alpha) for i in range(len(grid))])

    alpha = next(a for a in ALPHAS
                 if _first_alert(S, A, taus(a), chk, grid)[0][val_neg].mean() <= cfg.TARGET_FPR)
    variants = {"moc_1pct": (taus(cfg.TARGET_FPR), chk), "tich_luy_1pct": (taus(alpha), chk),
                "moi_moc": (taus(cfg.TARGET_FPR), np.ones_like(chk))}
    te = (info["part"] == "test").to_numpy()
    groups = _ttd_groups(info[te], SHORT[mod])
    y = info["y"].to_numpy()[te]
    per_hash = info[te].drop(columns="part").reset_index(drop=True)
    per_hash.insert(0, "source", mod)
    per_hash["nhom"] = np.where(per_hash["n_len"] < SHORT[mod], "ngan", "dai")
    rows = []
    for v, (t, c) in variants.items():
        hit_all, n_all, obs_all = _first_alert(S, A, t, c, grid)
        hit, n_at, obs_at = hit_all[te], n_all[te], obs_all[te]
        per_hash[f"ttd_N_{v}"], per_hash[f"ttd_obs_{v}"] = n_at, obs_at
        for g, k in groups.items():
            rows.append({"source": mod, "variant": v, "group": g,
                         "alpha": alpha if v == "tich_luy_1pct" else cfg.TARGET_FPR,
                         **_ttd_stats(hit, n_at, obs_at, k & (y == MIRAI), k & (y == BENIGN)),
                         "val_cum_fpr": float(hit_all[val_neg].mean())})
    return pd.DataFrame(rows), per_hash, alpha


# ----------------------------------------------------------------------
# Dấu vân tay khởi động (2 syscall đầu)
# ----------------------------------------------------------------------
def _startup_signature(base: pd.DataFrame) -> np.ndarray:
    """Tập syscall (tên đã gộp) trong 2 syscall đầu của mỗi Hash, cùng thứ tự dòng với base."""
    df = data.with_prefix(base, {"strace": 2})
    cols = [c for c in df.columns if c.startswith("strace_sem_") and c.endswith("_max")]
    names = np.array([c[len("strace_sem_"):-len("_max")] for c in cols])
    return np.array(["+".join(names[r]) for r in df[cols].to_numpy() > 0])


def _startup(base: pd.DataFrame, split: dict):
    """Bảng đếm (tập 2 syscall đầu x nhãn x kiến trúc) + luật 1 dòng HỌC TRÊN TRAIN:
    cảnh báo Mirai khi 2 syscall đầu khác tập phổ biến nhất của lành tính trong train."""
    sig, fam = _startup_signature(base), base["MalwareFamily"].to_numpy()
    lab = np.where(np.isin(fam, [BENIGN, MIRAI]), fam, OTHER)
    tab = (pd.DataFrame({"signature": sig, "label": lab, "arch": base["Arch"].to_numpy()})
           .groupby(["signature", "label", "arch"]).size().rename("n").reset_index())
    sub = np.isin(fam, [BENIGN, MIRAI])
    y, s = fam[sub], sig[sub]
    tr, _, te = splits.masks(base["Hash"][sub], split)
    benign_sig = pd.Series(s[tr & (y == BENIGN)]).mode().iat[0]
    alert = s[te] != benign_sig
    rule = {"source": "strace", "horizon": 2, "model": "rule_startup", "rule": f"2 syscall đầu != {benign_sig}",
            **_rate("tpr", alert, y[te] == MIRAI), **_rate("fpr", alert, y[te] == BENIGN),
            "n_mirai": int((y[te] == MIRAI).sum()), "n_benign": int((y[te] == BENIGN).sum())}
    share = {g: float((s[y == g] == benign_sig).mean()) for g in (BENIGN, MIRAI)}
    return tab, rule, share


# ----------------------------------------------------------------------
# Hình
# ----------------------------------------------------------------------
def _style(ax, mod, ylabel):
    ax.set_xscale("log")
    ax.set_xticks(GRIDS[mod], [str(g) for g in GRIDS[mod]])
    ax.minorticks_off()
    ax.set_xlabel(XLABEL[mod])
    ax.set_ylabel(ylabel)
    ax.grid(alpha=0.3)
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)


def _line(ax, t, col, color, label, band=None, ls="-"):
    t = t.sort_values("horizon")
    ax.plot(t["horizon"], t[col], ls, color=color, lw=2, marker="o", ms=5, label=label)
    if band:
        ax.fill_between(t["horizon"], t[band[0]], t[band[1]], color=color, alpha=0.15, lw=0)


def _ref(ax, v):
    """Mốc tham chiếu: mô hình cả lần chạy chấm trên đặc trưng cả lần chạy (ghi giá trị ở mép phải)."""
    ax.axhline(v, color=C["ref"], ls=":", lw=1.5, label="mô hình cả lần chạy trên dữ liệu cả lần chạy (tham chiếu)")
    ax.text(1.0, v, f"{v:.3f} ", transform=ax.get_yaxis_transform(), ha="right", va="bottom", fontsize=8,
            color=C["ink"])


def _curves(ax, df, mod, col, band):
    """3 đường chung cho hình TPR/FPR và macro-F1: tiền tố, đối chứng, pcap+strace (ô PCAP)."""
    t = df[df["source"] == mod]
    _line(ax, t[t["model"] == "prefix"], col, C["s1"], "mô hình tiền tố (học đúng tầm, nhân quả)", band=band)
    _line(ax, t[t["model"] == "full_on_prefix"], col, C["s2"], "đối chứng: mô hình cả lần chạy áp lên tiền tố",
          ls="--")
    if mod == "pcap":
        _line(ax, df[(df["source"] == COMBO) & (df["model"] == "prefix")], col, C["s3"],
              "pcap N + strace N (tham khảo - không cùng thời điểm)")
    _ref(ax, t.loc[t["model"] == "full", col].iat[0])


def _shared_legend(fig, axes, ncol=3):
    seen = {}
    for ax in np.ravel(axes):
        for h, lab in zip(*ax.get_legend_handles_labels()):
            seen.setdefault(lab, h)
    fig.legend(list(seen.values()), list(seen.keys()), loc="lower center", ncol=ncol, fontsize=9, frameon=False)


def _fig_tpr(mir: pd.DataFrame):
    fig, axes = report.new_fig(16, 8.8, nrows=2, ncols=3)
    rule = mir[mir["model"] == "rule_startup"]
    for j, mod in enumerate(SOURCES):
        for i, (col, ylab) in enumerate((("tpr", "TPR Mirai (test)"), ("fpr", "FPR lành tính (test)"))):
            ax = axes[i, j]
            _curves(ax, mir, mod, col, band=(f"{col}_lo", f"{col}_hi"))
            if mod == "strace" and len(rule):
                ax.plot(rule["horizon"], rule[col], "*", color=C["s4"], ms=14, zorder=5,
                        label="luật 1 dòng (không học máy): 2 syscall đầu khác mẫu khởi động của lành tính")
            if col == "tpr":
                ax.set_ylim(0, 1.02)
                ax.set_title(TITLE[mod])
            else:
                ax.axhline(cfg.TARGET_FPR, color=C["ink"], ls="-.", lw=1, label="mục tiêu FPR 1% (chọn ngưỡng trên val)")
                ax.set_yscale("symlog", linthresh=0.01)
                ax.set_ylim(0, 1.05)
                ax.set_yticks([0, 0.005, 0.01, 0.1, 1], ["0", "0,5%", "1%", "10%", "100%"])
            _style(ax, mod, ylab)
    _shared_legend(fig, axes)
    fig.suptitle("Phát hiện sớm Mirai (Mirai vs Lành tính) theo lượng dữ liệu đã quan sát - ngưỡng chọn trên "
                 "validation để FPR lành tính <= 1%\n(3 nguồn không đồng bộ thời gian: mỗi cột là 1 trục riêng; "
                 "dải màu = CI Wilson 95%; trục FPR tuyến tính dưới 1%, log phía trên)", fontsize=11)
    fig.tight_layout(rect=(0, 0.07, 1, 1))
    return report.save_fig(fig, EXP, "tpr_at_fpr1")


def _fig_family(fam: pd.DataFrame, task: str = "family"):
    fig, axes = report.new_fig(16, 5.2, ncols=3)
    for ax, mod in zip(axes, SOURCES):
        _curves(ax, fam, mod, "macro_f1", band=("macro_f1_lo", "macro_f1_hi"))
        ax.set_ylim(0, 1.02)
        ax.set_title(TITLE[mod])
        _style(ax, mod, f"macro-F1 {task} (test)")
    _shared_legend(fig, axes, ncol=2)
    title = {"family": "Bài toán family (Lành tính + Mirai, DarkNexus, Gafgyt, Generic)",
             "malfam": "Bài toán malfam (CHỈ mã độc: Mirai, DarkNexus, Gafgyt, Generic - không dính lối tắt "
                       "Benign/Mirai)"}[task]
    fig.suptitle(f"{title}: macro-F1 theo tầm quan sát - dải màu = CI 95% bootstrap theo Hash", fontsize=11)
    fig.tight_layout(rect=(0, 0.12, 1, 1))
    return report.save_fig(fig, EXP, f"{task}_macro_f1")


def _fig_startup(tab: pd.DataFrame, top: int = 8):
    """Tập 2 syscall đầu tiên theo nhãn: dấu vân tay khởi động (libc / trình nạp) chứ chưa phải hành vi."""
    piv = tab.pivot_table(index="signature", columns="label", values="n", aggfunc="sum", fill_value=0)
    piv = piv.loc[piv.sum(1).sort_values(ascending=False).index[:top]][::-1]
    fig, ax = report.new_fig(11, 5.2)
    y = np.arange(len(piv))
    groups = [(BENIGN, C["s1"]), (MIRAI, C["s2"]), (OTHER, C["s3"])]
    for k, (lab, color) in enumerate(groups):
        v = piv[lab] if lab in piv else np.zeros(len(piv))
        ax.barh(y + (1 - k) * 0.27, v, 0.25, color=color, label=lab)
        for yi, n in zip(y + (1 - k) * 0.27, v):
            if n:
                ax.text(n, yi, f" {int(n)}", va="center", fontsize=7.5, color=C["ink"])
    ax.set_yticks(y, [s.replace("+", " + ") for s in piv.index], fontsize=9)
    ax.set_xlabel("Số Hash (17.023 Hash đủ 3 nguồn, mọi kiến trúc)")
    ax.set_title("Tập 2 syscall đầu tiên của mỗi Hash (tên đã gộp giữa kiến trúc): toàn bộ lành tính đều là "
                 "execve + set_thread_area\n-> mô hình tiền tố tách Mirai từ N=2 nhờ mã khởi động (libc / trình "
                 "nạp), chưa phải hành vi độc hại", fontsize=10)
    ax.legend(fontsize=9, loc="lower right")
    ax.grid(axis="x", alpha=0.3)
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)
    return report.save_fig(fig, EXP, "startup_signature")


def _cum_panel(ax, per_hash, summ, mod, variant):
    """Tỉ lệ Mirai test đã bị phát hiện tới mốc N, theo kiến trúc; tiêu đề ghi FPR tích lũy lành tính."""
    grid, mir = GRIDS[mod], per_hash[(per_hash["source"] == mod) & (per_hash["y"] == MIRAI)]
    for k, arch in enumerate(sorted(mir["Arch"].unique())):
        v = mir.loc[mir["Arch"] == arch, f"ttd_N_{variant}"].to_numpy()
        ax.plot(grid, [(v <= g).mean() for g in grid], color=C[f"s{k + 1}"], lw=2, marker="o", ms=5,
                label=f"{arch} (n={len(v)})")
    s = summ.set_index(["source", "variant", "group"])
    fpr = {v: s.loc[(mod, v, "tat_ca"), "cum_fpr"] for v in (variant, "tich_luy_1pct")}
    ax.set_ylim(0, 1.02)
    ax.set_title(f"{TITLE[mod]}: phát hiện tích lũy theo kiến trúc\nFPR tích lũy lành tính {fpr[variant]:.3f} "
                 f"({variant}); {fpr['tich_luy_1pct']:.3f} (tich_luy_1pct)", fontsize=9.5)
    _style(ax, mod, "Tỉ lệ Mirai (test) đã bị phát hiện")
    ax.legend(fontsize=8, loc="lower right")


def _fig_ttd(per_hash: pd.DataFrame, summ: pd.DataFrame, variant: str = "moc_1pct"):
    grid, n = GRIDS["strace"], SHORT["strace"]
    mir = per_hash[(per_hash["source"] == "strace") & (per_hash["y"] == MIRAI)]
    fig, (a1, a2, a3) = report.new_fig(18, 4.9, ncols=3)
    cats = [str(g) for g in grid] + ["chưa\nphát hiện"]
    x = np.arange(len(cats))
    for k, (grp, lab) in enumerate((("ngan", f"Mirai ngắn (< {n} syscall)"), ("dai", f"Mirai dài (>= {n} syscall)"))):
        v = mir.loc[mir["nhom"] == grp, f"ttd_N_{variant}"]
        cnt = [int((v == g).sum()) for g in grid] + [int(np.isinf(v).sum())]
        a1.bar(x + (k - 0.5) * 0.4, cnt, 0.38, color=C[f"s{k + 1}"], label=f"{lab}, n={len(v)}")
    a1.set_xticks(x, cats)
    a1.set_xlabel("Mốc N syscall có cảnh báo đầu tiên")
    a1.set_ylabel("Số Hash Mirai (test)")
    a1.set_title(f"STRACE: phân bố thời gian đến khi phát hiện (ngưỡng {variant})", fontsize=9.5)
    a1.legend(fontsize=8)
    a1.grid(axis="y", alpha=0.3)
    _cum_panel(a2, per_hash, summ, "strace", variant)
    _cum_panel(a3, per_hash, summ, "pcap", variant)
    fig.suptitle("Thời gian đến khi phát hiện (TTD) Mirai - kiểm tra ở mỗi mốc khi bản ghi còn tiếp + 1 lần khi bản "
                 "ghi kết thúc; STRACE phát hiện ở N=2 là nhờ dấu vân tay khởi động (xem startup_signature)",
                 fontsize=11)
    fig.tight_layout()
    return report.save_fig(fig, EXP, "ttd")


def _fig_reach(reach: pd.DataFrame, labels: list):
    fig, axes = report.new_fig(16, 4.4, ncols=3)
    colors = [C["s1"], C["s2"], C["s3"], C["s4"], C["s5"]]
    for ax, mod in zip(axes, SOURCES):
        t = reach[reach["source"] == mod]
        for lab, color in zip(labels, colors):
            u = t[t["label"] == lab]
            _line(ax, u, "frac_reached", color, f"{lab} (n={u['n'].iat[0]})")
        ax.set_ylim(0, 1.02)
        ax.set_title(TITLE[mod])
        _style(ax, mod, "Tỉ lệ Hash test đã đạt đủ tầm")
        ax.legend(fontsize=7.5, loc="lower left")
    fig.suptitle("Bao nhiêu Hash còn chạy tới tầm quan sát? (Hash ngắn hơn tầm được chấm trên phần đã có; SAR: "
                 "theo thời lượng timestamp)", fontsize=11)
    fig.tight_layout()
    return report.save_fig(fig, EXP, "reach")


# ----------------------------------------------------------------------
# Tóm tắt
# ----------------------------------------------------------------------
def _pick(df: pd.DataFrame, col: str, model: str = "prefix") -> dict:
    t = df[df["model"] == model].set_index(["source", "horizon"])[col]
    unit = {"strace": "N", "sar": "T", "pcap": "N"}
    return {f"{m}_{unit[m]}{h}": round(float(t[(m, h)]), 4) for m, hs in REPORT_AT.items() for h in hs}


def _summary(mir, fam, mal, summ, alpha, split) -> dict:
    s = summ.set_index(["source", "variant", "group"])

    def ttd(mod, v, g):
        r = s.loc[(mod, v, g)]
        return {"n_mirai": int(r["n_mirai"]), "median_N": _fin(r["median_N"]), "p90_N": _fin(r["p90_N"]),
                "median_obs": _fin(r["median_obs"]), "p90_obs": _fin(r["p90_obs"]),
                "pct_never_by_last_N": _fin(r["pct_never"]), "cum_fpr_benign": _fin(r["cum_fpr"])}

    def groups(mod):
        return (f"ngan_<{SHORT[mod]}", f"dai_>={SHORT[mod]}", "ARM", "MIPS", "MIPSEL", "x86")
    full = mir[mir["model"] == "full"].set_index("source")
    ffull = fam[fam["model"] == "full"].set_index("source")
    out = {
        "split_id": split["split_id"], "model": f"lgbm {LGBM_KW}",
        "mirai_tpr_at_fpr1": _pick(mir, "tpr"),
        "mirai_fpr_test": _pick(mir, "fpr"),
        "mirai_tpr_full_run": {m: round(float(full.loc[m, "tpr"]), 4) for m in SOURCES},
        "control_full_on_prefix_tpr": _pick(mir, "tpr", "full_on_prefix"),
        "control_full_on_prefix_fpr": _pick(mir, "fpr", "full_on_prefix"),
        "family_macro_f1": _pick(fam, "macro_f1"),
        "family_macro_f1_full_run": {m: round(float(ffull.loc[m, "macro_f1"]), 4) for m in SOURCES},
        "malfam_macro_f1": _pick(mal, "macro_f1"),
        "malfam_macro_f1_full_run": {m: round(float(v), 4) for m, v in
                                     mal[mal["model"] == "full"].set_index("source")["macro_f1"].items() if m in SOURCES},
        "mirai_tpr_strict": _pick(mir, "tpr", "prefix_strict"),
        "mirai_fpr_test_strict": _pick(mir, "fpr", "prefix_strict"),
    }
    for mod in TTD_SOURCES:
        out[f"ttd_{mod}_moc_1pct"] = ttd(mod, "moc_1pct", "tat_ca")
        out[f"ttd_{mod}_tich_luy_1pct"] = {**ttd(mod, "tich_luy_1pct", "tat_ca"), "alpha": alpha[mod]}
        out[f"ttd_{mod}_moc_1pct_nhom"] = {g: ttd(mod, "moc_1pct", g) for g in groups(mod)}
    return out


def run() -> dict:
    t0 = time.time()
    with threadpool_limits(limits=cfg.N_JOBS):
        base = data.aligned()
        split = splits.get_split(base)
        labels = data.frequent_families(base)
        labels = [BENIGN, MIRAI] + [x for x in labels if x not in (BENIGN, MIRAI)]
        dur = pd.to_datetime(base["sar_t1"]) - pd.to_datetime(base["sar_t0"])
        ctx = {"test": set(split["test"]), "labels": labels,
               "sar_dur": pd.Series(dur.dt.total_seconds().to_numpy(), index=base["Hash"])}
        acc = {"mirai": [], "family": [], "malfam": [], "per_class": [], "arch": [], "reach": [], "ttd": {}}
        for mod in SOURCES + (COMBO,):
            _run_source(base, split, mod, acc, ctx)
        ttd = {mod: _ttd(acc["ttd"][mod], mod) for mod in TTD_SOURCES}
        summ = pd.concat([t[0] for t in ttd.values()], ignore_index=True)
        per_hash = pd.concat([t[1] for t in ttd.values()], ignore_index=True)
        alpha = {mod: t[2] for mod, t in ttd.items()}
        sig_tab, rule, share = _startup(base, split)

    mir = pd.DataFrame(acc["mirai"] + [rule])
    fam, reach = pd.DataFrame(acc["family"]), pd.DataFrame(acc["reach"])
    mal = pd.DataFrame(acc["malfam"])
    report.save_csv(mir, EXP, "horizon_mirai")
    report.save_csv(sig_tab, EXP, "startup_signature")
    report.save_csv(fam, EXP, "horizon_family")
    report.save_csv(mal, EXP, "horizon_malfam")
    report.save_csv(pd.concat(acc["per_class"], ignore_index=True), EXP, "per_class_family")
    report.save_csv(pd.DataFrame(acc["arch"]), EXP, "horizon_arch")
    report.save_csv(reach, EXP, "reach")
    report.save_csv(summ, EXP, "ttd_summary")
    report.save_csv(per_hash, EXP, "ttd_hash")
    _fig_tpr(mir)
    _fig_family(fam)
    _fig_family(mal, "malfam")
    _fig_ttd(per_hash, summ)
    _fig_reach(reach, labels)
    _fig_startup(sig_tab)
    out = _summary(mir, fam, mal, summ, alpha, split)
    out["startup_rule"] = {"rule": rule["rule"], "tpr": round(rule["tpr"], 4), "fpr": round(rule["fpr"], 4),
                           "share_benign_with_sig": round(share[BENIGN], 4),
                           "share_mirai_with_sig": round(share[MIRAI], 4)}
    out["runtime_s"] = round(time.time() - t0, 1)
    report.save_json({**out, "notes": NOTES}, EXP, "summary")
    return out


if __name__ == "__main__":
    import json
    print(json.dumps(run(), ensure_ascii=False, indent=1))
