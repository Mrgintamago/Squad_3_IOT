"""
Đọc + tiền xử lý dữ liệu .parquet: loại nhãn Unknown, tổng hợp SAR/PCAP/STRACE
theo Hash (cả 3 nguồn đều có thể nhiều dòng/mẫu), điền NaN, loại cột hằng số.

LƯU Ý QUAN TRỌNG (theo README.pdf chính thức của dataset):
Nhóm tác giả cảnh báo file strace.parquet rất lớn, load toàn bộ vào RAM
bằng pd.read_parquet() mặc định có thể gây lỗi memory. Hàm
aggregate_strace_streaming() bên dưới đọc theo batch VÀ tổng hợp ngay
trong từng batch (không bao giờ gộp toàn bộ dữ liệu gốc vào RAM).
"""

import pandas as pd
import pyarrow.parquet as pq
import config as cfg


def load_modality(path: str, engine: str = "pyarrow") -> pd.DataFrame:
    """Đọc 1 file parquet (SAR hoặc PCAP - file nhỏ, load thẳng OK)."""
    df = pd.read_parquet(path, engine=engine)
    print(f"[load_modality] {path} -> {df.shape[0]:,} dòng, {df.shape[1]} cột")
    return df


def aggregate_strace_streaming(path: str, batch_size: int = 200_000,
                                 call_prefix: str = None,
                                 row_filter_func=None) -> pd.DataFrame:
    """
    Đọc STRACE theo batch VÀ TỔNG HỢP (mean/std/max theo Hash) NGAY TRONG
    TỪNG BATCH, sau đó cộng dồn kết quả tổng hợp qua các batch.

    QUAN TRỌNG: hàm này KHÔNG BAO GIỜ giữ toàn bộ dữ liệu gốc (hàng chục
    triệu dòng) trong RAM cùng lúc - chỉ giữ bảng tổng hợp theo Hash (kích
    thước bằng số mẫu duy nhất, nhỏ hơn rất nhiều). Đây là cách sửa lỗi
    "Unable to allocate ... MiB" xảy ra khi dùng pd.concat() gộp toàn bộ
    batch trước rồi mới groupby (cách làm cũ gây tràn RAM).

    Công thức tổng hợp online (không cần giữ dữ liệu gốc):
        mean = sum(x) / count
        var  = sum(x^2) / count - mean^2
        std  = sqrt(var)
        max  = max qua từng batch, cộng dồn bằng phép max theo cặp
    """
    if call_prefix is None:
        call_prefix = cfg.STRACE_CALL_PREFIX

    parquet_file = pq.ParquetFile(path)
    acc_sum = None      # tổng dồn theo Hash, dùng để tính mean
    acc_sumsq = None    # tổng bình phương dồn theo Hash, dùng để tính std
    acc_count = None    # số dòng dồn theo Hash
    acc_max = None      # giá trị lớn nhất dồn theo Hash
    meta_records = {}   # Hash -> (MalwareFamily, Arch), chỉ giữ 1 lần/Hash
    call_cols = None
    total_rows = 0

    for i, batch in enumerate(parquet_file.iter_batches(batch_size=batch_size)):
        chunk = batch.to_pandas()
        if row_filter_func is not None:
            chunk = row_filter_func(chunk)
        if len(chunk) == 0:
            continue

        if call_cols is None:
            call_cols = [c for c in chunk.columns if c.startswith(call_prefix)]
            print(f"[aggregate_strace_streaming] Số cột {call_prefix}*: {len(call_cols)}")

        grouped = chunk.groupby(cfg.COL_HASH)

        b_sum = grouped[call_cols].sum()
        b_sumsq = chunk[call_cols].pow(2).groupby(chunk[cfg.COL_HASH]).sum()
        b_count = grouped.size()
        b_max = grouped[call_cols].max()

        # Lưu metadata (nhãn, kiến trúc) lần đầu gặp mỗi Hash - dùng dict nên
        # KHÔNG tốn RAM đáng kể (chỉ bằng số mẫu duy nhất, không phải số dòng)
        first_meta = chunk.groupby(cfg.COL_HASH)[[cfg.COL_LABEL, cfg.COL_ARCH]].first()
        for h, row in first_meta.iterrows():
            if h not in meta_records:
                meta_records[h] = (row[cfg.COL_LABEL], row[cfg.COL_ARCH])

        if acc_sum is None:
            acc_sum, acc_sumsq, acc_count, acc_max = b_sum, b_sumsq, b_count, b_max
        else:
            acc_sum = acc_sum.add(b_sum, fill_value=0)
            acc_sumsq = acc_sumsq.add(b_sumsq, fill_value=0)
            acc_count = acc_count.add(b_count, fill_value=0)
            # Gộp max: ghép 2 bảng nhỏ (theo Hash) rồi lấy max theo từng Hash -
            # bảng này CHỈ lớn bằng số mẫu duy nhất, không phải số dòng gốc
            acc_max = pd.concat([acc_max, b_max]).groupby(level=0).max()

        total_rows += len(chunk)
        print(f"  [batch {i}] đã tổng hợp {len(chunk):,} dòng "
              f"(tổng lũy kế: {total_rows:,}, số Hash duy nhất hiện tại: {len(acc_count):,})")

    mean = acc_sum.div(acc_count, axis=0)
    variance = acc_sumsq.div(acc_count, axis=0) - mean.pow(2)
    variance[variance < 0] = 0.0  # tránh số âm do sai số dấu phẩy động
    std = variance.pow(0.5)

    mean.columns = [f"strace_{c}_mean" for c in mean.columns]
    std.columns = [f"strace_{c}_std" for c in std.columns]
    acc_max.columns = [f"strace_{c}_max" for c in acc_max.columns]

    result = pd.concat([mean, std, acc_max], axis=1).reset_index()

    meta_df = pd.DataFrame(
        [(h, v[0], v[1]) for h, v in meta_records.items()],
        columns=[cfg.COL_HASH, cfg.COL_LABEL, cfg.COL_ARCH],
    )
    result = result.merge(meta_df, on=cfg.COL_HASH, how="left")
    print(f"[aggregate_strace_streaming] Hoàn tất: {result.shape[0]:,} mẫu, {result.shape[1]} cột")
    return result


def drop_unknown(df: pd.DataFrame) -> pd.DataFrame:
    """Loại bỏ các mẫu có nhãn Unknown theo khuyến nghị của trang dataset."""
    before = len(df)
    df = df[~df[cfg.COL_LABEL].isin(cfg.DROP_LABELS)].copy()
    print(f"[drop_unknown] Loại {before - len(df):,} dòng có nhãn Unknown")
    return df





def aggregate_by_hash(df: pd.DataFrame, feature_cols: list = None,
                       modality_name: str = "") -> pd.DataFrame:
    """
    Hàm tổng quát dùng cho CẢ 3 nguồn (SAR, PCAP, STRACE) - vì cả 3 đều có
    thể có NHIỀU DÒNG cho cùng 1 Hash (SAR có cột timestamp/interval - ghi
    theo thời gian; STRACE có nhiều cửa sổ trượt; PCAP có thể nhiều luồng
    mạng cho 1 lần chạy mã độc). Tổng hợp mean/std/max theo Hash để đưa về
    đúng 1 dòng/mẫu trước khi đưa vào mô hình dạng bảng (RF/XGBoost/LightGBM).

    Args:
        feature_cols: danh sách cột đặc trưng cần tổng hợp. None = tự động
            lấy toàn bộ cột số, trừ Hash/MalwareFamily/Arch.
    """
    meta_cols = [c for c in [cfg.COL_HASH, cfg.COL_LABEL, cfg.COL_ARCH] if c in df.columns]

    if feature_cols is None:
        feature_cols = [c for c in df.select_dtypes(include="number").columns
                         if c not in meta_cols]

    print(f"[aggregate_by_hash:{modality_name}] Số đặc trưng tổng hợp: {len(feature_cols)}")

    agg_dict = {c: ["mean", "std", "max"] for c in feature_cols}
    grouped = df.groupby(cfg.COL_HASH).agg(agg_dict)
    grouped.columns = [f"{modality_name}_{c[0]}_{c[1]}" if modality_name else "_".join(c)
                        for c in grouped.columns]
    grouped = grouped.reset_index()

    meta = df.groupby(cfg.COL_HASH)[meta_cols].first().reset_index(drop=True)
    result = pd.concat([grouped, meta.drop(columns=[cfg.COL_HASH], errors="ignore")], axis=1)
    print(f"[aggregate_by_hash:{modality_name}] Tổng hợp xong: {result.shape}")
    return result


def fill_missing_global_mean(df: pd.DataFrame, feature_cols: list) -> pd.DataFrame:
    """
    Điền giá trị thiếu (NaN/Inf) bằng TRUNG BÌNH TOÀN CỤC của từng cột -
    đúng theo cách nhóm tác giả dataset xử lý trong script mẫu của họ
    (KHÔNG điền bằng 0, vì 0 có thể là giá trị hợp lệ và sẽ làm lệch phân
    phối dữ liệu thật).

    LƯU Ý: dùng np.isinf + .where() thay vì df.replace([inf, -inf], NA) vì
    .replace() bị lỗi nội bộ pandas (IndexError: pop index out of range)
    trên DataFrame "phân mảnh" (nhiều cột sinh ra từ nhiều lần concat/merge
    liên tiếp, như trường hợp ghép SAR+PCAP+STRACE ở đây). df.copy() giúp
    "dồn lại" (defragment) bộ nhớ trong, vừa né được bug vừa tăng tốc các
    thao tác tiếp theo trên DataFrame.
    """
    df = df.copy()  # defragment - bắt buộc để tránh bug pandas nêu trên
    import numpy as np
    values = df[feature_cols].to_numpy(dtype="float64", copy=True)
    values[np.isinf(values)] = np.nan
    df[feature_cols] = values
    means = df[feature_cols].mean(numeric_only=True)
    df[feature_cols] = df[feature_cols].fillna(means)
    return df


def drop_near_zero_variance(df: pd.DataFrame, feature_cols: list,
                              threshold: float = 1e-6) -> list:
    """
    Loại các cột gần như hằng số (VD cpu-load[<number>].cpu được mô tả là
    "is always fixed" trong description.xlsx) - không có giá trị phân biệt
    cho mô hình, chỉ tốn tài nguyên tính toán.
    Trả về danh sách tên cột NÊN GIỮ LẠI.
    """
    variances = df[feature_cols].var(numeric_only=True)
    keep_cols = variances[variances > threshold].index.tolist()
    dropped = len(feature_cols) - len(keep_cols)
    print(f"[drop_near_zero_variance] Loại {dropped}/{len(feature_cols)} cột gần như hằng số")
    return keep_cols


def load_tabular_dataset_single_arch(arch: str, strace_batch_size: int = 200_000) -> pd.DataFrame:
    """
    Xử lý ĐẦY ĐỦ 1 kiến trúc: đọc SAR/PCAP/STRACE, loại Unknown, tổng hợp
    theo Hash, ghép 3 nguồn lại. KHÔNG điền NaN / loại NZV ở đây - hai bước
    đó chỉ nên chạy 1 lần trên dữ liệu ĐÃ GỘP CẢ 4 KIẾN TRÚC (xem
    load_tabular_dataset()) để đảm bảo tính nhất quán giữa các kiến trúc.
    """
    paths = cfg.get_arch_paths(arch)
    print(f"\n{'='*60}\n[load_tabular_dataset_single_arch] Kiến trúc: {arch}\n{'='*60}")

    sar_raw = drop_unknown(load_modality(paths["sar"]))
    sar_agg = aggregate_by_hash(sar_raw, modality_name="sar")
    del sar_raw

    pcap_raw = drop_unknown(load_modality(paths["pcap"]))
    pcap_agg = aggregate_by_hash(pcap_raw, modality_name="pcap")
    del pcap_raw

    strace_agg = aggregate_strace_streaming(
        paths["strace"], batch_size=strace_batch_size, row_filter_func=drop_unknown,
    )

    full = pd.merge(sar_agg, pcap_agg, on=cfg.COL_HASH, how="inner",
                     suffixes=("_sarmeta", "_pcapmeta"))
    full = pd.merge(full, strace_agg, on=cfg.COL_HASH, how="inner",
                     suffixes=("", "_stracemeta"))
    dup_meta_cols = [c for c in full.columns
                      if c.endswith("_sarmeta") or c.endswith("_pcapmeta") or c.endswith("_stracemeta")]
    full = full.drop(columns=dup_meta_cols)
    full = full.copy()  # defragment
    print(f"[load_tabular_dataset_single_arch:{arch}] Sau khi ghép SAR+PCAP+STRACE: {full.shape}")
    return full


def load_tabular_dataset(strace_batch_size: int = 200_000,
                          nzv_threshold: float = 1e-6) -> pd.DataFrame:
    """
    Pipeline tiền xử lý đầy đủ, GỘP CẢ NHIỀU KIẾN TRÚC (cfg.ARCHITECTURES):

    1. Với MỖI kiến trúc trong cfg.ARCHITECTURES: đọc SAR/PCAP/STRACE, loại
       Unknown, tổng hợp theo Hash, ghép 3 nguồn (load_tabular_dataset_single_arch).
    2. Gộp (concat) kết quả của tất cả kiến trúc lại thành 1 bảng duy nhất.
       Dùng outer join (qua concat + reindex) để tự động xử lý trường hợp
       một số kiến trúc có tập cột hơi khác nhau (VD số core CPU khác nhau
       giữa các kiến trúc) - cột thiếu ở kiến trúc nào sẽ là NaN, được xử
       lý tiếp ở bước 4.
    3. Điền NaN bằng trung bình toàn cục TRÊN TOÀN BỘ dữ liệu đã gộp (không
       phải tính riêng từng kiến trúc) để đảm bảo nhất quán.
    4. Loại cột gần như hằng số TRÊN TOÀN BỘ dữ liệu đã gộp.

    Args:
        strace_batch_size: số dòng đọc mỗi batch khi xử lý STRACE. Giảm số
            này (VD 100_000) nếu máy vẫn báo lỗi memory.
        nzv_threshold: ngưỡng phương sai tối thiểu để giữ lại 1 cột.
    """
    per_arch_tables = []
    for arch in cfg.ARCHITECTURES:
        try:
            t = load_tabular_dataset_single_arch(arch, strace_batch_size=strace_batch_size)
            per_arch_tables.append(t)
        except FileNotFoundError as e:
            print(f"[load_tabular_dataset] BỎ QUA kiến trúc {arch} - không tìm thấy file: {e}")

    if len(per_arch_tables) == 0:
        raise RuntimeError("Không đọc được dữ liệu từ bất kỳ kiến trúc nào trong "
                            f"cfg.ARCHITECTURES = {cfg.ARCHITECTURES}. Kiểm tra lại "
                            "cfg.DATASET_ROOT và cấu trúc thư mục.")

    # Gộp tất cả kiến trúc lại - dùng concat (tự động outer-join theo tên cột,
    # cột nào thiếu ở 1 kiến trúc sẽ thành NaN, được điền ở bước sau)
    full = pd.concat(per_arch_tables, ignore_index=True, sort=False)
    full = full.copy()  # defragment sau concat nhiều bảng lớn
    print(f"\n[load_tabular_dataset] Sau khi GỘP {len(per_arch_tables)} kiến trúc "
          f"({', '.join(cfg.ARCHITECTURES)}): {full.shape}")

    # --- Điền NaN bằng trung bình toàn cục (trên dữ liệu đã gộp) ---
    meta_cols = [c for c in [cfg.COL_HASH, cfg.COL_LABEL, cfg.COL_ARCH] if c in full.columns]
    feature_cols = [c for c in full.select_dtypes(include="number").columns if c not in meta_cols]
    full = fill_missing_global_mean(full, feature_cols)

    # --- Loại cột gần như hằng số (trên dữ liệu đã gộp) ---
    keep_cols = drop_near_zero_variance(full, feature_cols, threshold=nzv_threshold)
    full = full[keep_cols + meta_cols]
    print(f"[load_tabular_dataset] Kết quả cuối cùng (đã gộp {len(cfg.ARCHITECTURES)} "
          f"kiến trúc): {full.shape}")

    return full


if __name__ == "__main__":
    df = load_tabular_dataset()
    print(df[cfg.COL_LABEL].value_counts())
    if cfg.COL_ARCH in df.columns:
        print("\nPhân bố theo kiến trúc:")
        print(df[cfg.COL_ARCH].value_counts())
    df.to_parquet(f"{cfg.RESULTS_DIR}/tabular_merged_{cfg.ARCHITECTURE_TAG}.parquet")
