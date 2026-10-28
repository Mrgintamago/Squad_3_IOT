"""
Bảng đặc trưng 1 dòng / Hash cho pipeline offline, tính bằng DuckDB (không nạp
cả file STRACE ~30 triệu dòng vào RAM).

Khác với data_loader.py (pipeline cũ):
- std dùng CÙNG 1 quy ước cho mọi nguồn: độ lệch chuẩn tổng thể (ddof=0).
- STRACE có 2 không gian tên syscall:
    raw: giữ nguyên tên cột như file (giống pipeline cũ, gồm cả cột bị cắt cụt)
    sem: gộp biến thể giữa kiến trúc (chown32 -> chown, fstat64 -> fstat,
         rt_sigaction -> sigaction, openat -> open, set_tls -> set_thread_area...)
         và BỎ 23 cột tên bị cắt cụt mà description.xlsx ghi
         "Incomplete output due to program termination".
  Cột syscall không có ở 1 kiến trúc = syscall đó không xuất hiện -> điền 0.
  Cột SAR không có ở 1 kiến trúc (VD cpu-load[3] trên máy 1 lõi) -> để NaN.
- Có thêm bảng TIỀN TỐ (phát hiện sớm, nhân quả): thống kê chỉ trên N syscall /
  T giây / N bản ghi PCAP ĐẦU TIÊN của mỗi Hash. Hash ngắn hơn N thì dùng phần
  đã có (đúng như lúc đang quan sát), và ghi lại số dòng thực có (n_avail_*).

Mọi bảng lưu ở outputs/cache/ (không đưa lên git), mỗi DATASET_ROOT một thư mục (config.feature_cache_dir).
Tạo lại bằng build_all(force=True).
"""

import json
import os
import re
import time

import duckdb
import pandas as pd
import pyarrow.parquet as pq

import config as cfg

META_COLS = ["Hash", "Arch", "MalwareFamily"]
MODALITIES = ("sar", "pcap", "strace")

# Gộp tên syscall tương đương giữa kiến trúc (sau khi đã bỏ "_" đầu, "rt_",
# hậu tố "_time64" và hậu tố 32/64 - xem semantic_name)
_ALIASES = {
    "llseek": "lseek", "newselect": "select", "ugetrlimit": "getrlimit",
    "mmap2": "mmap", "openat": "open", "unlinkat": "unlink", "pipe2": "pipe",
    "umount2": "umount", "epoll_pwait": "epoll_wait", "inotify_init1": "inotify_init",
    "set_tls": "set_thread_area", "fstatat": "fstat", "newfstatat": "fstat",
}


def semantic_name(call_col: str) -> str:
    """'Call_<tên>' -> tên syscall đã chuẩn hóa để so được giữa ARM/MIPS/MIPSEL/x86."""
    n = call_col[len(cfg.STRACE_CALL_PREFIX):].lstrip("_")
    n = re.sub(r"^rt_", "", n)
    n = re.sub(r"_time64$", "", n)
    n = re.sub(r"(32|64)$", "", n)
    return _ALIASES.get(n, n)


def clean_name(name: str) -> str:
    """Tên cột an toàn cho LightGBM/XGBoost (chỉ chữ, số, '_')."""
    return re.sub(r"_+", "_", re.sub(r"[^0-9A-Za-z_]", "_", name)).strip("_")


def truncated_calls() -> list:
    """Cột Call_* mà description.xlsx đánh dấu là tên bị cắt do chương trình kết thúc."""
    desc = pd.read_excel(cfg.DESCRIPTION_XLSX_PATH, sheet_name="strace", header=1)
    mask = desc["Description"].astype(str).str.contains("Incomplete output", case=False)
    return sorted(desc.loc[mask, "Feature"].tolist())


def _con() -> duckdb.DuckDBPyConnection:
    con = duckdb.connect()
    con.sql(f"SET threads={os.cpu_count() or 4}")
    con.sql("SET memory_limit='10GB'")
    con.sql("SET preserve_insertion_order=false")
    return con


def _src(path: str) -> str:
    return f"read_parquet('{path}', file_row_number=true)"


def _schema(path: str) -> dict:
    sch = pq.ParquetFile(path).schema_arrow
    return {f.name: str(f.type) for f in sch}


def _numeric_cols(path: str, exclude=()) -> list:
    num = ("int", "uint", "float", "double", "decimal")
    return [c for c, t in _schema(path).items()
            if c not in META_COLS and c not in exclude and t.startswith(num)]


def _aggs(expr: str, prefix: str, guard: bool = False) -> list:
    """3 thống kê cho 1 biểu thức: mean, std (ddof=0), max.
    guard=True: coi inf/NaN là thiếu (VD PCAP 'Rate' = inf khi chia cho 0)."""
    if guard:
        d = f"CAST({expr} AS DOUBLE)"
        expr = f"(CASE WHEN isinf({d}) OR isnan({d}) THEN NULL ELSE {d} END)"
    return [f"avg({expr}) AS \"{prefix}_mean\"",
            f"stddev_pop({expr}) AS \"{prefix}_std\"",
            f"max({expr}) AS \"{prefix}_max\""]


def _sem_groups(call_cols: list, truncated: set) -> dict:
    groups = {}
    for c in call_cols:
        if c not in truncated:
            groups.setdefault(semantic_name(c), []).append(c)
    return groups


def _sem_expr(members: list) -> str:
    return "(" + " + ".join(f'coalesce("{c}", 0)' for c in members) + ")"


def _check_contiguous(con, path: str, modality: str, arch: str):
    """Mỗi Hash phải nằm liền 1 khối trong file (để cắt tiền tố theo vị trí dòng)."""
    bad = con.sql(f"""SELECT count(*) FROM (SELECT Hash, count(*) n,
                      max(file_row_number) - min(file_row_number) + 1 span
                      FROM {_src(path)} GROUP BY Hash) WHERE n <> span""").fetchone()[0]
    if bad:
        raise RuntimeError(f"{arch}/{modality}: {bad} Hash không nằm liền khối - không cắt tiền tố được")


# ----------------------------------------------------------------------
# Bảng cả lần chạy
# ----------------------------------------------------------------------
def _full_strace(con, path: str, truncated: set) -> pd.DataFrame:
    calls = [c for c in _schema(path) if c.startswith(cfg.STRACE_CALL_PREFIX)]
    sel = []
    for c in calls:
        sel += _aggs(f'"{c}"', f"strace_raw_{clean_name(c[5:])}")
    for name, members in _sem_groups(calls, truncated).items():
        sel += _aggs(_sem_expr(members), f"strace_sem_{clean_name(name)}")
    df = con.sql(f"""SELECT Hash, any_value(MalwareFamily) AS MalwareFamily, count(*) AS n_strace,
                     {', '.join(sel)} FROM {_src(path)} GROUP BY Hash""").df()
    # "Dấu vân tay" của toàn bộ bản ghi STRACE: 2 Hash trùng dấu = bản ghi giống hệt nhau
    sig = con.sql(f"""
        WITH r AS (SELECT Hash, file_row_number rn, hash(concat_ws(',', *COLUMNS('Call_.*'))) h
                   FROM {_src(path)})
        SELECT Hash, CAST(hash(list(h ORDER BY rn)) AS VARCHAR) AS strace_sig FROM r GROUP BY Hash""").df()
    return df.merge(sig, on="Hash")


def _full_sar(con, path: str) -> pd.DataFrame:
    cols = _numeric_cols(path, exclude=("interval",))
    sel = []
    for c in cols:
        sel += _aggs(f'"{c}"', f"sar_{clean_name(c)}", guard=True)
    return con.sql(f"""SELECT Hash, any_value(MalwareFamily) AS MalwareFamily, count(*) AS n_sar,
                       min(timestamp) AS sar_t0, max(timestamp) AS sar_t1, {', '.join(sel)}
                       FROM {_src(path)} GROUP BY Hash""").df()


def _full_pcap(con, path: str) -> pd.DataFrame:
    sel = []
    for c in _numeric_cols(path):
        sel += _aggs(f'"{c}"', f"pcap_{clean_name(c)}", guard=True)
    return con.sql(f"""SELECT Hash, any_value(MalwareFamily) AS MalwareFamily, count(*) AS n_pcap,
                       {', '.join(sel)} FROM {_src(path)} GROUP BY Hash""").df()


def _merge_modalities(parts: dict, arch: str) -> pd.DataFrame:
    """Outer join 3 nguồn theo Hash; nhãn lấy từ nguồn nào có."""
    out = None
    for mod, df in parts.items():
        df = df.rename(columns={"MalwareFamily": f"_label_{mod}"})
        out = df if out is None else out.merge(df, on="Hash", how="outer")
    labels = out[[f"_label_{m}" for m in parts]]
    out.insert(1, "MalwareFamily", labels.bfill(axis=1).iloc[:, 0])
    out.insert(1, "Arch", arch)
    for m in parts:
        out[f"has_{m}"] = out[f"_label_{m}"].notna()
    return out.drop(columns=[f"_label_{m}" for m in parts])


def _full_path() -> str:
    return os.path.join(cfg.feature_cache_dir(), "features_full.parquet")


def _meta_path() -> str:
    return os.path.join(cfg.feature_cache_dir(), "feature_meta.json")


def build_full(force: bool = False) -> pd.DataFrame:
    if os.path.exists(_full_path()) and not force:
        return pd.read_parquet(_full_path())
    con, truncated = _con(), set(truncated_calls())
    tables, meta = [], {"truncated_calls": sorted(truncated), "sar_cols": {}, "strace_raw": {},
                        "strace_sem": {}, "sem_members": {}}
    for arch in cfg.ARCHITECTURES:
        t = time.time()
        p = cfg.get_arch_paths(arch)
        for mod in MODALITIES:
            _check_contiguous(con, p[mod], mod, arch)
        parts = {"sar": _full_sar(con, p["sar"]), "pcap": _full_pcap(con, p["pcap"]),
                 "strace": _full_strace(con, p["strace"], truncated)}
        tables.append(_merge_modalities(parts, arch))
        calls = [c for c in _schema(p["strace"]) if c.startswith(cfg.STRACE_CALL_PREFIX)]
        groups = _sem_groups(calls, truncated)
        meta["sar_cols"][arch] = [clean_name(c) for c in _numeric_cols(p["sar"], exclude=("interval",))]
        meta["strace_raw"][arch] = [clean_name(c[5:]) for c in calls]
        meta["strace_sem"][arch] = sorted(clean_name(n) for n in groups)
        for n, members in groups.items():
            meta["sem_members"].setdefault(clean_name(n), set()).update(members)
        print(f"[features] {arch}: {len(tables[-1]):,} Hash ({time.time() - t:.0f}s)")
    full = pd.concat(tables, ignore_index=True, sort=False)
    # syscall không có cột ở 1 kiến trúc = không xuất hiện -> 0 (chỉ cho Hash có STRACE)
    st_cols = [c for c in full.columns if c.startswith("strace_") and c != "strace_sig"]
    full.loc[full["has_strace"], st_cols] = full.loc[full["has_strace"], st_cols].fillna(0)
    float_cols = full.select_dtypes("float64").columns
    full[float_cols] = full[float_cols].astype("float32")
    os.makedirs(cfg.feature_cache_dir(), exist_ok=True)
    full.to_parquet(_full_path(), index=False)
    meta["sem_members"] = {k: sorted(v) for k, v in meta["sem_members"].items()}
    with open(_meta_path(), "w", encoding="utf-8") as f:
        json.dump(meta, f, indent=1)
    return full


# ----------------------------------------------------------------------
# Bảng tiền tố (phát hiện sớm)
# ----------------------------------------------------------------------
def _prefix_dir() -> str:
    return os.path.join(cfg.feature_cache_dir(), "prefix")


def _prefix_path(modality: str, n: int) -> str:
    return os.path.join(_prefix_dir(), f"{modality}_{n}.parquet")


def _prefix_strace(con, path: str, truncated: set, grid: list) -> dict:
    calls = [c for c in _schema(path) if c.startswith(cfg.STRACE_CALL_PREFIX)]
    groups = _sem_groups(calls, truncated)
    names = {clean_name(n): _sem_expr(m) for n, m in groups.items()}
    cols = ", ".join(f'CAST({e} AS UTINYINT) AS "{n}"' for n, e in names.items())
    con.sql(f"""CREATE OR REPLACE TEMP TABLE pre AS
        WITH st AS (SELECT Hash, min(file_row_number) s FROM {_src(path)} GROUP BY Hash)
        SELECT r.Hash, r.file_row_number - st.s AS k, {cols}
        FROM {_src(path)} r JOIN st USING (Hash) WHERE r.file_row_number - st.s < {max(grid)}""")
    out = {}
    for n in grid:
        sel = []
        for name in names:
            sel += _aggs(f'"{name}"', f"strace_sem_{name}")
        out[n] = con.sql(f"""SELECT Hash, count(*) AS n_avail_strace, {', '.join(sel)}
                             FROM pre WHERE k < {n} GROUP BY Hash""").df()
    con.sql("DROP TABLE pre")
    return out


def _prefix_sar(con, path: str, grid: list) -> dict:
    cols = _numeric_cols(path, exclude=("interval",))
    sel = []
    for c in cols:
        sel += _aggs(f'"{c}"', f"sar_{clean_name(c)}", guard=True)
    con.sql(f"""CREATE OR REPLACE TEMP TABLE pre AS
        SELECT *, epoch(CAST(timestamp AS TIMESTAMP))
                  - min(epoch(CAST(timestamp AS TIMESTAMP))) OVER (PARTITION BY Hash) AS sec
        FROM read_parquet('{path}')""")
    out = {t: con.sql(f"""SELECT Hash, count(*) AS n_avail_sar, {', '.join(sel)}
                          FROM pre WHERE sec < {t} GROUP BY Hash""").df() for t in grid}
    con.sql("DROP TABLE pre")
    return out


def _prefix_pcap(con, path: str, grid: list) -> dict:
    cols = _numeric_cols(path)
    sel = []
    for c in cols:
        sel += _aggs(f'"{c}"', f"pcap_{clean_name(c)}", guard=True)
    con.sql(f"""CREATE OR REPLACE TEMP TABLE pre AS
        WITH st AS (SELECT Hash, min(file_row_number) s FROM {_src(path)} GROUP BY Hash)
        SELECT r.*, r.file_row_number - st.s AS k FROM {_src(path)} r JOIN st USING (Hash)
        WHERE r.file_row_number - st.s < {max(grid)}""")
    out = {n: con.sql(f"""SELECT Hash, count(*) AS n_avail_pcap, {', '.join(sel)}
                          FROM pre WHERE k < {n} GROUP BY Hash""").df() for n in grid}
    con.sql("DROP TABLE pre")
    return out


def build_prefix(force: bool = False):
    grids = {"strace": cfg.PREFIX_STRACE_N, "sar": cfg.PREFIX_SAR_T, "pcap": cfg.PREFIX_PCAP_N}
    todo = [m for m, g in grids.items() if force or not all(os.path.exists(_prefix_path(m, n)) for n in g)]
    if not todo:
        return
    os.makedirs(_prefix_dir(), exist_ok=True)
    con, truncated = _con(), set(truncated_calls())
    for mod in todo:
        per_n = {n: [] for n in grids[mod]}
        for arch in cfg.ARCHITECTURES:
            t = time.time()
            path = cfg.get_arch_paths(arch)[mod]
            if mod == "strace":
                res = _prefix_strace(con, path, truncated, grids[mod])
            elif mod == "sar":
                res = _prefix_sar(con, path, grids[mod])
            else:
                res = _prefix_pcap(con, path, grids[mod])
            for n, df in res.items():
                per_n[n].append(df)
            print(f"[features] tiền tố {mod} {arch} ({time.time() - t:.0f}s)")
        for n, parts in per_n.items():
            df = pd.concat(parts, ignore_index=True, sort=False)
            feat = [c for c in df.columns if c.startswith(f"{mod}_")]
            if mod == "strace":
                df[feat] = df[feat].fillna(0)
            df[feat] = df[feat].astype("float32")
            df.to_parquet(_prefix_path(mod, n), index=False)


def build_all(force: bool = False) -> pd.DataFrame:
    full = build_full(force)
    build_prefix(force)
    return full


# ----------------------------------------------------------------------
# Đọc lại
# ----------------------------------------------------------------------
def load_full() -> pd.DataFrame:
    if not os.path.exists(_full_path()):
        return build_full()
    return pd.read_parquet(_full_path())


def load_prefix(modality: str, n: int) -> pd.DataFrame:
    """Bảng tiền tố của 1 nguồn (Hash + đặc trưng + n_avail_<nguồn>)."""
    path = _prefix_path(modality, n)
    if not os.path.exists(path):
        build_prefix()
    return pd.read_parquet(path)


def feature_meta() -> dict:
    if not os.path.exists(_meta_path()):
        build_full()
    with open(_meta_path(), encoding="utf-8") as f:
        return json.load(f)


if __name__ == "__main__":
    t0 = time.time()
    df = build_all(force=True)
    print(f"[features] xong: {df.shape} trong {time.time() - t0:.0f}s -> {cfg.feature_cache_dir()}")
