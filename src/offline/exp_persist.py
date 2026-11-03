"""
E13 - Báo nhầm của luật không sar (D19, bo100_nosar): đỉnh ngẫu nhiên hay do chính chương trình? Phần A (chỉ CIC).

Câu hỏi: trên sandbox 29/10, 5/40 lành tính báo nhầm (luật any), mỗi lần chỉ 1 lần chấm vượt ngưỡng; luật "2 lần chấm
liền nhau đều vượt ngưỡng" (any_x2) bỏ được cả 5. Đây là cách sửa thật hay chỉ may mắn vì lưới chấm thưa?
  H1 (đỉnh ngẫu nhiên): ~16 lần chấm / lần chạy, thỉnh thoảng 1 lần vượt ngưỡng do nhiễu; lần chấm bên cạnh bình thường.
  H2 (do chương trình / môi trường): vài chương trình lành tính thật sự giống Mirai ở 1 giai đoạn; lần chấm bên cạnh
      cũng đáng ngờ, chạy lại thì báo lại. Phần B (chạy lại trên sandbox, cần Quang) mới phân định dứt khoát.

Cách làm (KHÔNG mở test, chỉ train / val của tập chia; không học trên sandbox, D16):
  1. Học lại mô hình E11 (exp_shortcut.fit_all, ghép nhóm bo100_nosar), lấy π bỏ-một-ra của MỌI lần chấm trên
     validation, xếp theo giờ (giờ strace U, như E11) -> chuỗi luật any của từng lần chạy.
  2. Hiệu chỉnh: α_any = α lớn nhất để <= 1 % lần chạy lành tính val có 1 lần chấm π <= α (phải trùng E11). α_x2 = như vậy
     cho any_x2: lần chạy báo khi có 2 lần chấm liền nhau đều π <= α (thống kê = min các cặp liền nhau của max π).
     Báo cáo tỉ lệ báo nhầm, % Mirai bắt <= 10 s, có khoảng tin cậy Clopper-Pearson.
  3. Đỉnh hay kéo dài (lành tính val): lần chấm "mức báo động" = π <= α_any (mọi lần chấm như vậy, không chỉ lần đầu;
     2 lần mức báo động cạnh nhau thì là hàng xóm của nhau). Thống kê: trung vị log10 π của lần chấm ngay trước / sau
     (cùng lần chạy), và tỉ lệ lần chạy có mức báo động mà có 2 lần liền. Phân phối rỗng: xáo π giữa các lần
     chạy lành tính trong từng (nguồn, tầm), N_PERM lần (giữ phân phối π mỗi tầm, bỏ liên hệ trong lần chạy). H1: quan
     sát giống phân phối rỗng; H2: lần chấm bên cạnh đáng ngờ hơn (log10 π nhỏ hơn), nhiều lần chạy có 2 lần liền hơn.
     Mức phụ (độ nhạy) π <= LOOSE để có nhiều lần chấm hơn.
     Giới hạn (ghi trước): đặc trưng cộng dồn nên 2 lần chấm liền nhau của cùng lần chạy luôn liên quan một phần ->
     quan sát lệch khỏi phân phối rỗng một chút là bình thường; phần này chỉ ủng hộ, không phân định H1 / H2.
  4. Áp α_x2 vào điểm chấm sống của đợt sandbox 29/10 (realtime/exp_sandbox_live.py, giờ đã ghi) -> số lần chạy báo.

Chạy (từ src/):  python -m offline.exp_persist   (cần ~9 GB RAM như E11; bước 4 cần đã chạy exp_sandbox_live.py)
Đầu ra outputs/results/offline/persist/: val_scores.parquet (mọi lần chấm của val: Hash, nhãn, thứ tự, giờ, nguồn, tầm, π
  đủ độ chính xác, để kiểm lại bước 3 không cần học lại), val_runs.csv (1 dòng / lần chạy val: min π, thống kê x2, giờ báo
  any / x2), null.csv (thống kê của từng lần xáo), sandbox_runs.csv (đợt 29/10), summary.json
"""

import argparse
import json
import os
import time

import numpy as np
import pandas as pd

import config as cfg
from offline import data, report, splits
from offline import exp_shift as X
from offline import exp_shortcut as S
from offline import exp_stream as E

P = E.P
EXP = "persist"
FSET = "bo100_nosar"
N_PERM = 1000
LOOSE = 0.01                     # mức phụ: π <= 1 % ở 1 lần chấm
BENIGN, MIRAI = data.BENIGN, data.MIRAI
LIVE_DIR = os.path.join(cfg.RESULTS_DIR, "realtime")                       # như realtime/replay.OUT
LIVE_BATCH = os.path.basename(os.path.dirname(cfg.SANDBOX_1029_RUNS_DIR))   # tên đợt như exp_sandbox_live


def x2_stat(pis) -> float:
    """min qua các cặp lần chấm liền nhau của max(π_i, π_i+1): luật any_x2 báo với α khi và chỉ khi thống kê <= α."""
    return min((max(a, b) for a, b in zip(pis, pis[1:])), default=1.0)


def first_x2(series, alpha: float) -> float:
    """Giờ của lần chấm thứ 2 trong cặp liền nhau đầu tiên có π <= α (inf nếu không có). series: [(giờ, π, ...)] như
    stream_policy.stat_series."""
    for (_, a, *_), (t, b, *_) in zip(series, series[1:]):
        if a <= alpha and b <= alpha:
            return t
    return np.inf


def first_any(series, alpha: float) -> float:
    return P.first_alarm(series, alpha)[0]


def shuffle_slots(ev: pd.DataFrame, rng) -> pd.DataFrame:
    """Xáo π giữa các lần chạy trong từng (nguồn, tầm); giữ nguyên Hash, nguồn, tầm, thứ tự."""
    out = ev.copy()
    col = out.columns.get_loc("pi")
    pi = ev["pi"].to_numpy()
    for idx in ev.groupby(["source", "h"]).indices.values():
        out.iloc[idx, col] = rng.permutation(pi[idx])
    return out


def neighbour_stat(ev: pd.DataFrame, alpha: float) -> dict:
    """ev: lần chấm (Hash, order, pi). Lần chấm mức báo động = π <= α. Trung vị log10 π của lần chấm ngay trước / sau
    (cùng lần chạy), và tỉ lệ lần chạy có mức báo động mà có 2 lần liền."""
    e = ev.sort_values(["Hash", "order"])
    g = e.groupby("Hash")["pi"]
    prev, nxt = g.shift(1), g.shift(-1)
    hit = e["pi"] <= alpha
    nb = pd.concat([prev[hit], nxt[hit]]).dropna()
    runs_hit = e.loc[hit, "Hash"].nunique()
    runs_pair = e.loc[hit & (prev <= alpha), "Hash"].nunique()
    return {"n_hit": int(hit.sum()), "n_runs_hit": int(runs_hit), "n_neighbours": int(len(nb)),
            "nb_log10_median": float(np.log10(nb).median()) if len(nb) else np.nan,
            "share_x2": runs_pair / runs_hit if runs_hit else np.nan}


def _rates(series: dict, ben: list, mir: list, first, alpha: float) -> dict:
    tb = np.array([first(series[h], alpha) for h in ben])
    tm = np.array([first(series[h], alpha) for h in mir])
    k, c10 = int(np.isfinite(tb).sum()), int((tm <= 10).sum())
    return {"alpha": alpha, "alpha_exact": repr(alpha), "n_benign": len(ben), "n_false_alarm": k,
            "fpr_run": k / len(ben), "fpr_run_ci": list(E._cp(k, len(ben))), "n_mirai": len(mir),
            "caught_by_10s": c10 / len(mir), "caught_by_10s_ci": list(E._cp(c10, len(mir))),
            "caught_total": float(np.isfinite(tm).mean()), "median_ttd_s": float(np.median(tm))}


def _sandbox(a_any: float, a_x2: float):
    """Áp α vào điểm chấm sống của đợt 29/10 (π của cả validation, như lúc chạy sống)."""
    path = os.path.join(LIVE_DIR, f"sandbox_live_{LIVE_BATCH}.json")
    if not os.path.exists(path):
        return None, {"skipped": "chưa chạy realtime/exp_sandbox_live.py"}
    with open(path, encoding="utf-8") as f:
        jsonl = os.path.join(LIVE_DIR, json.load(f)["jsonl"])
    if not os.path.exists(jsonl):
        return None, {"skipped": f"không có {jsonl} (chạy lại realtime/exp_sandbox_live.py)"}
    with open(jsonl, encoding="utf-8") as f:
        r = pd.DataFrame([json.loads(x) for x in f]).sort_values(["run_id", "t_s"], kind="stable")
    rows = []
    for rid, g in r.groupby("run_id", sort=False):
        s = [(t, pi, None, None, None) for t, pi in zip(g["t_s"], g["pi"])]     # dạng stat_series
        rows.append({"run_id": rid, "kind": g["kind"].iloc[0], "chip": g["chip"].iloc[0], "n_scores": len(s),
                     "t_any": first_any(s, a_any), "t_x2": first_x2(s, a_x2)})
    per = pd.DataFrame(rows)
    out = {"jsonl": os.path.basename(jsonl), "clock": "strace: giờ máy IoT; pcap: giờ Ubuntu (exp_sandbox_live)"}
    for kind, g in per.groupby("kind"):
        out[kind] = {"n": len(g)}
        for rule in ("any", "x2"):
            t = g[f"t_{rule}"].to_numpy()
            k = int(np.isfinite(t).sum())
            out[kind][rule] = {"n_alarm": k, "share": k / len(g), "share_ci": list(E._cp(k, len(g))),
                               "by_10s": int((t <= 10).sum()), "median_s": float(np.median(t))}
    return per, out


def _scores(ev: dict, hashes: list) -> pd.DataFrame:
    """Lần chấm của các lần chạy, theo thứ tự giờ: Hash, order, giờ, nguồn, tầm, π."""
    return pd.DataFrame([{"Hash": h, "order": i, "t": t, "source": src, "h": hh, "pi": pi}
                         for h in hashes for i, (t, src, pi, _, hh) in enumerate(ev[h])])


def _e11_any() -> dict:
    """Số E11 của cùng nhóm, luật any (để kiểm E13 dựng lại đúng chuỗi điểm)."""
    path = os.path.join(cfg.OFFLINE_RESULTS_DIR, "shortcut", "alarm_val.csv")
    if not os.path.exists(path):
        return {}
    a = pd.read_csv(path, dtype={"alpha_exact": str})                 # repr đủ chữ số, so khớp từng bit
    a = a[(a["fset"] == FSET) & (a["rule"] == "any") & (a["group"] == "tat_ca") & (a["time_model"] == X.TM)]
    return {} if a.empty else {"alpha_exact": a["alpha_exact"].iloc[0], "n_false_alarm": int(a["n_false_alarm"].iloc[0])}


def run() -> dict:
    t0 = time.time()
    base = data.aligned()
    split = splits.get_split(base)
    info = E._run_info(base, split)
    pcap_t = E._pcap_times(base, info, list(split["val"]))
    val, _, _, _ = S.fit_all(base, split, sb={}, sb_skip={})
    val = S._combine(val)
    val = val[val["fset"] == FSET]
    sched = E._schedules(info.to_dict("index"), val["Hash"].unique(), S.STARTS[FSET], X.TM, pcap_t)
    ev = E._events(val, sched, "pi_loo")
    label = info["MalwareFamily"].to_dict()
    series = {h: P.stat_series(e, "any") for h, e in ev.items()}
    ben = sorted(h for h in series if label[h] == BENIGN)
    mir = sorted(h for h in series if label[h] == MIRAI)
    stat = {h: (min((x[1] for x in series[h]), default=1.0), x2_stat([x[1] for x in series[h]])) for h in ben + mir}
    a_any = P.alpha_for_rate([stat[h][0] for h in ben])
    a_x2 = P.alpha_for_rate([stat[h][1] for h in ben])
    rate_any, rate_x2 = _rates(series, ben, mir, first_any, a_any), _rates(series, ben, mir, first_x2, a_x2)
    e11 = _e11_any()
    rate_any["matches_e11"] = bool(e11["alpha_exact"] == repr(a_any)
                                   and e11["n_false_alarm"] == rate_any["n_false_alarm"]) if e11 else None
    scores_b, scores_m = _scores(ev, ben), _scores(ev, mir)
    pd.concat([scores_b.assign(y=BENIGN), scores_m.assign(y=MIRAI)]).to_parquet(
        os.path.join(report.result_dir(EXP), "val_scores.parquet"), index=False)
    report.save_csv(pd.DataFrame([{"Hash": h, "y": label[h], "Arch": info.at[h, "Arch"], "n_scores": len(series[h]),
                                   "min_pi": stat[h][0], "x2_stat": stat[h][1],
                                   "t_any": first_any(series[h], a_any), "t_x2": first_x2(series[h], a_x2)}
                                  for h in ben + mir]), EXP, "val_runs")
    # đỉnh hay kéo dài: lành tính val, so với phân phối rỗng (xáo π trong từng tầm)
    levels = {"alpha_any": a_any, "loose": LOOSE}
    obs = {lv: neighbour_stat(scores_b, a) for lv, a in levels.items()}
    rng = np.random.default_rng(cfg.OFFLINE_SEED)
    null = []
    for i in range(N_PERM):
        shuffled = shuffle_slots(scores_b, rng)
        null += [{"perm": i, "level": lv, **neighbour_stat(shuffled, a)} for lv, a in levels.items()]
    null = pd.DataFrame(null)
    report.save_csv(null, EXP, "null")
    spike = {}
    for lv, a in levels.items():
        nl, o = null[null["level"] == lv], obs[lv]
        spike[lv] = {"alpha": a, "observed": o, "mirai_observed": neighbour_stat(scores_m, a),
                     "null_nb_log10_median": [float(nl["nb_log10_median"].quantile(q)) for q in (0.025, 0.5, 0.975)],
                     "null_share_x2": [float(nl["share_x2"].quantile(q)) for q in (0.025, 0.5, 0.975)],
                     # một phía: H2 dự đoán lần chấm bên cạnh đáng ngờ hơn (π nhỏ hơn) và nhiều 2 lần liền hơn
                     "p_nb_lower": float((1 + (nl["nb_log10_median"] <= o["nb_log10_median"]).sum()) / (1 + N_PERM)),
                     "p_x2_higher": float((1 + (nl["share_x2"] >= o["share_x2"]).sum()) / (1 + N_PERM))}
    per_sb, sb = _sandbox(a_any, a_x2)
    if per_sb is not None:
        report.save_csv(per_sb, EXP, "sandbox_runs")
    out = {"split_id": split["split_id"], "minutes": round((time.time() - t0) / 60, 1), "fset": FSET, "task": S.TASK,
           "model": f"{E.MODEL} {E.LGBM_KW}", "time_model": X.TM, "alpha_mode": "pooled", "target_fpr": cfg.TARGET_FPR,
           "test": "không mở", "n_perm": N_PERM, "val_any": rate_any, "val_x2": rate_x2, "spike_test": spike,
           "sandbox_1029": sb,
           "caveats": ["Giờ strace trên val là giả định U (như E9 / E11).",
                       "Đặc trưng cộng dồn: lần chấm liền nhau luôn liên quan một phần; bước 3 chỉ ủng hộ, không "
                       "phân định H1 / H2 (cần phần B: chạy lại trên sandbox).",
                       "Sandbox 29/10: 40 lành tính, 37 Mirai; 0/40 không có nghĩa là 0 %."]}
    report.save_json(out, EXP, "summary")
    return out

if __name__ == "__main__":
    argparse.ArgumentParser().parse_args()
    print(json.dumps(run(), ensure_ascii=False, indent=1))
