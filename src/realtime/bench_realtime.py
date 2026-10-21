"""Đo nhanh các khối của pipeline thời gian thực (máy trạm, không phải thiết bị IoT).

Trả lời 4 câu hỏi cho tài liệu docs/research_notes/Tâm/kien_truc_pipeline_thoi_gian_thuc.md:
  1. Dữ liệu đến nhanh cỡ nào (số cửa sổ mỗi giây, mỗi máy IoT) -> đọc từ dataset/.
  2. Mô hình chấm 1 dòng một lần so với chấm theo lô (batch) khác nhau bao nhiêu.
  3. Nhiều luồng (thread) có chấm nhanh hơn không (GIL), so với nhiều tiến trình.
  4. Đọc pcap, tách dòng strace, cập nhật cửa sổ trượt tốn bao nhiêu mỗi bản ghi.

Chạy: python src/realtime/bench_realtime.py [--rates-only]  (ghi outputs/results/realtime/bench.json)
"""
from __future__ import annotations

import json
import os
import platform
import queue
import re
import sys
import tempfile
import threading
import time
import multiprocessing as mp
from collections import Counter, deque
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path

import numpy as np
import pandas as pd
import pyarrow.parquet as pq
import lightgbm as lgb

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "outputs" / "results" / "realtime"
ARCHS = ["arm", "mips", "mipsel", "x86"]
SEED = 0


def timeit(fn, n):
    t = []
    for _ in range(n):
        t0 = time.perf_counter()
        fn()
        t.append(time.perf_counter() - t0)
    t.sort()
    return {"p50_ms": t[len(t) // 2] * 1e3, "p95_ms": t[int(len(t) * 0.95)] * 1e3,
            "p99_ms": t[int(len(t) * 0.99)] * 1e3}


# 1. Tốc độ dữ liệu đến -------------------------------------------------------
def data_rates():
    """Số dòng mỗi giây của từng lần chạy = số dòng / thời lượng của CHÍNH lần chạy đó (giờ sar đầu → cuối + 1 s).
    Số dòng sar ít hơn thời lượng khi sar bị hụt bản ghi (MIPS có khoảng trống 32-33 s), nên không chia cho số dòng
    sar. strace/pcap không có giờ trong dataset: tốc độ ở đây là trung bình cả lần chạy (giả định chia đều)."""
    res = {}
    for a in ARCHS:
        sar = pq.read_table(ROOT / f"dataset/{a}/sar.parquet", columns=["Hash", "timestamp"]).to_pandas()
        ts = pd.to_datetime(sar["timestamp"])
        g_sar = ts.groupby(sar["Hash"])
        span = ((g_sar.max() - g_sar.min()).dt.total_seconds() + 1).rename("span")
        rows_sar = sar.groupby("Hash").size()
        for m in ["strace", "pcap"]:
            g = pq.read_table(ROOT / f"dataset/{a}/{m}.parquet", columns=["Hash"]).to_pandas().groupby("Hash").size()
            rate = (g / span.reindex(g.index)).dropna()
            q = g.quantile([0.5, 0.95, 0.99]).to_dict()
            r = rate.quantile([0.5, 0.95, 0.99]).to_dict()
            res[f"{a}/{m}"] = {"windows_per_hash_p50": float(q[0.5]), "p95": float(q[0.95]), "p99": float(q[0.99]),
                               "max": int(g.max()), "sar_rows_p50": float(rows_sar.median()),
                               "sar_span_s_p50": float(span.median()),
                               "rate_per_s_p50": float(r[0.5]), "rate_per_s_p95": float(r[0.95]),
                               "rate_per_s_p99": float(r[0.99]), "rate_per_s_max": float(rate.max())}
    return res


# 2-3. Mô hình ----------------------------------------------------------------
def load_windows(mod, n=200_000):
    # strace MIPS có ~30 triệu dòng: chỉ đọc vài row group, lấy mẫu từng nhóm để không hết RAM
    pf = pq.ParquetFile(ROOT / f"dataset/mips/{mod}.parquet")
    rgs = np.random.default_rng(SEED).permutation(pf.metadata.num_row_groups)[:8]
    parts = []
    for rg in rgs:
        t = pf.read_row_group(int(rg)).to_pandas()
        t = t[t.MalwareFamily.isin(["Mirai", "Benign"])]
        parts.append(t.sample(min(n // len(rgs), len(t)), random_state=SEED))
        del t
    t = pd.concat(parts, ignore_index=True)
    y = (t.MalwareFamily == "Mirai").astype(int).values
    X = t.drop(columns=["Hash", "MalwareFamily", "Arch"]).replace([np.inf, -np.inf], np.nan).astype("float32")
    return X, y


def bench_model(mod):
    X, y = load_windows(mod)
    clf = lgb.LGBMClassifier(n_estimators=50, num_leaves=31, verbose=-1, random_state=SEED)
    clf.fit(X, y)
    bst = clf.booster_
    Xn = X.values
    rng = np.random.default_rng(SEED)
    res = {"n_features": X.shape[1], "n_trees": 50, "size_kb": len(bst.model_to_string()) / 1024}

    i = iter(rng.integers(0, len(X), 100_000))
    res["sklearn_dataframe_1row"] = timeit(lambda: clf.predict_proba(X.iloc[[next(i)]]), 300)
    res["booster_numpy_1row"] = timeit(lambda: bst.predict(Xn[next(i):][:1], num_threads=1), 1000)

    per_row = {}
    for b in [1, 8, 32, 128, 512, 2048]:
        r = timeit(lambda: bst.predict(Xn[: b], num_threads=1), 200 if b < 512 else 50)
        per_row[b] = {"batch_p50_ms": r["p50_ms"], "us_per_row": r["p50_ms"] * 1e3 / b,
                      "rows_per_s": b / (r["p50_ms"] / 1e3)}
    res["batch_1thread"] = per_row

    # Python thuần: duyệt cây từ JSON, giống bản xuất cho thiết bị biên không có lightgbm
    trees = [t["tree_structure"] for t in bst.dump_model()["tree_info"]]

    def walk(node, x):
        while "leaf_value" not in node:
            v = x[node["split_feature"]]
            if v != v:  # NaN -> theo default_left
                node = node["left_child"] if node["default_left"] else node["right_child"]
            else:
                node = node["left_child"] if v <= node["threshold"] else node["right_child"]
        return node["leaf_value"]

    rows = Xn[:2000].tolist()
    t0 = time.perf_counter()
    raw = [sum(walk(t, r) for t in trees) for r in rows]
    res["pure_python_us_per_row"] = (time.perf_counter() - t0) / len(rows) * 1e6
    ref = bst.predict(Xn[:2000], raw_score=True)
    res["pure_python_max_abs_diff"] = float(np.max(np.abs(np.array(raw) - ref)))

    # 3. Song song: 4 luồng so với 4 tiến trình, mỗi đơn vị chấm lô 256 dòng
    work = [Xn[k * 256:(k + 1) * 256] for k in range(400)]

    def run_threads(nw):
        t0 = time.perf_counter()
        with ThreadPoolExecutor(nw) as ex:
            list(ex.map(lambda a: bst.predict(a, num_threads=1), work))
        return len(work) * 256 / (time.perf_counter() - t0)

    res["threads_rows_per_s"] = {nw: run_threads(nw) for nw in [1, 2, 4]}
    path = Path(tempfile.gettempdir()) / f"bench_{mod}.txt"
    bst.save_model(str(path))
    res["processes_rows_per_s"] = {}
    for nw in [1, 2, 4]:
        with ProcessPoolExecutor(nw, initializer=_init_proc, initargs=(str(path),)) as ex:
            list(ex.map(_proc_predict, work[:nw]))  # khởi động
            t0 = time.perf_counter()
            list(ex.map(_proc_predict, work))
            res["processes_rows_per_s"][nw] = len(work) * 256 / (time.perf_counter() - t0)
    return res


_BST = None


def _init_proc(p):
    global _BST
    _BST = lgb.Booster(model_file=p)


def _proc_predict(a):
    return _BST.predict(a, num_threads=1)


# 4. Đọc và tách --------------------------------------------------------------
STRACE_RE = re.compile(r"^(\d+)\s+(\d\d:\d\d:\d\d\.\d+)\s+(?:<\.\.\.\s+)?(\w+)(?:\(| resumed>)")


def bench_parse():
    res = {}
    calls = ["read", "write", "socket", "connect", "sendto", "recvfrom", "open", "close", "fcntl64", "_newselect"]
    lines = []
    rng = np.random.default_rng(SEED)
    for k in range(200_000):
        c = calls[rng.integers(len(calls))]
        if k % 50 == 0:
            lines.append(f"{1200 + k % 7} 12:00:{k % 60:02d}.{k:06d} <... {c} resumed>) = 0 <0.000021>")
        else:
            lines.append(f'{1200 + k % 7} 12:00:{k % 60:02d}.{k:06d} {c}(3<socket:[4242]>, "\\x00\\x01", 2048) = 2 <0.000013>')
    t0 = time.perf_counter()
    names = [m.group(3) for m in map(STRACE_RE.match, lines) if m]
    res["strace_regex_us_per_line"] = (time.perf_counter() - t0) / len(lines) * 1e6

    # cửa sổ trượt 20 syscall, bước 1: cập nhật cộng/trừ so với đếm lại từ đầu
    vocab = {c: i for i, c in enumerate(calls)}
    win, cnt, out = deque(), np.zeros(len(calls), "float32"), 0
    t0 = time.perf_counter()
    for nm in names:
        win.append(vocab[nm]); cnt[vocab[nm]] += 1
        if len(win) > 20:
            cnt[win.popleft()] -= 1
        out += 1
    res["sliding_incremental_us_per_syscall"] = (time.perf_counter() - t0) / out * 1e6
    t0 = time.perf_counter()
    for k in range(20, 20 + 50_000):
        Counter(names[k - 20:k])
    res["sliding_recount_us_per_syscall"] = (time.perf_counter() - t0) / 50_000 * 1e6

    # pcap: tạo 50k gói, đọc bằng dpkt và scapy
    from scapy.all import IP, TCP, UDP, Ether, wrpcap, rdpcap  # noqa
    pk = []
    for k in range(50_000):
        l4 = TCP(sport=40000 + k % 1000, dport=23, flags="S") if k % 3 else UDP(sport=53, dport=5353)
        pk.append(Ether() / IP(src="192.168.61.3", dst=f"10.{k % 250}.{k % 200}.1", ttl=64) / l4)
    f = Path(tempfile.gettempdir()) / "bench.pcap"
    wrpcap(str(f), pk)
    import dpkt
    t0 = time.perf_counter()
    n = 0
    with open(f, "rb") as fh:
        for ts, buf in dpkt.pcap.Reader(fh):
            eth = dpkt.ethernet.Ethernet(buf)
            ip = eth.data
            _ = (ip.ttl, ip.p, len(buf), getattr(ip.data, "flags", 0))
            n += 1
    res["dpkt_us_per_packet"] = (time.perf_counter() - t0) / n * 1e6
    t0 = time.perf_counter()
    rdpcap(str(f), count=10_000)
    res["scapy_us_per_packet"] = (time.perf_counter() - t0) / 10_000 * 1e6
    return res


# 5. Chi phí hàng đợi -----------------------------------------------------------
def _mp_consumer(q, n):
    for _ in range(n):
        q.get()


def bench_queues():
    res, n = {}, 100_000
    item = np.zeros(39, "float32")
    q = queue.Queue(maxsize=10_000)
    th = threading.Thread(target=lambda: [q.get() for _ in range(n)])
    th.start(); t0 = time.perf_counter()
    for _ in range(n):
        q.put(item)
    th.join()
    res["thread_queue_us_per_item"] = (time.perf_counter() - t0) / n * 1e6
    for b in [1, 64]:
        mq = mp.Queue(maxsize=10_000)
        k = n // b
        p = mp.Process(target=_mp_consumer, args=(mq, k)); p.start()
        blob = np.zeros((b, 39), "float32")
        t0 = time.perf_counter()
        for _ in range(k):
            mq.put(blob)
        p.join()
        res[f"mp_queue_batch{b}_us_per_row"] = (time.perf_counter() - t0) / n * 1e6
    return res


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    res = {"env": f"Python {platform.python_version()} trên máy trạm {platform.processor() or platform.machine()}, "
                  f"{os.cpu_count()} nhân, lightgbm {lgb.__version__}; KHÔNG phải thiết bị IoT"}
    res["data_rates"] = data_rates()
    if "--rates-only" in sys.argv:              # chỉ đo lại tốc độ dữ liệu, giữ các phần khác của bench.json
        old = json.loads((OUT / "bench.json").read_text())
        old.update(env=res["env"], data_rates=res["data_rates"])
        (OUT / "bench.json").write_text(json.dumps(old, indent=2, ensure_ascii=False))
        print(json.dumps(res["data_rates"], indent=2, ensure_ascii=False))
        return
    res["model_pcap"] = bench_model("pcap")
    res["model_strace"] = bench_model("strace")
    res["parse"] = bench_parse()
    res["queues"] = bench_queues()
    (OUT / "bench.json").write_text(json.dumps(res, indent=2, ensure_ascii=False))
    print(json.dumps(res, indent=2, ensure_ascii=False))


if __name__ == "__main__":
    main()
