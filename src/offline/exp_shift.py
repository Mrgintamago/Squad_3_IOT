"""
E10 - Đặc trưng bền với lệch miền (dataset CIC -> sandbox của Quang, Phần I 27/10).

Câu hỏi: bỏ hoặc đổi nhóm đặc trưng nào thì mô hình theo tầm của E9 (học trên dataset CIC) đoán trên dữ liệu sandbox
giống như trên dataset, và mất bao nhiêu chất lượng trên validation CIC?

Cách làm:
  - Mỗi nhóm đặc trưng (data.SHIFT_FSETS + 'lowshift'), mỗi (bài toán, nguồn, tầm): 1 lgbm cấu hình E9, học trên TRAIN,
    điểm π hiệu chỉnh trên VALIDATION (π bỏ-một-ra để chọn α, như E9). Không mở test, không ghi bundle của E9.
  - Validation CIC: chất lượng theo tầm (macro-F1 malfam / AUC mirai) và luật báo động theo cả lần chạy (giả định giờ
    strace U, α pooled), bằng chính các hàm của exp_stream.
  - Sandbox (cfg.SANDBOX_1027_DIR, đặc trưng tính bằng cùng features.py, mỗi thư mục 1 cache riêng):
      Mọi số sandbox chỉ tính các lần chấm có thật lúc chạy sống (stream_policy.schedule), không tính tầm vượt độ dài.
      malfam: % cùng họ sandbox vs dataset (cùng Hash, nguồn, tầm) và % đúng họ trên sandbox; chỉ Hash train + val của
              tập chia (Hash test để làm tập test kín), tách Hash train (phía dataset là trong mẫu) và val.
      nhiễu chạy lại (T3): % cùng họ giữa các lần chạy y nguyên (arm_K3_*, mips_K2_*) - trần của độ khớp.
      mirai: % lần chạy lành tính sandbox (benign/, 25-26/10, cấu hình cũ) có báo động, và % lần chạy Mirai sandbox
             có báo động, với α chọn trên validation CIC của cùng nhóm đặc trưng.
  - 'engineered': 'robust' + 3 đặc trưng bất biến với tốc độ giả lập (data.add_shift_features): kB / gói gửi ra (sar),
    phần CPU chế độ hệ thống (sar), số syscall gửi ra mạng / cửa sổ (strace). Lý do: lượng gửi ra mỗi giây của cùng
    Hash ở sandbox thấp hơn dataset (MIPS ~14 so với ~22 gói/s), nên đặc trưng theo giây lệch; tỉ số thì không.
  - 'lowshift': bỏ đặc trưng lệch nhiều trên sandbox ARM + MIPS: KS(sandbox, dataset cùng Hash) > max(NOISE_X × nhiễu
    chạy lại, SHIFT_MIN). Chọn trên Hash train + val của ARM + MIPS; độ khớp của nhóm này chỉ đọc ở MIPSEL + x86 (chip
    không dùng để chọn). Ngưỡng đặt trước khi xem số.
  - Giới hạn: 10 Hash / chip, còn ~8 sau khi bỏ Hash test (31 Hash: 16 ARM + MIPS, 15 MIPSEL + x86; 23 thuộc train nên
    phía dataset là trong mẫu); đây là thử nghiệm sơ bộ, lặp lại trên bộ 300 hash. Dòng gộp 'tat_ca' của 'lowshift' có cả
    Hash dùng để chọn: đọc 'lowshift' ở dòng doc_MIPSEL_x86.

Chạy (từ src/):  python -m offline.exp_shift [--fsets main nonet ...]
Đầu ra outputs/results/offline/shift/:
  horizon_val.csv     chất lượng từng mô hình tầm trên validation CIC
  alarm_val.csv       luật báo động theo cả lần chạy trên validation CIC (tất cả nhóm, ho_macro, từng chip)
  sandbox_agree.csv   malfam: % cùng họ / % đúng họ trên sandbox, theo nhóm đặc trưng, nguồn, phần tập chia, chip,
                      nhóm họ (Mirai / họ khác: H4), tầm (H5)
  sandbox_rows.parquet, cic_rows.parquet   từng lần chấm sandbox / dataset (để kiểm lại)
  sandbox_noise.csv   malfam: % cùng họ giữa 2 lần chạy y nguyên
  sandbox_alarm.csv   mirai: % lần chạy sandbox có báo động, theo lần chạy và luật
  sandbox_agree_ci.csv  % cùng họ + khoảng tin cậy 95 % (lấy mẫu lại theo Hash) và hiệu so với 'main'
  lowshift_drop.csv   đặc trưng bị bỏ ở 'lowshift' (KS lệch, nhiễu)
  robust_features.json  danh sách cột của 'robust' và 'engineered' theo (nguồn, tầm) + tên gốc theo nguồn
  summary.json        bảng tóm tắt mỗi nhóm đặc trưng
Mô hình huấn luyện lại (nhóm SAVE_FSETS): outputs/models/shift/<nhóm>/bundle_<bài toán>.pkl, cùng dạng bundle của
E9 (α cho U và F50): realtime/replay.Scorer đọc được khi trỏ replay.MODEL_DIR vào thư mục đó.
"""

import argparse
import itertools
import json
import os
import pickle
import time

import numpy as np
import pandas as pd
from sklearn.metrics import f1_score, roc_auc_score

import config as cfg
from offline import data, metrics, report, splits, zoo
from offline import exp_stream as E

P = E.P                       # realtime/stream_policy (exp_stream đã thêm src/realtime vào sys.path)
EXP = "shift"
TASKS = E.TASKS
SOURCES = E.SOURCES
FSETS = data.SHIFT_FSETS + ("engineered", "lowshift")
SANDBOX = cfg.SANDBOX_1027_DIR
MAIN_RUNS = cfg.SANDBOX_MAIN_RUNS
REPEAT_RUNS = cfg.SANDBOX_REPEAT_RUNS
SELECT_CHIPS = ("ARM", "MIPS")         # chọn 'lowshift'; MIPSEL + x86 để đọc độ khớp
SHIFT_MIN, NOISE_X = 0.3, 2.0
TM = "U"
MODEL_DIR = os.path.join(cfg.OUTPUT_DIR, "models", "shift")
SAVE_FSETS = ("robust",)       # cột là tập con của đặc trưng sống (stream_features); 'engineered' thì không
N_BOOT = 2000
BENIGN, MIRAI = data.BENIGN, data.MIRAI


# ----------------------------------------------------------------------
# Dữ liệu sandbox
# ----------------------------------------------------------------------
def _load_root(path: str):
    """(base, {(nguồn, tầm): bảng tiền tố}) của 1 thư mục cùng bố cục dataset/. Đổi cfg tạm thời rồi trả lại."""
    old = cfg.DATASET_ROOT, cfg.ARCHITECTURES
    chips = [a for a in old[1] if os.path.isdir(os.path.join(path, a.lower()))]
    try:
        cfg.DATASET_ROOT, cfg.ARCHITECTURES = path, chips
        base = data.aligned()
        pre = {(m, h): data.add_shift_features(data.with_prefix(base, {m: h})) for m in SOURCES for h in P.GRIDS[m]}
    finally:
        cfg.DATASET_ROOT, cfg.ARCHITECTURES = old
    return base, pre


def _scheduled(base: pd.DataFrame, start_strace: int = 0) -> set:
    """{(Hash, nguồn, tầm)} được chấm như lúc chạy sống (stream_policy.schedule): các tầm trong độ dài bản ghi + 1 lần
    lúc kết thúc. Bảng tiền tố có dòng ở MỌI tầm (Hash ngắn lặp lại phần đã có), nên phải lọc trước khi đếm báo động.
    start_strace: strace bỏ start_strace dòng đầu (biến thể bo100 của E9 / E11)."""
    t0, t1 = pd.to_datetime(base["sar_t0"]), pd.to_datetime(base["sar_t1"])
    D = ((t1 - t0).dt.total_seconds() + 1).round()          # như exp_stream._run_info
    out = set()
    for hh, ns, npc, d in zip(base["Hash"], base["n_strace"], base["n_pcap"], D):
        for mod, n in (("strace", ns), ("pcap", npc), ("sar", d)):
            start = start_strace if mod == "strace" else 0
            out |= {(hh, mod, h) for h, _, _ in P.schedule(mod, int(n), float(d), start=start)}
    return out


def _keep_trainval(pre: dict, part: dict) -> dict:
    """Mã độc sandbox: chỉ giữ Hash train + val của tập chia (Hash test để làm tập test kín, D16)."""
    return {k: v[v["Hash"].map(part).isin(("train", "val"))].reset_index(drop=True) for k, v in pre.items()}


def _sandbox(part: dict) -> dict:
    """{tên lần chạy: (loại, chip, {(nguồn, tầm): bảng}, {(Hash, nguồn, tầm) được chấm})}. Mã độc: chỉ Hash train + val (Hash test để làm tập test kín).
    Lành tính tự build không thuộc tập chia nên giữ hết."""
    mal = sorted(set(MAIN_RUNS.values()) | {r for v in REPEAT_RUNS.values() for r in v})
    ben = sorted(os.listdir(cfg.sandbox_1027_dir("benign")))
    out = {}
    for kind, names in (("malware", mal), ("benign", ben)):
        for name in names:
            t = time.time()
            base, pre = _load_root(cfg.sandbox_1027_dir(kind, name))
            if kind == "malware":
                pre = _keep_trainval(pre, part)
            chip = base["Arch"].iloc[0] if base["Arch"].nunique() == 1 else "nhieu"
            out[name] = (kind, chip, pre, _scheduled(base))
            print(f"[shift] sandbox {name}: {base['Hash'].nunique()} Hash ({time.time() - t:.0f}s)")
    return out


def _x(df: pd.DataFrame, cols: list) -> pd.DataFrame:
    """Đưa bảng sandbox (1 chip) về đúng cột của mô hình. Như features.py: syscall không có cột = 0, sar/pcap = NaN."""
    X = df.reindex(columns=cols).astype("float32")
    st = [c for c in cols if c.startswith("strace_")]
    X[st] = X[st].fillna(0.0)
    return X


def _task_rows(df: pd.DataFrame, task: str, fams: list):
    """Như data.task_frame nhưng với danh sách họ của dataset (bảng sandbox quá nhỏ để tự đếm họ)."""
    fam = df["MalwareFamily"]
    keep = fam.isin([BENIGN, MIRAI]) if task == "mirai" else fam.isin(fams) & (fam != BENIGN)
    return df[keep].reset_index(drop=True)


# ----------------------------------------------------------------------
# 'lowshift': đặc trưng lệch ít so với nhiễu chạy lại
# ----------------------------------------------------------------------
def _only_scheduled(df: pd.DataFrame, mod: str, h: int, sched: set) -> pd.DataFrame:
    return df[[(x, mod, h) in sched for x in df["Hash"]]]


def _lowshift(cols: list, mod: str, h: int, cic: pd.DataFrame, sb: dict, cic_sched: set) -> tuple:
    """(cột giữ lại, bảng cột bị bỏ). cic = bảng tiền tố dataset của (mod, h). Chỉ so các lần chấm có thật lúc chạy
    sống ở cả 2 phía (bảng tiền tố lặp lại Hash ngắn ở tầm vượt độ dài)."""
    sel = pd.concat([_only_scheduled(sb[MAIN_RUNS[c]][2][(mod, h)], mod, h, sb[MAIN_RUNS[c]][3])
                     for c in SELECT_CHIPS], ignore_index=True)
    ref = _only_scheduled(cic[cic["Hash"].isin(set(sel["Hash"]))], mod, h, cic_sched)
    shift = metrics.ks_by_column(_x(sel, cols), _x(ref, cols), cols)
    noise = []
    for chip in SELECT_CHIPS:
        for r1, r2 in itertools.combinations(REPEAT_RUNS[chip], 2):
            a = _only_scheduled(sb[r1][2][(mod, h)], mod, h, sb[r1][3])
            b = _only_scheduled(sb[r2][2][(mod, h)], mod, h, sb[r2][3])
            both = set(a["Hash"]) & set(b["Hash"])
            noise.append(metrics.ks_by_column(_x(a[a["Hash"].isin(both)], cols), _x(b[b["Hash"].isin(both)], cols), cols))
    noise = pd.concat(noise, axis=1).mean(axis=1)
    bad = shift > np.maximum(NOISE_X * noise.fillna(0.0), SHIFT_MIN)
    dropped = pd.DataFrame({"source": mod, "h": h, "feature": cols, "ks_shift": shift.to_numpy(),
                            "ks_noise": noise.to_numpy(), "dropped": bad.to_numpy()})
    return [c for c in cols if not bad[c]], dropped[dropped["dropped"]]


# ----------------------------------------------------------------------
# Huấn luyện + chấm
# ----------------------------------------------------------------------
def fit_all(base, split, fsets, sb, cic_sched):
    fams = [f for f in data.frequent_families(base) if f != BENIGN]
    mal_hashes = {h for kind, _, pre, _ in sb.values() if kind == "malware"
                  for h in pre[(SOURCES[0], P.GRIDS[SOURCES[0]][0])]["Hash"]}
    val_rows, qual, sb_rows, cic_rows, drops = [], [], [], [], []
    bundles, feat = {f: {t: {} for t in TASKS} for f in SAVE_FSETS}, {}
    for mod in SOURCES:
        for h in P.GRIDS[mod]:
            df = data.add_shift_features(data.with_prefix(base, {mod: h}))
            eng_cols = data.feature_columns(df.columns, mod)
            all_cols = [c for c in eng_cols if c not in data.SHIFT_ENG_COLS]
            for fset in fsets:
                if fset == "engineered":
                    cols = data.shift_columns(eng_cols, "robust")
                elif fset == "lowshift":
                    cols, d = _lowshift(all_cols, mod, h, df, sb, cic_sched)
                    drops.append(d)
                else:
                    cols = data.shift_columns(all_cols, fset)
                feat.setdefault(fset, {}).setdefault(mod, {})[h] = list(cols)
                for task in TASKS:
                    t0 = time.perf_counter()
                    X, y, meta = data.get_xy(df, task, mod)
                    X = X[cols]
                    m = dict(zip(("train", "val", "test"), splits.masks(meta["Hash"], split)))
                    model = zoo.build(E.MODEL, **E.LGBM_KW).fit(X[m["train"]], y[m["train"]])
                    p_val, pred_val = E._scores(model, X[m["val"]], task)
                    tail, in_tail = E._tail(task, p_val, pred_val, y[m["val"]])
                    if task == "mirai":
                        q = roc_auc_score(y[m["val"]] == MIRAI, p_val)
                    else:
                        q = f1_score(y[m["val"]], pred_val, average="macro")
                    key = {"fset": fset, "task": task, "source": mod, "h": h}
                    if fset in SAVE_FSETS:
                        bundles[fset][task][(mod, h)] = {"model": model, "cols": list(cols), "tail": tail}
                    qual.append({**key, "n_features": len(cols), "n_train": int(m["train"].sum()),
                                 "n_val": int(m["val"].sum()), "metric": "auc" if task == "mirai" else "macro_f1",
                                 "val": q, "fit_s": time.perf_counter() - t0})
                    val_rows.append(pd.DataFrame({**key, "Hash": meta["Hash"][m["val"]].to_numpy(), "p": p_val,
                                                  "pred": pred_val, "pi": tail.pi(p_val),
                                                  "pi_loo": tail.pi_loo(p_val, in_tail)}))
                    for name, (kind, chip, pre, sched) in sb.items():
                        if task == "malfam" and kind != "malware":
                            continue
                        sub = _task_rows(pre[(mod, h)], task, fams)
                        if not len(sub):
                            continue
                        p, pred = E._scores(model, _x(sub, cols), task)
                        sb_rows.append(pd.DataFrame({**key, "run": name, "kind": kind, "chip": chip,
                                                     "Hash": sub["Hash"].to_numpy(), "y": sub["MalwareFamily"].to_numpy(),
                                                     "pred": pred, "pi": tail.pi(p),
                                                     "scheduled": [(x, mod, h) in sched for x in sub["Hash"]]}))
                    if task == "malfam":
                        # dataset: chỉ Hash train + val có ở sandbox (không chấm Hash test)
                        sel = (meta["Hash"].isin(mal_hashes) & (m["train"] | m["val"])).to_numpy()
                        if sel.any():
                            _, pred_c = E._scores(model, X[sel], task)
                            cic_rows.append(pd.DataFrame({**key, "Hash": meta["Hash"][sel].to_numpy(), "pred": pred_c}))
            print(f"[shift] {mod:6s} tầm {h:5d}: " + " | ".join(
                f"{r['fset']}/{r['task']} {r['val']:.3f}" for r in qual[-len(fsets) * len(TASKS):]))
    cat = lambda xs: pd.concat(xs, ignore_index=True) if xs else pd.DataFrame()  # noqa: E731
    return cat(val_rows), pd.DataFrame(qual), cat(sb_rows), cat(cic_rows), cat(drops), bundles, feat


# ----------------------------------------------------------------------
# Đánh giá
# ----------------------------------------------------------------------
def _rules(task):
    return list(SOURCES) + ["any"] + (["2of3"] if task == "mirai" else [])


def alarm_val(val, info, pcap_t, starts: dict = None, skip_rules: dict = None):
    """Luật báo động theo cả lần chạy trên validation CIC (π bỏ-một-ra, α pooled) - như E9, cho mọi giả định giờ của
    strace (luật 'sar', 'pcap' chỉ ở U vì có giờ riêng). Số báo cáo chính dùng TM. starts: {nhóm: số dòng strace bỏ
    đầu} cho biến thể bo100 (E11). skip_rules: {nhóm: luật không tính} (E11: nhóm không có nguồn sar)."""
    info_d = info.to_dict("index")
    y_d, arch_d = info["MalwareFamily"].to_dict(), info["Arch"].to_dict()
    starts, skip_rules = starts or {}, skip_rules or {}
    rows, alphas, sched = [], {}, {}
    for tm in P.TIME_MODELS:
        for (fset, task), s in val.groupby(["fset", "task"], sort=False):
            start = starts.get(fset, 0)
            if (start, tm) not in sched:
                sched[(start, tm)] = E._schedules(info_d, val["Hash"].unique(), start, tm, pcap_t)
            ev = E._events(s, sched[(start, tm)], "pi_loo")
            for rule in _rules(task):
                if (rule in P.OWN_CLOCK and tm != "U") or rule in skip_rules.get(fset, ()):
                    continue
                series = {hh: P.stat_series(e, rule) for hh, e in ev.items()}
                a = E._choose_alpha(task, series, y_d, arch_d, "pooled")
                alphas[(fset, task, rule, tm)] = a
                variant = "bo100" if start else "main"               # _per_run đếm syscall từ dòng start
                pr = E._per_run(series, a, info_d, task, variant)
                key = {"fset": fset, "task": task, "variant": variant, "rule": rule, "time_model": tm,
                       "alpha_mode": "pooled", "clock": E._clock(rule, tm)}
                rows += [{**r, "feasible": E._feasible(series, a)} for r in E._summ_rows(pr, task, rule, key, a)]
                print(f"[shift] {fset:10s} {task:6s} {rule:6s} {tm:3s} α={a:.4g}")
    return pd.DataFrame(rows), alphas


def sandbox_agree(sb_rows, cic_rows, part):
    """malfam trên lần chạy chính của từng chip: % cùng họ với dataset, % đúng họ (sandbox / dataset)."""
    s = sb_rows[(sb_rows["task"] == "malfam") & sb_rows["run"].isin(MAIN_RUNS.values()) & sb_rows["scheduled"]]
    keys = ["fset", "source", "h", "Hash"]
    mg = s.merge(cic_rows[keys + ["pred"]], on=keys, suffixes=("_sb", "_cic"))
    mg["part"] = mg["Hash"].map(part)
    mg["chips"] = np.where(mg["chip"].isin(SELECT_CHIPS), "chon_ARM_MIPS", "doc_MIPSEL_x86")
    mg["ho"] = np.where(mg["y"] == MIRAI, MIRAI, "ho_khac")
    mg["agree"] = mg["pred_sb"] == mg["pred_cic"]
    mg["correct_sb"] = mg["pred_sb"] == mg["y"]
    mg["correct_cic"] = mg["pred_cic"] == mg["y"]
    out = []
    for by in (["fset"], ["fset", "source"], ["fset", "part"], ["fset", "chips"], ["fset", "chips", "source"],
               ["fset", "ho"], ["fset", "ho", "source"], ["fset", "source", "h"]):
        g = mg.groupby(by).agg(n=("agree", "size"), n_hash=("Hash", "nunique"), agree=("agree", "mean"),
                               correct_sb=("correct_sb", "mean"), correct_cic=("correct_cic", "mean")).reset_index()
        out.append(g.assign(by="+".join(by)))
    return pd.concat(out, ignore_index=True), mg


def agree_ci(mg, n_boot=N_BOOT, seed=cfg.OFFLINE_SEED):
    """% cùng họ (tính theo lần chấm) + khoảng tin cậy 95 % lấy mẫu lại theo Hash (các lần chấm của 1 Hash không độc
    lập), và hiệu so với 'main' lấy mẫu ghép cặp (cùng Hash cho mọi nhóm). Theo chip chọn / chip đọc và tất cả."""
    rng = np.random.default_rng(seed)
    rows = []
    for chips, g in [("tat_ca", mg)] + list(mg.groupby("chips")):
        tab = g.groupby(["Hash", "fset"])["agree"].agg(["sum", "size"]).unstack("fset")
        hs = tab.index.to_numpy()
        idx = rng.integers(0, len(hs), size=(n_boot, len(hs)))
        k, n = tab["sum"].to_numpy(float), tab["size"].to_numpy(float)
        fsets = list(tab["sum"].columns)
        boot = k[idx].sum(1) / n[idx].sum(1)                     # n_boot × nhóm
        point = k.sum(0) / n.sum(0)
        j0 = fsets.index("main") if "main" in fsets else None
        for j, f in enumerate(fsets):
            r = {"chips": chips, "fset": f, "n_hash": len(hs), "n": int(n[:, j].sum()), "agree": point[j],
                 "lo": float(np.percentile(boot[:, j], 2.5)), "hi": float(np.percentile(boot[:, j], 97.5))}
            if j0 is not None:
                d = boot[:, j] - boot[:, j0]
                r.update({"diff_vs_main": point[j] - point[j0], "diff_lo": float(np.percentile(d, 2.5)),
                          "diff_hi": float(np.percentile(d, 97.5))})
            rows.append(r)
    return pd.DataFrame(rows)


def save_bundles(bundles, alphas, alarm, model_dir=MODEL_DIR, strace_start: dict = None):
    """Bundle cùng dạng E9 (replay.Scorer đọc được với mọi giả định giờ); α chọn trên validation. strace_start: {nhóm:
    số dòng strace bỏ đầu} (E11 bo100), ghi vào bundle cho người đọc bundle bỏ đúng số dòng."""
    for fset, by_task in bundles.items():
        d = os.path.join(model_dir, fset)
        os.makedirs(d, exist_ok=True)
        for task, models in by_task.items():
            at = alarm[(alarm["fset"] == fset) & (alarm["task"] == task) & (alarm["group"] == "tat_ca")]
            a_tm = {tm: {r: alphas[(fset, task, r, tm)] for r in _rules(task) if (fset, task, r, tm) in alphas}
                    for tm in P.TIME_MODELS}
            obj = {"task": task, "fset": fset, "grids": P.GRIDS, "models": models, "lgbm": E.LGBM_KW,
                   "calibration": "alpha_on_loo_val",
                   "alpha_by_tm": a_tm,
                   "infeasible": [(r["rule"], r["time_model"]) for _, r in at[~at["feasible"].astype(bool)].iterrows()],
                   **({"strace_start": strace_start[fset]} if strace_start and fset in strace_start else {})}
            with open(os.path.join(d, f"bundle_{task}.pkl"), "wb") as f:
                pickle.dump(obj, f)


def sandbox_noise(sb_rows):
    """malfam: % cùng họ giữa 2 lần chạy y nguyên (cùng Hash, nguồn, tầm)."""
    s = sb_rows[(sb_rows["task"] == "malfam") & sb_rows["scheduled"]]
    keys = ["fset", "source", "h", "Hash"]
    out = []
    for chip, runs in REPEAT_RUNS.items():
        for r1, r2 in itertools.combinations(runs, 2):
            a = s[s["run"] == r1][keys + ["pred"]]
            b = s[s["run"] == r2][keys + ["pred"]]
            res = metrics.agreement(a, b, keys, by=["fset", "source"])
            out.append(res.assign(chip=chip, pair=f"{r1}~{r2}"))
    return pd.concat(out, ignore_index=True)


def sandbox_alarm(sb_rows, alphas):
    """mirai: lần chạy có báo động khi min π của luật <= α (α chọn trên validation CIC cùng nhóm đặc trưng).
    Luật 1 nguồn và 'any' không phụ thuộc thứ tự lần chấm nên tính được không cần giờ; '2of3' bỏ qua."""
    s = sb_rows[(sb_rows["task"] == "mirai") & sb_rows["scheduled"]]
    rows = []
    for (fset, run, kind, hh, y), g in s.groupby(["fset", "run", "kind", "Hash", "y"], sort=False):
        r = {"fset": fset, "run": run, "kind": kind, "Hash": hh, "y": y}
        for rule in list(SOURCES) + ["any"]:
            gg = g if rule == "any" else g[g["source"] == rule]
            r[f"alarm_{rule}"] = bool(len(gg)) and float(gg["pi"].min()) <= alphas[(fset, "mirai", rule, TM)]
        rows.append(r)
    per = pd.DataFrame(rows)
    cols = [c for c in per.columns if c.startswith("alarm_")]
    agg = per.groupby(["fset", "kind", "run", "y"])[cols].agg(["sum", "size"])
    agg.columns = [f"{a}_{b}" for a, b in agg.columns]
    return per, agg.reset_index()


def _rate_or_none(x, feasible: bool):
    """Tỉ lệ của luật; None khi luật không có α khả thi (luật không bao giờ báo nên tỉ lệ 0 là giả)."""
    return float(x) if feasible else None


def _summary(qual, alarm, agree, noise, alarm_sb, fsets) -> dict:
    out = {}
    for fset in fsets:
        r = {}
        a = alarm[(alarm["fset"] == fset) & (alarm["rule"] == "any") & (alarm["time_model"] == TM)]
        mf = a[a["task"] == "malfam"].set_index("group")
        mi = a[a["task"] == "mirai"].set_index("group")
        # α không khả thi (exp_stream._feasible) = luật không bao giờ báo: tỉ lệ 0 là giả, ghi None
        ok = {}
        if len(mf):
            ok["malfam"] = r["val_malfam_any_feasible"] = bool(mf.at["tat_ca", "feasible"])
            r["val_malfam_any_caught_10s"] = _rate_or_none(mf.at["tat_ca", "caught_by_10s"], ok["malfam"])
            r["val_malfam_any_wrong_first"] = _rate_or_none(mf.at["tat_ca", "wrong_first_alarm"], ok["malfam"])
            r["val_malfam_any_ho_macro_10s"] = _rate_or_none(mf.at["ho_macro", "caught_by_10s"], ok["malfam"])
        if len(mi):
            ok["mirai"] = r["val_mirai_any_feasible"] = bool(mi.at["tat_ca", "feasible"])
            r["val_mirai_any_fpr_run"] = _rate_or_none(mi.at["tat_ca", "fpr_run"], ok["mirai"])
            r["val_mirai_any_caught_10s"] = _rate_or_none(mi.at["tat_ca", "caught_by_10s"], ok["mirai"])
        q = qual[qual["fset"] == fset]
        r["val_malfam_macro_f1_mean_horizons"] = float(q[q["task"] == "malfam"]["val"].mean())
        r["n_features_mean"] = float(q["n_features"].mean())
        g = agree[(agree["fset"] == fset) & (agree["by"] == "fset+chips")].set_index("chips")
        for chips in g.index:
            r[f"sb_agree_{chips}"] = float(g.at[chips, "agree"])
            r[f"sb_correct_{chips}"] = float(g.at[chips, "correct_sb"])
            r[f"sb_n_{chips}"] = int(g.at[chips, "n"])
        nz = noise[noise["fset"] == fset]
        if len(nz):
            r["sb_noise_agree"] = float(nz["n_agree"].sum() / nz["n"].sum())
        s = alarm_sb[alarm_sb["fset"] == fset]
        for kind, lab in (("benign", BENIGN), ("malware", MIRAI)):
            k = s[(s["kind"] == kind) & (s["y"] == lab)]
            if kind == "malware":
                k = k[k["run"].isin(MAIN_RUNS.values())]           # mỗi Hash 1 lần (bỏ lần chạy lặp lại)
            if len(k):
                r[f"sb_{kind}_alarm_any"] = _rate_or_none(k["alarm_any_sum"].sum() / k["alarm_any_size"].sum(),
                                                          ok["mirai"])   # sandbox_alarm dùng α của mirai
                r[f"sb_{kind}_n_runs"] = int(k["alarm_any_size"].sum())
        out[fset] = r
    return out


def run(fsets=FSETS) -> dict:
    t0 = time.time()
    base = data.aligned()
    split = splits.get_split(base)
    part = {h: k for k in ("train", "val", "test") for h in split[k]}
    info = E._run_info(base, split)
    pcap_t = E._pcap_times(base, info, list(split["val"]))
    sb = _sandbox(part)
    cic_sched = _scheduled(base[base["Hash"].isin({h for _, _, p, _ in sb.values() for h in p[("sar", 1)]["Hash"]})])
    val, qual, sb_rows, cic_rows, drops, bundles, feat = fit_all(base, split, list(fsets), sb, cic_sched)
    for name, d in (("sandbox_rows", sb_rows), ("cic_rows", cic_rows)):
        d.astype({"pred": "string"}).to_parquet(os.path.join(report.result_dir(EXP), f"{name}.parquet"), index=False)
    report.save_csv(qual, EXP, "horizon_val")
    alarm, alphas = alarm_val(val, info, pcap_t)
    report.save_csv(alarm, EXP, "alarm_val")
    save_bundles({f: b for f, b in bundles.items() if f in fsets}, alphas, alarm)
    agree, mg = sandbox_agree(sb_rows, cic_rows, part)
    report.save_csv(agree, EXP, "sandbox_agree")
    report.save_csv(agree_ci(mg), EXP, "sandbox_agree_ci")
    keep = {f: v for f, v in feat.items() if f in ("robust", "engineered")}
    report.save_json({f: {"by_source_h": {m: {str(h): c for h, c in hs.items()} for m, hs in v.items()},
                          "base_names": {m: sorted({data._base_name(c) for hs in v[m].values() for c in hs})
                                         for m in v},
                          "n_columns": {m: {str(h): len(c) for h, c in hs.items()} for m, hs in v.items()}}
                      for f, v in keep.items()}, EXP, "robust_features")
    noise = sandbox_noise(sb_rows)
    report.save_csv(noise, EXP, "sandbox_noise")
    per_run, alarm_sb = sandbox_alarm(sb_rows, alphas)
    report.save_csv(alarm_sb, EXP, "sandbox_alarm")
    if len(drops):
        report.save_csv(drops, EXP, "lowshift_drop")
    out = {"split_id": split["split_id"], "minutes": round((time.time() - t0) / 60, 1), "fsets": list(fsets),
           "model": f"{E.MODEL} {E.LGBM_KW}", "time_model": TM, "alpha_mode": "pooled", "test": "không mở",
           "sandbox": SANDBOX, "main_runs": MAIN_RUNS, "repeat_runs": REPEAT_RUNS,
           "lowshift": {"select_chips": SELECT_CHIPS, "shift_min": SHIFT_MIN, "noise_x": NOISE_X},
           "by_fset": _summary(qual, alarm, agree, noise, alarm_sb, fsets)}
    report.save_json(out, EXP, "summary")
    return out


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--fsets", nargs="+", choices=FSETS, default=list(FSETS))
    a = ap.parse_args()
    print(json.dumps(run(a.fsets), ensure_ascii=False, indent=1))
