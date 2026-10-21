"""
Giao diện xem nhanh dataset CIC-YNU-IoTMal 2026 - CHỈ ĐỌC, chạy trên máy mình.

Cách chạy (đứng ở thư mục gốc repo):
    pip install -r src/requirements.txt
    streamlit run src/dataset_viewer.py

.streamlit/config.toml ở thư mục gốc đặt server.address = localhost, nên
trang chỉ mở được từ chính máy đang chạy (http://localhost:8501).

Đọc parquet bằng DuckDB thay vì pd.read_parquet: file STRACE có tới ~30 triệu
dòng, mỗi trang chỉ đọc đúng khoảng dòng cần xem (lọc theo file_row_number)
nên không nạp cả file vào RAM.
"""

import os
import re

import duckdb
import pandas as pd
import pyarrow.parquet as pq
import streamlit as st

import config as cfg

MODALITIES = {
    "sar": "SAR · tài nguyên hệ thống (1 dòng / giây)",
    "pcap": "PCAP · đặc trưng lưu lượng mạng",
    "strace": "STRACE · cửa sổ trượt 20 syscall",
}
META_COLS = [cfg.COL_HASH, cfg.COL_LABEL, cfg.COL_ARCH]
# Cột vẽ mặc định ở tab "Diễn biến" (bỏ qua cột nào không có ở kiến trúc đang xem)
DEFAULT_PLOT_COLS = {
    "sar": ["cpu-load[0].usr", "cpu-load[0].sys", "process-and-context-switch.cswch"],
    "pcap": ["Rate", "Telnet", "syn_flag_number"],
}
MAX_PLOT_ROWS = 20_000   # giới hạn số dòng vẽ 1 lần (Hash STRACE dài nhất ~184 nghìn dòng)


def _src(path: str) -> str:
    """Biểu thức read_parquet có thêm cột file_row_number (thứ tự dòng trong file)."""
    return f"read_parquet('{path.replace(chr(39), chr(39) * 2)}', file_row_number=true)"


@st.cache_resource
def _con():
    return duckdb.connect()


def query(sql: str, params=None) -> pd.DataFrame:
    return _con().cursor().execute(sql, params or []).df()


@st.cache_data(show_spinner=False)
def file_info(path: str) -> dict:
    meta = pq.ParquetFile(path)
    return {"rows": meta.metadata.num_rows, "columns": meta.schema_arrow.names}


@st.cache_data(show_spinner="Đang lập chỉ mục Hash...")
def hash_index(path: str) -> pd.DataFrame:
    """1 dòng / Hash: nhãn, số dòng, vị trí dòng đầu/cuối trong file.
    Mỗi Hash được ghi liền một khối nên [start, end] chính là các dòng của nó."""
    return query(f"""
        SELECT "{cfg.COL_HASH}" AS Hash, any_value("{cfg.COL_LABEL}") AS MalwareFamily,
               count(*) AS n_rows, min(file_row_number) AS start, max(file_row_number) AS "end"
        FROM {_src(path)} GROUP BY 1 ORDER BY start
    """)


def read_hash_rows(path: str, h: dict, offset: int, limit: int) -> pd.DataFrame:
    """Đọc `limit` dòng của 1 Hash, bắt đầu từ dòng thứ `offset` của Hash đó."""
    lo = int(h["start"]) + offset
    df = query(f"""
        SELECT * FROM {_src(path)}
        WHERE file_row_number BETWEEN ? AND ? AND "{cfg.COL_HASH}" = ?
        ORDER BY file_row_number
    """, [lo, min(lo + limit - 1, int(h["end"])), h["Hash"]])
    df.index = df.pop("file_row_number") - int(h["start"])
    df.index.name = "dòng"
    return df


@st.cache_data(show_spinner=False)
def column_descriptions() -> pd.DataFrame:
    """Mô tả cột từ description.xlsx; tên dạng 'cpu-load[<number>].usr' dùng chung cho mọi chỉ số."""
    if not os.path.exists(cfg.DESCRIPTION_XLSX_PATH):
        return pd.DataFrame(columns=["Feature", "Description", "Arch"])
    sheets = []
    for name, header in (("sar", 0), ("pcap", 0), ("strace", 1)):
        df = pd.read_excel(cfg.DESCRIPTION_XLSX_PATH, sheet_name=name, header=header)
        sheets.append(df[["Feature", "Description", "Arch"]].dropna(subset=["Feature"]))
    return pd.concat(sheets).drop_duplicates("Feature").set_index("Feature")


def describe(columns) -> pd.DataFrame:
    desc = column_descriptions()
    rows = []
    for c in columns:
        key = c if c in desc.index else re.sub(r"\[\d+\]", "[<number>]", c)
        if key in desc.index:
            rows.append({"Cột": c, "Mô tả": desc.at[key, "Description"], "Có ở kiến trúc": desc.at[key, "Arch"]})
    return pd.DataFrame(rows)


def family_summary(idx: pd.DataFrame) -> pd.DataFrame:
    return (idx.groupby("MalwareFamily")["n_rows"]
            .agg(so_hash="size", tong_dong="sum", trung_vi="median", it_nhat="min", nhieu_nhat="max")
            .sort_values("so_hash", ascending=False)
            .rename(columns={"so_hash": "Số Hash", "tong_dong": "Tổng dòng", "trung_vi": "Dòng/Hash (trung vị)",
                             "it_nhat": "Ít nhất", "nhieu_nhat": "Nhiều nhất"}))


# ----------------------------------------------------------------------
# Thanh bên: chọn file và Hash
# ----------------------------------------------------------------------
st.set_page_config(page_title="Xem dataset CIC-YNU-IoTMal", layout="wide")
st.sidebar.title("Dataset CIC-YNU-IoTMal 2026")

arch = st.sidebar.selectbox("Kiến trúc", cfg.ARCHITECTURES)
modality = st.sidebar.radio("Nguồn dữ liệu", list(MODALITIES), format_func=MODALITIES.get)
path = cfg.get_arch_paths(arch)[modality]
if not os.path.exists(path):
    st.error(f"Không tìm thấy {path}")
    st.stop()

info = file_info(path)
idx = hash_index(path)

families = sorted(idx["MalwareFamily"].unique())
chosen_fam = st.sidebar.multiselect("Họ mã độc", families, default=families, placeholder="Chọn họ...")
search = st.sidebar.text_input("Tìm Hash (gõ vài ký tự)").strip().lower()
sub = idx[idx["MalwareFamily"].isin(chosen_fam)]
if search:
    sub = sub[sub["Hash"].str.contains(search, regex=False)]
st.sidebar.caption(f"{len(sub):,} / {len(idx):,} Hash khớp bộ lọc")
if sub.empty:
    st.warning("Không có Hash nào khớp bộ lọc.")
    st.stop()

by_hash = sub.set_index("Hash")
h_id = st.sidebar.selectbox(
    "Hash", by_hash.index,
    format_func=lambda x: f"{x[:10]}… · {by_hash.at[x, 'MalwareFamily']} · {by_hash.at[x, 'n_rows']:,}",
)
h = {"Hash": h_id, **by_hash.loc[h_id].to_dict()}
feature_cols = [c for c in info["columns"] if c not in META_COLS]

st.title(f"{arch} · {modality.upper()}")
tab_overview, tab_rows, tab_plot, tab_arch = st.tabs(
    ["Tổng quan file", "Dữ liệu theo Hash", "Diễn biến theo Hash", "So sánh kiến trúc"])

# ----------------------------------------------------------------------
with tab_overview:
    c1, c2, c3 = st.columns(3)
    c1.metric("Số dòng", f"{info['rows']:,}")
    c2.metric("Số cột đặc trưng", len(feature_cols))
    c3.metric("Số Hash", f"{len(idx):,}")
    st.subheader("Theo họ mã độc")
    st.dataframe(family_summary(idx), width="stretch")
    st.subheader("Danh sách Hash (theo bộ lọc ở thanh bên)")
    st.dataframe(sub[["Hash", "MalwareFamily", "n_rows"]].rename(columns={"n_rows": "Số dòng"}),
                 width="stretch", hide_index=True, height=320)

# ----------------------------------------------------------------------
with tab_rows:
    n = int(h["n_rows"])
    st.markdown(f"**Hash** `{h['Hash']}` · **{h['MalwareFamily']}** · {n:,} dòng")
    c1, c2, c3 = st.columns([1, 1, 2])
    page_size = c1.selectbox("Dòng mỗi trang", [50, 100, 500, 1000], index=1)
    n_pages = (n - 1) // page_size + 1
    page = c2.number_input(f"Trang (1–{n_pages})", 1, n_pages, 1)
    hide_zero = c3.checkbox("Ẩn cột toàn 0 trong trang này", value=(modality == "strace"))
    picked = st.multiselect("Chỉ hiện các cột (để trống = tất cả)", feature_cols, placeholder="Chọn cột...")

    df = read_hash_rows(path, h, (page - 1) * page_size, page_size)
    show = picked or [c for c in df.columns if c not in META_COLS]
    if hide_zero:
        nums = df[show].select_dtypes("number")
        show = [c for c in show if c not in nums.columns or nums[c].ne(0).any()]
    st.dataframe(df[show], width="stretch", height=520)
    if modality == "strace":
        st.caption("Mỗi dòng = 20 syscall gần nhất; dòng sau trượt thêm đúng 1 syscall. "
                   "19 dòng đầu của mỗi Hash là giai đoạn cửa sổ chưa đầy.")
    with st.expander("Mô tả các cột đang hiện (description.xlsx)"):
        st.dataframe(describe(show), width="stretch", hide_index=True)

# ----------------------------------------------------------------------
with tab_plot:
    n = int(h["n_rows"])
    lo, hi = 0, min(n, MAX_PLOT_ROWS)
    if n > MAX_PLOT_ROWS:
        lo, hi = st.slider(f"Khoảng dòng (tối đa {MAX_PLOT_ROWS:,} dòng mỗi lần)", 0, n, (0, MAX_PLOT_ROWS))
        hi = min(hi, lo + MAX_PLOT_ROWS)
    df = read_hash_rows(path, h, lo, max(hi - lo, 1))
    nums = df[[c for c in feature_cols if c in df.columns]].select_dtypes("number")

    if modality == "strace":
        default = nums.sum().sort_values(ascending=False).head(6).index.tolist()
        x_note = "Trục X: thứ tự cửa sổ (≈ thứ tự syscall). STRACE không có thời gian thực."
    else:
        default = [c for c in DEFAULT_PLOT_COLS[modality] if c in nums.columns]
        x_note = ("Trục X: số giây kể từ dòng đầu (cột timestamp)." if modality == "sar"
                  else "Trục X: thứ tự bản ghi. PCAP không có cột thời gian.")
    cols = st.multiselect("Cột cần vẽ", list(nums.columns), default=default, placeholder="Chọn cột...")
    if cols:
        plot = nums[cols]
        if modality == "sar" and "timestamp" in df.columns:
            t = pd.to_datetime(df["timestamp"], errors="coerce")
            plot = plot.set_index((t - t.iloc[0]).dt.total_seconds().rename("giây"))
        st.line_chart(plot, height=420)
    st.caption(x_note)

# ----------------------------------------------------------------------
with tab_arch:
    st.markdown(f"Cùng nguồn **{modality.upper()}** trên cả {len(cfg.ARCHITECTURES)} kiến trúc.")
    per_arch = {}
    for a in cfg.ARCHITECTURES:
        p = cfg.get_arch_paths(a)[modality]
        if os.path.exists(p):
            per_arch[a] = hash_index(p)
    count = pd.DataFrame({a: d["MalwareFamily"].value_counts() for a, d in per_arch.items()}).fillna(0).astype(int)
    count["Tổng"] = count.sum(axis=1)
    st.subheader("Số Hash theo họ")
    st.dataframe(count.sort_values("Tổng", ascending=False), width="stretch")
    st.subheader("Số dòng mỗi Hash (trung vị)")
    median = pd.DataFrame({a: d.groupby("MalwareFamily")["n_rows"].median() for a, d in per_arch.items()})
    st.dataframe(median.loc[count.sort_values("Tổng", ascending=False).index], width="stretch")
    if modality == "strace":
        st.caption("Với STRACE, số dòng ≈ số syscall ghi được. Chú ý ARM ngắn hơn hẳn 3 kiến trúc còn lại.")
