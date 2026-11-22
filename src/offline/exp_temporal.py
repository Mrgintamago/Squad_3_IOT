"""
Đánh giá chia THEO THỜI GIAN cho phân loại họ mã độc (malfam: Mirai, DarkNexus, Gafgyt, Generic).

Vì sao chỉ malfam: toàn bộ mẫu lành tính thu ở 01/2026, mã độc ở 04/2025 - 09/2025 (audit mục 1), nên mọi cách chia
theo thời gian đều dồn lành tính vào một phía. Bài toán 5 lớp (family) và Mirai/Benign không chia theo thời gian được.

Giao thức (chỉ dùng thời điểm bắt đầu ghi SAR `sar_t0` làm mốc thời gian của Hash):
  T1  huấn luyện trên 04/2025, kiểm thử trên 06/2025 + 09/2025 (xa nhất, họ hiếm thay đổi lớn)
  T2  xếp mọi Hash mã độc theo thời gian: 64% đầu huấn luyện, 20% cuối kiểm thử (16% giữa bỏ để có khoảng cách)
  R2  đối chứng của T2: chia ngẫu nhiên phân tầng cùng cỡ train/test (chênh T2 - R2 = tác động của thời gian)
Mô hình LightGBM mặc định (không chọn siêu tham số, nên không cần tập validation); bộ đặc trưng: all, strace, sar, pcap.
Macro-F1 chỉ tính trên các lớp có mặt ở tập kiểm thử; lớp không có trong train được ghi riêng (không thể dự đoán).

Kết quả: outputs/results/offline/temporal/{protocols,results,per_class}.csv, summary.json
"""

import time

import numpy as np
import pandas as pd
from sklearn.model_selection import train_test_split
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, zoo

EXP = "temporal"
FSETS = ("all", "strace", "sar", "pcap")
N_CI = 500


def _protocols(t: pd.Series, y: np.ndarray, arch: np.ndarray) -> dict:
    """Trả {tên: (chỉ số train, chỉ số test)} (vị trí trong mảng)."""
    ym = t.dt.to_period("M").astype(str).to_numpy()
    order = np.argsort(t.to_numpy(), kind="stable")
    n = len(order)
    tr2, te2 = order[: int(0.64 * n)], order[int(0.80 * n):]
    r_tr, r_te = train_test_split(np.arange(n), train_size=len(tr2), test_size=len(te2),
                                  random_state=cfg.OFFLINE_SEED, stratify=y)
    # T3 chỉ trong ARM (04/2025 chỉ có ARM nên T1 lẫn kiến trúc với thời gian): 04 -> 06; R3 = đối chứng ngẫu nhiên cùng cỡ
    a04, a06 = np.flatnonzero((arch == "ARM") & (ym == "2025-04")), np.flatnonzero((arch == "ARM") & (ym == "2025-06"))
    a_all = np.concatenate([a04, a06])
    r3_tr, r3_te = train_test_split(a_all, train_size=len(a04), test_size=len(a06),
                                    random_state=cfg.OFFLINE_SEED, stratify=y[a_all])
    return {"T1 04/2025 -> 06+09/2025": (np.flatnonzero(ym == "2025-04"), np.flatnonzero(ym != "2025-04")),
            "T3 chỉ ARM: 04/2025 -> 06/2025": (a04, a06),
            "R3 đối chứng ngẫu nhiên cùng cỡ T3 (chỉ ARM)": (r3_tr, r3_te),
            "T2 64% đầu -> 20% cuối theo thời gian": (tr2, te2),
            "R2 đối chứng ngẫu nhiên cùng cỡ T2": (r_tr, r_te)}


def run() -> dict:
    t0 = time.time()
    with threadpool_limits(limits=cfg.N_JOBS):
        df = data.aligned()
        sub, y = data.task_frame(df, "malfam")
        t = pd.to_datetime(sub["sar_t0"])
        prot = _protocols(t, y, sub["Arch"].to_numpy())
        rows, per_class, proto_rows = [], [], []
        for pname, (tr, te) in prot.items():
            for part, idx in (("train", tr), ("test", te)):
                cnt = pd.Series(y[idx]).value_counts()
                proto_rows.append({"protocol": pname, "part": part, "n": len(idx),
                                   "t_min": str(t.iloc[idx].min())[:10], "t_max": str(t.iloc[idx].max())[:10],
                                   **{c: int(cnt.get(c, 0)) for c in sorted(set(y))}})
            labels = sorted(set(y[te]))
            missing = sorted(set(labels) - set(y[tr]))
            for fs in FSETS:
                cols = data.feature_columns(sub.columns, fs)
                X = sub[cols].astype("float32")
                m = zoo.build("lgbm").fit(X.iloc[tr], y[tr])
                p = m.predict(X.iloc[te])
                r = metrics.evaluate(y[te], p, labels)
                lo, hi = metrics.bootstrap_ci(y[te], p, n=N_CI, labels=labels)
                major = metrics.major_f1(y[te], p, labels)
                rows.append({"protocol": pname, "fset": fs, "n_train": len(tr), "n_test": len(te),
                             "macro_f1": r["macro_f1"], "ci_lo": lo, "ci_hi": hi, "mcc": r["mcc"],
                             "macro_f1_lop_lon": None if np.isnan(major) else major,
                             "lop_khong_co_trong_train": "|".join(missing)})
                per_class += [{"protocol": pname, "fset": fs, "label": c, **v} for c, v in r["per_class"].items()]
                print(f"[temporal] {pname} | {fs}: macro-F1 {r['macro_f1']:.3f} [{lo:.3f}, {hi:.3f}] "
                      f"({time.time() - t0:.0f}s)")
    res, pc = pd.DataFrame(rows), pd.DataFrame(per_class)
    report.save_csv(pd.DataFrame(proto_rows), EXP, "protocols")
    report.save_csv(res, EXP, "results")
    report.save_csv(pc, EXP, "per_class")
    out = {"results": res.round(4).to_dict("records"),
           "caveats": ["Chỉ malfam; lành tính không chia theo thời gian được (toàn bộ ở 01/2026).",
                       "Mốc thời gian là sar_t0 (bắt đầu ghi SAR), không phải ngày mẫu xuất hiện ngoài đời.",
                       "Mã độc chỉ thuộc 3 cụm thời gian (04, 06, 09/2025; 09 chỉ 14 mẫu) nên 'tương lai' là một đợt thu khác, "
                       "có thể cùng đổi cấu hình sandbox.",
                       "Họ hiếm (Gafgyt, Generic) rất ít ở 04/2025; macro-F1 của T1 dao động mạnh theo mẫu.",
                       "Cùng bản ghi strace vẫn có thể xuất hiện ở train và test (chia theo thời gian, không theo nhóm)."],
           "runtime_s": round(time.time() - t0, 1)}
    report.save_json(out, EXP, "summary")
    return out
