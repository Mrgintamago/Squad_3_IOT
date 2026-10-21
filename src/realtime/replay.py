"""Bộ phát lại (mục 10.1): phát các lần chạy có sẵn trong dataset qua đúng pipeline sống, theo nhịp thời gian thật.

Mô phỏng sandbox: M máy IoT (mặc định 12 = 3 khe × 4 chip), mỗi máy chạy lần lượt từng mẫu. Mỗi máy có 1 coroutine
"forwarder" gửi từng dòng (strace, sar, pcap) đúng giờ của nó (giờ sự kiện / tốc độ) vào hàng đợi chung; 1 coroutine
"pipeline" (vòng lặp sự kiện duy nhất, không đa luồng) nhận dòng, cập nhật đặc trưng cộng dồn (stream_features),
chấm theo lịch (stream_policy), gom lô các dòng cần chấm cùng lúc rồi gọi mô hình 1 lần, quyết định báo động.

Giờ của dòng: sar dùng giờ thật; strace/pcap dùng giả định U như exp_stream (dataset không có giờ cho 2 nguồn này).
Lịch chấm do pipeline tự quyết: strace/pcap khi số dòng chạm tầm; sar theo nhịp tim (heartbeat) ở giây T; chấm lúc
kết thúc khi nhận dấu kết thúc của nguồn (strace: tiến trình thoát; sar/pcap: hết lần chạy).

Ghi log JSONL mỗi lần chấm (chờ trong hàng đợi, thời gian xử lý, cỡ lô, π, báo động), tóm tắt trễ p50/p95/p99, và
đối chiếu kết quả từng lần chạy với exp_stream (per_run_val.parquet): phải trùng giờ báo động và họ đoán.

Chạy (cần đã chạy offline/exp_stream.py để có mô hình):
  python src/realtime/replay.py --task malfam --runs 24 --speed 1            # đúng nhịp, đo trễ
  python src/realtime/replay.py --task malfam --runs 400 --speed 0           # nhanh nhất có thể, đo sức xử lý
"""
from __future__ import annotations

import argparse
import asyncio
import json
import os
import pickle
import sys
import time
from collections import defaultdict

import numpy as np
import pandas as pd

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import stream_features as SF  # noqa: E402
import stream_policy as P  # noqa: E402
from stream_features import cfg  # noqa: E402
from offline import data, splits  # noqa: E402

OUT = os.path.join(cfg.RESULTS_DIR, "realtime")
MODEL_DIR = os.path.join(cfg.OUTPUT_DIR, "models", "stream")
RES_DIR = os.path.join(cfg.OFFLINE_RESULTS_DIR, "stream")
MAX_STRACE_ROWS = 20000      # giới hạn RAM khi nạp; lịch chấm chỉ cần tới 1000 dòng
ROW, CHECK, END = 0, 1, 2    # cùng giờ: dòng trước, rồi nhịp tim, rồi dấu kết thúc


# ----------------------------------------------------------------------
# Mô hình
# ----------------------------------------------------------------------
class Scorer:
    """Mô hình theo tầm + hiệu chỉnh π của exp_stream; chấm cả lô 1 lần mỗi (nguồn, tầm)."""

    def __init__(self, task: str, tm: str = "U"):
        with open(os.path.join(MODEL_DIR, f"bundle_{task}.pkl"), "rb") as f:
            b = pickle.load(f)
        # α chọn riêng cho từng giả định giờ; luật 'sar' chỉ có ở U (sar có giờ thật, không phụ thuộc giả định)
        self.task, self.models = task, b["models"]
        self.alpha = {**b["alpha_by_tm"]["U"], **b["alpha_by_tm"][tm]}
        self._asm = {}

    def assemble(self, mod, h, arch, vec):
        key = (mod, h, arch)
        if key not in self._asm:
            self._asm[key] = SF.Assembler(self.models[(mod, h)]["cols"], mod, arch)
        return self._asm[key](vec)

    def score(self, mod, h, X: np.ndarray):
        """(π, họ đoán) cho từng dòng của X."""
        m = self.models[(mod, h)]
        model = m["model"]
        raw = model.booster.booster_.predict(X)
        pr = np.column_stack([1 - raw, raw]) if raw.ndim == 1 else raw
        classes = np.asarray(model.classes_, dtype=object)
        if self.task == "mirai":
            p = pr[:, list(classes).index(data.MIRAI)]
            pred = np.where(p >= 0.5, data.MIRAI, data.BENIGN)
        else:
            p, pred = pr.max(1), classes[pr.argmax(1)]
        return m["tail"].pi(p), pred


# ----------------------------------------------------------------------
# Dữ liệu phát lại
# ----------------------------------------------------------------------
def build_runs(task: str, part: str, n_runs: int, seed: int, tm: str):
    """Chọn n_runs lần chạy của part, dựng danh sách sự kiện (giờ, loại, nguồn, dữ liệu) của từng lần chạy."""
    base = data.aligned()
    split = splits.get_split(base)
    sub, _ = data.task_frame(base, task)       # chọn họ trên cả bảng như exp_stream, rồi mới lọc theo phần
    sub = sub[sub["Hash"].isin(set(split[part]))]
    if n_runs < len(sub):
        sub = sub.sample(n_runs, random_state=seed)
    t0, t1 = pd.to_datetime(sub["sar_t0"]), pd.to_datetime(sub["sar_t1"])
    sub = sub.assign(D=((t1 - t0).dt.total_seconds() + 1).round().astype(int)).reset_index(drop=True)
    runs = []
    for arch, g in sub.groupby("Arch"):
        hashes = list(g["Hash"])
        loaded = {m: SF.load_runs(m, arch, hashes, max_rows=MAX_STRACE_ROWS if m == "strace" else None)
                  for m in P.SOURCES}
        for _, r in g.iterrows():
            ev = []
            D = float(r["D"])
            for mod in P.SOURCES:
                df = loaded[mod].get(r["Hash"])
                if df is None or df.empty:
                    continue
                X = SF.spec(mod, arch).rows(df)
                if mod == "sar":
                    times = df["sec"].to_numpy() + 1.0
                    n_sec = int(r["D"])
                    ev += [(T, CHECK, mod, T) for T in P.GRIDS["sar"] if T <= n_sec]
                    ev.append((float(n_sec), END, mod, None))
                else:
                    n = int(r[f"n_{mod}"])                 # độ dài thật của bản ghi (có thể > số dòng đã nạp)
                    times = P.row_time(np.arange(1, len(X) + 1), n, D, tm)
                    ev.append((D, END, mod, None))
                ev += [(float(t), ROW, mod, X[i]) for i, t in enumerate(times)]
            ev.sort(key=lambda e: (e[0], P.SOURCES.index(e[2]), e[1]))   # cùng thứ tự với exp_stream
            runs.append({"run_id": f"{arch}-{r['Hash'][:12]}", "hash": r["Hash"], "arch": arch,
                         "y": r["MalwareFamily"], "D": D, "events": ev})
    return runs


# ----------------------------------------------------------------------
# Pipeline
# ----------------------------------------------------------------------
class RunState:
    def __init__(self, run, rules):
        self.run = run
        self.src = {m: SF.SourceState(m, run["arch"]) for m in P.SOURCES}
        self.next_h = {m: 0 for m in P.SOURCES}           # chỉ số tầm kế tiếp trong lưới
        self.ended = set()
        self.deciders = {r: P.Decider(r) for r in rules}
        self.alarm = {r: None for r in rules}


class Pipeline:
    def __init__(self, scorer: Scorer, rules, log, max_batch: int = 512):
        self.scorer, self.rules, self.log, self.max_batch = scorer, rules, log, max_batch
        self.q = asyncio.Queue()
        self.state = {}
        self.stats = defaultdict(list)
        self.n_rows = 0
        self.busy_s = 0.0

    def _due(self, st, mod, kind, payload):
        """Lần chấm đến hạn sau sự kiện này: [(tầm, là_kết_thúc)]."""
        grid, i = P.GRIDS[mod], st.next_h[mod]
        if kind == ROW and mod != "sar":
            if i < len(grid) and st.src[mod].n_rows == grid[i]:
                st.next_h[mod] += 1
                return [(grid[i], False)]
        elif kind == CHECK and mod == "sar":
            if i < len(grid) and grid[i] == payload:
                st.next_h[mod] += 1
                return [(payload, False)]
        elif kind == END:
            st.ended.add(mod)
            if mod == "sar":
                n_sec = int(st.run["D"])
                if n_sec < grid[-1]:
                    st.next_h[mod] = len(grid)
                    return [(min(T for T in grid if T > n_sec), True)]
            else:
                m = st.src[mod].n_rows
                if m < grid[-1]:
                    st.next_h[mod] = len(grid)
                    return [(min(h for h in grid if h > m), True)]
        return []

    async def run(self, n_runs: int):
        done = 0
        while done < n_runs:
            items = [await self.q.get()]
            while len(items) < self.max_batch and not self.q.empty():
                items.append(self.q.get_nowait())
            t_deq = time.perf_counter()
            due = []                                        # các lần chấm đến hạn, theo đúng thứ tự sự kiện
            for kind, run_id, payload in items:
                if kind == "start":
                    self.state[run_id] = RunState(payload, self.rules)
                    continue
                if kind == "stop":
                    done += 1
                    continue
                st = self.state[run_id]
                t_ev, ek, mod, data_, t_emit = payload
                if ek == ROW:
                    st.src[mod].push(data_)
                    self.n_rows += 1
                for h, is_end in self._due(st, mod, ek, data_):
                    due.append((st, mod, h, t_ev, t_emit, is_end, st.src[mod].vector()))
            # gom lô: mỗi (nguồn, tầm) 1 lần gọi mô hình cho mọi lần chạy đang chờ
            groups = defaultdict(list)
            for i, d in enumerate(due):
                groups[(d[1], d[2])].append(i)
            res = [None] * len(due)
            for (mod, h), idx in groups.items():
                X = np.stack([self.scorer.assemble(mod, h, due[i][0].run["arch"], due[i][6]) for i in idx])
                pis, preds = self.scorer.score(mod, h, X)
                for i, pi, pred in zip(idx, pis, preds):
                    res[i] = (float(pi), pred, len(idx))
            t_done = time.perf_counter()
            for (st, mod, h, t_ev, t_emit, is_end, _), (pi, pred, nb) in zip(due, res):
                rec = {"run_id": st.run["run_id"], "source": mod, "h": h, "end": is_end, "t_event": t_ev,
                       "wait_s": t_deq - t_emit, "proc_s": t_done - t_deq, "batch": nb, "pi": pi, "pred": pred}
                for rule, d in st.deciders.items():
                    stat, p = d.update(mod, pi, pred)
                    if stat is not None and st.alarm[rule] is None and stat <= self.scorer.alpha[rule]:
                        st.alarm[rule] = (t_ev, p)
                        rec.setdefault("alarm", []).append(rule)
                self.stats["wait_s"].append(rec["wait_s"])
                self.stats["proc_s"].append(rec["proc_s"])
                self.stats["total_s"].append(t_done - t_emit)
                self.stats["batch"].append(nb)
                self.log.write(json.dumps(rec, ensure_ascii=False) + "\n")
            self.busy_s += time.perf_counter() - t_deq


async def device(runs, q: asyncio.Queue, speed: float, t_start: float):
    """1 máy IoT: chạy lần lượt các mẫu; gửi từng dòng đúng giờ (giờ sự kiện / tốc độ)."""
    clock = t_start
    for run in runs:
        await q.put(("start", run["run_id"], run))
        for t_ev, ek, mod, payload in run["events"]:
            if speed > 0:
                delay = clock + t_ev / speed - time.perf_counter()
                if delay > 0:
                    await asyncio.sleep(delay)
            elif q.qsize() > 20000:
                await asyncio.sleep(0)                     # nhanh nhất có thể, nhưng không để hàng đợi phình vô hạn
            await q.put(("ev", run["run_id"], (t_ev, ek, mod, payload, time.perf_counter())))
        await q.put(("stop", run["run_id"], None))
        clock += run["D"] / speed if speed > 0 else 0.0


def pct(x, q):
    return float(np.percentile(x, q)) if len(x) else None


async def main_async(a):
    scorer = Scorer(a.task, a.time_model)
    rules = list(scorer.alpha)
    runs = build_runs(a.task, a.part, a.runs, a.seed, a.time_model)
    n_dev = min(a.devices, len(runs))
    per_dev = [runs[i::n_dev] for i in range(n_dev)]
    os.makedirs(OUT, exist_ok=True)
    tag = f"{a.task}_{a.part}_{a.time_model}_x{a.speed:g}_{len(runs)}runs"
    log_path = os.path.join(OUT, f"replay_{tag}.jsonl")
    with open(log_path, "w", encoding="utf-8") as log:
        pipe = Pipeline(scorer, rules, log)
        t_start = time.perf_counter() + 0.2
        wall0, cpu0 = time.perf_counter(), time.process_time()
        await asyncio.gather(pipe.run(len(runs)), *(device(d, pipe.q, a.speed, t_start) for d in per_dev))
        wall, cpu = time.perf_counter() - wall0, time.process_time() - cpu0
    res = []
    for st in pipe.state.values():
        for rule, al in st.alarm.items():
            res.append({"Hash": st.run["hash"], "Arch": st.run["arch"], "y": st.run["y"], "rule": rule,
                        "t_alarm": al[0] if al else np.inf, "pred_at_alarm": al[1] if al else None})
    res = pd.DataFrame(res)
    # đối chiếu với exp_stream (cùng mô hình, π, α, lịch chấm, giả định U)
    ref = pd.read_parquet(os.path.join(RES_DIR, f"per_run_{a.part}.parquet"))
    ref = ref[(ref["task"] == a.task) & (ref["variant"] == "main")
              & ((ref["time_model"] == a.time_model) | ((ref["rule"] == "sar") & (ref["time_model"] == "U")))]
    m = res.merge(ref[["Hash", "rule", "t_alarm", "pred_at_alarm"]], on=["Hash", "rule"], suffixes=("", "_ref"))
    # per_run_val.parquet giữ đủ chữ số; giờ tính cùng công thức nên chỉ lệch ở mức làm tròn float
    same_t = np.isclose(m["t_alarm"].replace(np.inf, -1), m["t_alarm_ref"].replace(np.inf, -1), rtol=0, atol=1e-9)
    same_p = (m["pred_at_alarm"].fillna("-").astype(str) == m["pred_at_alarm_ref"].fillna("-").astype(str))
    sim_s = max(r["D"] for r in runs) if runs else 0
    out = {"task": a.task, "part": a.part, "speed": a.speed, "n_runs": len(runs), "devices": n_dev,
           "time_model": a.time_model, "rules": rules, "wall_s": round(wall, 2), "cpu_s": round(cpu, 2),
           "cpu_share_of_wall": round(cpu / wall, 3) if wall else None,
           "rows_processed": pipe.n_rows, "rows_per_s": round(pipe.n_rows / wall, 1) if wall else None,
           "pipeline_busy_s": round(pipe.busy_s, 2), "n_checks": len(pipe.stats["proc_s"]),
           "latency_s": {k: {"p50": pct(v, 50), "p95": pct(v, 95), "p99": pct(v, 99), "max": max(v) if v else None}
                         for k, v in pipe.stats.items() if k != "batch"},
           "batch": {"mean": float(np.mean(pipe.stats["batch"])) if pipe.stats["batch"] else None,
                     "max": max(pipe.stats["batch"]) if pipe.stats["batch"] else None},
           "match_exp_stream": {"n": int(len(m)), "same_alarm_time": int(same_t.sum()),
                                "same_pred": int(same_p.sum()), "all_match": bool(same_t.all() and same_p.all())},
           "log": os.path.relpath(log_path, cfg.PROJECT_ROOT),
           "note": "giờ sự kiện strace/pcap theo giả định U; trễ = từ lúc forwarder giả gửi dòng tới lúc có điểm"}
    if a.speed > 0:
        out["sim_time_per_wave_s"] = sim_s
    with open(os.path.join(OUT, f"replay_{tag}.json"), "w", encoding="utf-8") as f:
        json.dump(out, f, indent=1, ensure_ascii=False)
    print(json.dumps(out, indent=1, ensure_ascii=False))
    if not out["match_exp_stream"]["all_match"]:
        bad = m[~(same_t & same_p)].head(10)
        print("KHÔNG KHỚP:\n", bad.to_string())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--task", default="malfam", choices=("malfam", "mirai"))
    ap.add_argument("--part", default="val", choices=("val",), help="test chỉ mở trong exp_stream --final")
    ap.add_argument("--runs", type=int, default=24)
    ap.add_argument("--devices", type=int, default=12, help="số máy IoT chạy cùng lúc (3 khe × 4 chip)")
    ap.add_argument("--speed", type=float, default=1.0, help="1 = đúng nhịp, 10, 100; 0 = nhanh nhất có thể")
    ap.add_argument("--time-model", default="U", choices=P.TIME_MODELS)
    ap.add_argument("--seed", type=int, default=cfg.OFFLINE_SEED)
    asyncio.run(main_async(ap.parse_args()))


if __name__ == "__main__":
    main()
