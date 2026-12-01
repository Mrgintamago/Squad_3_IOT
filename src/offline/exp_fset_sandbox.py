"""Chấm 2 bộ đặc trưng ứng viên của D22 (C, F) trên sandbox, so với mốc bo100_nosar (D19) - spec 002 (Quang).

Câu hỏi (README mục 8.1 của Thuyên): trên dữ liệu CIC không tách được C và F; trên sandbox bộ nào báo nhầm lành tính ít hơn
mà vẫn bắt được Mirai? Kết quả để nhóm chốt D23.

Bộ: F (276 cột strace dùng chung), F_bo100 (F, strace bỏ 100 syscall đầu = chấm từ dòng SKIP_ROWS 119), C (40 strace + 22
pcap), C_bo100, và mốc bo100_nosar (bundle có sẵn, không huấn luyện lại).

Cách làm (research.md của spec 002):
  --train   Mô hình theo tầm như exp_shortcut (LightGBM của E9, train CIC train, α trên CIC val ≤ 1 % lành tính, giờ
            strace U), cột = cột bảng tiền tố ∩ danh sách bộ; lưu bundle cùng dạng bo100_nosar vào
            outputs/models/fset_sandbox/<bộ>/. Phụ: 1 mô hình toàn bản ghi / bộ (C, F), chấm toàn bản ghi các lượt sandbox.
  --score   Chấm theo tầm qua ĐÚNG đường sống (live.py, file NDJSON): 20261103 phát lại luồng NDJSON thật đã lưu;
            20261102, 20261029 dựng NDJSON từ bảng pha 2 (exp_sandbox_live.run_events, như Tâm 4/11). Ghi theo lượt và
            bảng theo bộ × đợt × nửa × chip.
  --summary Luật chọn (spec FR-012) trên nửa "select" của đợt 20261102; 20261103 kiểm cùng / ngược chiều; 20261029 tham khảo.
Không mở test (D16: lượt có Hash test bị loại, chỉ đếm). Không gộp đợt (D7). Sandbox chỉ đánh giá, không huấn luyện trên nó.

Chạy (từ gốc repo): python src/offline/exp_fset_sandbox.py --train | --score | --summary | --all
Đầu ra: outputs/results/offline/fset_sandbox/ (contracts/results_schema.md của spec 002).
"""
import argparse
import glob
import gzip
import json
import os
import re
import shutil
import subprocess
import sys
import time

import numpy as np
import pandas as pd
from sklearn.metrics import roc_auc_score

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.dirname(HERE), os.path.join(os.path.dirname(HERE), "realtime")]
import config as cfg  # noqa: E402
from offline import data, fset_lists as FL, report, splits, zoo  # noqa: E402
from offline import exp_shift as X  # noqa: E402
from offline import exp_shortcut as S  # noqa: E402
from offline import exp_stream as E  # noqa: E402
import exp_sandbox_live as SL  # noqa: E402

P = E.P
EXP = "fset_sandbox"
TASK = "mirai"
OUT = os.path.join(cfg.OFFLINE_RESULTS_DIR, EXP)
MODEL_DIR = os.path.join(cfg.MODELS_DIR, EXP)
WORK = os.path.join(cfg.CACHE_DIR, EXP)                           # NDJSON dựng lại, JSONL của live.py (không lên git)
BASELINE = os.path.join(cfg.MODELS_DIR, "shortcut", "bo100_nosar")
FSETS = ("F", "F_bo100", "C", "C_bo100")
BATCHES = ("20261102", "20261103", "20261029")                     # 20261102 = đợt quyết định (spec, clarify 1/12)
DECIDE = "20261102"
SOURCE_COMMIT = "5efd737 (feature/analysis, gộp vào main 43bf95c)"
LIVE = os.path.join(os.path.dirname(HERE), "realtime", "live.py")


def _spec(fset: str) -> tuple:
    """(danh sách bộ, có bỏ 100 syscall đầu không)"""
    return FL.load(fset.split("_")[0]), fset.endswith("_bo100")


def _skip_rules(fset: str) -> tuple:
    lst, _ = _spec(fset)
    return ("sar", "2of3") + (() if "pcap" in lst["by_source"] else ("pcap",))


# ----------------------------------------------------------------------
# Huấn luyện (CIC)
# ----------------------------------------------------------------------
def _aligned(path: str) -> pd.DataFrame:
    """Bảng toàn bản ghi của 1 thư mục cùng bố cục dataset/ (đổi cfg tạm thời như exp_shift._load_root)."""
    old = cfg.DATASET_ROOT, cfg.ARCHITECTURES
    chips = [a for a in old[1] if os.path.isdir(os.path.join(path, a.lower()))]
    try:
        cfg.DATASET_ROOT, cfg.ARCHITECTURES = path, chips
        return data.aligned()
    finally:
        cfg.DATASET_ROOT, cfg.ARCHITECTURES = old


def _fit(X_, y, m, cols):
    model = zoo.build(E.MODEL, **E.LGBM_KW).fit(X_[m["train"]][cols], y[m["train"]])
    p_val, pred_val = E._scores(model, X_[m["val"]][cols], TASK)
    tail, in_tail = E._tail(TASK, p_val, pred_val, y[m["val"]])
    return model, p_val, pred_val, tail, in_tail


def train() -> dict:
    t0 = time.time()
    base = data.aligned()
    split = splits.get_split(base)
    info = E._run_info(base, split)
    pcap_t = E._pcap_times(base, info, list(split["val"]))
    for arch in cfg.ARCHITECTURES:                                 # spec() có lru_cache: đọc schema dataset gốc trước
        E.SF.spec("strace", arch)
    cic_skip = S._skip_frames(base, list(split["train"]) + list(split["val"]))   # không tính bảng cho Hash test
    val_rows, qual, models, meta = [], [], {}, {}
    for fset in FSETS:
        lst, bo = _spec(fset)
        meta[fset] = {"list_sha1": lst["list_sha1"], "strace_start": P.SKIP_ROWS if bo else 0,
                      "cols_by_source": {m: len(v) for m, v in lst["by_source"].items()}, "missing_cols": {}}
        for mod, keep in lst["by_source"].items():
            for h in P.GRIDS[mod]:
                df = cic_skip[h] if (bo and mod == "strace") else data.with_prefix(base, {mod: h})
                X_, y, mt = data.get_xy(df, TASK, mod)
                cols = [c for c in keep if c in X_.columns]
                miss = sorted(set(keep) - set(cols))
                if miss:
                    meta[fset]["missing_cols"][mod] = miss
                m = dict(zip(("train", "val", "test"), splits.masks(mt["Hash"], split)))
                model, p_val, pred_val, tail, in_tail = _fit(X_, y, m, cols)
                models[(fset, mod, h)] = {"model": model, "cols": cols, "tail": tail}
                key = {"fset": fset, "task": TASK, "source": mod, "h": h}
                auc = roc_auc_score(y[m["val"]] == data.MIRAI, p_val)
                qual.append({**key, "n_features": len(cols), "auc": auc})
                val_rows.append(pd.DataFrame({**key, "Hash": mt["Hash"][m["val"]].to_numpy(), "p": p_val,
                                              "pred": pred_val, "pi": tail.pi(p_val),
                                              "pi_loo": tail.pi_loo(p_val, in_tail)}))
                print(f"[{EXP}] {fset:8s} {mod:6s} tầm {h:5d}: AUC {auc:.4f} ({len(cols)} cột)", flush=True)
    val, qual = pd.concat(val_rows, ignore_index=True), pd.DataFrame(qual)
    report.save_csv(qual, EXP, "horizon_val")
    alarm, alphas = X.alarm_val(val, info, pcap_t, starts={f: P.SKIP_ROWS for f in FSETS if f.endswith("_bo100")},
                                skip_rules={f: _skip_rules(f) for f in FSETS})
    report.save_csv(alarm, EXP, "alarm_val")
    bundles = {f: {TASK: {(mod, h): v for (ff, mod, h), v in models.items() if ff == f}} for f in FSETS}
    X.save_bundles(bundles, alphas, alarm, model_dir=MODEL_DIR,
                   strace_start={f: meta[f]["strace_start"] for f in FSETS})
    for f in FSETS:
        a = alarm[(alarm["fset"] == f) & (alarm["group"] == "tat_ca") & (alarm["time_model"] == X.TM)]
        meta[f]["alpha"] = {r: alphas[(f, TASK, r, X.TM)] for r in a["rule"].unique() if (f, TASK, r, X.TM) in alphas}
        meta[f]["val"] = {r["rule"]: {"fpr_run": X._rate_or_none(r["fpr_run"], bool(r["feasible"])),
                                      "caught_by_10s": X._rate_or_none(r["caught_by_10s"], bool(r["feasible"]))}
                          for _, r in a.iterrows()}
        meta[f]["val_auc_mean"] = {s: float(g["auc"].mean()) for s, g in qual[qual["fset"] == f].groupby("source")}
    meta["_whole"] = train_whole(base, split)
    out = {"source_commit": SOURCE_COMMIT, "split_id": split["split_id"], "model": f"{E.MODEL} {E.LGBM_KW}",
           "time_model": X.TM, "target_fpr": cfg.TARGET_FPR, "minutes": round((time.time() - t0) / 60, 1),
           "fsets": meta}
    report.save_json(out, EXP, "fsets")
    return out


def train_whole(base, split) -> dict:
    """Phụ (spec FR-011): 1 mô hình toàn bản ghi / bộ, α trên val (≤ TARGET_FPR lành tính), chấm toàn bản ghi sandbox."""
    X_, y, mt = data.get_xy(base, TASK, "all")
    m = dict(zip(("train", "val", "test"), splits.masks(mt["Hash"], split)))
    part = {h: k for k in ("train", "val", "test") for h in split[k]}
    sb = _sandbox_whole(part)
    rows, out = [], {}
    for name in ("C", "F"):
        cols = [c for c in FL.load(name)["features"] if c in X_.columns]
        model, p_val, pred_val, tail, in_tail = _fit(X_, y, m, cols)
        neg = tail.pi_loo(p_val, in_tail)[np.asarray(y[m["val"]] == data.BENIGN)]
        a = P.alpha_for_rate(neg)
        out[name] = {"alpha": a, "n_cols": len(cols)}
        for (batch, run, chip), df in sb.items():
            if not len(df):
                continue
            p, _ = E._scores(model, X._x(df, cols), TASK)
            pi = tail.pi(p)
            rows.append(pd.DataFrame({"fset": name, "batch": batch, "run_dir": run, "chip": chip,
                                      "hash": df["Hash"].to_numpy(), "truth": df["MalwareFamily"].to_numpy(),
                                      "p_mirai": p, "pi": pi, "alarm": pi <= a}))
    w = pd.concat(rows, ignore_index=True)
    w["half"] = w["hash"].map(FL.half)
    report.save_csv(w, EXP, "scores_whole")
    report.save_csv(_table(w.assign(status="scored"), time_col=None), EXP, "table_whole")
    return out


def _sandbox_whole(part: dict) -> dict:
    out = {}
    for batch in BATCHES:
        for run_dir in sorted(glob.glob(os.path.join(cfg.SANDBOX_DIR, batch, "runs", "*"))):
            run = os.path.basename(run_dir)
            df = _aligned(run_dir)
            if cfg.sandbox_run_kind(run) == "malware":
                df = df[df["Hash"].map(part).isin(("train", "val"))]     # D16
            df = df[df["MalwareFamily"].isin([data.BENIGN, data.MIRAI])].reset_index(drop=True)
            out[(batch, run, df["Arch"].iloc[0] if len(df) else "")] = df
            print(f"[{EXP}] toàn bản ghi {batch}/{run}: {len(df)} lượt", flush=True)
    return out


# ----------------------------------------------------------------------
# Chấm theo tầm qua đường sống
# ----------------------------------------------------------------------
def _ndjson(batch: str, part: dict) -> str:
    """NDJSON của 1 đợt: 20261103 = luồng thật đã lưu; đợt khác = dựng từ bảng pha 2 (exp_sandbox_live.run_events)."""
    os.makedirs(WORK, exist_ok=True)
    path = os.path.join(WORK, f"{batch}.ndjson")
    if os.path.exists(path):
        return path
    live = sorted(glob.glob(os.path.join(cfg.SANDBOX_DIR, batch, "live", "*", "*.edge.ndjson.gz")))
    with open(path, "wb") as f:
        if live:
            for g in live:
                f.write(gzip.open(g, "rb").read())
        else:
            trval = {h for h, k in part.items() if k in ("train", "val")}
            mx = P.SKIP_ROWS + max(P.GRIDS["strace"])
            for run_dir in sorted(glob.glob(os.path.join(cfg.SANDBOX_DIR, batch, "runs", "*"))):
                run = os.path.basename(run_dir)
                kind = cfg.sandbox_run_kind(run)
                for chip_dir in sorted(glob.glob(os.path.join(run_dir, "*"))):
                    lines, _ = SL.run_events(run, chip_dir, kind, trval if kind == "malware" else None, mx)
                    f.write("".join(x + "\n" for x in lines).encode("utf-8"))
    return path


def _runs(ndjson: str, batch: str, part: dict) -> pd.DataFrame:
    """1 dòng / lượt trong NDJSON: chip, loại, Hash, gốc, nửa, đã loại (D16), số dòng strace / cửa sổ pcap."""
    import live as LV
    runs = {}
    with open(ndjson, encoding="utf-8") as f:
        for line in f:
            e = json.loads(line)
            rid, typ = e.get("run_id"), e.get("type")
            if typ == "run_start":
                sha, kind = e.get("sha256", ""), e.get("run_kind", "")
                runs[rid] = {"batch": batch, "run_id": rid, "chip": e.get("chip"), "kind": kind, "hash": sha,
                             "truth": LV.truth(sha, kind), "n_strace": 0, "n_pcap": 0}
            elif rid in runs and typ in ("strace", "pcap_window"):
                runs[rid]["n_strace" if typ == "strace" else "n_pcap"] += 1
    df = pd.DataFrame(runs.values())
    df["truth"] = np.where(df["kind"].str.contains("benign"), data.BENIGN, df["truth"])
    df["half"] = df["hash"].map(FL.half)
    df["excluded"] = np.where(df["hash"].map(part).eq("test"), "test_hash", "")
    return df


def _live_alarms(ndjson: str, model_dir: str, tag: str) -> pd.DataFrame:
    res = subprocess.run([sys.executable, "-X", "utf8", LIVE, "--task", TASK, "--model-dir", model_dir, ndjson],
                         check=True, capture_output=True, text=True, encoding="utf-8",
                         env=dict(os.environ, PYTHONIOENCODING="utf-8"))
    src = re.search(r"; ghi (\S+\.jsonl)", res.stdout).group(1)
    dst = os.path.join(WORK, f"{tag}.jsonl")
    shutil.move(src, dst)                                         # không để lẫn vào outputs/results/realtime/
    al = SL.first_alarms(dst)
    return al[al["rule"] == "any"].set_index("run_id")


def score() -> pd.DataFrame:
    base = data.aligned()
    split = splits.get_split(base)
    part = {h: k for k in ("train", "val", "test") for h in split[k]}
    dirs = {"bo100_nosar": BASELINE, **{f: os.path.join(MODEL_DIR, f) for f in FSETS}}
    rows = []
    for batch in BATCHES:
        nd = _ndjson(batch, part)
        runs = _runs(nd, batch, part)
        print(f"[{EXP}] {batch}: {len(runs)} lượt ({(runs['excluded'] != '').sum()} hash test, chỉ đếm)", flush=True)
        for fset, d in dirs.items():
            start = json.load(open(os.path.join(OUT, "fsets.json"), encoding="utf-8"))["fsets"].get(
                fset, {}).get("strace_start", P.SKIP_ROWS)
            al = _live_alarms(nd, d, f"{batch}_{fset}")
            r = runs.assign(fset=fset)
            r["alarm"] = r["run_id"].isin(al.index)
            for c in ("t_s", "source", "h"):
                r[{"t_s": "t_alarm_s", "h": "horizon"}.get(c, c)] = r["run_id"].map(al[c])
            short = r["n_strace"] < (start + min(P.GRIDS["strace"]))       # strace chưa tới tầm đầu (sau start)
            no_pcap = (r["n_pcap"] == 0) | (fset.startswith("F"))
            r["status"] = np.where(r["excluded"] != "", "excluded",
                                   np.where(short & no_pcap & ~r["alarm"], "not_scorable", "scored"))
            rows.append(r)
            print(f"[{EXP}]   {fset:12s} báo động {int(r['alarm'].sum())}/{len(r)}", flush=True)
    sc = pd.concat(rows, ignore_index=True)
    report.save_csv(sc.drop(columns=["kind"]), EXP, "scores_stream")
    report.save_csv(sc[sc["fset"] == sc["fset"].iloc[0]][["batch", "run_id", "chip", "kind", "hash", "truth", "half",
                                                          "excluded", "n_strace", "n_pcap"]], EXP, "runs")
    tab = _table(sc, time_col="t_alarm_s")
    report.save_csv(tab, EXP, "table_main")
    b = tab[(tab["fset"] == "bo100_nosar") & (tab["batch"] == "20261103") & (tab["half"] == "all") & (tab["chip"] == "all")]
    if len(b):
        r = b.iloc[0]
        print(f"[{EXP}] kiểm SC-001 bo100_nosar 3/11: lành tính {r.n_benign_alarm}/{r.n_benign}, "
              f"Mirai {r.n_mirai_alarm}/{r.n_mirai} (báo cáo: 10/40, 36/37)", flush=True)
    return tab


def _table(sc: pd.DataFrame, time_col) -> pd.DataFrame:
    rows = []
    s = sc[sc["status"] == "scored"]
    for (fset, batch), g0 in s.groupby(["fset", "batch"]):
        for half in ("all", "select", "holdout"):
            g1 = g0 if half == "all" else g0[g0["half"] == half]
            for chip in ["all"] + sorted(g1["chip"].dropna().unique()):
                g = g1 if chip == "all" else g1[g1["chip"] == chip]
                ben, mir = g[g["truth"] == data.BENIGN], g[g["truth"] == data.MIRAI]
                all_ = sc[(sc["fset"] == fset) & (sc["batch"] == batch)]
                if half != "all":
                    all_ = all_[all_["half"] == half]
                if chip != "all":
                    all_ = all_[all_["chip"] == chip]
                row = {"fset": fset, "batch": batch, "half": half, "chip": chip, "n_benign": len(ben),
                       "n_benign_alarm": int(ben["alarm"].sum()), "n_mirai": len(mir),
                       "n_mirai_alarm": int(mir["alarm"].sum()),
                       "n_not_scorable": int((all_["status"] == "not_scorable").sum()),
                       "n_excluded": int((all_["status"] == "excluded").sum())}
                if time_col:
                    t = mir.loc[mir["alarm"], time_col].dropna()
                    row["median_t_alarm_s"] = round(float(t.median()), 2) if len(t) else None
                rows.append(row)
    return pd.DataFrame(rows)


# ----------------------------------------------------------------------
# Tóm tắt + luật chọn (spec FR-012)
# ----------------------------------------------------------------------
def _counts(sc: pd.DataFrame, fset: str, batch: str, half: str) -> dict:
    """Lành tính: lượt chấm được có báo động / lượt chấm được. Mirai: báo động / MỌI lượt Mirai (trừ hash test): lượt
    không chấm được (strace quá ngắn, không có pcap bù) là bỏ lọt khi chạy thật."""
    g = sc[(sc["fset"] == fset) & (sc["batch"] == batch) & (sc["status"] != "excluded")]
    if half != "all":
        g = g[g["half"] == half]
    ben = g[(g["truth"] == data.BENIGN) & (g["status"] == "scored")]
    mir = g[g["truth"] == data.MIRAI]
    t = mir.loc[mir["alarm"], "t_alarm_s"].dropna()
    return {"benign_alarm": int(ben["alarm"].sum()), "n_benign": len(ben), "mirai_alarm": int(mir["alarm"].sum()),
            "n_mirai": len(mir), "mirai_not_scorable": int((mir["status"] == "not_scorable").sum()),
            "median_t_alarm_s": round(float(t.median()), 2) if len(t) else None}


def _pick(sc: pd.DataFrame, batch: str, half: str, a: str, b: str) -> dict:
    ca, cb = _counts(sc, a, batch, half), _counts(sc, b, batch, half)
    if not ca["n_benign"] or not cb["n_benign"]:
        return {"decision": "undecided", "why": "thiếu số"}
    fa, fb = ca["benign_alarm"], cb["benign_alarm"]
    da, db = ca["mirai_alarm"] / max(ca["n_mirai"], 1), cb["mirai_alarm"] / max(cb["n_mirai"], 1)
    base = {a: ca, b: cb}
    if abs(fa - fb) <= 2:
        return {**base, "decision": "undecided", "why": f"chênh báo nhầm {abs(fa - fb)} lượt ≤ 2"}
    win, lose, dw, dl = (a, b, da, db) if fa < fb else (b, a, db, da)
    if dl - dw > 0.05:
        return {**base, "decision": "undecided",
                "why": f"{win} báo nhầm ít hơn nhưng bắt Mirai thấp hơn {lose} {100 * (dl - dw):.1f} điểm % (> 5)"}
    return {**base, "decision": win, "why": f"báo nhầm ít hơn {abs(fa - fb)} lượt, phát hiện Mirai không kém quá 5 điểm %"}


def summary() -> dict:
    sc = pd.read_csv(os.path.join(OUT, "scores_stream.csv"), dtype={"batch": str, "hash": str})
    out = {"rule": "FR-012: báo nhầm lành tính thấp hơn, phát hiện Mirai (trên mọi lượt Mirai) không thấp hơn bộ kia quá "
                   "5 điểm %, chênh ≤ 2 lượt = chưa phân biệt", "decide_batch": DECIDE, "half": "select", "pairs": {},
           "by_fset": {}}
    for f in ("bo100_nosar",) + FSETS:
        out["by_fset"][f] = {b: {h: _counts(sc, f, b, h) for h in ("select", "holdout", "all")} for b in BATCHES}
    for a, b in (("C", "F"), ("C_bo100", "F_bo100"), ("F_bo100", "bo100_nosar"), ("C_bo100", "bo100_nosar"),
                 ("F", "bo100_nosar"), ("C", "bo100_nosar")):
        d = _pick(sc, DECIDE, "select", a, b)
        chk = _pick(sc, "20261103", "all", a, b)
        d["check_20261103"] = chk["decision"]
        d["same_direction_20261103"] = chk["decision"] == d["decision"] or "undecided" in (chk["decision"], d["decision"])
        out["pairs"][f"{a}_vs_{b}"] = d
    r = _counts(sc, "bo100_nosar", "20261103", "all")
    out["baseline_check"] = {**r, "expected": "10/40, 36/37",
                             "ok": (r["benign_alarm"], r["n_benign"], r["mirai_alarm"], r["n_mirai"]) == (10, 40, 36, 37)}
    report.save_json(out, EXP, "summary")
    print(json.dumps(out, ensure_ascii=False, indent=1))
    return out


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    for k in ("train", "score", "summary", "all"):
        ap.add_argument(f"--{k}", action="store_true")
    a = ap.parse_args()
    if a.train or a.all:
        train()
    if a.score or a.all:
        score()
    if a.summary or a.all:
        summary()
