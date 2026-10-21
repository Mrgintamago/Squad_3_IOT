"""
E9 - Phát hiện trong lúc chạy (T7, thay đổi O1-O5 + C1-C3 của tài liệu kiến trúc thời gian thực):
mô hình theo tầm, lịch chấm như lúc chạy sống, ngưỡng theo cả lần chạy, hợp nhất muộn 3 nguồn, kiểm soát lối tắt.

Cách làm:
  - Mô hình theo tầm (O1): mỗi (bài toán, nguồn, tầm) 1 lgbm (cấu hình nhanh như E1) học trên tiền tố của TRAIN
    (features.load_prefix). Bài toán chính là malfam (chỉ mã độc, đoán họ: C1); mirai (Mirai/lành tính) báo cáo kèm
    kiểm soát lối tắt.
  - Lịch chấm và giờ (O2): realtime/stream_policy.schedule. sar dùng giờ thật; strace/pcap dùng giả định U (chia đều
    trên thời lượng sar của lần chạy), thêm F50 để xem độ nhạy. TTD báo cáo bằng giây, và bằng số dòng cho strace/pcap.
  - Điểm π hiệu chỉnh trên VALIDATION cho từng (nguồn, tầm), một α chung chọn trên validation để tỉ lệ lần chạy lành
    tính có báo động (mirai) / lần chạy có báo động đầu tiên sai họ (malfam) <= 1% (O3, ngưỡng theo cả lần chạy).
  - Luật: từng nguồn; 'any' (nguồn nào báo trước); '2of3' (2 nguồn cùng báo, chỉ mirai) (O5).
  - Kiểm soát lối tắt: C2 'bo100' = strace bỏ 100 syscall đầu (tính đặc trưng bằng realtime/stream_features, đồng hồ
    vẫn từ 0); C3 'probe' = mô hình chỉ thấy số dòng đã có, giờ chấm, kiến trúc. Nếu probe bắt nhanh như mô hình thật
    thì tốc độ đó không đến từ hành vi.
  - 'nonet' = sar bỏ cột mạng (sar_network_*) và ngắt (sar_interrupts_*): các cột forwarder làm lệch khi đo trong máy
    MIPS (tài liệu mục 7.2, 7.5). Cho biết mất bao nhiêu nếu phải bỏ chúng khi chạy sống.
  - TEST chỉ mở với --final, và chỉ 1 lần (ghi dấu outputs/results/offline/stream/test_opened.json TRƯỚC khi chấm test).

Chạy (từ src/):  python -m offline.exp_stream            # train + validation
                 python -m offline.exp_stream --final    # thêm test, 1 lần
Đầu ra outputs/results/offline/stream/:
  horizon_val.csv      chất lượng từng mô hình tầm trên validation (AUC / macro-F1 theo dòng, để kiểm tra)
  alpha.json           α đã chọn cho mỗi (bài toán, cách, luật, giả định giờ) + tỉ lệ đạt trên validation
  ttd_val.csv          tỉ lệ đã bắt theo giây, TTD trung vị/p90, bỏ lọt, báo động giả theo lần chạy, theo nhóm
                       (cả lần chạy, từng chip, từng họ, và ho_macro = trung bình đều các họ)
  per_run_val.parquet  kết quả từng lần chạy validation, đủ chữ số (để replay đối chiếu; CSV sẽ ~12 MB)
  ttd_test.csv, per_run_test.parquet   (chỉ khi --final)
Mô hình + hiệu chỉnh cho bộ phát lại: outputs/models/stream/bundle_<bài toán>.pkl (không đưa lên git).
"""

import argparse
import datetime as dt
import json
import os
import pickle
import sys
import time

import numpy as np
import pandas as pd
from sklearn.metrics import f1_score, roc_auc_score

import config as cfg
from offline import data, report, splits, zoo

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "realtime"))
import stream_features as SF  # noqa: E402
import stream_policy as P  # noqa: E402

EXP = "stream"
MODEL = "lgbm"
LGBM_KW = {"n_estimators": 150, "learning_rate": 0.2}   # như E1
TASKS = ("malfam", "mirai")
SOURCES = P.SOURCES
VARIANTS = ("main", "bo100", "nonet", "probe")
OWN_SOURCE = {"bo100": "strace", "nonet": "sar"}     # cách chỉ đổi 1 nguồn; nguồn khác lấy của main
NONET_DROP = ("sar_network_", "sar_interrupts_")
REPORT_T = [1, 2, 5, 10, 20, 30, 60, 120]
N_BOOT = 1000
BENIGN, MIRAI = data.BENIGN, data.MIRAI
MODEL_DIR = os.path.join(cfg.OUTPUT_DIR, "models", "stream")
MARK = os.path.join(cfg.OFFLINE_RESULTS_DIR, EXP, "test_opened.json")
ARCH_CODE = {a: i for i, a in enumerate(cfg.ARCHITECTURES)}


# ----------------------------------------------------------------------
# Bảng đặc trưng mỗi (cách, nguồn, tầm)
# ----------------------------------------------------------------------
def _run_info(base: pd.DataFrame) -> pd.DataFrame:
    """Hash, nhãn, kiến trúc, số dòng mỗi nguồn, thời lượng D (giây sar)."""
    t0, t1 = pd.to_datetime(base["sar_t0"]), pd.to_datetime(base["sar_t1"])
    info = base[["Hash", "Arch", "MalwareFamily"] + data.LENGTH_COLS].copy()
    info["D"] = ((t1 - t0).dt.total_seconds() + 1).round().astype(int)
    return info.set_index("Hash")


def _skip_table(base: pd.DataFrame, hashes: list, h: int, cache: dict) -> pd.DataFrame:
    """C2: đặc trưng strace của h dòng đầu SAU khi bỏ SKIP_ROWS dòng (tính bằng stream_features)."""
    if not cache:
        grid = P.GRIDS["strace"]
        per_n = {n: [] for n in grid}
        for arch, hs in base[base["Hash"].isin(set(hashes))].groupby("Arch")["Hash"]:
            sp = SF.spec("strace", arch)
            runs = SF.load_runs("strace", arch, list(hs), max_rows=max(grid), start_row=P.SKIP_ROWS)
            mats = {n: np.zeros((len(runs), len(sp.out_names)), np.float32) for n in grid}
            avail = {n: np.zeros(len(runs), int) for n in grid}
            for i, df in enumerate(runs.values()):
                st, X = SF.SourceState("strace", arch), sp.rows(df)
                for n in grid:
                    while st.n_rows < min(n, len(X)):
                        st.push(X[st.n_rows])
                    mats[n][i], avail[n][i] = st.vector(), st.n_rows
            for n in grid:
                per_n[n].append(pd.DataFrame(mats[n], columns=sp.out_names)
                                .assign(Hash=list(runs), n_avail_strace=avail[n]))
            print(f"[stream] bo100 strace {arch}: {len(runs)} Hash có > {P.SKIP_ROWS} dòng")
        for n in grid:
            cache[n] = pd.concat(per_n[n], ignore_index=True, sort=False).fillna(0.0)
    out = base[["Hash", "Arch", "MalwareFamily"] + data.LENGTH_COLS].merge(cache[h], on="Hash", how="inner")
    feat = [c for c in out.columns if c.startswith("strace_sem_")]
    out[feat] = out[feat].astype("float32")
    return out


def _probe_xy(df: pd.DataFrame, mod: str, h: int, info: pd.DataFrame, task: str):
    """C3: chỉ số dòng đã có, giờ chấm (giả định U), kiến trúc."""
    sub, y = data.task_frame(df, task)
    n_av = sub[f"n_avail_{mod}"].to_numpy(dtype=float)
    meta = info.loc[sub["Hash"]]
    n_len = meta[f"n_{mod}"].to_numpy(dtype=float) if mod != "sar" else meta["D"].to_numpy(dtype=float)
    D = meta["D"].to_numpy(dtype=float)
    if mod == "sar":
        t = np.minimum(h, D)
    else:
        t = np.where(n_len >= h, h / np.maximum(n_len, 1) * D, D)
    X = pd.DataFrame({"n_avail": n_av, "t_check": t,
                      **{f"arch_{a}": (sub["Arch"] == a).to_numpy(float) for a in cfg.ARCHITECTURES}})
    return X.astype("float32"), y, sub[["Hash", "Arch", "MalwareFamily"]].reset_index(drop=True)


def _frame(variant, base, mod, h, skip_cache, hashes):
    if variant == "bo100":
        return _skip_table(base, hashes, h, skip_cache)
    return data.with_prefix(base, {mod: h})


# ----------------------------------------------------------------------
# Huấn luyện + điểm π
# ----------------------------------------------------------------------
def _scores(model, X, task):
    if task == "mirai":
        p = model.proba(X, MIRAI)
        return p, np.where(p >= 0.5, MIRAI, BENIGN)
    pr = model.predict_proba(X)
    return pr.max(1), np.asarray(model.classes_, dtype=object)[pr.argmax(1)]


def _tail(task, p_val, pred_val, y_val):
    if task == "mirai":
        return P.Tail(p_val[y_val == BENIGN], (y_val == BENIGN).sum())
    return P.Tail(p_val[pred_val != y_val], len(y_val))


def fit_all(base, split, info, final: bool):
    """Mọi mô hình tầm. Trả về bảng điểm từng (cách, bài toán, nguồn, tầm, Hash) cho val (+ test nếu final),
    bảng chất lượng theo tầm, và bundle (mô hình + hiệu chỉnh) của cách 'main' cho bộ phát lại."""
    parts = ("val", "test") if final else ("val",)
    rows, qual, bundles = [], [], {t: {} for t in TASKS}
    skip_cache = {}
    need = split["train"] + split["val"] + (split["test"] if final else [])
    for variant in VARIANTS:
        for mod in SOURCES:
            if variant in OWN_SOURCE and mod != OWN_SOURCE[variant]:
                continue
            for h in P.GRIDS[mod]:
                df = _frame(variant, base, mod, h, skip_cache, need)
                for task in TASKS:
                    t0 = time.perf_counter()
                    if variant == "probe":
                        X, y, meta = _probe_xy(df, mod, h, info, task)
                    else:
                        X, y, meta = data.get_xy(df, task, mod)
                    if variant == "nonet":
                        X = X[[c for c in X.columns if not c.startswith(NONET_DROP)]]
                    m = dict(zip(("train", "val", "test"), splits.masks(meta["Hash"], split)))
                    model = zoo.build(MODEL, **LGBM_KW).fit(X[m["train"]], y[m["train"]])
                    p_val, pred_val = _scores(model, X[m["val"]], task)
                    tail = _tail(task, p_val, pred_val, y[m["val"]])
                    if task == "mirai":
                        q = roc_auc_score(y[m["val"]] == MIRAI, p_val)
                    else:
                        q = f1_score(y[m["val"]], pred_val, average="macro")
                    qual.append({"variant": variant, "task": task, "source": mod, "h": h,
                                 "n_train": int(m["train"].sum()), "n_val": int(m["val"].sum()),
                                 "metric": "auc" if task == "mirai" else "macro_f1", "val": q,
                                 "fit_s": time.perf_counter() - t0})
                    for part in parts:
                        if part == "val":
                            p, pred = p_val, pred_val
                        else:
                            p, pred = _scores(model, X[m["test"]], task)
                        rows.append(pd.DataFrame({"variant": variant, "task": task, "source": mod, "h": h,
                                                  "part": part, "Hash": meta["Hash"][m[part]].to_numpy(),
                                                  "p": p, "pred": pred, "pi": tail.pi(p)}))
                    if variant == "main":
                        bundles[task][(mod, h)] = {"model": model, "cols": list(X.columns), "tail": tail}
                print(f"[stream] {variant:5s} {mod:6s} tầm {h:5d}: " + " | ".join(
                    f"{r['task']} {r['metric']} {r['val']:.3f}" for r in qual[-len(TASKS):]))
    return pd.concat(rows, ignore_index=True), pd.DataFrame(qual), bundles


# ----------------------------------------------------------------------
# Lịch chấm -> chuỗi thống kê theo giờ -> báo động
# ----------------------------------------------------------------------
def _events(scores: pd.DataFrame, info: pd.DataFrame, variant: str, tm: str) -> dict:
    """{Hash: [(t, source, π, pred, h)] theo giờ} cho 1 cách và 1 giả định giờ."""
    look = dict(zip(zip(scores["source"], scores["h"], scores["Hash"]), zip(scores["pi"], scores["pred"])))
    present = [m for m in SOURCES if m in set(scores["source"])]
    out = {}
    for hh in scores["Hash"].unique():
        r = info.loc[hh]
        ev = []
        for mod in present:
            n = r["D"] if mod == "sar" else r[f"n_{mod}"]
            start = P.SKIP_ROWS if (variant == "bo100" and mod == "strace") else 0
            for h, t, _ in P.schedule(mod, int(n), float(r["D"]), tm, start):
                key = (mod, h, hh)
                if key in look:                        # bo100: Hash quá ngắn không có dòng sau khi bỏ
                    pi, pred = look[key]
                    ev.append((t, mod, float(pi), pred, h))
        ev.sort(key=lambda e: (e[0], SOURCES.index(e[1])))
        out[hh] = ev
    return out


def _rules(task, variant):
    rules = [OWN_SOURCE[variant], "any"] if variant in OWN_SOURCE else list(SOURCES) + ["any"]
    return rules + ["2of3"] if task == "mirai" else rules


def _variant_scores(scores, task, variant):
    """bo100/nonet: nguồn của cách đó + 2 nguồn còn lại như 'main' (để hợp nhất)."""
    s = scores[scores["task"] == task]
    if variant in OWN_SOURCE:
        own = OWN_SOURCE[variant]
        return pd.concat([s[s["variant"] == variant], s[(s["variant"] == "main") & (s["source"] != own)]])
    return s[s["variant"] == variant]


def _drops(series):
    """Các điểm min-chạy giảm ngặt của stat: (giá trị, họ đoán) - báo động đầu tiên với α chỉ có thể ở đây."""
    v, p, cur = [], [], np.inf
    for _, stat, pred, _, _ in series:
        if stat < cur:
            cur = stat
            v.append(stat)
            p.append(pred)
    return np.array(v), p


def _choose_alpha(task, series_val: dict, y_val: pd.Series) -> float:
    if task == "mirai":
        neg = [min((s[1] for s in series_val[h]), default=1.0) for h in y_val.index[y_val == BENIGN]]
        return P.alpha_for_rate(neg, cfg.TARGET_FPR)
    # malfam: α lớn nhất mà tỉ lệ lần chạy có báo động đầu tiên SAI họ <= mục tiêu
    cand = np.unique(np.concatenate([[s[1] for s in v] for v in series_val.values() if v] + [[0.0]]))
    wrong = np.zeros(len(cand))
    for hh, s in series_val.items():
        v, p = _drops(s)
        if not len(v):
            continue
        j = np.searchsorted(-v, -cand, side="left")    # lần đầu v_j <= α
        bad = np.array([pp != y_val[hh] for pp in p] + [False])
        wrong += bad[j]
    ok = wrong / len(series_val) <= cfg.TARGET_FPR
    return float(cand[ok].max())


def _per_run(series: dict, alpha: float, info: pd.DataFrame, task: str, variant: str) -> pd.DataFrame:
    rows = []
    for hh, s in series.items():
        t, pred, h, src = P.first_alarm(s, alpha)
        r = info.loc[hh]
        y = r["MalwareFamily"]
        if task == "mirai":
            outcome = "none" if not np.isfinite(t) else ("alarm" if y == MIRAI else "false_alarm")
        else:
            outcome = "none" if not np.isfinite(t) else ("correct" if pred == y else "wrong")
        n_at = None
        if h is not None and src in ("strace", "pcap"):
            start = P.SKIP_ROWS if (variant == "bo100" and src == "strace") else 0
            n_at = min(start + h, int(r[f"n_{src}"]))    # lần chấm lúc kết thúc: tầm kế tiếp > số dòng thật
        rows.append({"Hash": hh, "Arch": r["Arch"], "y": y, "t_alarm": t, "source_at_alarm": src,
                     "h_at_alarm": h, "n_at_alarm": n_at, "pred_at_alarm": pred, "outcome": outcome})
    return pd.DataFrame(rows)


def _q(x, q):
    return float(np.quantile(x, q, method="inverted_cdf")) if len(x) else np.nan


def _boot(t, fn, n=N_BOOT, seed=cfg.OFFLINE_SEED):
    """Khoảng tin cậy 95% bootstrap theo lần chạy; fn tính trên trục 1. inverted_cdf như _q: trung vị có thể là inf."""
    if len(t) == 0:
        return (np.nan, np.nan)
    idx = np.random.default_rng(seed).integers(0, len(t), size=(n, len(t)))
    lo, hi = np.percentile(fn(t[idx]), [2.5, 97.5], method="inverted_cdf")
    return float(lo), float(hi)


def _summ(pr: pd.DataFrame, task: str, rows: bool = False) -> dict:
    """rows: luật 1 nguồn strace/pcap, báo thêm TTD theo số dòng."""
    if task == "mirai":
        pos, neg = pr[pr["y"] == MIRAI], pr[pr["y"] == BENIGN]
        t = np.where(pos["outcome"] == "alarm", pos["t_alarm"], np.inf)
        out = {"n_pos": len(pos), "n_benign": len(neg),
               "fpr_run": float((neg["outcome"] == "false_alarm").mean()) if len(neg) else np.nan}
    else:
        pos = pr
        t = np.where(pos["outcome"] == "correct", pos["t_alarm"], np.inf)
        out = {"n_pos": len(pos), "wrong_first_alarm": float((pos["outcome"] == "wrong").mean())}
    out["no_alarm"] = float((pos["outcome"] == "none").mean()) if len(pos) else np.nan
    for T in REPORT_T:
        out[f"caught_by_{T}s"] = float((t <= T).mean()) if len(t) else np.nan
    out["caught_total"] = float(np.isfinite(t).mean()) if len(t) else np.nan
    out["median_ttd_s"], out["p90_ttd_s"] = _q(t, 0.5), _q(t, 0.9)
    med = lambda x: np.quantile(x, 0.5, axis=1, method="inverted_cdf")  # noqa: E731
    out["caught_by_10s_lo"], out["caught_by_10s_hi"] = _boot(t, lambda x: (x <= 10).mean(1))
    out["median_ttd_lo"], out["median_ttd_hi"] = _boot(t, med)
    if rows:
        # như giây: lần chạy bỏ lọt tính là inf, để trung vị không chỉ tính trên lần chạy đã bắt
        n_at = pd.to_numeric(pos["n_at_alarm"], errors="coerce").to_numpy(dtype=float)
        n_at = np.where(np.isfinite(t), n_at, np.inf)
        out["median_n_at_alarm"], out["p90_n_at_alarm"] = _q(n_at, 0.5), _q(n_at, 0.9)
        out["median_n_at_alarm_lo"], out["median_n_at_alarm_hi"] = _boot(n_at, med)
    return out


def _groups(pr: pd.DataFrame, task: str) -> dict:
    g = {"tat_ca": pr}
    for a in sorted(pr["Arch"].unique()):
        g[a] = pr[pr["Arch"] == a]
    if task == "malfam":
        for fam in sorted(pr["y"].unique()):
            g[f"ho_{fam}"] = pr[pr["y"] == fam]
    return g


def evaluate(scores, info, split, final):
    alphas, summ, per_run = [], {"val": [], "test": []}, {"val": [], "test": []}
    parts = ("val", "test") if final else ("val",)
    for task in TASKS:
        for variant in VARIANTS:
            sc = _variant_scores(scores, task, variant)
            for tm in P.TIME_MODELS:
                ev = {part: _events(sc[sc["part"] == part], info, variant, tm) for part in parts}
                for rule in _rules(task, variant):
                    if rule == "sar" and tm != "U":
                        continue                                   # sar có giờ thật, không phụ thuộc giả định
                    series = {part: {h: P.stat_series(e, rule) for h, e in ev[part].items()} for part in parts}
                    y_val = info.loc[list(series["val"]), "MalwareFamily"]
                    a = _choose_alpha(task, series["val"], y_val)
                    key = {"task": task, "variant": variant, "rule": rule, "time_model": tm}
                    for part in parts:
                        pr = _per_run(series[part], a, info, task, variant)
                        rows = rule in ("strace", "pcap")
                        if not rows:
                            pr["n_at_alarm"] = np.nan                  # số dòng chỉ có nghĩa với 1 nguồn
                        per_run[part].append(pr.assign(**key))
                        fam_rows = []
                        for gname, g in _groups(pr, task).items():
                            row = {**key, "group": gname, "alpha": a, **_summ(g, task, rows)}
                            summ[part].append(row)
                            if gname.startswith("ho_"):
                                fam_rows.append(row)
                            if gname == "tat_ca":
                                alphas.append({**key, "part": part, "alpha": a, **{
                                    k: row[k] for k in ("fpr_run", "wrong_first_alarm", "caught_by_10s",
                                                        "caught_total", "median_ttd_s") if k in row}})
                        if fam_rows:
                            # Mirai chiếm ~96% mẫu mã độc: trung bình đều các họ để họ hiếm không bị che
                            keys = [k for k in fam_rows[0] if k.startswith("caught_") and not k.endswith(("_lo", "_hi"))]
                            summ[part].append({**key, "group": "ho_macro", "alpha": a, "n_pos": len(pr), **{
                                k: float(np.mean([r[k] for r in fam_rows]))
                                for k in keys + ["no_alarm", "wrong_first_alarm"]}})
                        if part == "val":
                            r = alphas[-1]
                            print(f"[stream] {task:6s} {variant:5s} {rule:6s} {tm:3s} α={a:.4g}: "
                                  f"bắt ≤10s {r['caught_by_10s']:.3f}, tổng {r['caught_total']:.3f}, "
                                  f"TTD trung vị {r['median_ttd_s']:.1f}s, "
                                  + (f"FPR lần chạy {r['fpr_run']:.3f}" if task == "mirai" else
                                     f"báo sai họ {r['wrong_first_alarm']:.3f}"))
    return pd.DataFrame(alphas), summ, per_run


def save_bundles(bundles, alphas):
    """alpha_by_tm[giả định giờ][luật]. Luật 'sar' chỉ có ở U (sar có giờ thật): bộ phát lại lấy U rồi đè bằng tm."""
    os.makedirs(MODEL_DIR, exist_ok=True)
    a = alphas[(alphas["variant"] == "main") & (alphas["part"] == "val")]
    for task, b in bundles.items():
        at = a[a["task"] == task]
        obj = {"task": task, "grids": P.GRIDS, "models": b, "lgbm": LGBM_KW,
               "alpha_by_tm": {tm: {r["rule"]: r["alpha"] for _, r in at[at["time_model"] == tm].iterrows()}
                               for tm in P.TIME_MODELS}}
        with open(os.path.join(MODEL_DIR, f"bundle_{task}.pkl"), "wb") as f:
            pickle.dump(obj, f)


def _write_mark(obj):
    os.makedirs(os.path.dirname(MARK), exist_ok=True)
    with open(MARK, "w", encoding="utf-8") as f:
        json.dump(obj, f, ensure_ascii=False, indent=1, default=str)


def _open_test(force_reopen: bool) -> dict:
    """Ghi dấu TRƯỚC khi chấm test: nếu chạy hỏng giữa chừng thì vẫn biết test đã bị nhìn."""
    prev = None
    if os.path.exists(MARK):
        if not force_reopen:
            raise SystemExit(f"test đã mở 1 lần ({MARK}); theo đặc tả không mở lại")
        with open(MARK, encoding="utf-8") as f:
            prev = json.load(f)
    history = (prev.get("history", []) + [{k: v for k, v in prev.items() if k != "history"}]) if prev else []
    mark = {"status": "opening", "opened_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
            "force_reopen": prev is not None, "history": history}
    _write_mark(mark)
    return mark


def _save_full(df: pd.DataFrame, name: str):
    """Parquet thay vì report.save_csv: giữ đủ chữ số (bộ phát lại so giờ báo động với kết quả này) và nhỏ hơn ~25 lần."""
    df = df.astype({"pred_at_alarm": "string", "source_at_alarm": "string"})
    df.to_parquet(os.path.join(report.result_dir(EXP), f"{name}.parquet"), index=False)


def run(final: bool = False, force_reopen: bool = False) -> dict:
    mark = _open_test(force_reopen) if final else None
    t0 = time.time()
    base = data.aligned()
    split = splits.get_split(base)
    info = _run_info(base)
    scores, qual, bundles = fit_all(base, split, info, final)
    report.save_csv(qual, EXP, "horizon_val")
    alphas, summ, per_run = evaluate(scores, info, split, final)
    save_bundles(bundles, alphas)
    report.save_json(alphas.to_dict("records"), EXP, "alpha")
    for part in ("val", "test") if final else ("val",):
        report.save_csv(pd.DataFrame(summ[part]), EXP, f"ttd_{part}")
        _save_full(pd.concat(per_run[part], ignore_index=True), f"per_run_{part}")
    out = {"split_id": split["split_id"], "final": final, "minutes": round((time.time() - t0) / 60, 1),
           "model": f"{MODEL} {LGBM_KW}", "target_rate": cfg.TARGET_FPR}
    if final:
        _write_mark({**mark, "status": "done", "done_utc": dt.datetime.now(dt.timezone.utc).isoformat(), **out})
    report.save_json(out, EXP, "summary")
    return out


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--final", action="store_true", help="mở test (chỉ 1 lần)")
    ap.add_argument("--force-reopen", action="store_true", help="mở lại test (trái đặc tả, phải ghi rõ lý do)")
    a = ap.parse_args()
    print(json.dumps(run(a.final, a.force_reopen), ensure_ascii=False, indent=1))
