"""
E11 - Lối tắt của mô hình mirai (Mirai / lành tính) và báo nhầm lành tính trên sandbox (T7, giả thuyết B1).

Câu hỏi: mô hình mirai của E9 báo động 90 % lần chạy lành tính sandbox. Có phải vì mô hình học dấu vết của đợt thu
thập / máy (lối tắt, D5) thay vì hành vi chương trình không?

Biến thể (mỗi biến thể chỉ đổi 1 nguồn; luật 'any' / '2of3' ghép nguồn đó với 2 nguồn còn lại của 'main', như E9):
  main      cấu hình E9 (đối chứng; số validation phải trùng E9)
  bo100     strace bỏ 100 syscall đầu (exp_stream._skip_table, chấm từ syscall SKIP_ROWS như E9): bỏ dấu vết khởi động
  activity  sar bỏ nhóm trạng thái máy (data.sar_activity_columns: memory, filesystems, kernel, hugepages, swap, power,
            serial): các nhóm này mô tả image / máy, mang được tháng thu thập (E0: sar_filesystems_0_Iused đứng đầu)
  activity_nodisk  như activity, bỏ thêm nhóm disk (data.SAR_BATCH_GROUPS): disk await / avgqu-sz của Benign CIC gấp ~5
            lần mã độc -> lối tắt đợt thu (điều tra dataset của Quang 29/10)
Nhóm luật không dùng sar (không học thêm mô hình; ghép từ các biến thể trên, chỉ có luật strace / pcap / any):
  main_nosar   strace + pcap của 'main'
  bo100_nosar  strace bo100 + pcap của 'main': bỏ cả 2 lối tắt đã biết (syscall khởi động, dấu vết đợt thu ở sar)
Sandbox: lành tính 25-26/10 + Mirai lần chạy chính (exp_shift, 20261027, khoá 'sb_*' của summary) và đợt lành tính +
mã độc cùng khung giờ 29/10 (SANDBOX_1029, D17, khoá 'sb1029_*'); 2 đợt khác điều kiện nên tách riêng (D7).
Cùng cách làm của E10 (exp_shift): lgbm cấu hình E9 học trên TRAIN, π / α trên VALIDATION (α pooled, giờ strace U), không
mở test, bỏ Hash test của sandbox; báo động sandbox chỉ tính lần chấm có thật lúc chạy sống.

Đọc kết quả:
  - Báo động lành tính sandbox giảm mạnh ở 1 biến thể mà validation CIC giữ được -> lối tắt ở nguồn đó gây báo nhầm (B1).
  - Không giảm -> không phải lối tắt này; còn B2 (loại chương trình) / B3 (môi trường), cần T6 (chạy lành tính CIC trong
    sandbox) để tách.
  - Tầm của báo động đầu tiên ở lành tính sandbox: luật sar báo ở 1–2 s thì chưa có hành vi chương trình để học.

Chạy (từ src/):  python -m offline.exp_shortcut
Đầu ra outputs/results/offline/shortcut/: horizon_val.csv (AUC theo tầm), alarm_val.csv, sandbox_alarm.csv,
  benign_first_alarm.csv (tầm báo động đầu tiên ở lành tính sandbox), benign_paired_network.csv (cùng chương trình
  lành tính ở mạng cô lập và INetSim: chỉ đổi mạng, B3), summary.json (2 file benign_* chỉ tính đợt 25-26/10)
Bundle (SAVE_FSETS): outputs/models/shortcut/<nhóm>/bundle_mirai.pkl, cùng dạng E9 (replay.Scorer), thêm trường
  strace_start: số dòng strace bỏ đầu trước khi tính đặc trưng (bo100); người đọc bundle phải bỏ đúng số dòng này.
"""

import argparse
import json
import os
import time

import numpy as np
import pandas as pd
from sklearn.metrics import roc_auc_score

import config as cfg
from offline import data, report, splits, zoo
from offline import exp_shift as X
from offline import exp_stream as E

P = E.P
EXP = "shortcut"
TASK = "mirai"
SOURCES = E.SOURCES
VARIANTS = {"main": None, "bo100": "strace", "activity": "sar", "activity_nodisk": "sar"}   # biến thể -> nguồn bị đổi
NOSAR = {"main_nosar": "main", "bo100_nosar": "bo100"}          # nhóm không sar -> biến thể lấy strace
STARTS = {"bo100": P.SKIP_ROWS, "bo100_nosar": P.SKIP_ROWS}      # strace bắt đầu chấm từ dòng này (như E9)
DROP_GROUPS = {"activity": data.SAR_STATE_GROUPS,                # biến thể sar -> nhóm cột sar bị bỏ
               "activity_nodisk": data.SAR_STATE_GROUPS + data.SAR_BATCH_GROUPS}
BENIGN, MIRAI = data.BENIGN, data.MIRAI
SANDBOX_1029 = cfg.SANDBOX_1029_RUNS_DIR
MODEL_DIR = os.path.join(cfg.MODELS_DIR, "shortcut")
SAVE_FSETS = ("bo100_nosar",)


# ----------------------------------------------------------------------
# Bảng đặc trưng
# ----------------------------------------------------------------------
def _skip_frames(base: pd.DataFrame, hashes: list) -> dict:
    """{tầm: bảng strace sau SKIP_ROWS dòng} (exp_stream._skip_table; Hash ngắn hơn không có dòng, như lúc chạy sống)."""
    cache = {}
    return {h: E._skip_table(base, hashes, h, cache) for h in P.GRIDS["strace"]}


def _skip_root(path: str, keep: set = None) -> tuple:
    """(base, bảng strace bo100 theo tầm) của 1 thư mục sandbox; keep: chỉ tính cho các Hash này (mã độc: train + val,
    không tính cho Hash test). Đổi cfg tạm thời rồi trả lại."""
    old = cfg.DATASET_ROOT, cfg.ARCHITECTURES
    chips = [a for a in old[1] if os.path.isdir(os.path.join(path, a.lower()))]
    try:
        cfg.DATASET_ROOT, cfg.ARCHITECTURES = path, chips
        base = data.aligned()
        if keep is not None:
            base = base[base["Hash"].isin(keep)].reset_index(drop=True)
        return base, _skip_frames(base, list(base["Hash"]))
    finally:
        cfg.DATASET_ROOT, cfg.ARCHITECTURES = old


def _cols(variant: str, df: pd.DataFrame, mod: str) -> list:
    cols = data.feature_columns(df.columns, mod)
    cols = [c for c in cols if c not in data.SHIFT_ENG_COLS]
    return data.sar_activity_columns(cols, DROP_GROUPS[variant]) if variant in DROP_GROUPS else cols


# ----------------------------------------------------------------------
# Huấn luyện + chấm
# ----------------------------------------------------------------------
def fit_all(base, split, sb, sb_skip):
    need = list(split["train"]) + list(split["val"])            # không bao giờ tính bảng cho Hash test
    cic_skip = _skip_frames(base, need)
    val_rows, qual, sb_rows, models = [], [], [], {}
    for variant, own in VARIANTS.items():
        for mod in SOURCES if own is None else [own]:
            for h in P.GRIDS[mod]:
                df = cic_skip[h] if variant == "bo100" else data.with_prefix(base, {mod: h})
                cols = _cols(variant, df, mod)
                X_, y, meta = data.get_xy(df, TASK, mod)
                X_ = X_[cols]
                m = dict(zip(("train", "val", "test"), splits.masks(meta["Hash"], split)))
                model = zoo.build(E.MODEL, **E.LGBM_KW).fit(X_[m["train"]], y[m["train"]])
                p_val, pred_val = E._scores(model, X_[m["val"]], TASK)
                tail, in_tail = E._tail(TASK, p_val, pred_val, y[m["val"]])
                models[(variant, mod, h)] = {"model": model, "cols": list(cols), "tail": tail}
                key = {"fset": variant, "task": TASK, "source": mod, "h": h}
                qual.append({**key, "n_features": len(cols), "n_train": int(m["train"].sum()),
                             "n_val": int(m["val"].sum()), "auc": roc_auc_score(y[m["val"]] == MIRAI, p_val)})
                val_rows.append(pd.DataFrame({**key, "Hash": meta["Hash"][m["val"]].to_numpy(), "p": p_val,
                                              "pred": pred_val, "pi": tail.pi(p_val),
                                              "pi_loo": tail.pi_loo(p_val, in_tail)}))
                for name, (kind, chip, pre, sched) in sb.items():
                    if variant == "bo100":
                        frame, sched = sb_skip[name][1][h], sb_skip[name][2]
                    else:
                        frame = pre[(mod, h)]
                    if kind == "malware":
                        frame = frame[frame["Hash"].isin(set(pre[(mod, P.GRIDS[mod][0])]["Hash"]))]  # Hash train + val
                    sub = frame[frame["MalwareFamily"].isin([BENIGN, MIRAI])].reset_index(drop=True)
                    if not len(sub):
                        continue
                    p, pred = E._scores(model, X._x(sub, cols), TASK)
                    sb_rows.append(pd.DataFrame({**key, "run": name, "kind": kind, "chip": chip,
                                                 "Hash": sub["Hash"].to_numpy(), "y": sub["MalwareFamily"].to_numpy(),
                                                 "pred": pred, "pi": tail.pi(p),
                                                 "scheduled": [(x, mod, h) in sched for x in sub["Hash"]]}))
                print(f"[shortcut] {variant:15s} {mod:6s} tầm {h:5d}: AUC {qual[-1]['auc']:.4f} ({len(cols)} cột)")
    sb_rows = pd.concat(sb_rows, ignore_index=True) if sb_rows else pd.DataFrame()   # sb rỗng: E12 chỉ chấm CIC
    return pd.concat(val_rows, ignore_index=True), pd.DataFrame(qual), sb_rows, models


def _parts(fset: str) -> list:
    """[(biến thể, nguồn)] ghép thành 1 nhóm: nguồn của biến thể + 2 nguồn còn lại của 'main' (như
    exp_stream._variant_scores); nhóm NOSAR bỏ nguồn sar. Dùng chung cho điểm (_combine) và bundle (_bundles)."""
    variant = NOSAR.get(fset, fset)
    own = VARIANTS[variant]
    parts = [(variant if src == own else "main", src) for src in SOURCES]
    return [(v, src) for v, src in parts if not (fset in NOSAR and src == "sar")]


def _combine(rows: pd.DataFrame) -> pd.DataFrame:
    out = [rows[(rows["fset"] == v) & (rows["source"] == src)].assign(fset=fset)
           for fset in list(VARIANTS) + list(NOSAR) for v, src in _parts(fset)]
    return pd.concat(out, ignore_index=True)


def _bundles(models: dict) -> dict:
    """{nhóm: {TASK: {(nguồn, tầm): mô hình}}} cho SAVE_FSETS (models: {(biến thể, nguồn, tầm): mô hình})."""
    out = {}
    for fset in SAVE_FSETS:
        parts = set(_parts(fset))
        out[fset] = {TASK: {(mod, h): m for (v, mod, h), m in models.items() if (v, mod) in parts}}
    return out


def first_alarm(sb_rows, alphas) -> pd.DataFrame:
    """Lành tính sandbox: tầm nhỏ nhất có π <= α của từng nguồn, theo lần chạy (run, Hash; cùng chương trình ở mạng cô
    lập và INetSim là 2 lần chạy), chỉ lần chấm có thật. Đơn vị tầm theo nguồn: strace = số dòng (bo100: tính từ dòng
    SKIP_ROWS; lần chạy <= SKIP_ROWS dòng không có lần chấm nên không vào mẫu số), sar = giây, pcap = cửa sổ 10 gói."""
    s = sb_rows[(sb_rows["kind"] == "benign") & sb_rows["scheduled"]]
    rows = []
    for (fset, src), g in s.groupby(["fset", "source"]):
        a = alphas[(fset, TASK, src, X.TM)]
        hit = g[g["pi"] <= a].groupby(["run", "Hash"])["h"].min()
        n = len(g[["run", "Hash"]].drop_duplicates())
        r = {"fset": fset, "source": src, "alpha": a, "n_runs": n, "n_alarm": int(len(hit))}
        for hh in P.GRIDS[src]:
            r[f"share_by_h{hh}"] = float((hit <= hh).sum() / n)
        rows.append(r)
    return pd.DataFrame(rows)


def paired_network(per_run) -> pd.DataFrame:
    """Cùng chương trình lành tính (cùng Hash) chạy ở mạng cô lập và INetSim (benign/<bộ> và <bộ>+inetsim): chỉ đổi
    mạng. Đếm cặp theo (báo động cô lập, báo động INetSim) cho từng luật -> tách tác động của môi trường mạng (B3)."""
    b = per_run[per_run["kind"] == "benign"].copy()
    b["net"] = np.where(b["run"].str.contains("+inetsim", regex=False), "inetsim", "co_lap")
    b["gen"] = b["run"].str.replace("+inetsim", "", regex=False)
    rows = []
    for fset, g in b.groupby("fset"):
        w = g.pivot_table(index=["gen", "Hash"], columns="net",
                          values=[f"alarm_{r}" for r in list(SOURCES) + ["any"]], aggfunc="first").dropna()
        for rule in list(SOURCES) + ["any"]:
            iso, ine = w[(f"alarm_{rule}", "co_lap")].astype(bool), w[(f"alarm_{rule}", "inetsim")].astype(bool)
            rows.append({"fset": fset, "rule": rule, "n_pairs": len(w), "alarm_co_lap": int(iso.sum()),
                         "alarm_inetsim": int(ine.sum()), "only_co_lap": int((iso & ~ine).sum()),
                         "only_inetsim": int((~iso & ine).sum()), "both": int((iso & ine).sum())})
    return pd.DataFrame(rows)


def _summary(qual, alarm, alarm_sb, first, runs_1029: set) -> dict:
    out = {}
    for variant in list(VARIANTS) + list(NOSAR):
        r = {}
        q = qual[qual["fset"] == variant]
        for src, g in q.groupby("source"):
            r[f"val_auc_{src}_mean"] = float(g["auc"].mean())
            r[f"val_auc_{src}_h{int(g['h'].min())}"] = float(g.loc[g["h"].idxmin(), "auc"])
        a = alarm[(alarm["fset"] == variant) & (alarm["task"] == TASK) & (alarm["group"] == "tat_ca")
                  & (alarm["time_model"] == X.TM)]
        ok = {row["rule"]: bool(row["feasible"]) for _, row in a.iterrows()}   # không khả thi: ghi None
        for _, row in a.iterrows():
            feasible = ok[row["rule"]]
            r[f"val_{row['rule']}_fpr_run"] = X._rate_or_none(row["fpr_run"], feasible)
            r[f"val_{row['rule']}_caught_10s"] = X._rate_or_none(row["caught_by_10s"], feasible)
            r[f"val_{row['rule']}_feasible"] = feasible
        s = alarm_sb[alarm_sb["fset"] == variant]
        rules = [x for x in list(SOURCES) + ["any"] if not (variant in NOSAR and x == "sar")]
        for key_prefix, is_1029 in (("sb", False), ("sb1029", True)):
            batch = s[s["run"].isin(runs_1029) == is_1029]
            for kind, lab in (("benign", BENIGN), ("malware", MIRAI)):
                k = batch[(batch["kind"] == kind) & (batch["y"] == lab)]
                if kind == "malware" and not is_1029:
                    k = k[k["run"].isin(X.MAIN_RUNS.values())]
                for rule in rules:
                    if len(k):
                        r[f"{key_prefix}_{kind}_{rule}_alarm"] = X._rate_or_none(
                            k[f"alarm_{rule}_sum"].sum() / k[f"alarm_{rule}_size"].sum(), ok[rule])
                r[f"{key_prefix}_{kind}_n_runs"] = int(k["alarm_any_size"].sum()) if len(k) else 0
        f = first[first["fset"] == variant].set_index("source")
        if "sar" in f.index:
            r["sb_benign_sar_alarm_by_2s"] = float(f.at["sar", "share_by_h2"])
        out[variant] = r
    return out


def run() -> dict:
    t0 = time.time()
    base = data.aligned()
    split = splits.get_split(base)
    part = {h: k for k in ("train", "val", "test") for h in split[k]}
    info = E._run_info(base, split)
    pcap_t = E._pcap_times(base, info, list(split["val"]))
    sb = {n: v for n, v in X._sandbox(part).items() if v[0] == "benign" or n in X.MAIN_RUNS.values()}
    for arch in cfg.ARCHITECTURES:            # stream_features.spec có lru_cache: đọc schema của dataset gốc trước
        E.SF.spec("strace", arch)
    paths = {name: cfg.sandbox_1027_dir(kind, name)
             for name, (kind, _, _, _) in sb.items()}
    runs_1029 = set(os.listdir(SANDBOX_1029))
    for name in sorted(runs_1029):                               # đợt 29/10: mã độc chỉ Hash train + val (D16)
        kind = "benign" if "_benign_" in name else "malware"     # tên thư mục <chip>_benign_* / <chip>_malware_*
        paths[name] = os.path.join(SANDBOX_1029, name)
        b, pre = X._load_root(paths[name])
        if kind == "malware":
            pre = X._keep_trainval(pre, part)
        sb[name] = (kind, b["Arch"].iloc[0], pre, X._scheduled(b))
    sb_skip = {}
    for name, (kind, _, pre, _) in sb.items():
        keep = set(pre[("sar", 1)]["Hash"]) if kind == "malware" else None
        b, frames = _skip_root(paths[name], keep)
        sb_skip[name] = (b, frames, X._scheduled(b, start_strace=P.SKIP_ROWS))
    val, qual, sb_rows, models = fit_all(base, split, sb, sb_skip)
    report.save_csv(qual, EXP, "horizon_val")
    val, sb_rows = _combine(val), _combine(sb_rows)
    alarm, alphas = X.alarm_val(val, info, pcap_t, starts=STARTS, skip_rules={f: ("sar", "2of3") for f in NOSAR})
    report.save_csv(alarm, EXP, "alarm_val")
    X.save_bundles(_bundles(models), alphas, alarm, model_dir=MODEL_DIR,
                   strace_start={f: STARTS.get(f, 0) for f in SAVE_FSETS})
    per_run, alarm_sb = X.sandbox_alarm(sb_rows, alphas)
    report.save_csv(alarm_sb, EXP, "sandbox_alarm")
    old = ~per_run["run"].isin(runs_1029)                        # 2 file benign_*: chỉ đợt 25-26/10 như trước
    paired = paired_network(per_run[old])
    report.save_csv(paired, EXP, "benign_paired_network")
    first = first_alarm(sb_rows[~sb_rows["run"].isin(runs_1029)], alphas)
    report.save_csv(first, EXP, "benign_first_alarm")
    out = {"split_id": split["split_id"], "minutes": round((time.time() - t0) / 60, 1), "task": TASK,
           "variants": VARIANTS, "nosar": NOSAR, "sandbox_1029": SANDBOX_1029,
           "model": f"{E.MODEL} {E.LGBM_KW}", "time_model": X.TM, "alpha_mode": "pooled",
           "test": "không mở", "sandbox": X.SANDBOX, "sar_state_groups": data.SAR_STATE_GROUPS,
           "sar_batch_groups": data.SAR_BATCH_GROUPS,
           "skip_rows": P.SKIP_ROWS, "by_variant": _summary(qual, alarm, alarm_sb, first, runs_1029)}
    report.save_json(out, EXP, "summary")
    return out


if __name__ == "__main__":
    argparse.ArgumentParser().parse_args()
    print(json.dumps(run(), ensure_ascii=False, indent=1))
