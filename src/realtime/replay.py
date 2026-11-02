"""Bộ phát lại (mục 10.1): phát các lần chạy có sẵn trong dataset qua đúng pipeline sống, theo nhịp thời gian thật.

Mô phỏng sandbox: M máy IoT (mặc định 12 = 3 khe × 4 chip), mỗi máy chạy lần lượt từng mẫu. Mỗi máy có 1 coroutine
"forwarder" gửi từng dòng (strace, sar, pcap) đúng giờ của nó (giờ tới tay / tốc độ) vào hàng đợi chung; 1 coroutine
"pipeline" (vòng lặp sự kiện duy nhất, không đa luồng) nhận dòng, cập nhật đặc trưng cộng dồn (stream_features),
chấm theo lịch (stream_policy), gom lô các dòng cần chấm cùng lúc rồi gọi mô hình 1 lần, quyết định báo động.
Mô hình chạy 1 luồng (LightGBM num_threads=1), để số đo CPU là của 1 nhân.

Giờ sự kiện của dòng: sar giờ thật; pcap đồng hồ riêng của dataset (cộng dồn Number × IAT); strace giả định U hoặc
F50 như exp_stream (dataset không có giờ cho strace).

Lịch chấm do pipeline tự quyết từ dữ liệu: strace/pcap khi số dòng chạm tầm; sar giây T ngay khi đã có đủ dòng sec < T
(tới dòng sec = T-1, vì sar ghi 1 dòng mỗi giây), hoặc khi tới 1 dòng sec >= T (giây bị thiếu), hoặc khi đồng hồ chạm
T (+ grace khi chạy sống), hoặc lúc kết thúc; chấm lúc kết thúc khi nhận dấu kết thúc của nguồn. Qua tầm lớn nhất thì
không cập nhật đặc trưng của nguồn đó nữa (không còn lần chấm nào).

Hai chế độ:
  mặc định (giờ sự kiện): dòng tới đúng giờ sự kiện. Kết quả từng lần chạy phải trùng exp_stream
      (per_run_val_deployed.parquet: π của cả validation, như lúc chạy sống): giờ báo động, họ đoán, nguồn, tầm.
  --live: mô phỏng forwarder đã đo (mục 7.2): strace và sar đi qua busybox `tail -F | nc`, đọc file mỗi 1 s (pha
      ngẫu nhiên cho mỗi lần chạy × nguồn) + mạng ε = 0,10-0,15 s; dấu kết thúc của strace/sar đi trong cùng luồng
      (sau dòng cuối); pcap bắt trên máy chủ (ε = 5 ms). Không có nhịp tim: hẹn giờ của máy chủ ở T + grace (1,5 s).
      Báo: trễ báo động sống - giờ sự kiện theo luật, số lần chấm sar thiếu dòng (đặc trưng khác offline), báo động có
      đổi họ / nguồn không.
  --strace-text: strace đi dạng dòng log văn bản (dựng lại từ dataset bằng syscalls_from_rows); pipeline tách tên
      (parse_strace_line) và dựng cửa sổ 20 syscall (SyscallWindow) trong vòng đo giờ: đo đúng chi phí đường strace sống.
Đo: trễ từ lúc dòng đến hạn (t_sched) và từ lúc forwarder giả gửi (t_emit) tới lúc có điểm, độ trễ gửi của chính
forwarder giả (t_emit - t_sched), theo từng lần chấm và theo từng vòng lặp (kèm độ dài hàng đợi); cỡ lô mỗi lần gọi
mô hình; CPU riêng của phần xử lý (thread_time) và của cả tiến trình (gồm forwarder giả). Forwarder giả gửi theo khúc
(mọi dòng đã đến hạn mỗi lần thức dậy, như 1 lần đọc socket), nên giờ gửi của 1 dòng có thể muộn hơn giờ đến hạn của
nó một chút: báo riêng là emit_late_s.

Chạy (cần đã chạy offline/exp_stream.py để có mô hình):
  python src/realtime/replay.py --task malfam --runs 24 --speed 1 --stagger 120   # đúng nhịp, đo trễ
  python src/realtime/replay.py --task malfam --runs 400 --speed 0                # nhanh nhất có thể, đo sức xử lý
  python src/realtime/replay.py --task malfam --runs 12 --heavy --speed 1 --max-strace-rows 0   # 12 lần chạy nặng nhất
  python src/realtime/replay.py --task malfam --runs 400 --speed 0 --live         # trễ forwarder + luật sống
  python src/realtime/replay.py --task malfam --runs 100000 --speed 0 --part test # chỉ sau exp_stream --final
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
MAX_STRACE_ROWS = 20000      # giới hạn RAM khi nạp; lịch chấm chỉ cần tới 1000 dòng (0 = không giới hạn)
ROW, CHECK, END = 0, 1, 2    # cùng giờ: dòng trước, rồi nhịp tim / hẹn giờ, rồi dấu kết thúc
POLL_S = 1.0                 # busybox tail -F đọc file mỗi 1 s
FWD_EPS, FWD_JITTER = 0.10, 0.05
PCAP_EPS = 0.005
LIVE_GRACE = 1.5             # hẹn giờ sar ở T + grace: dòng sec = T-1 xong lúc T, tới tay muộn nhất ~T + 1,15 s
QUEUE_CAP = 100              # tốc độ 0: số khúc tối đa trong hàng đợi (không để phình vô hạn)
CHUNK = 256                  # tốc độ 0: số sự kiện mỗi khúc


# ----------------------------------------------------------------------
# Mô hình
# ----------------------------------------------------------------------
class Scorer:
    """Mô hình theo tầm + hiệu chỉnh π của exp_stream; chấm cả lô 1 lần mỗi (nguồn, tầm), 1 luồng."""

    def __init__(self, task: str, tm: str = "U", model_dir: str = None):
        with open(os.path.join(model_dir or MODEL_DIR, f"bundle_{task}.pkl"), "rb") as f:
            b = pickle.load(f)
        # α chọn riêng cho từng giả định giờ của strace; luật 'sar', 'pcap' chỉ có ở U (có giờ riêng)
        self.task, self.models = task, b["models"]
        self.alpha = {**b["alpha_by_tm"]["U"], **b["alpha_by_tm"][tm]}
        # bundle E11 (VD bo100_nosar): bỏ strace_start dòng strace đầu, có thể thiếu nguồn (không có mô hình sar)
        self.strace_start = int(b.get("strace_start", 0))
        self.sources = {mod for mod, _ in self.models}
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
        raw = model.booster.booster_.predict(X, num_threads=1)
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
def _arrivals(times, mod: str, live: bool, rng) -> np.ndarray:
    """Giờ tới tay máy chủ của các dòng có giờ sự kiện `times` (đã xếp tăng)."""
    t = np.asarray(times, dtype=float)
    if not live:
        return t
    if mod == "pcap":
        return t + PCAP_EPS
    phase = rng.uniform(0, POLL_S)
    k = np.ceil((t - phase) / POLL_S)                 # lần đọc đầu tiên lúc phase + k·POLL_S >= t
    ks, inv = np.unique(k, return_inverse=True)
    jit = FWD_EPS + rng.uniform(0, FWD_JITTER, len(ks))   # cùng 1 lần đọc thì tới cùng lúc
    return phase + k * POLL_S + jit[inv]


def _strace_lines(raw: np.ndarray, cols: list) -> list:
    """Dòng log `strace -f -tt -T` dựng lại từ các dòng cửa sổ của dataset (None nếu không suy ngược được)."""
    try:
        names = SF.syscalls_from_rows(raw, cols)
    except ValueError:
        return None
    return [f"1000 12:00:00.{i % 1000000:06d} {n}(0x1, 0x2) = 0 <0.000010>" for i, n in enumerate(names)]


def build_runs(a) -> tuple:
    """Chọn lần chạy của part, dựng danh sách sự kiện (giờ tới tay, giờ sự kiện, loại, nguồn, dữ liệu) từng lần chạy."""
    base = data.aligned()
    split = splits.get_split(base)
    sub, _ = data.task_frame(base, a.task)       # chọn họ trên cả bảng như exp_stream, rồi mới lọc theo phần
    sub = sub[sub["Hash"].isin(set(split[a.part]))]
    t0, t1 = pd.to_datetime(sub["sar_t0"]), pd.to_datetime(sub["sar_t1"])
    sub = sub.assign(D=((t1 - t0).dt.total_seconds() + 1).round().astype(int))
    if a.heavy:
        # như mục 5 của tài liệu: bỏ lần chạy sar hỏng (D < 60 s, thời lượng thật không biết); nếu không, vài chục
        # nghìn dòng strace bị dồn vào 1-5 s và phép thử thành một cú dồn dập, không phải tải của mẫu nặng
        sub = sub[sub["D"] >= 60]
        sub = sub.assign(rate=sub["n_strace"] / sub["D"]).nlargest(a.runs, "rate")
    elif a.runs < len(sub):
        sub = sub.sample(a.runs, random_state=a.seed)
    if a.shard:
        # chia theo thứ tự Hash (cố định), để phát lại cả một phần lớn mà không hết RAM (1.540 lần chạy test cần > 14 GB)
        i, k = (int(x) for x in a.shard.split("/"))
        sub = sub.sort_values("Hash").iloc[i::k]
    sub = sub.reset_index(drop=True)
    rng = np.random.default_rng(a.seed + 1)
    cap = a.max_strace_rows or None
    runs, info = [], {"rows_uncapped": int(sub[data.LENGTH_COLS].to_numpy().sum()), "text_fallback": 0}
    for arch, g in sub.groupby("Arch"):
        hashes = list(g["Hash"])
        loaded = {m: SF.load_runs(m, arch, hashes, max_rows=cap if m == "strace" else None) for m in P.SOURCES}
        for _, r in g.iterrows():
            ev, D, sar_need = [], float(r["D"]), {}
            n_sec = int(r["D"])
            text = False
            for mod in P.SOURCES:
                df = loaded[mod].get(r["Hash"])
                if df is None or df.empty:
                    continue
                sp = SF.spec(mod, arch)
                X = sp.rows(df)
                payload = list(X)
                if mod == "sar":
                    sec = df["sec"].to_numpy()
                    t_ev = sec + 1.0
                    payload = [(X[i], float(sec[i])) for i in range(len(X))]
                    sar_need = {T: int((sec < T).sum()) for T in P.GRIDS["sar"]}
                    sar_need["end"] = len(sec)
                    if a.live:                  # hẹn giờ của máy chủ; máy chủ không biết trước D
                        ev += [(T + LIVE_GRACE, float(T), CHECK, mod, T) for T in P.GRIDS["sar"]]
                    else:                       # nhịp tim đúng giây T
                        ev += [(float(T), float(T), CHECK, mod, T) for T in P.GRIDS["sar"] if T <= n_sec]
                elif mod == "pcap":
                    t_ev = P.pcap_clock(df["Number"], df["IAT"], D)
                else:
                    t_ev = P.row_time(np.arange(1, len(X) + 1), int(r["n_strace"]), D, a.time_model)
                    if a.strace_text:
                        lines = _strace_lines(df[sp.raw_cols].to_numpy(dtype=np.float64), sp.raw_cols)
                        if lines is None:
                            info["text_fallback"] += 1
                        else:
                            payload, text = lines, True
                # dấu kết thúc lúc D; strace/sar đi trong cùng luồng nên tới cùng hoặc sau dòng cuối
                t_arr = _arrivals(np.append(t_ev, D), mod, a.live, rng)
                ev += [(float(t_arr[i]), float(t_ev[i]), ROW, mod, payload[i]) for i in range(len(payload))]
                ev.append((float(t_arr[-1]), D, END, mod, None))
            ev.sort(key=lambda e: (e[0], P.SOURCES.index(e[3]), e[2]))   # cùng thứ tự với exp_stream
            runs.append({"run_id": f"{arch}-{r['Hash'][:12]}", "hash": r["Hash"], "arch": arch,
                         "y": r["MalwareFamily"], "D": D, "events": ev, "sar_need": sar_need, "text": text,
                         "t_end": max(D, ev[-1][0]) if ev else D})
    return runs, info


# ----------------------------------------------------------------------
# Pipeline
# ----------------------------------------------------------------------
class RunState:
    def __init__(self, run, rules, strace_start: int = 0):
        self.run = run
        self.strace_skip_left = strace_start            # số dòng strace (bundle strace_start) còn phải bỏ, đếm sau cửa sổ 20
        self.src = {m: SF.SourceState(m, run["arch"]) for m in P.SOURCES}
        self.win = SF.SyscallWindow(run["arch"]) if run["text"] else None
        self.next_h = {m: 0 for m in P.SOURCES}           # chỉ số tầm kế tiếp trong lưới
        self.ended = set()
        self.deciders = {r: P.Decider(r) for r in rules}
        self.alarm = {r: None for r in rules}


class Pipeline:
    def __init__(self, scorer: Scorer, rules, max_events: int = 4096):
        self.scorer, self.rules, self.max_events = scorer, rules, max_events
        self.q = asyncio.Queue()
        self.state = {}
        self.stats = defaultdict(list)
        self.iters = []
        self.recs = []
        self.rows_in = self.rows_pushed = 0
        self.pending_ev = 0                        # sự kiện đã vào hàng đợi mà pipeline chưa lấy (tồn đọng)
        self.busy_s = self.cpu_s = 0.0
        self.n_timer = self.n_sar_short = 0

    def _fire(self, st, mod, is_end, timer=False):
        """1 lần chấm ở tầm kế tiếp của nguồn (lúc kết thúc: tầm kế tiếp > số dòng thật, như exp_stream)."""
        h = P.GRIDS[mod][st.next_h[mod]]
        st.next_h[mod] += 1
        short = False
        if mod == "sar":
            need = st.run["sar_need"]["end" if is_end else h]
            short = st.src[mod].n_rows != need             # thiếu dòng: đặc trưng khác offline
            self.n_sar_short += short
        self.n_timer += timer
        return (st, mod, h, is_end, st.src[mod].vector(), timer, short)

    def _handle(self, st, mod, kind, payload) -> list:
        """Xử lý 1 sự kiện; trả về các lần chấm đến hạn theo đúng thứ tự."""
        grid, src, out = P.GRIDS[mod], st.src[mod], []
        if mod not in self.scorer.sources:
            return out                                               # bundle không có mô hình của nguồn này
        pending = lambda: st.next_h[mod] < len(grid)  # noqa: E731
        if kind == ROW:
            self.rows_in += 1
            if mod == "sar":
                row, sec = payload
                while pending() and grid[st.next_h[mod]] <= sec:      # giây bị thiếu: chấm T trước dòng này
                    out.append(self._fire(st, mod, False))
                if not pending():
                    return out
                src.push(row)
                self.rows_pushed += 1
                while pending() and grid[st.next_h[mod]] <= sec + 1:  # đã có đủ dòng sec < T
                    out.append(self._fire(st, mod, False))
            else:
                if not pending():
                    return out                                       # qua tầm lớn nhất: bỏ qua
                if st.win is not None and mod == "strace":
                    parsed = SF.parse_strace_line(payload)
                    if parsed is None:
                        return out
                    payload = st.win.push(parsed[1])
                if mod == "strace" and st.strace_skip_left > 0:
                    st.strace_skip_left -= 1
                    return out
                src.push(payload)
                self.rows_pushed += 1
                if src.n_rows == grid[st.next_h[mod]]:
                    out.append(self._fire(st, mod, False))
        elif kind == CHECK:          # nhịp tim (giờ sự kiện) / hẹn giờ của máy chủ (chạy sống)
            if mod not in st.ended:
                while pending() and grid[st.next_h[mod]] <= payload:
                    out.append(self._fire(st, mod, False, timer=True))
        elif kind == END:
            st.ended.add(mod)
            if mod == "sar":
                n_sec = int(st.run["D"])
                while pending() and grid[st.next_h[mod]] <= n_sec:
                    out.append(self._fire(st, mod, False))
                if n_sec < grid[-1] and pending():
                    out.append(self._fire(st, mod, True))
            elif 0 < src.n_rows < grid[-1] and pending():          # không có dòng: không chấm (như schedule)
                out.append(self._fire(st, mod, True))
            st.next_h[mod] = len(grid)
        return out

    async def run(self, n_runs: int, speed: float):
        done = 0
        while done < n_runs:
            items = [await self.q.get()]
            n_ev = len(items[0][2][0]) if items[0][0] == "chunk" else 0
            while n_ev < self.max_events and not self.q.empty():
                items.append(self.q.get_nowait())
                n_ev += len(items[-1][2][0]) if items[-1][0] == "chunk" else 0
            t_deq, c0 = time.perf_counter(), time.thread_time()
            qlen = self.q.qsize()
            backlog = self.pending_ev                   # tồn đọng lúc lấy ra = sự kiện vừa lấy + còn trong hàng đợi
            self.pending_ev -= n_ev
            due = []                                        # các lần chấm đến hạn, theo đúng thứ tự sự kiện
            for kind, run_id, payload in items:
                if kind == "start":
                    self.state[run_id] = RunState(payload, self.rules, self.scorer.strace_start)
                    continue
                if kind == "stop":
                    done += 1
                    continue
                st = self.state[run_id]
                events, clock, t_emit = payload
                for t_arr, t_ev, ek, mod, data_ in events:
                    for f in self._handle(st, mod, ek, data_):
                        due.append(f + (t_arr, clock, t_emit))
            # gom lô: mỗi (nguồn, tầm) 1 lần gọi mô hình cho mọi lần chạy đang chờ
            groups = defaultdict(list)
            for i, d in enumerate(due):
                groups[(d[1], d[2])].append(i)
            res = [None] * len(due)
            for (mod, h), idx in groups.items():
                X = np.stack([self.scorer.assemble(mod, h, due[i][0].run["arch"], due[i][4]) for i in idx])
                pis, preds = self.scorer.score(mod, h, X)
                self.stats["call_batch"].append(len(idx))
                for i, pi, pred in zip(idx, pis, preds):
                    res[i] = (float(pi), pred)
            recs = []
            for (st, mod, h, is_end, _, timer, short, t_arr, clock, t_emit), (pi, pred) in zip(due, res):
                rec = {"run_id": st.run["run_id"], "source": mod, "h": h, "end": is_end, "t_arr": t_arr,
                       "timer": timer, "sar_short": short, "pi": pi, "pred": pred,
                       "t_sched": clock + t_arr / speed if speed > 0 else t_emit, "t_emit": t_emit}
                for rule, d in st.deciders.items():
                    stat, p = d.update(mod, pi, pred)
                    if stat is not None and st.alarm[rule] is None and stat <= self.scorer.alpha[rule]:
                        st.alarm[rule] = (t_arr, p, h, mod)
                        rec.setdefault("alarm", []).append(rule)
                recs.append(rec)
            t_done = time.perf_counter()
            cpu_it = time.thread_time() - c0
            self.cpu_s += cpu_it
            self.busy_s += t_done - t_deq
            # ghi log ngoài phần đo
            for rec in recs:
                rec.update({"wait_s": t_deq - rec["t_emit"], "proc_s": t_done - t_deq,
                            "total_s": t_done - rec["t_emit"], "sched_to_score_s": t_done - rec["t_sched"],
                            "emit_late_s": rec["t_emit"] - rec["t_sched"]})
                for k in ("wait_s", "proc_s", "total_s", "sched_to_score_s", "emit_late_s"):
                    self.stats[k].append(rec[k])
                del rec["t_sched"], rec["t_emit"]
            self.recs += recs
            self.iters.append({"t": t_deq, "cpu_s": cpu_it, "n_events": n_ev, "qlen": qlen, "backlog_events": backlog,
                               "n_checks": len(due), "proc_s": t_done - t_deq,
                               "max_total_s": max((r["total_s"] for r in recs), default=np.nan),
                               "max_sched_to_score_s": max((r["sched_to_score_s"] for r in recs), default=np.nan)})


async def device(runs, pipe: "Pipeline", speed: float, t_start: float):
    """1 máy IoT: chạy lần lượt các mẫu. Gửi các dòng theo từng khúc như 1 lần đọc socket: mỗi lần thức dậy gửi 1 khúc
    gồm mọi dòng đã đến hạn (giờ tới tay / tốc độ), để chi phí của forwarder giả không đè lên pipeline."""
    q, clock = pipe.q, t_start
    for run in runs:
        await q.put(("start", run["run_id"], run))
        ev, i, n = run["events"], 0, len(run["events"])
        while i < n:
            if speed > 0:
                now = time.perf_counter()
                wait = clock + ev[i][0] / speed - now
                if wait > 0:
                    await asyncio.sleep(wait)
                    now = time.perf_counter()
                lim = (now - clock) * speed                # mọi sự kiện có giờ tới tay <= lim đã đến hạn
                j = i + 1
                while j < n and ev[j][0] <= lim:
                    j += 1
            else:
                while q.qsize() > QUEUE_CAP:
                    await asyncio.sleep(0)
                j, now = min(i + CHUNK, n), time.perf_counter()
            pipe.pending_ev += j - i
            await q.put(("chunk", run["run_id"], (ev[i:j], clock, now)))
            i = j
            if speed == 0:
                await asyncio.sleep(0)                     # nhường cho máy khác và pipeline
        await q.put(("stop", run["run_id"], None))
        clock += run["t_end"] / speed if speed > 0 else 0.0


def pct(x, q):
    x = np.asarray([v for v in x if v is not None and np.isfinite(v)], dtype=float)
    return float(np.percentile(x, q)) if len(x) else None


def dist(x) -> dict:
    x = [v for v in x if v is not None and np.isfinite(v)]
    return {"n": len(x), "p50": pct(x, 50), "p90": pct(x, 90), "p95": pct(x, 95), "p99": pct(x, 99),
            "max": max(x) if x else None}


def _compare(res: pd.DataFrame, a) -> tuple:
    """So với exp_stream (cùng mô hình, π của cả validation, α, lịch chấm, giả định giờ)."""
    # test luôn dùng π của cả validation (như bundle), nên per_run_test chính là báo động "triển khai" của test
    ref = pd.read_parquet(os.path.join(RES_DIR, "per_run_val_deployed.parquet" if a.part == "val" else "per_run_test.parquet"))
    ref = ref[(ref["task"] == a.task) & (ref["variant"] == "main") & (ref["alpha_mode"] == "pooled")
              & ((ref["time_model"] == a.time_model) | (ref["rule"].isin(P.OWN_CLOCK) & (ref["time_model"] == "U")))]
    m = res.merge(ref[["Hash", "rule", "t_alarm", "pred_at_alarm", "source_at_alarm", "h_at_alarm"]],
                  on=["Hash", "rule"], suffixes=("", "_ref"))
    fin, fin_ref = np.isfinite(m["t_alarm"]), np.isfinite(m["t_alarm_ref"])
    s = lambda c: m[c].fillna("-").astype(str)  # noqa: E731
    same_p = s("pred_at_alarm") == s("pred_at_alarm_ref")
    same_src = s("source_at_alarm") == s("source_at_alarm_ref")
    same_h = pd.to_numeric(m["h_at_alarm"]).fillna(-1).to_numpy() == pd.to_numeric(m["h_at_alarm_ref"]).fillna(-1).to_numpy()
    if not a.live:
        # per_run giữ đủ chữ số; giờ tính cùng công thức nên chỉ lệch ở mức làm tròn float
        same_t = np.isclose(m["t_alarm"].replace(np.inf, -1), m["t_alarm_ref"].replace(np.inf, -1), rtol=0, atol=1e-9)
        ok = same_t & same_p & same_src & same_h
        return {"n": int(len(m)), "n_runs": int(m["Hash"].nunique()), "same_alarm_time": int(same_t.sum()),
                "same_pred": int(same_p.sum()), "same_source": int(same_src.sum()), "same_h": int(same_h.sum()),
                "all_match": bool(ok.all())}, m[~ok]
    out = {}
    for rule, g in m.groupby("rule"):
        both = np.isfinite(g["t_alarm"]) & np.isfinite(g["t_alarm_ref"])
        out[rule] = {"n": int(len(g)), "alarm_live": int(np.isfinite(g["t_alarm"]).sum()),
                     "alarm_event": int(np.isfinite(g["t_alarm_ref"]).sum()),
                     "same_pred": int(same_p[g.index].sum()), "same_source": int(same_src[g.index].sum()),
                     "delay_live_minus_event_s": dist((g["t_alarm"] - g["t_alarm_ref"])[both])}
        if a.task == "mirai":   # báo động giả trên lành tính, cùng π của cả validation (π của bundle, không phải bỏ-một-ra)
            neg = g["y"] != "Mirai"
            out[rule].update({"false_alarm_live": int((neg & np.isfinite(g["t_alarm"])).sum()),
                              "false_alarm_event": int((neg & np.isfinite(g["t_alarm_ref"])).sum()),
                              "n_benign": int(neg.sum())})
    return out, m[(fin != fin_ref) | ~same_p]


def _peak_cpu(it: pd.DataFrame, wall0: float, w: float) -> float:
    """CPU của pipeline trong cửa sổ w giây bận nhất, chia cho w (1 lần lặp tính hết vào cửa sổ nó bắt đầu)."""
    return float(it.groupby((it["t"] - wall0) // w)["cpu_s"].sum().max() / w)


async def main_async(a):
    scorer = Scorer(a.task, a.time_model)
    rules = list(scorer.alpha)
    runs, binfo = build_runs(a)
    n_dev = min(a.devices, len(runs))
    per_dev = [runs[i::n_dev] for i in range(n_dev)]
    os.makedirs(OUT, exist_ok=True)
    tag = (f"{a.task}_{a.part}_{a.time_model}_x{a.speed:g}_{len(runs)}runs" + ("_heavy" if a.heavy else "")
           + ("_nocap" if not a.max_strace_rows else "") + ("_text" if a.strace_text else "")
           + ("_live" if a.live else "") + (f"_st{a.stagger:g}" if a.stagger else "")
           + (f"_shard{a.shard.replace('/', 'of')}" if a.shard else ""))
    log_path = os.path.join(OUT, f"replay_{tag}.jsonl")
    rng = np.random.default_rng(a.seed + 2)
    offs = rng.uniform(0, a.stagger, n_dev) if a.stagger else np.zeros(n_dev)
    pipe = Pipeline(scorer, rules)
    t0 = time.perf_counter() + 0.2
    wall0, cpu0 = time.perf_counter(), time.process_time()
    await asyncio.gather(pipe.run(len(runs), a.speed),
                         *(device(d, pipe, a.speed, t0 + o) for d, o in zip(per_dev, offs)))
    wall, cpu = time.perf_counter() - wall0, time.process_time() - cpu0
    with open(log_path, "w", encoding="utf-8") as log:
        for rec in pipe.recs:
            log.write(json.dumps(rec, ensure_ascii=False, default=str) + "\n")
    res = []
    for st in pipe.state.values():
        for rule, al in st.alarm.items():
            res.append({"Hash": st.run["hash"], "Arch": st.run["arch"], "y": st.run["y"], "rule": rule,
                        "t_alarm": al[0] if al else np.inf, "pred_at_alarm": al[1] if al else None,
                        "h_at_alarm": al[2] if al else None, "source_at_alarm": al[3] if al else None})
    match, bad = _compare(pd.DataFrame(res), a)
    it = pd.DataFrame(pipe.iters)
    n_rows_emitted = sum(sum(e[2] == ROW for e in r["events"]) for r in runs)
    clock = (f"sar giờ thật, pcap đồng hồ Number×IAT, strace giả định {a.time_model}"
             + ("; chạy sống: tail -F đọc mỗi 1 s + ε, pcap +5 ms, hẹn giờ sar T + 1,5 s" if a.live else ""))
    out = {"task": a.task, "part": a.part, "speed": a.speed, "n_runs": len(runs), "devices": n_dev,
           "time_model": a.time_model, "live": a.live, "strace_text": a.strace_text, "heavy": a.heavy,
           "stagger_s": a.stagger, "max_strace_rows": a.max_strace_rows or None, "lgbm_num_threads": 1,
           "rules": rules, "wall_s": round(wall, 2),
           "process_cpu_s": round(cpu, 2), "process_cpu_share_of_wall": round(cpu / wall, 3) if wall else None,
           "pipeline_cpu_s": round(pipe.cpu_s, 3), "pipeline_cpu_share_of_wall": round(pipe.cpu_s / wall, 4),
           "pipeline_busy_s": round(pipe.busy_s, 3), "pipeline_busy_share_of_wall": round(pipe.busy_s / wall, 4),
           "rows_uncapped_total": binfo["rows_uncapped"], "rows_emitted": n_rows_emitted,
           "rows_received": pipe.rows_in, "rows_pushed": pipe.rows_pushed,
           "rows_received_per_s": round(pipe.rows_in / wall, 1) if wall else None,
           "rows_pushed_per_pipeline_cpu_s": round(pipe.rows_pushed / pipe.cpu_s, 1) if pipe.cpu_s else None,
           "strace_text_runs": sum(r["text"] for r in runs), "strace_text_fallback": binfo["text_fallback"],
           "n_checks": len(pipe.stats["proc_s"]), "n_checks_by_timer": pipe.n_timer,
           "n_sar_checks_short": pipe.n_sar_short,
           "latency_per_check_s": {k: dist(pipe.stats[k]) for k in ("wait_s", "proc_s", "total_s")
                                   + (("sched_to_score_s", "emit_late_s") if a.speed > 0 else ())},
           "pipeline_cpu_peak_share": ({f"per_{w:g}s": _peak_cpu(it, t0, w) for w in (1.0, 0.25)}
                                       | {"first_1s": float(it.loc[it["t"] - t0 < 1.0, "cpu_s"].sum())}
                                       if a.speed > 0 else None),
           "per_iteration": {"n_iter": len(it), "qlen_chunks": dist(it["qlen"]),
                             "backlog_events_at_dequeue": dist(it["backlog_events"]), "n_events": dist(it["n_events"]),
                             "n_checks": dist(it["n_checks"]), "proc_s": dist(it["proc_s"]),
                             "max_total_s": dist(it["max_total_s"])}
           | ({"max_sched_to_score_s": dist(it["max_sched_to_score_s"])} if a.speed > 0 else {}),
           "checks_per_model_call": {"mean": float(np.mean(pipe.stats["call_batch"])) if pipe.stats["call_batch"]
                                     else None, "max": max(pipe.stats["call_batch"], default=None),
                                     "n_calls": len(pipe.stats["call_batch"])},
           ("live_vs_event" if a.live else "match_exp_stream"): match,
           "log": os.path.relpath(log_path, cfg.PROJECT_ROOT),
           "note": f"giờ sự kiện: {clock}. Trễ = từ lúc forwarder giả gửi dòng (hoặc lúc dòng đến hạn) tới lúc có "
                   "điểm; giờ báo động là giờ tới tay (giờ sự kiện nếu không --live), không gồm trễ xử lý."
                   + (" Tốc độ 0: trễ chỉ là thời gian xả hàng đợi, không dùng làm trễ." if a.speed == 0 else "")}
    with open(os.path.join(OUT, f"replay_{tag}.json"), "w", encoding="utf-8") as f:
        json.dump(out, f, indent=1, ensure_ascii=False)
    print(json.dumps(out, indent=1, ensure_ascii=False))
    if len(bad) and not a.live:
        print("KHÔNG KHỚP:\n", bad.head(10).to_string())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--task", default="malfam", choices=("malfam", "mirai"))
    ap.add_argument("--part", default="val", choices=("val", "test"), help="test chỉ sau khi exp_stream --final đã chạy xong")
    ap.add_argument("--runs", type=int, default=24)
    ap.add_argument("--devices", type=int, default=12, help="số máy IoT chạy cùng lúc (3 khe × 4 chip)")
    ap.add_argument("--speed", type=float, default=1.0, help="1 = đúng nhịp, 10, 100; 0 = nhanh nhất có thể")
    ap.add_argument("--time-model", default="U", choices=P.TIME_MODELS, help="giả định giờ cho strace")
    ap.add_argument("--seed", type=int, default=cfg.OFFLINE_SEED)
    ap.add_argument("--heavy", action="store_true",
                    help="lấy --runs lần chạy có nhiều dòng strace / giây nhất (chỉ lần chạy có sar >= 60 s)")
    ap.add_argument("--max-strace-rows", type=int, default=MAX_STRACE_ROWS, help="0 = không giới hạn")
    ap.add_argument("--stagger", type=float, default=0.0, help="lệch giờ bắt đầu của mỗi máy, đều trong [0, S] giây")
    ap.add_argument("--strace-text", action="store_true", help="strace đi dạng dòng log, tách + dựng cửa sổ khi chạy")
    ap.add_argument("--live", action="store_true", help="mô phỏng trễ forwarder và luật chấm sar khi chạy sống")
    ap.add_argument("--shard", default="", help="i/k: chỉ phát phần thứ i (từ 0) trong k phần, chia theo thứ tự Hash")
    a = ap.parse_args()
    if a.part == "test":
        mark = os.path.join(RES_DIR, "test_opened.json")
        if not os.path.exists(mark) or json.load(open(mark, encoding="utf-8")).get("status") != "done":
            raise SystemExit(f"test chưa mở xong ({mark}): chỉ exp_stream --final được mở test")
    asyncio.run(main_async(a))


if __name__ == "__main__":
    main()
