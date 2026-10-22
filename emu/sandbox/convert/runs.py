"""1 lượt chạy (runs/<chip>/<sha>/) → 3 bảng giống dataset; gộp các lượt thành features/<tập>/<chip>/*.parquet.

Luật bỏ lượt hỏng của bài báo CIC (tr. 8, mục 3.4.1), áp dụng y như vậy để tập tự thu bị lọc giống dataset:
  - thiếu 1 trong 3 file strace.log, sar.out, network.pcap (file rỗng tính là thiếu);
  - 5 dòng đầu strace.log có errno 38 (ENOSYS), "-1 EFAULT" hoặc "-1 EINTR".
Lý do bỏ ghi vào run.json (khoá "convert"), không xoá log.

Nhãn (cột Hash, MalwareFamily, Arch như dataset): Hash = SHA-256 file mẫu; MalwareFamily lấy từ
outputs/results/hash_list.csv, file lành tính tự build (benign/build.sh → manifest.tsv) và selftest (busybox của
image) là "Benign", không biết thì "Unknown" (src/ bỏ Unknown). Arch = tên chip chữ thường như dataset.

Tập (không trộn, mỗi tập 1 thư mục): lượt sạch (cô lập, không forwarder trong máy, mẫu thật) → features/<chip>/;
lượt khác → features/_<tập>/<chip>/ với tập ghép từ: inetsim (mạng giả), agent (forwarder trong máy), selftest, bench.
"""
import csv
import glob
import json
import os
import re
import sys

import pyarrow as pa
import pyarrow.parquet as pq

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(REPO, "src"))
import config as cfg  # noqa: E402  (tên cột nhãn của src/)
import pcap_windows  # noqa: E402
import sar_agent  # noqa: E402
import sar_table  # noqa: E402
import strace_windows  # noqa: E402

CHIPS = ["arm", "mips", "mipsel", "x86"]
NEED = ["strace.log", "sar.out", "network.pcap"]
BAD_HEAD = re.compile(r"\bENOSYS\b|errno 38|= -1 EFAULT\b|= -1 EINTR\b")
AGENT_IFACES = {"arm": ("eth1", "br-lan"), "mips": ("eth0", "br-lan"), "mipsel": ("eth0", "br-lan"),
                "x86": ("eth0", "br-lan")}


def schema(chip, source):
    doc = json.load(open(os.path.join(HERE, "schema", f"{chip}_{source}.json")))
    return pa.schema([pa.field(n, pa.type_for_alias(t)) for n, t in doc["columns"]])


def bad_reason(run):
    """Lý do bỏ lượt theo luật bài báo, hoặc None."""
    miss = [f for f in NEED if not os.path.isfile(os.path.join(run, f)) or os.path.getsize(os.path.join(run, f)) == 0]
    if miss:
        return "thiếu " + ", ".join(miss)
    with open(os.path.join(run, "strace.log"), errors="replace") as f:
        head = [next(f, "") for _ in range(5)]
    for i, ln in enumerate(head, 1):
        m = BAD_HEAD.search(ln)
        if m:
            return f"strace.log dòng {i} có {m.group(0).strip()}"
    return None


_labels = None


PAPER_MODEL = "gpt-4.1-mini"     # mô hình bài báo dùng sinh lành tính; mô hình khác → tập riêng (subset)
_models = {}


def label_of(sha, kind, var):
    global _labels
    if _labels is None:
        _labels = {}
        p = os.path.join(REPO, "outputs", "results", "hash_list.csv")
        if os.path.isfile(p):
            for r in csv.DictReader(open(p)):
                _labels[r["Hash"]] = r["MalwareFamily"]
        for m in glob.glob(os.path.join(var, "benign", "*", "manifest.tsv")):
            for r in csv.DictReader(open(m), delimiter="\t"):
                _labels.setdefault(r["sha256"], r.get("label") or "Benign")
                if r.get("model"):
                    _models[r["sha256"]] = r["model"]
    if sha in _labels:
        return _labels[sha]
    return "Benign" if kind in ("selftest", "bench") else "Unknown"


def subset(info):
    model = _models.get(info.get("sha256"))
    parts = [f"model-{model}"] if model and model != PAPER_MODEL else []
    parts += [p for p, on in (("inetsim", info.get("fake_net")), ("agent", info.get("rt_agent")),
                             ("selftest", info.get("kind") == "selftest"), ("bench", info.get("kind") == "bench")) if on]
    return "+".join(parts)


def _table(rows, sch, extra):
    """rows: list dict theo tên cột (thiếu cột = null); ép đúng kiểu từng cột của dataset."""
    cols = []
    for fld in sch:
        vals = [r.get(fld.name) for r in rows] if fld.name not in extra else [extra[fld.name]] * len(rows)
        if pa.types.is_string(fld.type):
            vals = [None if v is None else str(v) for v in vals]
        elif pa.types.is_integer(fld.type):
            vals = [None if v is None or (isinstance(v, float) and v != v) else int(v) for v in vals]
        else:
            vals = [None if v is None else float(v) for v in vals]
        cols.append(pa.array(vals, type=fld.type))
    return pa.Table.from_arrays(cols, schema=sch)


def convert_run(run, var, tools):
    """Chuyển 1 lượt. Trả về dict tóm tắt (cũng ghi vào run.json["convert"])."""
    info = json.load(open(os.path.join(run, "run.json")))
    chip, sha = info["chip"], info["sha256"]
    label_of(sha, info.get("kind"), var)          # nạp nhãn + mô hình trước khi chọn tập
    out = {"subset": subset(info)}
    reason = bad_reason(run)
    if reason or info.get("status") not in ("done", None):
        out["skipped"] = reason or f"status {info.get('status')}"
    else:
        lab = {cfg.COL_HASH: sha, cfg.COL_LABEL: label_of(sha, info.get("kind"), var), cfg.COL_ARCH: chip}
        out["label"] = lab[cfg.COL_LABEL]
        fdir = os.path.join(run, "features")
        os.makedirs(fdir, exist_ok=True)
        # strace
        sch = schema(chip, "strace")
        calls = [f.name[len(cfg.STRACE_CALL_PREFIX):] for f in sch if f.name.startswith(cfg.STRACE_CALL_PREFIX)]
        names = strace_windows.syscall_names(os.path.join(run, "strace.log"))
        rows, unknown = strace_windows.windows(names, calls)
        dict_rows = [dict(zip((cfg.STRACE_CALL_PREFIX + c for c in calls), r)) for r in rows]
        pq.write_table(_table(dict_rows, sch, lab), os.path.join(fdir, "strace.parquet"))
        out["strace"] = {"syscalls": len(names), "windows": len(rows), "unknown": dict(unknown.most_common())}
        # sar
        sch = schema(chip, "sar")
        recs, ver = sar_table.records(os.path.join(run, "sar.out"), tools)
        names_s = {f.name for f in sch}
        extra_cols = sorted({k for r in recs for k in r} - names_s)
        missing_cols = sorted(names_s - {k for r in recs for k in r} - set(lab))
        corr = None
        if info.get("rt_agent"):
            corr = sar_agent_correction(recs, run, info, chip)
        pq.write_table(_table(recs, sch, lab), os.path.join(fdir, "sar.parquet"))
        out["sar"] = {"sysstat": ver, "rows": len(recs), "extra_cols": extra_cols, "missing_cols": missing_cols,
                      "agent_correction": corr}
        # pcap
        sch = schema(chip, "pcap")
        skip = None
        if info.get("rt_agent"):
            n = sar_ip(chip, info)
            skip = pcap_windows.agent_skip(tuple(info["rt_agent"]["ports"]), (n["vm"], n["worker"]))
        win, skipped = pcap_windows.windows_of(os.path.join(run, "network.pcap"), skip)
        pq.write_table(_table(win, sch, lab), os.path.join(fdir, "pcap.parquet"))
        out["pcap"] = {"windows": len(win), "agent_packets_removed": skipped}
    info["convert"] = out
    json.dump(info, open(os.path.join(run, "run.json"), "w"), ensure_ascii=False, indent=1)
    return out


def sar_ip(chip, info):
    """IP máy IoT và IP worker của lượt (từ máy đã chạy: subnet như cli/sandbox.py)."""
    sys.path.insert(0, os.path.join(os.path.dirname(HERE), "cli"))
    import sandbox as sbx
    n = sbx.subnet(info.get("slot") or chip)
    return {"vm": f"192.168.{n}.3", "worker": f"192.168.{n}.2"}


def sar_agent_correction(recs, run, info, chip):
    """Trừ lưu lượng forwarder khỏi cột mạng sar (tại chỗ), đếm theo gói thật trong network.pcap (convert/sar_agent.py)."""
    n = sar_ip(chip, info)
    return sar_agent.correct(recs, os.path.join(run, "network.pcap"), info["rt_agent"]["ports"], n["vm"], n["worker"],
                             AGENT_IFACES[chip], os.path.join(run, "sar.out"))


def latest_runs(var):
    """Mỗi (chip, sha, tập): lượt mới nhất."""
    best = {}
    for rj in sorted(glob.glob(os.path.join(var, "runs", "*", "*", "run.json"))):
        run = os.path.dirname(rj)
        try:
            info = json.load(open(rj))
        except (OSError, ValueError):
            continue
        label_of(info.get("sha256"), info.get("kind"), var)
        key = (info.get("chip"), info.get("sha256"), subset(info))
        if key not in best or info.get("finished", "") >= best[key][1]:
            best[key] = (run, info.get("finished", ""))
    return [v[0] for v in best.values()]


def rebuild(var):
    """Gộp bảng từng lượt thành features/<tập>/<chip>/{strace,sar,pcap}.parquet."""
    groups = {}
    for run in latest_runs(var):
        info = json.load(open(os.path.join(run, "run.json")))
        c = info.get("convert") or {}
        if c.get("skipped") or not all(os.path.isfile(os.path.join(run, "features", f"{x}.parquet"))
                                       for x in ("strace", "sar", "pcap")):
            continue
        sub = c.get("subset", "")
        groups.setdefault((sub, info["chip"]), []).append(run)
    written = []
    for (sub, chip), runs in sorted(groups.items()):
        d = os.path.join(var, "features", chip) if not sub else os.path.join(var, "features", "_" + sub, chip)
        os.makedirs(d, exist_ok=True)
        for src in ("strace", "sar", "pcap"):
            tabs = [pq.read_table(os.path.join(r, "features", src + ".parquet")) for r in sorted(runs)]
            pq.write_table(pa.concat_tables(tabs), os.path.join(d, src + ".parquet"))
        written.append((d, len(runs)))
    return written
