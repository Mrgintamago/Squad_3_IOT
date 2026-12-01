"""Luồng strace sống có cho đủ cột của bộ F (D22) không - spec 002, US2 (Quang).

So 3 thứ trên đợt chạy sống 20261103, theo chip:
  - tên syscall trong luồng NDJSON thật (đọc RAM), qua stream_features.parse_strace_line + bảng gộp tên ngữ nghĩa của chip;
  - tên syscall có trong bảng strace pha 2 (strace.log -> convert, bố cục dataset) của cùng lượt;
  - 92 lời gọi của F.
Rồi tính 276 cột F (mean / std / max trên cửa sổ 20 syscall, như dataset) từ 2 phía của cùng lượt và so độ lệch.

Chạy (từ gốc repo): python src/realtime/check_live_fcols.py
Đầu ra outputs/results/offline/fset_sandbox/: live_cols.csv, live_vs_phase2.csv, live_cols.json (kết luận theo chip).
"""
import glob
import gzip
import json
import os
import sys
from collections import defaultdict

import numpy as np
import pandas as pd

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.dirname(HERE)]
import stream_features as SF  # noqa: E402
from stream_features import cfg  # noqa: E402
from offline import fset_lists as FL  # noqa: E402

BATCH = os.path.join(cfg.SANDBOX_DIR, "20261103")
OUT = os.path.join(cfg.OFFLINE_RESULTS_DIR, "fset_sandbox")
ARCH = {a.lower(): a for a in cfg.ARCHITECTURES}


def _stats(mat: np.ndarray, sp) -> dict:
    """Vector strace_sem_<tên>_<mean|std|max> từ ma trận dòng theo tên ngữ nghĩa (như bảng toàn bản ghi)."""
    if not len(mat):
        return {}
    vals = np.concatenate([mat.mean(0), mat.std(0), mat.max(0)])
    names = [f"strace_sem_{n}_{s}" for s in SF.STATS for n in sp.names]
    return dict(zip(names, vals))


def live_runs() -> dict:
    """{(chip, sha): {'names': Counter-like set, 'feat': dict}} từ luồng NDJSON thật của đợt."""
    runs, win, names = {}, {}, defaultdict(set)
    rows = defaultdict(list)
    for g in sorted(glob.glob(os.path.join(BATCH, "live", "*", "*.edge.ndjson.gz"))):
        for line in gzip.open(g, "rt", encoding="utf-8"):
            e = json.loads(line)
            rid = e.get("run_id")
            if e.get("type") == "run_start":
                chip = ARCH[e["chip"].lower()]                    # luồng sống ghi chữ thường (arm), bảng: ARM
                runs[rid] = (chip, e.get("sha256", ""))
                win[rid] = SF.SyscallWindow(chip)
            elif e.get("type") == "strace" and rid in win:
                p = SF.parse_strace_line(e.get("line", ""))
                if p:
                    names[rid].add(p[1])
                    rows[rid].append(win[rid].push(p[1]))
    out = {}
    for rid, (chip, sha) in runs.items():
        sp = SF.spec("strace", chip)
        out[(chip, sha)] = {"names": names[rid], "feat": _stats(np.array(rows[rid]), sp),
                            "unknown": dict(win[rid].unknown)}
    return out


def phase2_runs() -> dict:
    out = {}
    for p in glob.glob(os.path.join(BATCH, "runs", "*", "*", "strace.parquet")):
        chip = ARCH[os.path.basename(os.path.dirname(p))]
        sp = SF.spec("strace", chip)
        tab = pd.read_parquet(p)
        for sha, g in tab.groupby("Hash", sort=False):
            raw = g[sp.raw_cols]
            used = {c[len(cfg.STRACE_CALL_PREFIX):] for c in sp.raw_cols if raw[c].to_numpy().any()}
            out[(chip, sha)] = {"names": used, "feat": _stats(sp.rows(g), sp)}
    return out


def main():
    F = FL.load("F")
    fsys, fcols = set(F["syscalls"]), F["features"]
    live, ph2 = live_runs(), phase2_runs()
    both = sorted(set(live) & set(ph2))
    rows, diff, verdict = [], [], {}
    for chip in sorted({c for c, _ in live}):
        sp = SF.spec("strace", chip)
        sem = lambda n: sp.names[sp.call_to_sem[n]] if sp.call_to_sem.get(n) is not None else None  # noqa: E731
        lk = [k for k in live if k[0] == chip]
        pk = [k for k in ph2 if k[0] == chip]
        n_live, n_ph2 = defaultdict(int), defaultdict(int)
        extra = defaultdict(int)
        for k in lk:
            for n in {sem(x) for x in live[k]["names"]}:
                if n:
                    n_live[n] += 1
            for x in live[k]["names"]:
                if sem(x) is None:
                    extra[x] += 1
        for k in pk:
            for n in {sem(x) for x in ph2[k]["names"]}:
                if n:
                    n_ph2[n] += 1
        for n in sorted(set(sp.names) | set(n_live) | set(n_ph2)):
            rows.append({"chip": chip, "syscall": n, "in_F": n in fsys, "in_live": n in n_live, "in_phase2": n in n_ph2,
                         "n_live_runs": n_live.get(n, 0), "n_phase2_runs": n_ph2.get(n, 0)})
        for x, c in sorted(extra.items()):
            rows.append({"chip": chip, "syscall": f"(không có cột) {x}", "in_F": False, "in_live": True, "in_phase2": False,
                         "n_live_runs": c, "n_phase2_runs": 0})
        f_live_cols = [c for c in fcols if c in set(SF.spec("strace", chip).out_names)]
        pairs = [k for k in both if k[0] == chip]
        for c in fcols:
            d = [abs(live[k]["feat"].get(c, 0.0) - ph2[k]["feat"].get(c, 0.0)) for k in pairs]
            diff.append({"chip": chip, "col": c, "mean_abs_diff": float(np.mean(d)) if d else None, "n_runs": len(d)})
        verdict[chip] = {"F_cols_produced_by_live_path": f"{len(f_live_cols)}/{len(fcols)}",
                         "F_syscalls_seen_live": len(fsys & set(n_live)), "F_syscalls_seen_phase2": len(fsys & set(n_ph2)),
                         "F_seen_phase2_not_live": sorted((fsys & set(n_ph2)) - set(n_live)),
                         "F_seen_live_not_phase2": sorted((fsys & set(n_live)) - set(n_ph2)),
                         "live_syscalls_without_column": sorted(extra), "runs_live": len(lk), "runs_phase2": len(pk),
                         "runs_paired": len(pairs)}
    os.makedirs(OUT, exist_ok=True)
    pd.DataFrame(rows).to_csv(os.path.join(OUT, "live_cols.csv"), index=False)
    dd = pd.DataFrame(diff)
    dd.to_csv(os.path.join(OUT, "live_vs_phase2.csv"), index=False, float_format="%.4f")
    with open(os.path.join(OUT, "live_cols.json"), "w", encoding="utf-8") as f:
        json.dump(verdict, f, ensure_ascii=False, indent=1)
    print(json.dumps(verdict, ensure_ascii=False, indent=1))
    print("10 cột F lệch nhất (luồng sống so với pha 2, trung bình |hiệu| trên các lượt ghép được):")
    print(dd.dropna().sort_values("mean_abs_diff", ascending=False).head(10).to_string(index=False))


if __name__ == "__main__":
    main()
