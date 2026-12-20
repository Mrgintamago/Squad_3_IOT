"""
Kiểm tra miền giá trị (value domain) của MỌI cột trong 12 tệp parquet: 3 nguồn (strace, sar, pcap) x 4 kiến trúc.

Mục đích: trả lời bằng số cho câu hỏi "cột này là gì, nhận giá trị gì, phân bố ra sao, có nhất quán giữa các kiến
trúc không", và cung cấp lát cắt cho 23 cột strace bị cắt cụt tên. Chỉ đọc dữ liệu thô, không học mô hình.

Mỗi cột (theo từng tệp):
    kiểu dữ liệu; số dòng; số ô thiếu (NULL); số ô NaN và vô cực (cột số thực); min, max, trung bình, độ lệch chuẩn
    (chia N); phân vị 1 / 50 / 99 (xấp xỉ, DuckDB approx_quantile); số giá trị khác nhau (xấp xỉ); tỉ lệ ô bằng 0;
    cột có toàn giá trị nguyên không; số Hash có ít nhất một giá trị khác 0.
    Cột chuỗi: số giá trị khác nhau và tối đa 5 giá trị mẫu.
    Mô tả, danh sách kiến trúc, nguồn tham khảo lấy từ description.xlsx của tác giả bộ dữ liệu (nếu có).

Đầu ra outputs/results/offline/domain/:
    columns.csv       một dòng cho mỗi (nguồn, kiến trúc, cột)
    cross_arch.csv    cột số có ở ít nhất 2 kiến trúc: min / trung vị / max của từng kiến trúc đặt cạnh nhau
    truncated_23.csv  lát cắt 23 cột strace bị cắt cụt tên: miền giá trị, số dòng khác 0, các Hash có giá trị khác 0
                      (nhãn, độ dài bản ghi, vị trí dòng khác 0 tính từ cuối bản ghi), tên lời gọi đầy đủ có thể
    summary.json      số cột theo nguồn x kiến trúc, tóm tắt 23 cột

Chạy (từ src/):  python -m offline.exp_domain      hoặc      python run_offline.py --steps domain
"""

import json
import os
import re
import time

import duckdb
import pandas as pd
import pyarrow.parquet as pq

import config as cfg
from offline import features as F

EXP = "domain"
OUT_DIR = os.path.join(cfg.OFFLINE_RESULTS_DIR, EXP)
SOURCES = ("strace", "sar", "pcap")
META = ("Hash", "MalwareFamily", "Arch")
NUM_PREFIX = ("int", "uint", "float", "double", "decimal")
CHUNK = 40   # số cột mỗi truy vấn tổng hợp


def _q(name: str) -> str:
    return '"' + name.replace('"', '""') + '"'


def _description() -> dict:
    """{(nguồn, tên cột chuẩn hóa mẫu): (mô tả, kiến trúc, nguồn tham khảo)} từ description.xlsx."""
    out = {}
    xls = pd.ExcelFile(cfg.DESCRIPTION_XLSX_PATH)
    for src in SOURCES:
        raw = pd.read_excel(xls, src, header=None).iloc[:, :4]
        raw.columns = ["feature", "description", "arch", "reference"]
        raw = raw[raw["feature"].notna() & (raw["feature"].astype(str) != "Feature")]
        for _, r in raw.iterrows():
            out[(src, str(r["feature"]).strip())] = (r["description"], r["arch"], r["reference"])
    return out


def _desc_key(src: str, col: str) -> str:
    """sar mô tả theo mẫu: cpu-load[3].usr -> cpu-load[<number>].usr."""
    return re.sub(r"\[\d+\]", "[<number>]", col) if src == "sar" else col


def _numeric_stats(con, path: str, cols: list, types: dict) -> list:
    rows = []
    src = f"read_parquet('{path}')"
    for i in range(0, len(cols), CHUNK):
        part = cols[i:i + CHUNK]
        sel = ["count(*) AS n_rows"]
        for j, c in enumerate(part):
            q = _q(c)
            is_float = types[c].startswith(("float", "double"))
            v = f"(CASE WHEN isnan({q}) OR isinf({q}) THEN NULL ELSE {q} END)" if is_float else q
            sel += [f"count({q}) AS nn_{j}",
                    (f"sum(CASE WHEN isnan({q}) THEN 1 ELSE 0 END) AS nan_{j}" if is_float else f"0 AS nan_{j}"),
                    (f"sum(CASE WHEN isinf({q}) THEN 1 ELSE 0 END) AS inf_{j}" if is_float else f"0 AS inf_{j}"),
                    f"min({v}) AS mn_{j}", f"max({v}) AS mx_{j}", f"avg({v}) AS mean_{j}",
                    f"stddev_pop({v}) AS std_{j}",
                    f"approx_quantile({v}, [0.01, 0.5, 0.99]) AS q_{j}",
                    f"approx_count_distinct({v}) AS nd_{j}",
                    f"sum(CASE WHEN {v} = 0 THEN 1 ELSE 0 END) AS z_{j}",
                    (f"bool_and({v} = floor({v})) AS int_{j}" if is_float else f"TRUE AS int_{j}")]
        rec = con.sql(f"SELECT {', '.join(sel)} FROM {src}").df().iloc[0].to_dict()
        # số Hash có giá trị khác 0
        hz = ", ".join(f"max(CASE WHEN {_q(c)} <> 0 THEN 1 ELSE 0 END) AS h_{j}" for j, c in enumerate(part))
        hz_sel = ", ".join(f"sum(h_{j}) AS h_{j}" for j in range(len(part)))
        hrec = dict(zip([f"h_{j}" for j in range(len(part))],
                        con.sql(f"SELECT {hz_sel} FROM (SELECT Hash, {hz} FROM {src} GROUP BY Hash)").fetchone()))
        for j, c in enumerate(part):
            q = rec[f"q_{j}"]
            q = list(q) if q is not None and not isinstance(q, float) and len(q) == 3 else [None, None, None]
            n_rows, nn = rec["n_rows"], rec[f"nn_{j}"]
            rows.append({"column": c, "dtype": types[c], "n_rows": n_rows, "n_null": n_rows - nn,
                         "n_nan": rec[f"nan_{j}"], "n_inf": rec[f"inf_{j}"], "min": rec[f"mn_{j}"],
                         "max": rec[f"mx_{j}"], "mean": rec[f"mean_{j}"], "std": rec[f"std_{j}"],
                         "p01": q[0], "p50": q[1], "p99": q[2], "n_distinct_approx": rec[f"nd_{j}"],
                         "share_zero": (rec[f"z_{j}"] or 0) / n_rows if n_rows else None,
                         "integer_valued": rec[f"int_{j}"], "n_hash_nonzero": hrec[f"h_{j}"]})
    return rows


def _string_stats(con, path: str, cols: list, types: dict) -> list:
    rows = []
    src = f"read_parquet('{path}')"
    for c in cols:
        q = _q(c)
        n_rows, nn, nd = con.sql(f"SELECT count(*), count({q}), approx_count_distinct({q}) FROM {src}").fetchone()
        sample = [x[0] for x in con.sql(f"SELECT DISTINCT {q} FROM {src} WHERE {q} IS NOT NULL LIMIT 5").fetchall()]
        rows.append({"column": c, "dtype": types[c], "n_rows": n_rows, "n_null": n_rows - nn,
                     "n_distinct_approx": nd, "sample_values": " | ".join(map(str, sample))})
    return rows


def _truncated_slice(con, col_df: pd.DataFrame) -> pd.DataFrame:
    """23 cột strace bị cắt cụt: thêm vị trí các dòng khác 0 trong bản ghi của Hash và tên đầy đủ có thể."""
    trunc = F.truncated_calls()
    out = []
    for arch in cfg.ARCHITECTURES:
        path = cfg.get_arch_paths(arch)["strace"]
        names = pq.ParquetFile(path).schema_arrow.names
        present = [c for c in trunc if c in names]
        full_names = [c[len(cfg.STRACE_CALL_PREFIX):] for c in names
                      if c.startswith(cfg.STRACE_CALL_PREFIX) and c not in trunc]
        for c in present:
            q = _q(c)
            hits = con.sql(f"""
                WITH r AS (SELECT Hash, MalwareFamily, file_row_number rn, {q} v
                           FROM read_parquet('{path}', file_row_number=true)),
                     b AS (SELECT Hash, min(rn) r0, max(rn) r1 FROM r GROUP BY Hash)
                SELECT r.Hash, any_value(r.MalwareFamily) AS lab, count(*) AS n_rows_nonzero,
                       min(b.r1 - r.rn) AS rows_from_end, any_value(b.r1 - b.r0 + 1) AS record_length
                FROM r JOIN b USING (Hash) WHERE r.v <> 0 GROUP BY r.Hash""").df()
            stem = c[len(cfg.STRACE_CALL_PREFIX):]
            cand = [n for n in full_names if n.startswith(stem)]
            st = col_df[(col_df["source"] == "strace") & (col_df["arch"] == arch) & (col_df["column"] == c)].iloc[0]
            out.append({"column": c, "arch": arch, "description": st["description"],
                        "min": st["min"], "max": st["max"], "n_null": st["n_null"], "n_rows": st["n_rows"],
                        "n_rows_nonzero": int(hits["n_rows_nonzero"].sum()) if len(hits) else 0,
                        "n_hash_nonzero": len(hits),
                        "labels": "; ".join(f"{h[:8]}:{lab}" for h, lab in zip(hits["Hash"], hits["lab"])),
                        "rows_from_end": "; ".join(map(str, hits["rows_from_end"].tolist())),
                        "record_length": "; ".join(map(str, hits["record_length"].tolist())),
                        "all_nonzero_in_last_row": bool(len(hits) and (hits["rows_from_end"] == 0).all()
                                                        and (hits["n_rows_nonzero"] == 1).all()),
                        "n_candidates": len(cand),
                        "candidate_full_names": ", ".join(cand) if len(cand) <= 6 else ", ".join(cand[:6]) + ", …"})
    return pd.DataFrame(out)


def run() -> dict:
    t0 = time.time()
    os.makedirs(OUT_DIR, exist_ok=True)
    con = duckdb.connect()
    con.sql(f"SET threads={os.cpu_count() or 4}")
    desc = _description()
    rows = []
    for src in SOURCES:
        for arch in cfg.ARCHITECTURES:
            path = cfg.get_arch_paths(arch)[src]
            types = {f.name: str(f.type) for f in pq.ParquetFile(path).schema_arrow}
            num = [c for c, t in types.items() if c not in META and t.startswith(NUM_PREFIX)]
            txt = [c for c, t in types.items() if c not in META and not t.startswith(NUM_PREFIX)]
            for r in _numeric_stats(con, path, num, types) + _string_stats(con, path, txt, types):
                d = desc.get((src, _desc_key(src, r["column"])), (None, None, None))
                rows.append({"source": src, "arch": arch, **r, "description": d[0],
                             "desc_arch": d[1], "desc_reference": d[2]})
            print(f"[domain] {src} {arch}: {len(num)} cột số, {len(txt)} cột chuỗi ({time.time() - t0:.0f}s)")
    col_df = pd.DataFrame(rows)
    col_df.to_csv(os.path.join(OUT_DIR, "columns.csv"), index=False)

    num_df = col_df[col_df["dtype"].str.startswith(NUM_PREFIX)]
    wide = num_df.pivot_table(index=["source", "column"], columns="arch", values=["min", "p50", "max"],
                              aggfunc="first")
    wide.columns = [f"{s}_{a}" for s, a in wide.columns]
    wide["n_arch"] = num_df.groupby(["source", "column"])["arch"].nunique()
    wide = wide[wide["n_arch"] >= 2].reset_index()
    wide.to_csv(os.path.join(OUT_DIR, "cross_arch.csv"), index=False)

    tr = _truncated_slice(con, col_df)
    tr.to_csv(os.path.join(OUT_DIR, "truncated_23.csv"), index=False)

    count = (col_df.assign(kind=col_df["dtype"].str.startswith(NUM_PREFIX).map({True: "số", False: "chuỗi"}))
             .groupby(["source", "arch", "kind"]).size().unstack(fill_value=0))
    summary = {
        "n_columns": {f"{s}/{a}": {k: int(v) for k, v in r.items()} for (s, a), r in count.iterrows()},
        "truncated": {"n_columns": int(tr["column"].nunique()), "n_column_arch_pairs": len(tr),
                      "value_range": [float(tr["min"].min()), float(tr["max"].max())],
                      "n_rows_nonzero": int(tr["n_rows_nonzero"].sum()),
                      "n_rows_total_in_files": int(tr.drop_duplicates("arch")["n_rows"].sum()),
                      "n_hash_nonzero": int(tr["n_hash_nonzero"].sum()),
                      "all_in_last_row": bool(tr.loc[tr["n_hash_nonzero"] > 0, "all_nonzero_in_last_row"].all()),
                      "n_unique_full_name": int((tr["n_candidates"] == 1).sum())},
        "seconds": round(time.time() - t0, 1),
    }
    with open(os.path.join(OUT_DIR, "summary.json"), "w", encoding="utf-8") as f:
        json.dump(summary, f, ensure_ascii=False, indent=1)
    print(f"[domain] xong: {len(col_df)} cột, {time.time() - t0:.0f}s -> {OUT_DIR}")
    return summary


if __name__ == "__main__":
    run()
