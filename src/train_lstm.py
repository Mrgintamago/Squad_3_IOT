"""
Mô hình 3: LSTM trên CHUỖI CÁC CỬA SỔ Call_* liên tiếp theo thời gian
(điểm mới so với bài báo gốc - bài gốc chỉ tổng hợp thống kê rồi dùng ML
cổ điển, chưa khai thác thứ tự thời gian giữa các cửa sổ).

QUAN TRỌNG - đã xác nhận từ description.xlsx (sheet 'strace'):
Mỗi dòng trong STRACE.parquet là 1 cửa sổ trượt 20-syscall ĐÃ ĐƯỢC ĐẾM SẴN.
Đây là CHUỖI ĐA BIẾN (multivariate time series): mỗi Hash có nhiều dòng
(cửa sổ) liên tiếp theo thời gian, mỗi dòng là 1 vector đặc trưng Call_*.

AN TOÀN RAM: file strace.parquet thật có thể lên tới ~30 triệu dòng (đã xác
nhận thực tế trên kiến trúc MIPS). Vì SEQ_MAX_LEN chỉ giữ lại N cửa sổ ĐẦU
TIÊN của mỗi Hash (mặc định 30), ta CHỈ CẦN lưu tối đa 30 dòng/Hash trong
lúc đọc theo batch - không bao giờ giữ toàn bộ file gốc trong RAM. Với
~4,300 mẫu (Hash) x 30 cửa sổ x ~127 đặc trưng, tổng dữ liệu giữ lại chỉ
khoảng vài chục MB, dù file gốc có hàng chục triệu dòng.
"""

import gc
import numpy as np
import pandas as pd
import pyarrow.parquet as pq
from sklearn.preprocessing import LabelEncoder, StandardScaler
from sklearn.model_selection import train_test_split
from sklearn.utils.class_weight import compute_class_weight
from tensorflow.keras.models import Sequential
from tensorflow.keras.layers import Masking, LSTM, Bidirectional, Dense, Dropout
from tensorflow.keras.utils import to_categorical

import config as cfg
from evaluate import evaluate_model, print_full_report, evaluate_target_attack


def get_union_call_columns(paths: list) -> list:
    """
    Vì mỗi kiến trúc có thể có tập lệnh gọi hệ thống (syscall) hơi khác
    nhau (VD ARM có thể có Call_epoll_pwait mà x86 không có), cần lấy HỢP
    (union) toàn bộ cột Call_* qua tất cả kiến trúc TRƯỚC khi đọc dữ liệu,
    để mọi mẫu (dù thuộc kiến trúc nào) đều có cùng số chiều đặc trưng khi
    đưa vào LSTM. Chỉ đọc schema (không đọc dữ liệu) nên rất nhanh và nhẹ.
    """
    all_cols = set()
    for path in paths:
        schema_names = pq.ParquetFile(path).schema_arrow.names
        call_cols = [c for c in schema_names if c.startswith(cfg.STRACE_CALL_PREFIX)]
        all_cols.update(call_cols)
    result = sorted(all_cols)
    print(f"[get_union_call_columns] Tổng số cột Call_* (hợp qua {len(paths)} "
          f"kiến trúc): {len(result)}")
    return result


def build_call_sequences_streaming(path: str, seq_max_len: int, call_cols: list,
                                    batch_size: int = 50_000,
                                    sequences: dict = None, labels: dict = None):
    """
    Đọc STRACE theo batch bằng pyarrow, với mỗi Hash CHỈ GIỮ TỐI ĐA
    seq_max_len dòng đầu tiên xuất hiện (theo đúng thứ tự đọc từ file gốc).
    Các dòng sau đó của cùng Hash (nếu có) bị bỏ qua ngay khi đọc, không bao
    giờ được nạp thêm vào RAM - đây là điểm mấu chốt giúp tránh tràn RAM dù
    file gốc có hàng chục triệu dòng.

    LƯU Ý VỀ RAM: batch_size mặc định đã giảm xuống 50.000 (thay vì 200.000)
    và có gọi gc.collect() định kỳ để tránh lỗi "Unable to allocate ... MiB"
    do bộ nhớ bị PHÂN MẢNH sau khi chạy liên tục qua nhiều batch/nhiều kiến
    trúc trên Windows (không phải do thiếu RAM tổng thể - lỗi này có thể
    xảy ra ngay cả khi cần cấp phát rất ít bộ nhớ). Nếu vẫn gặp lỗi tương
    tự, giảm tiếp batch_size xuống 20_000 hoặc 10_000.

    Args:
        call_cols: danh sách cột Call_* CỐ ĐỊNH (dùng chung cho mọi kiến
            trúc, lấy từ get_union_call_columns()) - cột nào không có ở
            kiến trúc này sẽ được coi là 0 (reindex).
        sequences, labels: dict có sẵn để CỘNG DỒN kết quả khi gọi hàm này
            nhiều lần cho nhiều kiến trúc khác nhau. None = tạo dict mới.

    Trả về:
        sequences: dict {Hash: list các vector Call_* (tối đa seq_max_len phần tử)}
        labels: dict {Hash: MalwareFamily}
    """
    if sequences is None:
        sequences = {}
    if labels is None:
        labels = {}

    parquet_file = pq.ParquetFile(path)
    total_rows_seen = 0

    for i, batch in enumerate(parquet_file.iter_batches(batch_size=batch_size)):
        chunk = batch.to_pandas()
        chunk = chunk[~chunk[cfg.COL_LABEL].isin(cfg.DROP_LABELS)]
        if len(chunk) == 0:
            del chunk
            continue

        # Reindex theo bộ cột Call_* THỐNG NHẤT qua mọi kiến trúc - cột
        # nào kiến trúc này không có sẽ tự động thành 0 (fill_value=0)
        call_values = chunk.reindex(columns=call_cols, fill_value=0).to_numpy(dtype="float32")
        hashes = chunk[cfg.COL_HASH].to_numpy()
        fam = chunk[cfg.COL_LABEL].to_numpy()

        for h, row, lbl in zip(hashes, call_values, fam):
            if h not in sequences:
                sequences[h] = []
                labels[h] = lbl
            if len(sequences[h]) < seq_max_len:
                # .copy() để không giữ tham chiếu tới toàn bộ mảng call_values
                # lớn hơn (giúp call_values được giải phóng thật sự sau batch này)
                sequences[h].append(row.copy())
            # Nếu đã đủ seq_max_len dòng cho Hash này, bỏ qua các dòng sau -
            # KHÔNG lưu thêm, giữ RAM luôn giới hạn dù file gốc còn rất dài.

        total_rows_seen += len(chunk)
        print(f"  [batch {i}] đã quét {len(chunk):,} dòng "
              f"(tổng lũy kế: {total_rows_seen:,}, số Hash duy nhất: {len(sequences):,})")

        # Dọn rác chủ động - giải phóng bộ nhớ của batch này ngay, tránh
        # tích tụ/phân mảnh qua hàng chục/hàng trăm batch liên tiếp
        del chunk, call_values, hashes, fam
        if i % 5 == 0:
            gc.collect()

    gc.collect()
    print(f"[build_call_sequences_streaming] Hoàn tất kiến trúc này: "
          f"{len(sequences):,} mẫu lũy kế")
    return sequences, labels


def sequences_to_arrays(sequences: dict, labels: dict, call_cols: list, seq_max_len: int,
                          min_samples_per_class: int = 2):
    """
    Chia train/test theo Hash, rồi chuyển thành mảng 3D (n_samples,
    seq_max_len, n_features) đã pad bằng 0. StandardScaler chỉ fit trên
    cửa sổ của tập train. Trả về (X_train, X_test, y_train, y_test, le, scaler).

    Tự động loại bỏ các Hash thuộc LỚP QUÁ HIẾM (dưới min_samples_per_class
    mẫu) trước khi tạo mảng - lý do giống hệt drop_rare_classes() trong
    preprocess.py: train_test_split(..., stratify=y) sẽ crash nếu có lớp
    chỉ có 1 mẫu (không đủ chia vào cả train và test).
    """
    # Đếm số Hash theo từng nhãn, loại nhãn có quá ít mẫu
    label_counts = pd.Series(list(labels.values())).value_counts()
    rare_labels = label_counts[label_counts < min_samples_per_class].index.tolist()
    if rare_labels:
        print(f"\n[sequences_to_arrays] CẢNH BÁO: loại bỏ {len(rare_labels)} lớp có "
              f"dưới {min_samples_per_class} mẫu:")
        for c in rare_labels:
            print(f"    - {c}: {label_counts[c]} mẫu")

    hash_list = [h for h in sequences.keys() if labels[h] not in rare_labels]
    n_features = len(call_cols)

    label_encoder = LabelEncoder()
    y = label_encoder.fit_transform([labels[h] for h in hash_list])

    # Chia train/test theo Hash TRƯỚC, rồi mới fit scaler CHỈ trên cửa sổ
    # của Hash thuộc train - fit trên toàn bộ là rò rỉ phân phối tập test
    h_train, h_test, y_train, y_test = train_test_split(
        hash_list, y, test_size=cfg.TEST_SIZE, random_state=cfg.RANDOM_STATE, stratify=y
    )
    scaler = StandardScaler()
    scaler.fit(np.concatenate([np.array(sequences[h]) for h in h_train], axis=0))

    def to_padded(hashes):
        X = np.zeros((len(hashes), seq_max_len, n_features), dtype="float32")
        for i, h in enumerate(hashes):
            seq_scaled = scaler.transform(np.array(sequences[h]))
            length = min(len(seq_scaled), seq_max_len)
            X[i, :length, :] = seq_scaled[:length]
        return X

    return to_padded(h_train), to_padded(h_test), y_train, y_test, label_encoder, scaler


def build_lstm_model(seq_max_len: int, num_features: int, num_classes: int):
    model = Sequential([
        Masking(mask_value=0.0, input_shape=(seq_max_len, num_features)),
        Bidirectional(LSTM(64, return_sequences=False)),
        Dropout(0.4),
        Dense(64, activation="relu"),
        Dropout(0.3),
        Dense(num_classes, activation="softmax"),
    ])
    model.compile(optimizer="adam", loss="categorical_crossentropy", metrics=["accuracy"])
    model.summary()
    return model


def compute_keras_class_weights(y_train):
    classes = np.unique(y_train)
    weights = compute_class_weight(class_weight="balanced", classes=classes, y=y_train)
    return dict(zip(classes, weights))


if __name__ == "__main__":
    import os
    import pandas as pd
    from evaluate import results_to_dataframe

    # Lấy bộ cột Call_* thống nhất qua TẤT CẢ kiến trúc trước (chỉ đọc
    # schema, rất nhanh) để đảm bảo mọi mẫu có cùng số chiều đặc trưng
    all_strace_paths = [cfg.get_arch_paths(arch)["strace"] for arch in cfg.ARCHITECTURES]
    call_cols = get_union_call_columns(all_strace_paths)

    # Lặp qua từng kiến trúc, cộng dồn vào CHUNG 1 dict sequences/labels
    sequences, labels = None, None
    for arch in cfg.ARCHITECTURES:
        print(f"\n{'='*60}\n[main] Đang xử lý kiến trúc: {arch}\n{'='*60}")
        strace_path = cfg.get_arch_paths(arch)["strace"]
        try:
            sequences, labels = build_call_sequences_streaming(
                strace_path, seq_max_len=cfg.SEQ_MAX_LEN, call_cols=call_cols,
                batch_size=50_000, sequences=sequences, labels=labels,
            )
        except FileNotFoundError as e:
            print(f"[main] BỎ QUA kiến trúc {arch} - không tìm thấy file: {e}")

    X_train, X_test, y_train, y_test, le, scaler = sequences_to_arrays(
        sequences, labels, call_cols, cfg.SEQ_MAX_LEN)
    num_classes = len(le.classes_)
    num_features = len(call_cols)
    print(f"[main] X_train shape: {X_train.shape}, X_test shape: {X_test.shape}, "
          f"số lớp: {num_classes}")

    class_weights = compute_keras_class_weights(y_train)

    y_train_cat = to_categorical(y_train, num_classes=num_classes)
    y_test_cat = to_categorical(y_test, num_classes=num_classes)

    model = build_lstm_model(cfg.SEQ_MAX_LEN, num_features, num_classes)
    model.fit(
        X_train, y_train_cat,
        validation_split=0.1,
        epochs=20,
        batch_size=64,
        class_weight=class_weights,
        verbose=1,
    )

    y_pred_proba = model.predict(X_test)
    y_pred = np.argmax(y_pred_proba, axis=1)

    lstm_result = evaluate_model(y_test, y_pred, cfg.LSTM_MODEL_NAME)
    print_full_report(y_test, y_pred, le, cfg.LSTM_MODEL_NAME)

    # Test riêng với tấn công mục tiêu (VD Mirai) - đúng yêu cầu đồ án
    evaluate_target_attack(y_test, y_pred, le, cfg.TARGET_ATTACK, cfg.LSTM_MODEL_NAME)

    model.save(f"{cfg.MODELS_DIR}/lstm_model.keras")

    # --- Ghi kết quả LSTM vào CHUNG 1 file so sánh với 3 mô hình cây ---
    # (RandomForest/XGBoost/LightGBM đã ghi vào file này khi chạy
    # train_tree_models.py trước đó) để bước select_and_test_attack.py có
    # thể xét cả 4 mô hình khi chọn mô hình tốt nhất.
    comparison_path = cfg.COMPARISON_CSV_PATH
    lstm_df = results_to_dataframe([lstm_result])

    if os.path.exists(comparison_path):
        existing = pd.read_csv(comparison_path)
        # Loại kết quả LSTM cũ (nếu chạy lại nhiều lần) trước khi nối thêm
        existing = existing[existing["model"] != cfg.LSTM_MODEL_NAME]
        combined = pd.concat([existing, lstm_df], ignore_index=True)
    else:
        print("[train_lstm] CHƯA có file so sánh từ train_tree_models.py - "
              "hãy chạy train_tree_models.py trước để có đủ cả 4 mô hình "
              "trong 1 bảng so sánh. Tạm thời chỉ lưu kết quả LSTM.")
        combined = lstm_df

    combined.to_csv(comparison_path, index=False)
    print(f"\n[train_lstm] Đã cập nhật bảng so sánh chung: {comparison_path}")
    print(combined.to_string(index=False))