"""1 lượt chạy (runs/<chip>/<sha>/) → 3 bảng giống dataset; gộp các lượt thành features/<tập>/<chip>/*.parquet.

Luật bỏ lượt hỏng của bài báo CIC (tr. 8, mục 3.4.1), áp dụng y như vậy để tập tự thu bị lọc giống dataset:
  - thiếu 1 trong 3 file strace.log, sar.out, network.pcap (file rỗng tính là thiếu);
  - 5 dòng đầu strace.log có errno 38 (ENOSYS), "-1 EFAULT" hoặc "-1 EINTR".
Lý do bỏ ghi vào run.json (khoá "convert"), không xoá log.

Nhãn (cột Hash, MalwareFamily, Arch như dataset): Hash = SHA-256 file mẫu; MalwareFamily lấy từ
outputs/results/hash_list.csv, selftest (busybox của image) và lành tính tự build (kind benign) là "Benign", không
biết thì "Unknown" (src/ bỏ Unknown). Arch = tên chip chữ thường như dataset.

Tập (không trộn, mỗi tập 1 thư mục): features/_<tập>/<chip>/ với tập ghép từ: model-<mô hình> (lành tính tự build),
inetsim / silent (mạng giả), agent (forwarder trong máy), rt (đọc realtime), selftest + nhóm phần cứng hw<vCPU>x<số máy>.
"""
import csv
import glob
import hashlib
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


def label_of(sha, kind):
    global _labels
    if _labels is None:
        _labels = {}
        p = os.path.join(REPO, "outputs", "results", "hash_list.csv")
        if os.path.isfile(p):
            for r in csv.DictReader(open(p)):
                _labels[r["Hash"]] = r["MalwareFamily"]
    if sha in _labels:
        return _labels[sha]
    return "Benign" if kind in ("selftest", "benign") else "Unknown"


def subset(info):
    net = "silent" if (info.get("fake_net") or {}).get("silent") else "inetsim"
    # responder (giả Internet trả lời) + QEMU khác 8.2 cũ: tách tập, kẻo lượt khác điều kiện gộp chung một bảng (27/10).
    # resp-<6 hex của thông số chip đó> để mỗi lần đổi tỉ lệ là một tập; q62 = QEMU 6.2 (như CIC). Tập cũ giữ tên.
    resp = (((info.get("fake_net") or {}).get("redirect") or {}).get("responder") or {}).get(info.get("chip"))
    if resp:
        net += "+resp-" + hashlib.sha256(resp.encode()).hexdigest()[:6]
    # máy hàng xóm (gói đi ra của máy cùng đợt chép sang, net/neighbors.py, 28/10): nb-<6 hex của p chip đó>
    nb = ((info.get("fake_net") or {}).get("neighbors") or {}).get(info.get("chip"))
    if nb:
        net += "+nb-" + hashlib.sha256(nb.encode()).hexdigest()[:6]
    # DNS AAAA trả NOERROR rỗng thay vì REFUSED (29/10, net/responder.conf DNS_AAAA): tập riêng
    if (info.get("fake_net") or {}).get("dns_aaaa") == "nodata":
        net += "+dns6"
    # sysntpd trong máy: NTP_OFF tắt hẳn (30/10), NTP_LATE hoãn tới khi resolv.conf về 127.0.0.1 (31/10): tập riêng
    for key, tag in (("ntp_off", "+ntpoff"), ("ntp_late", "+ntplate")):
        if info.get("chip") in ((info.get("fake_net") or {}).get(key) or "").split():
            net += tag
    qv = re.search(r"version (\d+)\.(\d+)", " ".join((info.get("provenance") or {}).get("qemu") or []))
    if qv and qv.groups() != ("8", "2"):
        net += f"+q{qv.group(1)}{qv.group(2)}"
    parts = [p for p, on in ((net, info.get("fake_net")), ("agent", info.get("rt_agent")),
                             ("rt", info.get("realtime") and not info.get("rt_agent")),
                             ("selftest", info.get("kind") == "selftest")) if on]
    # lành tính tự build (sandbox run --benign, note "benign <mô hình>/<tên>"): chương trình LLM khác của CIC → tập riêng
    # model-<mô hình> đứng đầu như tập lành tính 24–26/10 (D7)
    if info.get("kind") == "benign":
        parts.insert(0, "model-" + ((info.get("note") or "").split(" ", 1)[-1].split("/")[0] or "?"))
    # Hash test của mô hình (D16): chạy được nhưng để riêng làm tập test kín, không gộp với tập đem phân tích
    tk = ["sealed"] if (info.get("sha256") or "").lower() in test_hashes() else []
    return "+".join(parts + tk + [hw_group(info)])


def test_hashes():
    """Hash phần test của split_offline.json (D4). Thiếu file thì dừng: không đoán, kẻo lượt test gộp vào tập phân tích."""
    global _TEST
    if _TEST is None:
        p = os.path.join(REPO, "outputs", "results", "offline", "split_offline.json")
        if not os.path.isfile(p):
            raise FileNotFoundError(f"thiếu {p} (lab đồng bộ cùng code): cần để tách lượt hash test (D16)")
        _TEST = {h.lower() for h in json.load(open(p, encoding="utf-8"))["test"]}
    return _TEST


_TEST = None


def hw_group(info):
    """Nhóm phần cứng lúc chạy, tách tập (D7): máy chủ quá tải làm máy IoT chạy chậm, lệch số syscall / sar trong 120 s.
    hw<vCPU>x<số máy IoT cùng chip>, lấy từ run.json (provenance.vcpu, dispatch.slots của chip), vd hw4x3, hw8x4."""
    vcpu = (info.get("provenance") or {}).get("vcpu") or "?"
    d = info.get("dispatch") or {}
    n = len((d.get("slots") or {}).get(info.get("chip")) or []) or d.get("max_parallel") or "?"
    return f"hw{vcpu}x{n}"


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


def since(t, t0):
    """Giây từ t0 tới t, cả hai là giờ trong ngày (qua nửa đêm vẫn đúng); trong khoảng [-12 h, 12 h)."""
    return None if t is None else (t - t0 + 43200) % 86400 - 43200


def sar_tod(ts):
    """Giờ trong ngày (giây) của cột timestamp sar ("YYYY-MM-DD HH:MM:SS", đồng hồ máy IoT như strace -tt)."""
    try:
        h, m, s = ts.split()[1].split(":")
        return int(h) * 3600 + int(m) * 60 + float(s)
    except (AttributeError, IndexError, ValueError):
        return None


def write_times(fdir, src, sha, t, t_host=None):
    """features/<src>_time.parquet: 1 dòng / dòng của <src>.parquet, cùng thứ tự — t = giây kể từ lúc chạy mẫu
    (strace / sar: từ syscall đầu, đồng hồ máy IoT; pcap: từ t_exec_host, đồng hồ Ubuntu, null nếu lượt không có);
    pcap thêm t_host = giờ gói cuối cửa sổ (epoch Ubuntu). Bảng đặc trưng giữ đúng cột dataset (D16)."""
    cols = {"Hash": pa.array([sha] * len(t), pa.string()), "t": pa.array(t, pa.float64())}
    if t_host is not None:
        cols["t_host"] = pa.array(t_host, pa.float64())
    pq.write_table(pa.table(cols), os.path.join(fdir, src + "_time.parquet"))


def convert_run(run, var, tools):
    """Chuyển 1 lượt. Trả về dict tóm tắt (cũng ghi vào run.json["convert"])."""
    info = json.load(open(os.path.join(run, "run.json")))
    chip, sha = info["chip"], info["sha256"]
    out = {"subset": subset(info)}
    reason = bad_reason(run)
    if reason or info.get("status") not in ("done", None):
        out["skipped"] = reason or f"status {info.get('status')}"
    else:
        lab = {cfg.COL_HASH: sha, cfg.COL_LABEL: label_of(sha, info.get("kind")), cfg.COL_ARCH: chip}
        out["label"] = lab[cfg.COL_LABEL]
        fdir = os.path.join(run, "features")
        os.makedirs(fdir, exist_ok=True)
        # strace
        sch = schema(chip, "strace")
        calls = [f.name[len(cfg.STRACE_CALL_PREFIX):] for f in sch if f.name.startswith(cfg.STRACE_CALL_PREFIX)]
        tod = []
        names = strace_windows.syscall_names(os.path.join(run, "strace.log"), tod)
        rows, unknown = strace_windows.windows(names, calls)
        dict_rows = [dict(zip((cfg.STRACE_CALL_PREFIX + c for c in calls), r)) for r in rows]
        pq.write_table(_table(dict_rows, sch, lab), os.path.join(fdir, "strace.parquet"))
        g0 = next((t for t in tod if t is not None), None)       # syscall đầu (execve ./exec), đồng hồ máy IoT
        write_times(fdir, "strace", sha, [None if t is None or g0 is None else since(t, g0) for t in tod])
        out["strace"] = {"syscalls": len(names), "windows": len(rows), "unknown": dict(unknown.most_common())}
        # sar
        sch = schema(chip, "sar")
        try:
            recs, ver = sar_table.records(os.path.join(run, "sar.out"), tools)
        except ValueError as e:
            # sar.out hỏng (thường trang cuối toàn byte 0): giữ strace / pcap, lượt này thiếu nguồn sar như hash
            # in_sar = 0 của dataset gốc; xoá sar.parquet cũ nếu có để không gộp nhầm
            recs = None
            out["sar"] = {"error": str(e)[:200], "rows": 0, "extra_cols": [], "missing_cols": []}
            for f in ("sar.parquet", "sar_time.parquet"):
                if os.path.isfile(os.path.join(fdir, f)):
                    os.remove(os.path.join(fdir, f))
        if recs is not None:
            names_s = {f.name for f in sch}
            extra_cols = sorted({k for r in recs for k in r} - names_s)
            missing_cols = sorted(names_s - {k for r in recs for k in r} - set(lab))
            corr = None
            if info.get("rt_agent"):
                corr = sar_agent_correction(recs, run, info, chip)
            pq.write_table(_table(recs, sch, lab), os.path.join(fdir, "sar.parquet"))
            write_times(fdir, "sar", sha, [None if g0 is None else since(sar_tod(r.get("timestamp")), g0) for r in recs])
            out["sar"] = {"sysstat": ver, "rows": len(recs), "extra_cols": extra_cols, "missing_cols": missing_cols,
                          "agent_correction": corr}
        # pcap
        sch = schema(chip, "pcap")
        skip = None
        if info.get("rt_agent"):
            n = sar_ip(chip, info)
            skip = pcap_windows.agent_skip(tuple(info["rt_agent"]["ports"]), (n["vm"], n["worker"]))
        ends = []
        win, skipped = pcap_windows.windows_of(os.path.join(run, "network.pcap"), skip, ends)
        pq.write_table(_table(win, sch, lab), os.path.join(fdir, "pcap.parquet"))
        t0 = info.get("t_exec_host")                             # tshark chạy trên Ubuntu: cùng đồng hồ với t_exec_host
        write_times(fdir, "pcap", sha, [None if t0 is None else e - t0 for e in ends], t_host=ends)
        out["pcap"] = {"windows": len(win), "agent_packets_removed": skipped}
        out["quality"] = quality(chip, out, info)
    info["convert"] = out
    json.dump(info, open(os.path.join(run, "run.json"), "w"), ensure_ascii=False, indent=1)
    return out


# Dấu vân tay hiệu năng của dataset: ARM / x86 gần như mọi hash đủ 119–120 dòng sar, không hash nào 100–118 dòng
# (MIPS / MIPSEL thì thiếu ~22 dòng là bình thường). Lượt ARM / x86 thiếu dòng = máy IoT thiếu CPU → nên chạy lại.
SAR_FULL = {"arm": 119, "x86": 119}
STEAL_MAX = 5.0   # % steal trong lượt (Windows chiếm CPU của máy ảo) quá mức này thì lượt không ổn định


def quality(chip, out, info):
    """Danh sách cờ chất lượng (rỗng = đạt). Chỉ đánh dấu, không bỏ lượt: compare / người dùng tự lọc."""
    flags = []
    rows = (out.get("sar") or {}).get("rows") or 0
    if chip in SAR_FULL and rows < SAR_FULL[chip]:
        flags.append(f"sar_thieu_dong:{rows}")
    if (info.get("host_during") or {}).get("steal_pct", 0) > STEAL_MAX:
        flags.append(f"steal:{info['host_during']['steal_pct']}")
    return flags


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
        key =(info.get("chip"), info.get("sha256"), subset(info))
        if key not in best or info.get("finished", "") >= best[key][1]:
            best[key] = (run, info.get("finished", ""))
    return [v[0] for v in best.values()]


def rebuild(var):
    """Gộp bảng từng lượt thành features/<tập>/<chip>/{strace,sar,pcap}.parquet."""
    groups = {}
    for run in latest_runs(var):
        info = json.load(open(os.path.join(run, "run.json")))
        c = info.get("convert") or {}
        if c.get("skipped") or not os.path.isfile(os.path.join(run, "features", "strace.parquet")):
            continue
        sub = c.get("subset", "")
        groups.setdefault((sub, info["chip"]), []).append(run)
    written = []
    for (sub, chip), runs in sorted(groups.items()):
        d = os.path.join(var, "features", chip) if not sub else os.path.join(var, "features", "_" + sub, chip)
        os.makedirs(d, exist_ok=True)
        for src in ("strace", "sar", "pcap"):           # mỗi nguồn gộp các lượt CÓ nguồn đó (lượt sar hỏng vẫn có strace / pcap)
            have = [r for r in sorted(runs) if os.path.isfile(os.path.join(r, "features", src + ".parquet"))]
            if have:
                pq.write_table(pa.concat_tables([pq.read_table(os.path.join(r, "features", src + ".parquet"))
                                                 for r in have]), os.path.join(d, src + ".parquet"))
            # file giờ cùng thứ tự: chỉ gộp khi mọi lượt có (lượt convert trước 28/10 thì chưa) → không lệch dòng
            gio = [os.path.join(r, "features", src + "_time.parquet") for r in have]
            if have and all(os.path.isfile(f) for f in gio):
                pq.write_table(pa.concat_tables([pq.read_table(f) for f in gio]), os.path.join(d, src + "_time.parquet"))
            elif os.path.isfile(os.path.join(d, src + "_time.parquet")):
                os.remove(os.path.join(d, src + "_time.parquet"))
        written.append((d, len(runs)))
    return written
