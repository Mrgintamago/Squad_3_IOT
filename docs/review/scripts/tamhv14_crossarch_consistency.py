"""
Bước 7 của rà soát báo cáo: hợp cột của 4 kiến trúc - cùng tên cột có cùng nghĩa và cùng miền giá trị không.

Tệp này thuộc phần rà soát báo cáo (docs/review), KHÔNG phải một bước của pipeline chung (run_offline.py). Chỉ đọc dữ
liệu thô, feature_meta.json của bảng đặc trưng (outputs/cache) và kết quả có sẵn (tamhv14_domain, select, explain);
không học mô hình, không đổi đặc trưng.

Xem mỗi nguồn s trên kiến trúc a là một tập tên cột C_a^s. Bảng đầu vào dùng hợp U^s = ∪_a C_a^s; cột có ở cả 4 kiến
trúc là giao I^s = ∩_a C_a^s. Ghép theo tên chỉ đúng khi hai điều kiện đều thỏa:
    (1) cùng tên thì cùng nghĩa (cùng đại lượng, cùng đối tượng đo) ở mọi kiến trúc;
    (2) cùng miền giá trị (cùng kiểu, cùng đơn vị, khoảng giá trị so sánh được).
Script kiểm (1) và (2) cho từng nguồn:
    strace  tên cột = tên lời gọi sau chuẩn hóa (bước 5), giá trị = số lần gọi trong cửa sổ 20 lời gọi.
    pcap    tên cột do bộ chuyển đổi trên máy chủ sinh, không phụ thuộc kiến trúc của máy ảo.
    sar     tên cột do sadf (sysstat) sinh. Cột vô hướng (vd memory.memfree) chỉ một đại lượng của cả máy. Cột theo chỉ
            số (vd network.net-dev[1].rxpck) chỉ một THIẾT BỊ theo thứ tự liệt kê; thiết bị nào thì do cột định danh
            cùng nhóm cho biết (iface, intr, disk-device, filesystem, cpu, line, number). Script đọc cột định danh ở
            từng kiến trúc để biết cùng chỉ số có cùng thiết bị không.

Đầu ra docs/review/tamhv14_crossarch/:
    tamhv14_sets.csv            |C_a^s| từng kiến trúc, |U^s|, |I^s| cho strace (tên chung), sar, pcap
    tamhv14_sar_identity.csv    mỗi (nhóm có chỉ số, chỉ số k, kiến trúc): giá trị cột định danh và số Hash mỗi giá trị;
                                trạng thái: chỉ có ở 1 kiến trúc / khớp / lệch giữa kiến trúc, kèm số Hash có
                                thiết bị khác ở cùng chỉ số trong cùng kiến trúc
    tamhv14_sar_columns.csv     mỗi cột sar số trong U^sar: nhóm, chỉ số, trường, có ở kiến trúc nào, thuộc I không,
                                là cột định danh không, trạng thái nghĩa (vô hướng / chỉ số khớp / chỉ số lệch / ...)
    tamhv14_domain_cross.csv    mỗi cột số có ở >= 2 kiến trúc (3 nguồn): p01, p50, p99, max, có nguyên không theo
                                kiến trúc; cờ "khoảng [p01, p99] của hai kiến trúc không giao nhau"
    tamhv14_model_usage.csv     đặc trưng sar trong 100 đặc trưng của mô hình gọn K* và trong 50 đặc trưng SHAP cao nhất
                                của LightGBM đầy đủ: thuộc loại cột sar nào
    tamhv14_summary.json

Chạy (từ gốc repo, cần outputs/cache/feature_meta.json và docs/review/tamhv14_domain):
    python docs/review/scripts/tamhv14_crossarch_consistency.py
"""

import json
import os
import re
import sys
import time

import duckdb
import pandas as pd
import pyarrow.parquet as pq

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "src"))

import config as cfg  # noqa: E402
from offline import features as F  # noqa: E402

OUT_DIR = os.path.join(ROOT, "docs", "review", "tamhv14_crossarch")
PFX = "tamhv14_"   # quy ước: mọi tệp code / đầu ra của phần rà soát này có tiền tố tamhv14
DOMAIN = os.path.join(ROOT, "docs", "review", "tamhv14_domain", "tamhv14_columns.csv")
SELECTED = os.path.join(cfg.OFFLINE_RESULTS_DIR, "select", "selected_features.json")
SHAP_TOP = os.path.join(cfg.OFFLINE_RESULTS_DIR, "explain", "global_top.csv")
N_SHAP_TOP = 50
ARCHS = cfg.ARCHITECTURES
# Nhóm sar có chỉ số -> trường định danh thiết bị của nhóm đó
IDENTITY = {"interrupts": "intr", "network.net-dev": "iface", "network.net-edev": "iface", "disk": "disk-device",
            "filesystems": "filesystem", "cpu-load": "cpu", "network.softnet": "cpu",
            "power-management.cpu-frequency": "number", "serial": "line"}
_IDX = re.compile(r"^(?P<group>.+?)\[(?P<k>\d+)\]\.(?P<field>.+)$")


def _q(name: str) -> str:
    return '"' + name.replace('"', '""') + '"'


def _save(df, name):
    df.to_csv(os.path.join(OUT_DIR, PFX + name), index=False)


def _parse(col: str):
    m = _IDX.match(col)
    if not m:
        return col.split(".")[0], None, col
    return m["group"], int(m["k"]), m["field"]


def _sar_raw() -> dict:
    """Tên cột sar số theo tên gốc (như features._full_sar: cột số, bỏ interval) của từng kiến trúc."""
    return {a: F._numeric_cols(cfg.get_arch_paths(a)["sar"], exclude=("interval",)) for a in ARCHS}


def _sets(meta: dict) -> pd.DataFrame:
    pcap = {a: [c for c in F._numeric_cols(cfg.get_arch_paths(a)["pcap"])] for a in ARCHS}
    srcs = {"strace (tên chung)": meta["strace_sem"], "sar (tên gốc)": _sar_raw(), "pcap": pcap}
    rows = []
    for s, by_arch in srcs.items():
        sets = {a: set(by_arch[a]) for a in ARCHS}
        rows.append({"nguon": s, **{a: len(sets[a]) for a in ARCHS},
                     "hop_U": len(set.union(*sets.values())), "giao_I": len(set.intersection(*sets.values()))})
    return pd.DataFrame(rows)


def _identity(con, meta: dict) -> pd.DataFrame:
    """Giá trị cột định danh của từng (nhóm, chỉ số) ở từng kiến trúc, đọc từ sar.parquet."""
    rows = []
    for a in ARCHS:
        path = cfg.get_arch_paths(a)["sar"]
        names = pq.ParquetFile(path).schema_arrow.names
        for col in names:
            g, k, f = _parse(col)
            if k is None or IDENTITY.get(g) != f:
                continue
            df = con.sql(f"SELECT CAST({_q(col)} AS VARCHAR) AS v, count(DISTINCT Hash) AS n "
                         f"FROM read_parquet('{path}') GROUP BY 1 ORDER BY n DESC").df()
            for r in df.itertuples():
                rows.append({"nhom": g, "chi_so": k, "kien_truc": a, "cot_dinh_danh": col,
                             "gia_tri": r.v, "so_hash": int(r.n)})
    return pd.DataFrame(rows)


def _identity_status(ident: pd.DataFrame) -> pd.DataFrame:
    """Trạng thái của từng (nhóm, chỉ số). Giá trị chính của 1 kiến trúc = giá trị định danh của nhiều Hash nhất (bỏ ô
    trống). Trạng thái: chỉ có ở 1 kiến trúc / khớp / lệch giữa kiến trúc; cột riêng ghi khi trong 1 kiến trúc có Hash
    mang giá trị khác giá trị chính (thiết bị đổi thứ tự ở một số lần chạy)."""
    out = []
    ident = ident[ident["gia_tri"].notna() & (ident["gia_tri"].astype(str).str.lower() != "nan")]
    for (g, k), sub in ident.groupby(["nhom", "chi_so"]):
        main = sub.sort_values("so_hash", ascending=False).groupby("kien_truc").first()["gia_tri"]
        archs = sorted(main.index, key=ARCHS.index)
        minority = {a: int(sub[(sub["kien_truc"] == a) & (sub["gia_tri"] != main[a])]["so_hash"].sum()) for a in archs}
        if len(archs) == 1:
            st = "chỉ có ở 1 kiến trúc"
        elif main.nunique() > 1:
            st = "lệch giữa kiến trúc"
        else:
            st = "khớp"
        out.append({"nhom": g, "chi_so": k, "trang_thai": st, "kien_truc_co": " ".join(archs),
                    "so_hash_khac_gia_tri_chinh": sum(minority.values()),
                    **{f"dinh_danh_{a}": " | ".join(f"{v} ({n})" for v, n in zip(
                        sub[sub["kien_truc"] == a]["gia_tri"], sub[sub["kien_truc"] == a]["so_hash"]))
                       for a in ARCHS}})
    return pd.DataFrame(out)


def _sar_columns(meta: dict, ident_st: pd.DataFrame) -> pd.DataFrame:
    by_arch = {a: set(v) for a, v in _sar_raw().items()}
    union, inter = set.union(*by_arch.values()), set.intersection(*by_arch.values())
    st = {(r.nhom, r.chi_so): r.trang_thai for r in ident_st.itertuples()}
    rows = []
    for col in sorted(union):
        g, k, f = _parse(col)
        if k is None:
            kind = "vô hướng"
        elif g not in IDENTITY:
            kind = "chỉ số, không có cột định danh"
        else:
            kind = "chỉ số " + st.get((g, k), "không có cột định danh ở chỉ số này")
        rows.append({"cot": col, "dac_trung_goc": "sar_" + F.clean_name(col), "nhom": g, "chi_so": k,
                     "truong": f, "la_cot_dinh_danh": k is not None and IDENTITY.get(g) == f,
                     **{a: int(col in by_arch[a]) for a in ARCHS}, "thuoc_giao": col in inter,
                     "loai": kind})
    return pd.DataFrame(rows)


def _domain_cross() -> pd.DataFrame:
    d = pd.read_csv(DOMAIN)
    d = d[d["min"].notna()]
    rows = []
    for (s, col), sub in d.groupby(["source", "column"]):
        sub = sub.set_index("arch")
        if len(sub) < 2:
            continue
        r = {"nguon": s, "cot": col, "so_kien_truc": len(sub)}
        for a in ARCHS:
            for k in ("p01", "p50", "p99", "max", "integer_valued"):
                r[f"{k}_{a}"] = sub.at[a, k] if a in sub.index else None
        lo, hi = sub["p01"].astype(float), sub["p99"].astype(float)
        r["khoang_p01_p99_khong_giao"] = bool(lo.max() > hi.min())
        r["kieu_nguyen_khac_nhau"] = sub["integer_valued"].astype(str).nunique() > 1
        rows.append(r)
    return pd.DataFrame(rows)


def _model_usage(sar_cols: pd.DataFrame) -> pd.DataFrame:
    base = dict(zip(sar_cols["dac_trung_goc"], sar_cols["loai"]))
    ident = dict(zip(sar_cols["dac_trung_goc"], sar_cols["la_cot_dinh_danh"]))
    sel = json.load(open(SELECTED, encoding="utf-8"))["selected_features"]
    shap = pd.read_csv(SHAP_TOP).sort_values("rank_shap_balanced").head(N_SHAP_TOP)["feature"].tolist()
    rows = []
    for which, feats in (("mo_hinh_gon_K100", sel), (f"shap_top{N_SHAP_TOP}_lightgbm_day_du", shap)):
        for rank, f in enumerate(feats, 1):
            src = f.split("_")[0]
            b = re.sub(r"_(mean|std|max)(_\d+)?$", "", f)
            rows.append({"danh_sach": which, "hang": rank, "dac_trung": f, "nguon": src,
                         "loai_cot_sar": base.get(b, "") if src == "sar" else "",
                         "la_cot_dinh_danh": bool(ident.get(b, False)) if src == "sar" else False})
    return pd.DataFrame(rows)


def run() -> dict:
    t0 = time.time()
    os.makedirs(OUT_DIR, exist_ok=True)
    meta = F.feature_meta()
    con = duckdb.connect()
    sets = _sets(meta)
    _save(sets, "sets.csv")
    ident = _identity(con, meta)
    ident_st = _identity_status(ident)
    _save(ident_st, "sar_identity.csv")
    sar_cols = _sar_columns(meta, ident_st)
    _save(sar_cols, "sar_columns.csv")
    dom = _domain_cross()
    _save(dom, "domain_cross.csv")
    use = _model_usage(sar_cols)
    _save(use, "model_usage.csv")

    def counts(df):
        return {k: int(v) for k, v in df["loai"].value_counts().items()}
    summ = {
        "sets": sets.to_dict(orient="records"),
        "sar_hop_theo_loai": counts(sar_cols),
        "sar_giao_theo_loai": counts(sar_cols[sar_cols["thuoc_giao"]]),
        "sar_cot_dinh_danh_trong_hop": int(sar_cols["la_cot_dinh_danh"].sum()),
        "sar_dinh_danh_theo_nhom": {g: {k: int(v) for k, v in sub["trang_thai"].value_counts().items()}
                                    for g, sub in ident_st.groupby("nhom")},
        "mien_gia_tri_khong_giao_theo_nguon": {s: f"{int(sub['khoang_p01_p99_khong_giao'].sum())}/{len(sub)}"
                                               for s, sub in dom.groupby("nguon")},
        "mien_gia_tri_kieu_nguyen_khac_theo_nguon": {s: int(sub["kieu_nguyen_khac_nhau"].sum())
                                                     for s, sub in dom.groupby("nguon")},
        "su_dung_trong_mo_hinh": {w: {k if k else "(không phải sar)": int(v)
                                      for k, v in sub["loai_cot_sar"].value_counts().items()}
                                  for w, sub in use.groupby("danh_sach")},
        "seconds": round(time.time() - t0, 1),
    }
    with open(os.path.join(OUT_DIR, PFX + "summary.json"), "w", encoding="utf-8") as f:
        json.dump(summ, f, ensure_ascii=False, indent=1, default=str)
    print(json.dumps(summ, ensure_ascii=False, indent=1, default=str))
    return summ


if __name__ == "__main__":
    run()
