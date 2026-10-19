"""
Tiền xử lý: mã hóa nhãn, chia train/test, và 2 chiến lược xử lý mất cân bằng
lớp giống bài báo gốc (CW = class weighting, SM = SMOTE chỉ trên tập train).
"""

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


def prepare_features_labels(df: pd.DataFrame, min_samples_per_class: int = 2):
    """Tách X (đặc trưng số) và y (nhãn đã encode). Tự động loại lớp quá hiếm."""
    df = drop_rare_classes(df, min_samples=min_samples_per_class)

    drop_cols = [c for c in [cfg.COL_LABEL, cfg.COL_HASH, cfg.COL_ARCH] if c in df.columns]
    X = df.drop(columns=drop_cols)
    X = X.select_dtypes(include="number").fillna(0)  # giữ cột số, NaN -> 0
    X.columns = sanitize_column_names(X.columns)  # né lỗi XGBoost với [, ], <

    le = LabelEncoder()
    y = le.fit_transform(df[cfg.COL_LABEL])
    print(f"[prepare_features_labels] X: {X.shape}, số lớp: {len(le.classes_)}")
    print(f"Nhãn: {dict(zip(le.classes_, range(len(le.classes_))))}")
    return X, y, le


def train_test_split_stratified(X, y):
    """Chia hold-out test 20% (giữ nguyên tỉ lệ lớp, giống bài báo gốc)."""
    X_train, X_test, y_train, y_test = train_test_split(
        X, y,
        test_size=cfg.TEST_SIZE,
        random_state=cfg.RANDOM_STATE,
        stratify=y,
    )
    print(f"[split] Train: {X_train.shape}, Test: {X_test.shape}")
    return X_train, X_test, y_train, y_test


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