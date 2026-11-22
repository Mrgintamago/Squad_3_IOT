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

import re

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
SHIFT_FSETS = ("main", "nonet", "no_inbound", "mean_only", "robust")
_SUFFIX = re.compile(r"_(mean|std|max)(_\d+)?$")          # hậu tố thống kê (+ số chống trùng)
_DROP_MEAN_ONLY = re.compile(r"_(std|max)(_\d+)?$")      # bỏ khi chỉ giữ _mean
# Cột sar_network_* ĐƯỢC GIỮ ở bộ lọc no_inbound (tín hiệu "gửi ra", không phải "nhận vào")
_NO_INBOUND_NET = (
    re.compile(r"sar_network_net_dev_\d+_tx(pck|kB)"),
    re.compile(r"sar_network_net_sock6?_.*"),
    re.compile(r"sar_network_net_tcp_(active|oseg)"),
    re.compile(r"sar_network_net_udp_odgm"),
    re.compile(r"sar_network_net_ip_orq"),
)
_NO_INBOUND_PCAP = {"pcap_rst_count", "pcap_rst_flag_number", "pcap_ICMP",
                    "pcap_ack_count", "pcap_ack_flag_number"}
_NO_INBOUND_STRACE = {"strace_sem_recv", "strace_sem_recvfrom", "strace_sem_recvmsg"}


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


# Nhóm cột SAR đo trạng thái máy ảo, không đo hành vi chương trình (xem exp_validity4.py)
ENV_SAR_RE = re.compile(r"^sar_(disk|serial|memory_pgtbl|kernel_file_nr|filesystems|tty|inode)")


_ARCHINV = None


def _archinv_drop() -> set:
    """Cột bị bỏ do lệch phân phối giữa các kiến trúc (bước archinv ghi file này)."""
    global _ARCHINV
    if _ARCHINV is None:
        import json
        import os
        if not os.path.exists(cfg.ARCHINV_DROP_PATH):
            raise FileNotFoundError("chưa có archinv_drop.json: chạy `run_offline.py --steps archinv` trước")
        with open(cfg.ARCHINV_DROP_PATH, encoding="utf-8") as f:
            _ARCHINV = set(json.load(f)["drop"])
    return _ARCHINV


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
    if cfg.OFFLINE_FEATURE_MODE == "noenv":
        cols = [c for c in cols if not ENV_SAR_RE.match(c)]
    elif cfg.OFFLINE_FEATURE_MODE == "archinv":
        cols = [c for c in cols if c not in _archinv_drop()]
    return cols


def _base_name(name: str) -> str:
    """Tên gốc của cột: bỏ hậu tố _mean/_std/_max và số chống trùng phía sau."""
    return _SUFFIX.sub("", name)


def _keep_no_inbound(name: str) -> bool:
    """False nếu cột là tín hiệu "đến" từ bên ngoài (gói vào, ICMP, rst/ack, syscall recv)."""
    if name.startswith("sar_interrupts_"):
        return False
    base = _base_name(name)
    if name.startswith("sar_network_"):
        return any(p.fullmatch(base) for p in _NO_INBOUND_NET)
    return base not in _NO_INBOUND_PCAP and base not in _NO_INBOUND_STRACE


def shift_columns(columns, fset: str) -> list:
    """Cột của 1 bộ lọc đặc trưng cho thí nghiệm domain shift, giữ đúng thứ tự cột.

    5 bộ lọc (SHIFT_FSETS):
        main       - giữ nguyên toàn bộ cột.
        nonet      - bỏ sar_network_* và sar_interrupts_* (bộ đếm mạng / ngắt).
        no_inbound - bỏ tín hiệu "đến" từ bên ngoài: sar_interrupts_*, sar_network_*
                     không thuộc nhóm gửi ra (xem _NO_INBOUND_NET), rst/ack/ICMP của
                     pcap và syscall recv* của strace.
        mean_only  - chỉ giữ _mean, bỏ _std/_max (không dùng thống kê bậc cao).
        robust     - áp no_inbound rồi mean_only.
    """
    columns = list(columns)
    if fset == "main":
        return columns
    if fset == "nonet":
        return [c for c in columns if not c.startswith(("sar_network_", "sar_interrupts_"))]
    if fset == "no_inbound":
        return [c for c in columns if _keep_no_inbound(c)]
    if fset == "mean_only":
        return [c for c in columns if not _DROP_MEAN_ONLY.search(c)]
    if fset == "robust":
        return shift_columns(shift_columns(columns, "no_inbound"), "mean_only")
    raise ValueError(f"fset không hợp lệ: {fset} (chọn trong {SHIFT_FSETS})")


SHIFT_ENG_COLS = ("sar_eng_tx_kB_per_pck_mean", "sar_eng_cpu_sys_share_mean",
                  "strace_sem_eng_net_out_mean")
# Cột mạng gửi ra của sar: số gói và số kB trên mỗi giây (tổng qua mọi card mạng)
_TX_PCK = re.compile(r"sar_network_net_dev_\d+_txpck_mean")
_TX_KB = re.compile(r"sar_network_net_dev_\d+_txkB_mean")
# syscall "gửi ra mạng" của strace (đếm trong cửa sổ 20 syscall)
_STRACE_NET_OUT = ("strace_sem_socket_mean", "strace_sem_connect_mean", "strace_sem_sendto_mean",
                   "strace_sem_send_mean", "strace_sem_sendmsg_mean")
# Cột CPU mức người dùng / hệ thống của sar
_CPU_USR = "sar_cpu_load_0_usr_mean"
_CPU_SYS = "sar_cpu_load_0_sys_mean"


def _row_sum(df: pd.DataFrame, cols, min_count: int) -> pd.Series:
    """Tổng theo dòng của các cột CÓ MẶT trong df (bỏ qua cột thiếu).

    min_count = số giá trị không NaN tối thiểu để ra số: 1 -> toàn NaN thì NaN,
    0 -> toàn NaN thì 0.0 (quy ước của strace: syscall không có = 0)."""
    cols = [c for c in cols if c in df.columns]
    if not cols:
        return pd.Series(np.nan if min_count else 0.0, index=df.index, dtype="float64")
    return df[cols].sum(axis=1, skipna=True, min_count=min_count).astype("float64")


def add_shift_features(df: pd.DataFrame) -> pd.DataFrame:
    """Bản sao bảng tiền tố kèm 3 đặc trưng kỹ thuật bất biến với tốc độ giả lập.

    Ý tưởng: tốc độ (của QEMU, của máy chạy sandbox) làm mọi bộ đếm theo thời gian
    co giãn. Các đại lượng dưới đây là tỉ số của 2 tốc độ, hoặc tỉ lệ trong 1 cửa sổ
    cố định, nên gần như không đổi khi tốc độ giả lập đổi (dùng cho thí nghiệm domain
    shift, xem SHIFT_ENG_COLS):

        sar_eng_tx_kB_per_pck_mean  - kB trên mỗi gói gửi ra: tổng txkB / tổng txpck.
        sar_eng_cpu_sys_share_mean  - phần thời gian CPU ở chế độ hệ thống:
                                      sys / (usr + sys).
        strace_sem_eng_net_out_mean - tổng số syscall gửi ra mạng trong 1 cửa sổ
                                      20 syscall (cửa sổ cố định nên không phụ thuộc tốc độ).

    Tên vẫn giữ tiền tố nguồn (sar_/strace_sem_) và hậu tố _mean để feature_columns()
    và shift_columns() coi chúng như cột đặc trưng bình thường. Không sửa df đầu vào,
    không đổi thứ tự dòng hay index."""
    out = df.copy()

    # 1) kB trên mỗi gói gửi ra: mẫu số NaN hoặc 0 -> NaN (không có nghĩa với 0 gói)
    kB = _row_sum(df, [c for c in df.columns if _TX_KB.fullmatch(c)], min_count=1)
    pck = _row_sum(df, [c for c in df.columns if _TX_PCK.fullmatch(c)], min_count=1)
    out["sar_eng_tx_kB_per_pck_mean"] = kB.div(pck.where(pck != 0)).astype("float32")

    # 2) Phần CPU chế độ hệ thống: thiếu 1 trong 2 cột, hoặc tổng = 0 -> NaN
    if _CPU_USR in df.columns and _CPU_SYS in df.columns:
        usr = df[_CPU_USR].astype("float64")
        sys = df[_CPU_SYS].astype("float64")
        total = usr + sys
        share = sys.div(total.where(total != 0))
    else:
        share = pd.Series(np.nan, index=df.index, dtype="float64")
    out["sar_eng_cpu_sys_share_mean"] = share.astype("float32")

    # 3) Syscall gửi ra mạng: cột không có / toàn NaN = 0 (quy ước strace)
    out["strace_sem_eng_net_out_mean"] = _row_sum(df, _STRACE_NET_OUT, min_count=0).astype("float32")
    return out


# Nhóm cột sar mô tả TRẠNG THÁI của ảnh / máy (không phải hoạt động của chương trình)
SAR_STATE_GROUPS = ("memory", "filesystems", "kernel", "hugepages", "swap", "power", "serial")
# Nhóm cột sar là hoạt động nhưng mang lối tắt theo đợt thu của CIC (D5): disk await / avgqu-sz của Benign gấp ~5 lần
# mã độc dù Benign ghi ít hơn -> máy chủ khác lúc thu (Quang, emu/sandbox/experiments/dataset_audit_20261029/)
SAR_BATCH_GROUPS = ("disk",)
_SAR_GROUP = re.compile(r"^sar_([a-z]+)_")


def sar_activity_columns(columns, drop_groups=SAR_STATE_GROUPS) -> list:
    """Cột sar chỉ còn HOẠT ĐỘNG: bỏ các cột mô tả trạng thái, giữ đúng thứ tự cột.

    Các nhóm trong SAR_STATE_GROUPS mô tả trạng thái của ảnh / máy - dung lượng bộ nhớ,
    mức dùng inode và đĩa, bảng của kernel - nên chúng có thể mang dấu vết của thời kỳ
    thu thập (D5) thay vì hành vi của chương trình: probe theo tháng của bước audit xếp
    sar_filesystems_0_Iused lên đầu. Bỏ các nhóm này để xem mô hình còn học được gì từ
    hoạt động thật sự. drop_groups: các nhóm bị bỏ (mặc định SAR_STATE_GROUPS; thêm SAR_BATCH_GROUPS
    để bỏ cả nhóm mang lối tắt theo đợt thu).

    Tên không bắt đầu bằng "sar_" (Hash, strace_*, pcap_*, n_avail_sar, ...) luôn được
    giữ; tên "sar_" không khớp regex lấy nhóm cũng được giữ."""
    columns = list(columns)
    out = []
    for c in columns:
        m = _SAR_GROUP.match(c) if isinstance(c, str) else None
        if m and m.group(1) in drop_groups:
            continue
        out.append(c)
    return out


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
