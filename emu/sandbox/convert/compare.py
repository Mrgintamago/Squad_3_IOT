#!/usr/bin/env python3
"""So phân phối bảng tự thu với dataset (mặc định nhóm mã độc): PSI + KS từng cột, từng chip, từng nguồn (strace / sar / pcap).

  python compare.py [--features ~/sandbox_var/features/<tập>] [--chips arm,mips] [--out báo_cáo.md]

Tham chiếu = các dòng MalwareFamily == --label (mặc định malware = mọi họ trừ Benign / Unknown) trong dataset/<chip>/<nguồn>.parquet (đường dẫn qua src/config).
So theo DÒNG (cửa sổ / giây), không theo mẫu; tham chiếu lấy mẫu tối đa CAP dòng. Chỉ cột số có ở cả hai bảng.
PSI: 10 khoảng theo phân vị của tham chiếu (gộp mép trùng), thêm 1 khoảng riêng cho NaN/inf (Rate = inf ở cửa sổ
1 gói, cột sar thiếu = NaN) → lệch tỉ lệ thiếu cũng được tính. Ngưỡng quen dùng: < 0,1 giống; 0,1–0,25 lệch vừa;
> 0,25 lệch lớn. KS: khoảng cách lớn nhất giữa 2 hàm phân phối (chỉ giá trị hữu hạn), tự tính bằng numpy.
Cấu hình lượt chạy (ANALYSIS_DURATION, mạng giả hay cô lập, forwarder) đọc từ run.json, in kèm bảng.
"""
import argparse
import glob
import json
import os
import sys

import numpy as np
import pyarrow as pa
import pyarrow.compute as pc
import pyarrow.parquet as pq

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(REPO, "src"))
import config as cfg  # noqa: E402

SOURCES = ("strace", "sar", "pcap")
CHIPS = ("arm", "mips", "mipsel", "x86")
SKIP = {cfg.COL_HASH, cfg.COL_LABEL, cfg.COL_ARCH, "timestamp", "interval"}
EPS = 1e-4
CAP = 500_000          # số dòng tham chiếu tối đa mỗi bảng (lấy mẫu cố định seed 0)


def psi(ref, cur, bins=10):
    rf, cf = np.isfinite(ref), np.isfinite(cur)
    r, c = ref[rf], cur[cf]
    if len(r):
        edges = np.unique(np.quantile(r, np.linspace(0, 1, bins + 1)[1:-1]))
    else:
        edges = np.array([])
    rh = np.bincount(np.searchsorted(edges, r, side="right"), minlength=len(edges) + 1).astype(float)
    ch = np.bincount(np.searchsorted(edges, c, side="right"), minlength=len(edges) + 1).astype(float)
    rh = np.append(rh, (~rf).sum()) / max(len(ref), 1)
    ch = np.append(ch, (~cf).sum()) / max(len(cur), 1)
    rh, ch = np.clip(rh, EPS, None), np.clip(ch, EPS, None)
    return float(np.sum((ch - rh) * np.log(ch / rh)))


def ks(ref, cur):
    r, c = np.sort(ref[np.isfinite(ref)]), np.sort(cur[np.isfinite(cur)])
    if not len(r) or not len(c):
        return float("nan")
    x = np.concatenate([r, c])
    return float(np.max(np.abs(np.searchsorted(r, x, side="right") / len(r)
                                - np.searchsorted(c, x, side="right") / len(c))))


def numeric_cols(schema):
    return [f.name for f in schema if f.name not in SKIP and (str(f.type).startswith(("int", "uint", "double",
                                                                                       "float")))]


def keep_label(t, label):
    """label: None = mọi dòng; "malware" = mọi họ trừ Benign / Unknown; tên khác = đúng nhãn đó (Benign, Mirai...)."""
    col = t[cfg.COL_LABEL]
    if label == "malware":
        return t.filter(pc.invert(pc.is_in(col, value_set=pa.array(["Benign", "Unknown"]))))
    return t.filter(pc.equal(col, label))


def load(path, cols, label=None, cap=CAP):
    """Đọc theo row group, lọc nhãn ngay khi đọc (strace dataset ~30 triệu dòng, không đọc trọn được),
    rồi lấy mẫu ngẫu nhiên cố định tối đa `cap` dòng."""
    import pyarrow as pa
    f = pq.ParquetFile(path)
    parts = []
    for g in range(f.metadata.num_row_groups):
        t = f.read_row_group(g, columns=cols + ([cfg.COL_LABEL] if label else []))
        if label:
            t = keep_label(t, label).drop([cfg.COL_LABEL])
        parts.append(t)
    t = pa.concat_tables(parts)
    n = t.num_rows
    if n > cap:
        t = t.take(np.sort(np.random.default_rng(0).choice(n, cap, replace=False)))
    return {c: t[c].to_numpy(zero_copy_only=False).astype(float) for c in cols}, n


def run_configs(features_dir, chip):
    """Cấu hình các lượt góp vào bảng: đọc run.json qua cột Hash của bảng tự thu."""
    hashes = set()
    for src in SOURCES:
        p = os.path.join(features_dir, chip, f"{src}.parquet")
        if os.path.isfile(p):
            hashes |= set(pq.read_table(p, columns=[cfg.COL_HASH])[cfg.COL_HASH].to_pylist())
    var = os.path.abspath(features_dir)
    while var != "/" and not os.path.isdir(os.path.join(var, "runs")):
        var = os.path.dirname(var)
    base = os.path.basename(os.path.abspath(features_dir))
    want = base[1:] if base.startswith("_") else ""      # tên tập = thư mục features/_<tập>
    seen = {}
    for h in hashes:
        for rj in glob.glob(os.path.join(var, "runs", chip, h + "*", "run.json")):
            i = json.load(open(rj))
            if i.get("status") != "done" or (i.get("convert") or {}).get("subset", "") != want:
                continue
            key = (i.get("analysis_duration"),
                   "mạng giả" if i.get("fake_net") else "cô lập", "agent" if i.get("rt_agent") else "-")
            seen[key] = seen.get(key, 0) + 1
    return seen


def compare(features_dir, chips, top=8, label="malware"):
    out = [f"# PSI / KS: `{features_dir}` so với {label} của dataset", ""]
    for chip in chips:
        if not os.path.isdir(os.path.join(features_dir, chip)):
            continue
        out += [f"## {chip}", ""]
        conf = run_configs(features_dir, chip)
        if conf:
            out.append("Lượt: " + "; ".join(f"{n} lượt ANALYSIS_DURATION={d} s, {net}, forwarder {ag}"
                                           for (d, net, ag), n in sorted(conf.items(), key=str)))
            out.append("")
        out += [f"| nguồn | dòng tự thu | dòng {label} | cột | PSI trung vị | cột PSI > 0,25 | KS trung vị | lệch nhất (PSI) |",
                "|---|---:|---:|---:|---:|---:|---:|---|"]
        for src in SOURCES:
            mine = os.path.join(features_dir, chip, f"{src}.parquet")
            ref = cfg.get_arch_paths(chip)[src]
            if not (os.path.isfile(mine) and os.path.isfile(ref)):
                continue
            cols = sorted(set(numeric_cols(pq.read_schema(mine))) & set(numeric_cols(pq.read_schema(ref))))
            cur, n_cur = load(mine, cols)
            base, n_ref = load(ref, cols, label)
            res = [(c, psi(base[c], cur[c]), ks(base[c], cur[c])) for c in cols]
            p = np.array([r[1] for r in res])
            k = np.array([r[2] for r in res])
            worst = ", ".join(f"`{c}` {v:.2f}" for c, v, _ in sorted(res, key=lambda r: -r[1])[:top])
            out.append(f"| {src} | {n_cur} | {n_ref} | {len(cols)} | {np.median(p):.3f} | {(p > 0.25).sum()} | "
                       f"{np.nanmedian(k):.3f} | {worst} |")
        out.append("")
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    var = os.environ.get("SBX_VAR", os.path.expanduser("~/sandbox_var"))
    ap.add_argument("--features", default=os.path.join(var, "features"))
    ap.add_argument("--chips", default=",".join(CHIPS))
    ap.add_argument("--out")
    ap.add_argument("--label", default="malware",
                    help="nhóm tham chiếu trong dataset: malware (mặc định, mọi họ trừ Benign/Unknown), Mirai, Benign...")
    a = ap.parse_args()
    rep = compare(a.features, a.chips.split(","), label=a.label)
    print(rep)
    if a.out:
        open(a.out, "w", encoding="utf-8").write(rep + "\n")


if __name__ == "__main__":
    main()
