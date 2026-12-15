"""Bộ nhận sống: chấm luồng NDJSON v1 của sandbox (emu/sandbox/cli/edge_ndjson.py) bằng đúng pipeline của replay.py.

Chỉ thêm, không sửa code cũ: dùng lại Scorer (mô hình theo tầm + π của exp_stream) và Pipeline (đặc trưng cộng dồn,
lịch chấm, luật báo động) của replay.py. Khác replay ở chỗ dữ liệu vào là sự kiện thật của sandbox chứ không phải
dataset phát lại:
  run_start   → mở lần chạy (chip = arch); mốc 0 = t_exec_host (giờ Ubuntu lúc gửi lệnh strace ./exec)
  strace      → dòng log thô, pipeline tự tách tên syscall và dựng cửa sổ 20 (như --strace-text của replay)
  sar         → bản ghi đã giải mã, tên cột như dataset; giây = seq - 1 (sar ghi 1 bản ghi / giây)
  pcap_window → cửa sổ 10 gói tính sẵn, tên cột như dataset (null → NaN)
  run_end     → dấu kết thúc cả 3 nguồn
Giờ của mỗi điểm (t_s) = t_host của sự kiện − mốc 0, tức thời gian phát hiện tính từ lúc chạy mẫu.

Nguồn vào (chọn 1):
  python src/realtime/live.py --listen 127.0.0.1:9900     # sandbox đẩy tới (RT_EDGE=127.0.0.1:9900 trong sandbox.conf,
                                                          # laptop mở đường hầm: ssh -R 9900:127.0.0.1:9900 <ubuntu>)
  ssh <ubuntu> 'tail -n +1 -F <edge.ndjson>' | python src/realtime/live.py      # stdin
  python src/realtime/live.py runs/*/*/live/edge.ndjson   # file đã có (thử lại sau lượt chạy)
In báo động ngay khi có, cuối mỗi lần chạy in họ đoán của lần chấm sau cùng; ghi mọi lần chấm vào
outputs/results/realtime/live_<giờ>.jsonl; trạng thái từng lần chạy (audit) ở outputs/results/realtime/live_status.json.
--raw: chỉ xem dữ liệu sống đổ về (không nạp mô hình): mỗi giây 1 dòng mỗi lần chạy: số dòng strace / giây sar /
cửa sổ pcap đã tới, dòng strace mới nhất, giờ tính từ lúc chạy mẫu và độ trễ tới tay (giờ nhận − t_host của sự kiện).
"""
import argparse
import asyncio
import json
import os
import re
import statistics
import sys
import time
from collections import deque

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import replay as R  # noqa: E402
import stream_features as SF  # noqa: E402
import stream_policy as P  # noqa: E402
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "emu", "sandbox", "showcase"))
import behavior_report as B  # noqa: E402   nhãn hành vi (spec 003, US3): cùng luật với trang hồ sơ


STATUS = os.path.join(R.OUT, "live_status.json")
HASH_LIST = os.path.join(R.OUT, "..", "hash_list.csv")      # Hash → MalwareFamily của dataset (nhãn gốc)
_LABELS = {}


def truth(sha, kind):
    """Nhãn gốc để đối chiếu với họ mô hình đoán: chương trình lành tính của nhóm (kind benign) = Benign; mẫu thật tra
    MalwareFamily theo Hash trong dataset; không có trong dataset = '?'."""
    if kind in ("benign", "selftest"):
        return {"benign": "Benign", "selftest": "selftest"}[kind]
    if not _LABELS:
        try:
            import csv
            with open(HASH_LIST, encoding="utf-8") as f:
                _LABELS.update((r["Hash"], r["MalwareFamily"]) for r in csv.DictReader(f))
        except OSError:
            _LABELS["_"] = "?"
    return _LABELS.get(sha, "?")


_WEB = {}


def web_label(sha):
    """Nhãn tra từ web lúc tìm file mẫu (outputs/results/mb_lookup.csv + sample_sources_cache.jsonl của
    src/sample_sources.py): ưu tiên chữ ký MalwareBazaar, rồi tên ClamAV của YARAify, rồi họ của Hybrid Analysis.
    Không có thì ''. Chỉ để hiện kèm; kết luận đúng / sai vẫn theo nhãn dataset (nhãn mô hình học)."""
    if not _WEB:
        mb, yf, ha = {}, {}, {}
        d = os.path.join(R.OUT, "..")
        try:
            import csv
            with open(os.path.join(d, "mb_lookup.csv"), encoding="utf-8") as f:
                mb = {r["Hash"]: f"MalwareBazaar: {r['mb_signature']}" for r in csv.DictReader(f) if r.get("mb_signature")}
            with open(os.path.join(d, "sample_sources_cache.jsonl"), encoding="utf-8") as f:
                for line in f:
                    e = json.loads(line)
                    if e.get("source") == "yaraify" and e.get("yf_clamav"):
                        # "Unix.Trojan.Mirai-9954183-0;Unix.Dropper.Mirai-..." → "Mirai" (tên họ trong chữ ký ClamAV)
                        fam = sorted(set(re.findall(r"\.([A-Za-z][A-Za-z0-9]+)-\d+", e["yf_clamav"])))
                        yf[e["hash"]] = f"ClamAV (YARAify): {', '.join(fam) or e['yf_clamav'][:40]}"
                    elif e.get("source") == "hybrid" and e.get("ha_vx_family"):
                        ha[e["hash"]] = f"Hybrid Analysis: {e['ha_vx_family']}"
        except (OSError, ValueError):
            pass
        _WEB["_"] = {**ha, **yf, **mb}                 # sau đè trước: MalwareBazaar > YARAify > Hybrid
    return _WEB["_"].get(sha, "")


def web_note(sha):
    w = web_label(sha)
    return f" [web {w}]" if w else ""


def verdict(task, gt, pred=None):
    """So báo động (pred) hoặc không báo (pred None, lúc lần chạy xong) với nhãn gốc gt."""
    if gt in ("?", "Unknown", "selftest"):
        return f"gốc {gt}: không đối chiếu được"
    if pred is None:
        return "ĐÚNG: lành tính, không báo" if gt == "Benign" else f"BỎ LỌT: gốc {gt}"
    if gt == "Benign":
        return "BÁO NHẦM: gốc lành tính"
    if task == "mirai":       # mô hình chỉ phân Mirai / lành tính: báo động trên họ khác vẫn là bắt đúng mã độc
        return "ĐÚNG: mã độc" + ("" if gt == "Mirai" else f" (gốc {gt}, mô hình chỉ phân Mirai / lành tính)")
    return "ĐÚNG họ" if str(pred) == gt else f"SAI họ: gốc {gt}"


def _q(xs, p):
    return xs[min(len(xs) - 1, int(p * len(xs)))] if xs else None


def summarize(hist, since, mode):
    """Tổng kết đợt theo luật any (quyết định báo động), giờ tính từ lúc chạy mẫu (đồng hồ Ubuntu). Chỉ lượt đã xong;
    selftest không tính. Mã độc: bài mirai chỉ đếm gốc Mirai (mô hình 2 lớp Benign / Mirai), bài khác mọi gốc khác
    Benign; lành tính = gốc Benign."""
    done = [h for h in hist if h[3] and h[1] != "selftest"]
    mal = [h for h in done if (h[2] == "Mirai" if mode == "mirai" else h[2] not in ("Benign", "?", ""))]
    ben = [h for h in done if h[2] == "Benign"]

    def det(rows):
        ts = sorted(h[4][0] for h in rows if h[4])
        return {"n": len(rows), "hit": len(ts), "le10": sum(t <= 10 for t in ts),
                "median_s": statistics.median(ts) if ts else None, "p90_s": _q(ts, 0.9)}

    chips = sorted({h[0] for h in mal})
    return {"since": since, "mode": mode, "done": len(done), "pending": sum(not h[3] for h in hist),
            "malware": det(mal), "by_chip": {c: det([h for h in mal if h[0] == c]) for c in chips},
            "benign": {"n": len(ben), "false_alarm": sum(bool(h[4]) for h in ben),
                       "by_chip": {c: [sum(bool(h[4]) for h in ben if h[0] == c), sum(h[0] == c for h in ben)]
                                   for c in sorted({h[0] for h in ben})}}}


class Audit:
    """Trạng thái luồng sống của từng lần chạy, ghi ra live_status.json (bảng REALTIME của lab đọc mỗi 1,5 s):
    đã nhận bao nhiêu bản ghi mỗi nguồn, có mất không (seq của NDJSON nhảy cóc), trễ tới tay, báo động, họ đoán, đối
    chiếu với strace.log pha 2. Lệch đồng hồ Ubuntu − laptop ước bằng trễ nhỏ nhất đã thấy (đường hầm chỉ vài ms):
    Ubuntu rút card NAT thì không đồng bộ giờ, đo 25/10 lệch ~1 s, nên trễ thô gồm cả lệch này."""

    KEEP = 40
    TAIL = 40                # số dòng strace mới nhất giữ cho khung "Trace trực tiếp" của bảng REALTIME (đếm theo nhóm)
    EVENTS = 50              # số hành vi gắn nhãn gần nhất cho khu "Hành vi" của dashboard

    def __init__(self, mode, source):
        self.runs, self.mode, self.source = {}, mode, source
        self.conns, self.min_lag, self.started = 0, None, time.time()
        self.hist = {}           # run_id → (chip, kind, truth, ended, báo động any): tổng kết cả đợt (từ lúc mở bộ nhận)

    def event(self, e):
        now, typ, rid = time.time(), e.get("type"), e.get("run_id")
        if typ == "run_start":
            self.runs[rid] = {"run_id": rid, "chip": e.get("chip"), "sha": e.get("sha256", "")[:12],
                              "kind": e.get("run_kind", ""), "truth": truth(e.get("sha256", ""), e.get("run_kind", "")),
                              "web": web_label(e.get("sha256", "")),
                              "fake_net": e.get("fake_net"), "read": e.get("read"),
                              "t0": e.get("t_exec_host") or e["t_host"], "t": 0.0, "recv_at": now,
                              "n": {"strace": 0, "sar": 0, "pcap_window": 0}, "seq": {},
                              "gaps": {"strace": 0, "sar": 0, "pcap_window": 0}, "lag": [], "alarms": {}, "last": {},
                              "ended": False, "verified": None, "tail": deque(maxlen=self.TAIL),
                              "events": deque(maxlen=self.EVENTS), "_sp": B.StraceParser(), "_scan": B.ScanTracker(),
                              "_seen": {}}
            for old in sorted(self.runs, key=lambda k: self.runs[k]["recv_at"])[:-self.KEEP]:
                del self.runs[old]
            return
        r = self.runs.get(rid)
        if r is None or "t_host" not in e:
            return
        lag = now - e["t_host"]
        r["lag"].append(lag)
        self.min_lag = lag if self.min_lag is None else min(self.min_lag, lag)
        r["t"], r["recv_at"] = e["t_host"] - r["t0"], now
        if typ == "strace":
            r["tail"].append([round(r["t"], 1), e.get("line", "")[:160]])
            self.behave(r, e.get("line", ""))
        if typ in r["n"]:
            r["n"][typ] += 1
            sq = e.get("seq")
            if sq is not None:
                prev = r["seq"].get(typ, 0)
                if sq > prev + 1:
                    r["gaps"][typ] += sq - prev - 1
                r["seq"][typ] = max(prev, sq)
        elif typ == "run_end":
            r["ended"], r["verified"] = True, e.get("verified")

    def behave(self, r, line):
        """Dòng strace → hành vi gắn nhãn (B.label_line, B.ScanTracker). Hành vi trùng (cùng nhóm, nhãn, chi tiết) chỉ
        tăng đếm n; quét cập nhật số IP của chính sự kiện quét."""
        c = r["_sp"].feed(line)
        if not c:
            return
        _, pid, _, sys_, args, ret = c
        t = round(r["t"], 1)
        a = B.ADDR.search(args) if sys_ in ("connect", "sendto") else None
        if a and a.group(1) != "53" and not a.group(2).startswith("127."):
            port = int(a.group(1))
            new = r["_scan"].feed(r["t"], a.group(2), port)
            cur = r["_scan"].cur.get(port)
            ev = r["_seen"].get(("scan", port))
            if new:
                ev = {"t": round(new["t0"], 1), "g": "scan", "label": f"Quét cổng {port}", "n": 1, "raw": line[:200]}
                r["_seen"][("scan", port)] = ev
                r["events"].append(ev)
            if ev and cur:
                ev["detail"] = f"{cur['n_dst']} IP khác nhau"
                if cur["n_dst"] >= B.SCAN_MIN_DST:
                    return                           # lần thử trong đợt quét: không ghi thêm "Kết nối ra ngoài"
        lab = B.label_line(sys_, args, ret, pid)
        if not lab:
            return
        key = lab
        ev = r["_seen"].get(key)
        if ev:
            ev["n"] += 1
            return
        ev = {"t": t, "g": lab[0], "label": lab[1], "detail": lab[2], "n": 1, "raw": line[:200]}
        r["_seen"][key] = ev
        r["events"].append(ev)

    def alarm(self, rid, rule, t, pred, src, h):
        r = self.runs.get(rid)
        if r is not None and rule not in r["alarms"]:
            r["alarms"][rule] = [round(t, 1), str(pred), src, int(h)]

    def score(self, rid, src, pred):
        r = self.runs.get(rid)
        if r is not None:
            r["last"][src] = str(pred)

    def dump(self):
        out, now = [], time.time()
        skew = self.min_lag or 0.0
        for r in sorted(self.runs.values(), key=lambda x: x["recv_at"], reverse=True):
            lg = sorted(r["lag"]) or [0.0]
            med, p99 = lg[len(lg) // 2], lg[min(len(lg) - 1, int(0.99 * len(lg)))]
            out.append({**{k: v for k, v in r.items() if k not in ("lag", "seq", "tail", "events") and k[0] != "_"},
                        "tail": list(r["tail"]), "events": list(r["events"]),
                        "lag_ms_median": round(med * 1000), "lag_ms_p99": round(p99 * 1000),
                        "lag_ms_median_minus_skew": round((med - skew) * 1000), "idle_s": round(now - r["recv_at"], 1)})
        for r in self.runs.values():                 # giữ bản gọn của mọi lượt, kể cả lượt đã rơi khỏi KEEP
            self.hist[r["run_id"]] = (r["chip"], r["kind"], r["truth"], r["ended"], r["alarms"].get("any"))
        doc = {"updated": now, "mode": self.mode, "source": self.source, "connections": self.conns,
               "clock_skew_ms_est": None if self.min_lag is None else round(self.min_lag * 1000),
               "summary": summarize(self.hist.values(), self.started, self.mode), "runs": out}
        try:
            with open(STATUS + ".tmp", "w", encoding="utf-8") as f:
                json.dump(doc, f, ensure_ascii=False, default=str)
            os.replace(STATUS + ".tmp", STATUS)
        except OSError:
            pass                                     # bảng đang đọc đúng lúc thay file (Windows): lần sau ghi


async def status_loop(audit, stop):
    while not stop.is_set():
        audit.dump()
        await asyncio.sleep(0.5)
    audit.dump()


class Feed:
    """NDJSON → sự kiện của replay.Pipeline (hàng đợi "start" / "chunk" / "stop")."""

    def __init__(self, pipe, audit):
        self.pipe, self.runs, self.audit = pipe, {}, audit

    def _vec(self, mod, arch, row):
        cols = SF.spec(mod, arch).in_cols
        return np.array([np.nan if row.get(c) is None else float(row[c]) for c in cols], dtype=np.float64)

    def _put(self, rid, ev):
        self.pipe.pending_ev += len(ev)
        self.pipe.q.put_nowait(("chunk", rid, (ev, 0.0, time.perf_counter())))

    def line(self, raw):
        try:
            e = json.loads(raw)
        except ValueError:
            return
        self.audit.event(e)
        typ, rid = e.get("type"), e.get("run_id")
        if typ == "run_start":
            t0 = e.get("t_exec_host") or e["t_host"]
            run = {"run_id": rid, "arch": e["chip"], "text": True, "D": 120.0,
                   "sar_need": {T: T for T in P.GRIDS["sar"]}}
            self.runs[rid] = {"t0": t0, "run": run, "sha": e.get("sha256", ""), "kind": e.get("run_kind", ""),
                              "chip": e["chip"], "sar": 0}
            self.pipe.q.put_nowait(("start", rid, run))
            return
        r = self.runs.get(rid)
        if r is None:
            return                                   # lần chạy bắt đầu trước khi bộ nhận mở: bỏ (không ghép nửa lượt)
        t = e["t_host"] - r["t0"]
        r.setdefault("lag", []).append(time.time() - e["t_host"])   # trễ tới tay: giờ nhận − giờ Ubuntu đọc ra
        if typ == "strace":
            self._put(rid, [(t, t, R.ROW, "strace", e["line"])])
        elif typ == "sar":
            r["sar"] += 1
            self._put(rid, [(t, t, R.ROW, "sar", (self._vec("sar", r["chip"], e["row"]), float(e["seq"] - 1)))])
        elif typ == "pcap_window":
            self._put(rid, [(t, t, R.ROW, "pcap", self._vec("pcap", r["chip"], e["row"]))])
        elif typ == "run_end":
            r["run"]["D"] = float(r["sar"])
            r["run"]["sar_need"]["end"] = r["sar"]
            self._put(rid, [(t, t, R.END, m, None) for m in P.SOURCES])
            self.pipe.q.put_nowait(("stop", rid, None))
            r["ended"] = True


async def printer(pipe, feed, out, stop):
    """In báo động mới và họ đoán cuối của mỗi lần chạy; ghi mọi lần chấm ra JSONL."""
    seen, ended, last = 0, set(), {}
    while not (stop.is_set() and seen == len(pipe.recs) and pipe.q.empty()):
        for rec in pipe.recs[seen:]:
            r = feed.runs.get(rec["run_id"], {})
            row = {k: (v if not isinstance(v, (np.generic,)) else v.item()) for k, v in rec.items()}
            row.update(sha256=r.get("sha"), chip=r.get("chip"), kind=r.get("kind"), t_s=round(rec["t_arr"], 3))
            out.write(json.dumps(row, ensure_ascii=False, default=str) + "\n")
            feed.audit.score(rec["run_id"], rec["source"], rec["pred"])
            for rule in rec.get("alarm", []):
                feed.audit.alarm(rec["run_id"], rule, rec["t_arr"], rec["pred"], rec["source"], rec["h"])
                gt = truth(r.get("sha", ""), r.get("kind"))
                # chỉ luật "any" (hợp nhất) là quyết định báo động; strace / pcap riêng lẻ chỉ là thành phần
                vd = verdict(feed.audit.mode, gt, rec["pred"]) if rule == "any" else "luật 1 nguồn, chưa phải quyết định"
                print(f"[{r.get('chip')} {r.get('sha', '')[:12]} {r.get('kind')}] BÁO ĐỘNG luật {rule}: "
                      f"họ đoán {rec['pred']}, gốc {gt}{web_note(r.get('sha', ''))} → {vd}; "
                      f"π {rec['pi']:.4f}, nguồn {rec['source']} tầm {rec['h']}, "
                      f"{rec['t_arr']:.1f} s sau khi chạy mẫu (hiện ở đây sau "
                      f"{(time.time() - r.get('t0', 0) - rec['t_arr']) * 1000:.0f} ms kể từ lúc Ubuntu đọc ra)", flush=True)
            last[rec["run_id"]] = (rec["source"], rec["pred"])
        seen = len(pipe.recs)
        # tổng kết khi lần chạy đã nhận run_end và hàng đợi đã chấm hết (strace qua tầm cuối thì không có lần chấm
        # "kết thúc" nên không đợi đủ 3 nguồn)
        if pipe.q.empty():
            for rid, r in feed.runs.items():
                if r.get("ended") and rid not in ended:
                    ended.add(rid)
                    st = pipe.state.get(rid)
                    al = {k: v for k, v in (st.alarm if st else {}).items() if v}
                    lag = sorted(r.get("lag") or [0.0])
                    src, pred = last.get(rid, ("-", "-"))
                    gt = truth(r.get("sha", ""), r.get("kind"))
                    first = al["any"][1] if al.get("any") else None       # quyết định = luật hợp nhất any
                    print(f"[{r.get('chip')} {r.get('sha', '')[:12]} {r.get('kind')}] xong: gốc {gt}"
                          f"{web_note(r.get('sha', ''))} → "
                          f"{verdict(feed.audit.mode, gt, first)}; lần chấm cuối {src} họ {pred}; báo động: "
                          + (", ".join(f"{k} lúc {v[0]:.1f} s ({v[1]})" for k, v in al.items()) or "không")
                          + f"; trễ tới tay trung vị {lag[len(lag) // 2] * 1000:.0f} ms, p99 "
                            f"{lag[min(len(lag) - 1, int(0.99 * len(lag)))] * 1000:.0f} ms", flush=True)
        out.flush()
        await asyncio.sleep(0.2)


class RawView:
    """--raw: chỉ đếm và in dữ liệu tới, không chấm."""

    def __init__(self, audit):
        self.runs, self.last, self.audit = {}, 0.0, audit

    def line(self, raw):
        try:
            e = json.loads(raw)
        except ValueError:
            return
        self.audit.event(e)
        typ, rid, now = e.get("type"), e.get("run_id"), time.time()
        if typ == "run_start":
            self.runs[rid] = {"t0": e.get("t_exec_host") or e["t_host"], "chip": e.get("chip"),
                              "sha": e.get("sha256", "")[:12], "kind": e.get("run_kind", ""), "strace": 0, "sar": 0,
                              "pcap_window": 0, "line": "", "lag": 0.0, "t": 0.0}
            print(f"[{e.get('chip')} {e.get('sha256', '')[:12]}] bắt đầu ({e.get('run_kind')})", flush=True)
            return
        r = self.runs.get(rid)
        if r is None:
            return
        if typ in ("strace", "sar", "pcap_window"):
            r[typ] += 1
            r["t"] = e["t_host"] - r["t0"]
            r["lag"] = now - e["t_host"]
            if typ == "strace":
                r["line"] = e["line"][:90]
        elif typ == "run_end":
            print(f"[{r['chip']} {r['sha']}] xong: strace {r['strace']} dòng, sar {r['sar']} giây, pcap "
                  f"{r['pcap_window']} cửa sổ, đối chiếu pha 2: {e.get('verified')}", flush=True)
            del self.runs[rid]
            return
        if now - self.last >= 1.0:
            self.last = now
            for x in self.runs.values():
                print(f"  [{x['chip']} {x['sha']}] +{x['t']:5.1f} s  strace {x['strace']:6}  sar {x['sar']:4}  "
                      f"pcap {x['pcap_window']:5}  trễ tới tay {x['lag']:.2f} s  │ {x['line']}", flush=True)


async def read_stdin(feed):
    """stdin đọc bằng 1 luồng phụ: connect_read_pipe không chạy với stdin trên Windows (ProactorEventLoop)."""
    loop = asyncio.get_running_loop()
    while True:
        raw = await loop.run_in_executor(None, sys.stdin.buffer.readline)
        if not raw:
            return
        feed.line(raw)


async def serve_conn(reader, writer, feed):
    """1 kết nối của sandbox (mỗi bộ đọc realtime 1 kết nối). Giữ writer tới khi đọc xong: Python 3.13+ đóng kết nối
    khi StreamWriter bị thu dọn (bỏ writer đi là sandbox nhận BrokenPipe ngay)."""
    feed.audit.conns += 1
    try:
        await read_stream(reader, feed)
    finally:
        feed.audit.conns -= 1
        writer.close()


async def read_stream(reader, feed):
    while True:
        raw = await reader.readline()
        if not raw:
            return
        feed.line(raw)


async def raw_async(a):
    os.makedirs(R.OUT, exist_ok=True)
    view = RawView(Audit("raw", a.listen or ("file" if a.files else "stdin")))
    stop = asyncio.Event()
    asyncio.create_task(status_loop(view.audit, stop))
    if a.listen:
        host, port = a.listen.rsplit(":", 1)
        srv = await asyncio.start_server(lambda r, w: serve_conn(r, w, view), host, int(port))
        print(f"live --raw: chờ NDJSON tại {a.listen}", flush=True)
        async with srv:
            await srv.serve_forever()
    elif a.files:
        for f in a.files:
            with open(f, "rb") as fh:
                for raw in fh:
                    view.line(raw)
    else:
        await read_stdin(view)


async def main_async(a):
    if a.raw:
        return await raw_async(a)
    scorer = R.Scorer(a.task, a.time_model, a.model_dir)
    pipe = R.Pipeline(scorer, list(scorer.alpha))
    feed = Feed(pipe, Audit(a.task, a.listen or ("file" if a.files else "stdin")))
    os.makedirs(R.OUT, exist_ok=True)
    path = os.path.join(R.OUT, f"live_{time.strftime('%Y%m%d_%H%M%S')}.jsonl")
    stop = asyncio.Event()
    with open(path, "w", encoding="utf-8") as out:
        work = asyncio.create_task(pipe.run(10 ** 9, 0))
        show = asyncio.create_task(printer(pipe, feed, out, stop))
        asyncio.create_task(status_loop(feed.audit, stop))
        print(f"live: mô hình {a.task}, luật {list(scorer.alpha)}; ghi {path}", flush=True)
        if a.listen:
            host, port = a.listen.rsplit(":", 1)
            srv = await asyncio.start_server(lambda r, w: serve_conn(r, w, feed), host, int(port))
            print(f"live: chờ sandbox đẩy NDJSON tới {a.listen} (Ctrl-C để dừng)", flush=True)
            async with srv:
                await srv.serve_forever()
        elif a.files:
            for f in a.files:
                with open(f, "rb") as fh:
                    for raw in fh:
                        feed.line(raw)
                await asyncio.sleep(0)
        else:
            await read_stdin(feed)
        stop.set()
        await show
        work.cancel()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("files", nargs="*", help="edge.ndjson đã có; không ghi thì đọc stdin")
    ap.add_argument("--listen", default="", help="host:port nhận NDJSON qua TCP (RT_EDGE của sandbox)")
    ap.add_argument("--task", default="malfam", choices=("malfam", "mirai"))
    ap.add_argument("--time-model", default="U", choices=P.TIME_MODELS)
    ap.add_argument("--model-dir", default=None, help="thư mục bundle khác (VD outputs/models/shortcut/bo100_nosar, "
                    "luật không sar của E11 / D19); mặc định mô hình E9 outputs/models/stream")
    ap.add_argument("--raw", action="store_true", help="chỉ xem dữ liệu sống đổ về, không chấm bằng mô hình")
    a = ap.parse_args()
    try:
        asyncio.run(main_async(a))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
