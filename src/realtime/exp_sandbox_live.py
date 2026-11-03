"""Phát lại 1 đợt sandbox qua đúng đường sống (live.py) với giờ đã ghi của sandbox: thời gian phát hiện theo giờ thật.

Câu hỏi: luật báo động (mặc định bundle E11 bo100_nosar, D19) chạy sống trên sandbox thì báo bao nhiêu lần chạy, và
báo sau bao nhiêu giây kể từ lúc chạy mẫu? Số "bắt <= 10 s" của validation CIC dùng giờ strace giả định (U) và đồng hồ
pcap của dataset; sandbox có giờ thật (features/*_time.parquet của Quang, `strace -tt`).

Cách làm:
  - Mỗi lần chạy của đợt (mặc định cfg.SANDBOX_1029_RUNS_DIR): dựng lại luồng NDJSON v1 như emu/sandbox/cli/
    edge_ndjson.py: run_start, dòng strace (suy ngược tên syscall từ cửa sổ 20; syscall không có cột -> tên giữ chỗ,
    vẫn chiếm 1 chỗ trong cửa sổ như convert), bản ghi sar, cửa sổ pcap, run_end; t_host = mốc 0 + giờ đã ghi.
  - Giờ đã ghi: strace / sar = giây từ syscall đầu theo đồng hồ máy IoT (QEMU không KVM trôi -3...+14 s / lượt, xem
    edge_ndjson.py); pcap = giây từ lúc gửi lệnh chạy mẫu, đồng hồ Ubuntu. Sự kiện xếp theo giờ, như lúc tới tay.
  - Chạy live.py (file) với --model-dir, đọc live_<giờ>.jsonl: báo động đầu tiên của từng luật trong từng lần chạy.
  - Đối chiếu: tỉ lệ lần chạy có báo động phải trùng E11 (shortcut/summary.json, khoá sb1029_*) vì cùng mô hình, α,
    lịch; chỉ so trên lần chạy đủ 3 nguồn (E11 qua data.aligned bỏ lần chạy thiếu nguồn, đường sống thì vẫn chấm).
  - Mã độc: chỉ Hash train + val của tập chia (D16). Không mở test. Kiểu lần chạy: benign, malware (Mirai, như bài mirai
    của E11) và malware_other (mã độc họ khác: mô hình không học họ này, báo riêng).

Chạy (từ gốc repo):  python src/realtime/exp_sandbox_live.py [--batch DIR] [--model-dir DIR]
Đầu ra outputs/results/realtime/: sandbox_live_<đợt>_runs.csv (1 dòng / lần chạy: báo động, giờ, nguồn, tầm),
  sandbox_live_<đợt>.json (tóm tắt + đối chiếu E11). NDJSON dựng lại ở outputs/cache/sandbox_live/ (không lên git).
"""
import argparse
import glob
import json
import os
import re
import subprocess
import sys

import numpy as np
import pandas as pd

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import replay as R  # noqa: E402
import stream_features as SF  # noqa: E402
import stream_policy as P  # noqa: E402
from stream_features import cfg  # noqa: E402
from offline import data, splits  # noqa: E402

OUT = os.path.join(cfg.RESULTS_DIR, "realtime")
NDJSON_DIR = os.path.join(cfg.CACHE_DIR, "sandbox_live")
MODEL_DIR = os.path.join(cfg.MODELS_DIR, "shortcut", "bo100_nosar")   # bundle E11 (D19)
T0 = 1_000_000.0                 # mốc 0 giả của t_host (chỉ hiệu t_host - mốc 0 có nghĩa)
UNKNOWN = "khong_co_cot"         # tên giữ chỗ cho syscall không có cột trong dataset của chip


def _ffill(t: np.ndarray) -> np.ndarray:
    return pd.Series(t, dtype=float).ffill().fillna(0.0).to_numpy()


def _row(cols, x) -> dict:
    return {c: (None if not np.isfinite(v) else float(v)) for c, v in zip(cols, x)}


def run_events(run: str, chip_dir: str, kind: str, keep: set, max_strace: int) -> tuple:
    """(các dòng NDJSON đã xếp theo t_host, [thông tin từng lần chạy]) của mọi Hash trong 1 thư mục chip của 1 lượt."""
    arch = next(a for a in cfg.ARCHITECTURES if a.lower() == os.path.basename(chip_dir))
    tab = {m: pd.read_parquet(os.path.join(chip_dir, f"{m}.parquet")) for m in P.SOURCES}
    tim = {m: pd.read_parquet(os.path.join(chip_dir, f"{m}_time.parquet")) for m in P.SOURCES}
    out, meta = [], []
    fam = tab["strace"].drop_duplicates("Hash").set_index("Hash")["MalwareFamily"]
    for sha in fam.index:
        if keep is not None and sha not in keep:
            continue
        # bài mirai (E11): Mirai / lành tính; mã độc họ khác báo riêng
        k = kind if kind == "benign" or fam[sha] == data.MIRAI else "malware_other"
        rid = f"{run}/{sha[:12]}"
        ev = []
        for m in P.SOURCES:
            sp = SF.spec(m, arch)
            rows, t = tab[m][tab[m]["Hash"] == sha], tim[m][tim[m]["Hash"] == sha]["t"].to_numpy(dtype=float)
            if m == "strace":
                rows, t = rows.iloc[:max_strace], t[:max_strace]
                names = SF.syscalls_from_rows(rows[sp.raw_cols].to_numpy(dtype=np.float64), sp.raw_cols,
                                              unknown=UNKNOWN)
                ev += [(tt, {"type": "strace", "seq": i + 1, "line": f"1000 12:00:00.{i % 1000000:06d} {n}(0x1) = 0"})
                       for i, (tt, n) in enumerate(zip(_ffill(t), names))]
            else:
                x = rows[sp.in_cols].to_numpy(dtype=np.float64)
                typ = "sar" if m == "sar" else "pcap_window"
                ev += [(tt, {"type": typ, "seq": i + 1, "row": _row(sp.in_cols, x[i])}) for i, tt in enumerate(_ffill(t))]
        ev.sort(key=lambda e: e[0])
        t_end = ev[-1][0] if ev else 0.0
        head = {"v": 1, "chip": arch, "run_id": rid}
        full = all((tab[m]["Hash"] == sha).any() for m in P.SOURCES)    # đủ 3 nguồn = có trong E11 (data.aligned)
        out.append(json.dumps({**head, "type": "run_start", "sha256": sha, "run_kind": k, "t_host": T0,
                               "t_exec_host": T0}))
        meta.append({"run_id": rid, "kind": k, "chip": arch, "run": run, "all_sources": full})
        out += [json.dumps({**head, **e, "t_host": T0 + tt}) for tt, e in ev]
        out.append(json.dumps({**head, "type": "run_end", "t_host": T0 + t_end}))
    return out, meta


def first_alarms(jsonl: str) -> pd.DataFrame:
    """1 dòng / (lần chạy, luật): báo động đầu tiên (giờ, nguồn, tầm, π)."""
    with open(jsonl, encoding="utf-8") as f:
        recs = [json.loads(x) for x in f]
    rows = [{"run_id": r["run_id"], "kind": r["kind"], "chip": r["chip"], "rule": rule, "t_s": r["t_s"],
             "source": r["source"], "h": r["h"], "pi": r["pi"]} for r in recs for rule in r.get("alarm", [])]
    return pd.DataFrame(rows, columns=["run_id", "kind", "chip", "rule", "t_s", "source", "h", "pi"])


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--batch", default=cfg.SANDBOX_1029_RUNS_DIR, help="thư mục các lượt của 1 đợt sandbox")
    ap.add_argument("--model-dir", default=MODEL_DIR)
    a = ap.parse_args()
    base = data.aligned()
    split = splits.get_split(base)
    trval = set(split["train"]) | set(split["val"])
    skip = R.Scorer("mirai", model_dir=a.model_dir).strace_start
    max_strace = skip + max(P.GRIDS["strace"])                   # sau tầm lớn nhất pipeline không dùng dòng strace nữa
    batch = os.path.basename(os.path.dirname(os.path.normpath(a.batch)))
    os.makedirs(NDJSON_DIR, exist_ok=True)
    path = os.path.join(NDJSON_DIR, f"{batch}.ndjson")
    runs = []
    with open(path, "w", encoding="utf-8") as f:
        for run_dir in sorted(glob.glob(os.path.join(a.batch, "*"))):
            run = os.path.basename(run_dir)
            kind = "benign" if "_benign_" in run else "malware"          # tên thư mục <chip>_benign_* / <chip>_malware_*
            for chip_dir in sorted(glob.glob(os.path.join(run_dir, "*"))):
                lines, meta = run_events(run, chip_dir, kind, trval if kind == "malware" else None, max_strace)
                f.writelines(x + "\n" for x in lines)
                runs += meta
    print(f"[sandbox_live] {len(runs)} lần chạy -> {path}", flush=True)
    live = os.path.join(os.path.dirname(os.path.abspath(__file__)), "live.py")
    res = subprocess.run([sys.executable, live, "--task", "mirai", "--model-dir", a.model_dir, path], check=True,
                         capture_output=True, text=True)
    jsonl = re.search(r"; ghi (\S+\.jsonl)", res.stdout).group(1)          # live.py in đường dẫn file kết quả
    al = first_alarms(jsonl)
    per = pd.DataFrame(runs)
    rules = sorted(al["rule"].unique()) if len(al) else []
    for rule in rules:
        g = al[al["rule"] == rule].set_index("run_id")
        per[f"alarm_{rule}"] = per["run_id"].isin(g.index)
        for c in ("t_s", "source", "h"):
            per[f"{rule}_{c}"] = per["run_id"].map(g[c])
    per.to_csv(os.path.join(OUT, f"sandbox_live_{batch}_runs.csv"), index=False)
    summ = {"batch": a.batch, "model_dir": a.model_dir, "strace_start": skip, "jsonl": os.path.basename(jsonl),
            "test": "không mở (mã độc chỉ Hash train + val, D16)",
            "clock": "t_s: strace / sar từ syscall đầu theo giờ máy IoT (QEMU trôi -3...+14 s / lượt); pcap từ lúc gửi "
                     "lệnh chạy mẫu theo giờ Ubuntu", "by_kind": {}}
    for kind, g in per.groupby("kind"):
        s = {"n_runs": len(g)}
        for rule in rules:
            t = g[f"{rule}_t_s"].dropna()
            s[rule] = {"n_alarm": int(g[f"alarm_{rule}"].sum()),
                       "t_s_median": None if t.empty else round(float(t.median()), 2),
                       "t_s_p90": None if t.empty else round(float(t.quantile(0.9)), 2),
                       "share_by_10s": round(float((t <= 10).sum() / len(g)), 4)}
        summ["by_kind"][kind] = s
    e11 = os.path.join(cfg.OFFLINE_RESULTS_DIR, "shortcut", "summary.json")
    fset = os.path.basename(os.path.normpath(a.model_dir))
    if os.path.exists(e11) and os.path.samefile(a.batch, cfg.SANDBOX_1029_RUNS_DIR):   # E11 chấm đợt này (sb1029_*)
        with open(e11, encoding="utf-8") as f:
            v = json.load(f)["by_variant"].get(fset, {})
        summ["e11_alarm_share"] = {k: v[k] for k in v if k.startswith("sb1029_") and k.endswith("_alarm")}
        same = per[per["all_sources"]]                               # cùng tập lần chạy với E11
        summ["live_alarm_share_all_sources"] = {f"sb1029_{kind}_{rule}_alarm": float(g[f"alarm_{rule}"].mean())
                                                for kind, g in same.groupby("kind") if kind != "malware_other"
                                                for rule in rules}
    with open(os.path.join(OUT, f"sandbox_live_{batch}.json"), "w", encoding="utf-8") as f:
        json.dump(summ, f, ensure_ascii=False, indent=1)
    print(json.dumps(summ, ensure_ascii=False, indent=1))


if __name__ == "__main__":
    main()
