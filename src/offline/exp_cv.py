"""
E12 - Độ vững của số validation E11 (luật báo động mirai): CV 5 phần trên train + val.

Câu hỏi: số validation của E11 / D19 (VD bo100_nosar: báo nhầm 0,67 %, bắt Mirai <= 10 s 81,6 %) đến từ 1 lần chia
train / val. Đổi phần validation thì số dao động bao nhiêu?

Cách làm (KHÔNG mở tập test):
  - Chia train + val của tập chia chính thành N_FOLDS phần theo Hash, phân tầng theo họ (splits.kfold). Hash test giữ
    nguyên trong khoá 'test' của mỗi phần nên không bao giờ được tính bảng hay học.
  - Mỗi phần k: đúng cách làm của E11 (exp_shortcut.fit_all, mọi biến thể): lgbm cấu hình E9 học trên 4 phần còn lại, π
    bỏ-một-ra và α (pooled, 1 % lần chạy lành tính, giờ strace U) trên phần k (exp_shift.alarm_val). Không chấm sandbox.
  - Báo cáo theo (nhóm, luật): trung bình, độ lệch chuẩn, min, max qua các phần của tỉ lệ báo nhầm theo lần chạy và %
    Mirai bắt được <= 10 s (nhóm 'tat_ca'). α chọn và đo trên cùng phần k, như E9 / E11, nên mỗi phần là 1 lần lặp lại
    của đúng số E11 báo cáo.

Giới hạn: CV trong CIC không kiểm được lối tắt đợt thu (D5): mọi phần cùng đợt thu, nên mô hình dùng lối tắt vẫn tốt ở
mọi phần. Lối tắt chỉ đo được ngoài CIC (sandbox, E10 / E11). Chỉ 1 seed chia phần.

Chạy (từ src/):  python -m offline.exp_cv
Đầu ra outputs/results/offline/cv/: folds_alarm.csv (alarm_val của từng phần, cột fold), folds_auc.csv (AUC theo tầm
  của từng phần), summary.csv (trung bình / độ lệch theo nhóm, luật), summary.json
"""

import argparse
import json
import time

import pandas as pd

from offline import data, report, splits
from offline import exp_shift as X
from offline import exp_shortcut as S
from offline import exp_stream as E

EXP = "cv"
N_FOLDS = 5
FSETS = ("main", "bo100", "main_nosar", "bo100_nosar")      # nhóm báo cáo (học đủ biến thể như E11)
METRICS = ("fpr_run", "caught_by_10s")


def fold_splits(base: pd.DataFrame, split: dict, n_folds: int = N_FOLDS) -> list:
    """N phần: {train: các phần còn lại, val: phần k, test: test của tập chia (không dùng)}, theo Hash, phân tầng theo họ."""
    pool = base[base["Hash"].isin(set(split["train"]) | set(split["val"]))].drop_duplicates("Hash")
    hs = pool["Hash"].to_numpy()
    return [{"train": sorted(hs[a]), "val": sorted(hs[b]), "test": split["test"],
             "split_id": f"{split['split_id']}_cv{k}"}
            for k, (a, b) in enumerate(splits.kfold(pool["MalwareFamily"].to_numpy(), n_folds))]


def _summary_table(alarm: pd.DataFrame) -> pd.DataFrame:
    a = alarm[(alarm["group"] == "tat_ca") & (alarm["time_model"] == X.TM) & alarm["fset"].isin(FSETS)]
    a = a.assign(**{m: a[m].where(a["feasible"].astype(bool)) for m in METRICS})   # không khả thi: không tính (E10)
    g = a.groupby(["fset", "rule"], sort=False)
    out = g[list(METRICS)].agg(["mean", "std", "min", "max"])
    out.columns = [f"{m}_{s}" for m, s in out.columns]
    return out.assign(n_folds=g.size(), n_feasible=g["feasible"].apply(lambda x: int(x.astype(bool).sum()))).reset_index()


def run() -> dict:
    t0 = time.time()
    base = data.aligned()
    split = splits.get_split(base)
    alarms, quals = [], []
    for k, sp in enumerate(fold_splits(base, split)):
        info = E._run_info(base, sp)
        pcap_t = E._pcap_times(base, info, sp["val"])
        val, qual, _, _ = S.fit_all(base, sp, sb={}, sb_skip={})
        alarm, _ = X.alarm_val(S._combine(val), info, pcap_t, starts=S.STARTS,
                               skip_rules={f: ("sar", "2of3") for f in S.NOSAR})
        alarms.append(alarm.assign(fold=k))
        quals.append(qual.assign(fold=k))
        print(f"[cv] phần {k}: {len(sp['train'])} Hash học, {len(sp['val'])} Hash đo ({(time.time() - t0) / 60:.1f} phút)")
    alarm, qual = pd.concat(alarms, ignore_index=True), pd.concat(quals, ignore_index=True)
    report.save_csv(alarm, EXP, "folds_alarm")
    report.save_csv(qual, EXP, "folds_auc")
    tab = _summary_table(alarm)
    report.save_csv(tab, EXP, "summary")
    out = {"split_id": split["split_id"], "minutes": round((time.time() - t0) / 60, 1), "n_folds": N_FOLDS,
           "task": S.TASK, "model": f"{E.MODEL} {E.LGBM_KW}", "time_model": X.TM, "alpha_mode": "pooled",
           "test": "không mở", "stratify": "MalwareFamily",
           "by_fset_rule": {f"{r['fset']}|{r['rule']}": {c: (None if pd.isna(r[c]) else round(float(r[c]), 4))
                                                       for c in tab.columns if c not in ("fset", "rule")}
                            for _, r in tab.iterrows()},
           "caveats": ["α chọn và đo trên cùng phần (như E9 / E11).",
                       "CV trong CIC không kiểm được lối tắt đợt thu (D5).",
                       "1 seed chia phần; độ lệch qua 5 phần là ước lượng thô."]}
    report.save_json(out, EXP, "summary")
    return out


if __name__ == "__main__":
    argparse.ArgumentParser().parse_args()
    print(json.dumps(run(), ensure_ascii=False, indent=1))
