"""
Bài toán (task) và nhóm đặc trưng (feature set) dùng chung cho mọi thí nghiệm.

Bài toán (đều tính trên 17.023 Hash có đủ 3 nguồn, nhãn khác Unknown):
    family  - đa lớp: Benign + các họ có >= MIN_CLASS_HASHES Hash
              (Benign, Mirai, DarkNexus, Gafgyt, Generic). Giống bài toán của repo.
    binary  - Benign vs Malware (mọi họ, kể cả họ hiếm).
    mirai   - Mirai vs Benign (chỉ 2 lớp này) - bài toán realtime T7.
    malfam  - CHỈ mã độc, phân biệt các họ (Mirai, DarkNexus, Gafgyt, Generic).
              Không dính "bẫy ngày thu thập" (Benign thu 01/2026, mã độc thu 2025).

Nhóm đặc trưng: các nguồn nối bằng "+", VD "sar+pcap+strace".
    sar, pcap, strace (= tên syscall đã gộp, bỏ cột bị cắt), strace_raw (tên gốc,
    giống pipeline cũ), length (chỉ số dòng mỗi nguồn - baseline "lối tắt").
    "all" = "sar+pcap+strace", "repo" = "sar+pcap+strace_raw".
    Thêm hậu tố ":common" để chỉ giữ cột có ở CẢ 4 kiến trúc (dùng khi giữ
    lại 1 kiến trúc để test), VD "all:common", "strace:common".
"""

import numpy as np
import pandas as pd

import config as cfg
from offline import features as F

BENIGN = "Benign"
MALWARE = "Malware"
MIRAI = cfg.TARGET_ATTACK
TASKS = ("family", "binary", "mirai", "malfam")
LENGTH_COLS = ["n_sar", "n_pcap", "n_strace"]
_PREFIX = {"sar": "sar_", "pcap": "pcap_", "strace": "strace_sem_", "strace_raw": "strace_raw_"}
_NOT_FEATURES = {"sar_t0", "sar_t1", "strace_sig"}


def aligned(full: pd.DataFrame = None) -> pd.DataFrame:
    """Hash có đủ SAR + PCAP + STRACE và nhãn khác Unknown."""
    full = F.load_full() if full is None else full
    keep = (full["has_sar"] & full["has_pcap"] & full["has_strace"]
            & ~full["MalwareFamily"].isin(cfg.DROP_LABELS))
    return full[keep].reset_index(drop=True)


def frequent_families(df: pd.DataFrame) -> list:
    counts = df["MalwareFamily"].value_counts()
    return sorted(counts[counts >= cfg.MIN_CLASS_HASHES].index)


def task_frame(df: pd.DataFrame, task: str):
    """Lọc dòng thuộc bài toán và trả về (df_con, y). y là mảng nhãn dạng chuỗi."""
    fam = df["MalwareFamily"]
    if task == "family":
        sub = df[fam.isin(frequent_families(df))]
        y = sub["MalwareFamily"].to_numpy()
    elif task == "binary":
        sub = df
        y = np.where(sub["MalwareFamily"] == BENIGN, BENIGN, MALWARE)
    elif task == "mirai":
        sub = df[fam.isin([BENIGN, MIRAI])]
        y = sub["MalwareFamily"].to_numpy()
    elif task == "malfam":
        sub = df[fam.isin(frequent_families(df)) & (fam != BENIGN)]
        y = sub["MalwareFamily"].to_numpy()
    else:
        raise ValueError(f"task không hợp lệ: {task} (chọn trong {TASKS})")
    return sub.reset_index(drop=True), np.asarray(y, dtype=object)


def _common_names(meta: dict, key: str) -> set:
    return set.intersection(*(set(v) for v in meta[key].values()))


def feature_columns(columns, fset: str = "all") -> list:
    """Danh sách cột của 1 nhóm đặc trưng, giữ đúng thứ tự cột trong bảng."""
    fset, _, mod = fset.partition(":")
    fset = {"all": "sar+pcap+strace", "repo": "sar+pcap+strace_raw"}.get(fset, fset)
    parts = fset.split("+")
    columns = list(columns)
    cols = []
    for part in parts:
        if part == "length":
            cols += [c for c in LENGTH_COLS if c in columns]
        elif part in _PREFIX:
            p = _PREFIX[part]
            cols += [c for c in columns if c.startswith(p) and c not in _NOT_FEATURES]
        else:
            raise ValueError(f"nguồn không hợp lệ: {part}")
    if mod == "common":
        meta = F.feature_meta()
        sar_ok = {f"sar_{n}" for n in _common_names(meta, "sar_cols")}
        sem_ok = {f"strace_sem_{n}" for n in _common_names(meta, "strace_sem")}
        raw_ok = {f"strace_raw_{n}" for n in _common_names(meta, "strace_raw")}

        def keep(c):
            base = c.rsplit("_", 1)[0]   # bỏ _mean/_std/_max
            if c.startswith("sar_"):
                return base in sar_ok
            if c.startswith("strace_sem_"):
                return base in sem_ok
            if c.startswith("strace_raw_"):
                return base in raw_ok
            return True
        cols = [c for c in cols if keep(c)]
    elif mod:
        raise ValueError(f"hậu tố không hợp lệ: {mod}")
    return cols


def get_xy(df: pd.DataFrame, task: str, fset: str = "all"):
    """(X float32, y nhãn chuỗi, info[Hash, Arch, MalwareFamily]) cho 1 bài toán + nhóm đặc trưng."""
    sub, y = task_frame(df, task)
    X = sub[feature_columns(sub.columns, fset)].astype("float32")
    return X, y, sub[["Hash", "Arch", "MalwareFamily"]].reset_index(drop=True)


def with_prefix(base: pd.DataFrame, parts: dict) -> pd.DataFrame:
    """Ghép bảng tiền tố vào thông tin Hash/nhãn. parts = {"strace": 50, "sar": 10, ...}.
    Chỉ ghép đặc trưng; nhãn và kiến trúc lấy từ base (bảng aligned)."""
    out = base[["Hash", "Arch", "MalwareFamily"] + LENGTH_COLS]
    for mod, n in parts.items():
        out = out.merge(F.load_prefix(mod, n), on="Hash", how="left")
    return out
