"""
Tiền xử lý: mã hóa nhãn, chia train/test, và 2 chiến lược xử lý mất cân bằng
lớp giống bài báo gốc (CW = class weighting, SM = SMOTE chỉ trên tập train).
"""

import hashlib
import json
import os
import re
import numpy as np
import pandas as pd
from sklearn.model_selection import train_test_split
from sklearn.preprocessing import LabelEncoder
from sklearn.utils.class_weight import compute_class_weight
from imblearn.over_sampling import SMOTE

import config as cfg


def sanitize_column_names(columns) -> list:
    """
    XGBoost không cho phép tên cột chứa các ký tự [, ], < (thường gặp trong
    đặc trưng SAR như 'cpu-load[0].usr', 'interrupts[<number>].intr').
    Thay các ký tự này bằng '_' để cả Random Forest lẫn XGBoost/LightGBM
    đều chạy được với cùng 1 bộ dữ liệu, không đổi ý nghĩa của cột.
    """
    return [re.sub(r"[\[\]<>]", "_", str(c)) for c in columns]


def drop_rare_classes(df: pd.DataFrame, min_samples: int = 2) -> pd.DataFrame:
    """
    Loại bỏ các lớp có SỐ MẪU DƯỚI min_samples trước khi chia train/test.

    BẮT BUỘC phải làm bước này khi gộp nhiều kiến trúc, vì scikit-learn's
    train_test_split(..., stratify=y) YÊU CẦU mỗi lớp phải có >= 2 mẫu (để
    chia được ít nhất 1 mẫu vào train và 1 mẫu vào test). Một lớp chỉ có
    1 mẫu (VD Rudedevil khi gộp cả 4 kiến trúc) sẽ làm crash toàn bộ script
    với lỗi "The least populated class in y has only 1 member" nếu không
    được loại bỏ trước.
    """
    counts = df[cfg.COL_LABEL].value_counts()
    rare_classes = counts[counts < min_samples].index.tolist()

    if rare_classes:
        print(f"\n[drop_rare_classes] CẢNH BÁO: loại bỏ {len(rare_classes)} lớp có "
              f"dưới {min_samples} mẫu (không đủ để chia train/test có ý nghĩa):")
        for c in rare_classes:
            print(f"    - {c}: {counts[c]} mẫu")
        print("  => Cần nêu rõ hạn chế này trong báo cáo (dữ liệu quá hiếm ở "
              "một số họ mã độc, không đủ để đánh giá đáng tin cậy).")
        df = df[~df[cfg.COL_LABEL].isin(rare_classes)].copy()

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


META_COLS = [cfg.COL_HASH, cfg.COL_LABEL, cfg.COL_ARCH]


def _numeric_features(df: pd.DataFrame) -> pd.DataFrame:
    """Bỏ cột meta, giữ cột số, đổi Inf -> NaN."""
    X = df.drop(columns=[c for c in META_COLS if c in df.columns]).select_dtypes(include="number")
    # Dùng numpy thay vì df.replace([inf, -inf], ...): replace lỗi IndexError
    # trên DataFrame phân mảnh (nhiều lần concat/merge, như SAR+PCAP+STRACE)
    values = X.to_numpy(dtype="float64", copy=True)
    values[np.isinf(values)] = np.nan
    return pd.DataFrame(values, index=X.index, columns=X.columns)


def fit_transform(train_df: pd.DataFrame, nzv_threshold: float = 1e-6):
    """
    NƠI DUY NHẤT "học" tiền xử lý - chỉ được gọi trên TẬP TRAIN:
    giá trị điền NaN (mean), cột giữ lại (lọc NZV), danh sách nhãn.
    Trả về (X_train, y_train, contract). contract là dict thuần (lưu JSON
    được) để transform() và chương trình C tạo đúng vector đặc trưng.
    """
    X = _numeric_features(train_df)
    fill_values = X.mean().fillna(0)  # cột toàn NaN trên train -> 0
    X = X.fillna(fill_values)
    keep_cols = drop_near_zero_variance(X, list(X.columns), nzv_threshold)
    contract = {
        "raw_columns": keep_cols,                              # tên cột gốc, đúng thứ tự
        "columns": sanitize_column_names(keep_cols),           # tên sau khi sanitize (XGBoost)
        "fill_values": [float(fill_values[c]) for c in keep_cols],
        "classes": sorted(train_df[cfg.COL_LABEL].unique().tolist()),
    }
    return transform(train_df, contract) + (contract,)


def transform(df: pd.DataFrame, contract: dict):
    """Áp contract đã học lên bất kỳ tập nào (train/test/dữ liệu mới). Trả về (X, y)."""
    X = _numeric_features(df).reindex(columns=contract["raw_columns"])
    X = X.fillna(dict(zip(contract["raw_columns"], contract["fill_values"])))
    X.columns = contract["columns"]
    y = label_encoder(contract).transform(df[cfg.COL_LABEL])  # nhãn lạ -> ValueError
    return X, y


def label_encoder(contract: dict) -> LabelEncoder:
    return LabelEncoder().fit(contract["classes"])


def split_by_hash(df: pd.DataFrame) -> dict:
    """
    Chia hold-out test 20% THEO HASH (giữ tỉ lệ lớp, giống bài báo gốc),
    TRƯỚC mọi bước fit tiền xử lý. Cùng 1 Hash (VD xuất hiện ở 2 kiến trúc)
    luôn nằm trọn ở 1 phía. Lớp có < 2 Hash bị loại (stratify cần >= 2).
    Trả về dict lưu JSON được: split_id, train, test (danh sách Hash).
    split_id đổi khi danh sách test đổi -> biết 2 kết quả có cùng tập test không.
    """
    per_hash = drop_rare_classes(df.drop_duplicates(cfg.COL_HASH))
    h_train, h_test = train_test_split(
        per_hash[cfg.COL_HASH].tolist(), test_size=cfg.TEST_SIZE,
        random_state=cfg.RANDOM_STATE, stratify=per_hash[cfg.COL_LABEL],
    )
    test = sorted(h_test)
    split = {
        "split_id": hashlib.sha1("\n".join(test).encode()).hexdigest()[:8],
        "train": sorted(h_train),
        "test": test,
    }
    print(f"[split_by_hash] {split['split_id']}: train {len(h_train):,} Hash, test {len(test):,} Hash")
    return split


def save_split(split: dict):
    with open(cfg.SPLIT_PATH, "w", encoding="utf-8") as f:
        json.dump(split, f, indent=1)


def load_split() -> dict:
    """Đọc split do train_tree_models.py ghi - LSTM (và mô hình theo cửa sổ)
    phải dùng đúng danh sách Hash này để bảng so sánh công bằng."""
    if not os.path.exists(cfg.SPLIT_PATH):
        raise FileNotFoundError(f"Chưa có {cfg.SPLIT_PATH} - chạy train_tree_models.py trước")
    with open(cfg.SPLIT_PATH, encoding="utf-8") as f:
        return json.load(f)


def apply_split(df: pd.DataFrame, split: dict):
    """Trả về (train_df, test_df) theo danh sách Hash trong split."""
    return (df[df[cfg.COL_HASH].isin(set(split["train"]))],
            df[df[cfg.COL_HASH].isin(set(split["test"]))])


def get_class_weights(y_train) -> dict:
    """Tính class_weight cho chiến lược CW-CV."""
    classes = np.unique(y_train)
    weights = compute_class_weight(class_weight="balanced", classes=classes, y=y_train)
    return dict(zip(classes, weights))


def apply_smote(X_train, y_train):
    """
    Áp dụng SMOTE CHỈ trên tập train (chiến lược SM-CV) - không áp lên test
    để tránh rò rỉ thông tin, đúng như bài báo gốc lưu ý.

    Tự động điều chỉnh k_neighbors theo lớp có ít mẫu nhất, vì SMOTE mặc
    định cần >= 6 mẫu/lớp (k_neighbors=5) mới chạy được. Với dữ liệu thật
    có lớp cực hiếm (VD 'Generic' chỉ 2 mẫu trên kiến trúc MIPS), cần giảm
    k_neighbors xuống tương ứng, nếu không sẽ báo lỗi ValueError.
    """
    class_counts = pd.Series(y_train).value_counts()
    min_class_count = class_counts.min()

    if min_class_count < 2:
        print(f"[SMOTE] CẢNH BÁO: có lớp chỉ {min_class_count} mẫu trong tập train - "
              f"KHÔNG THỂ áp dụng SMOTE cho lớp này (cần tối thiểu 2 mẫu). "
              f"Bỏ qua SMOTE, chỉ dùng class weighting (CW-CV) cho lớp cực hiếm này.")
        return X_train, y_train

    k_neighbors = min(5, min_class_count - 1)
    if k_neighbors < 5:
        print(f"[SMOTE] Lớp nhỏ nhất chỉ có {min_class_count} mẫu -> giảm "
              f"k_neighbors từ 5 xuống {k_neighbors} để tránh lỗi.")

    sm = SMOTE(random_state=cfg.RANDOM_STATE, k_neighbors=k_neighbors)
    X_res, y_res = sm.fit_resample(X_train, y_train)
    print(f"[SMOTE] Trước: {X_train.shape[0]:,} mẫu -> Sau: {X_res.shape[0]:,} mẫu")
    return X_res, y_res