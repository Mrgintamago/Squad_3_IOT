"""Kiểm tra tiền xử lý không rò rỉ dữ liệu test và chia theo Hash. Chạy: python test_preprocess.py"""

import numpy as np
import pandas as pd

import config as cfg
from preprocess import fit_transform, transform, split_by_hash, apply_split


def make(rows):
    return pd.DataFrame(rows, columns=[cfg.COL_HASH, cfg.COL_LABEL, "a", "b[0]", "const"])


# --- 1. Tập test không được dùng khi fit ---
train = make([["h1", "Mirai", 1.0, np.nan, 5], ["h2", "Benign", 3.0, 4.0, 5], ["h3", "Mirai", np.inf, 6.0, 5]])
test = make([["h4", "Benign", np.nan, np.nan, 99], ["h5", "Mirai", 1000.0, 1000.0, 99]])

X_train, y_train, contract = fit_transform(train)
X_test, y_test = transform(test, contract)

assert contract["raw_columns"] == ["a", "b[0]"], contract              # cột hằng số bị loại
assert contract["columns"] == ["a", "b_0_"]                            # tên đã sanitize
assert contract["fill_values"] == [2.0, 5.0]                           # mean CHỈ trên train, Inf coi là NaN
assert contract["classes"] == ["Benign", "Mirai"]
assert X_test.iloc[0].tolist() == [2.0, 5.0]                           # test điền bằng mean của train
assert not X_train.isna().any().any() and list(y_test) == [0, 1]
assert fit_transform(train)[2] == contract                             # test không đổi contract

# --- 2. Chia theo Hash: không Hash nào ở cả 2 phía, lặp lại cho cùng kết quả ---
rows = [[f"h{i}", "Mirai" if i % 2 else "Benign", float(i), 0.0, 0] for i in range(20)]
rows += [["h1", "Mirai", 99.0, 0.0, 0], ["h2", "Benign", 99.0, 0.0, 0]]  # cùng Hash ở kiến trúc khác
rows += [["rare", "Tsunami", 1.0, 0.0, 0]]                                # lớp chỉ 1 Hash -> bị loại
df = make(rows)

split = split_by_hash(df)
assert not set(split["train"]) & set(split["test"])
assert "rare" not in split["train"] + split["test"]
assert len(split["test"]) == 4                                         # 20% của 20 Hash
assert split == split_by_hash(df)                                      # cùng split_id mỗi lần chạy

tr, te = apply_split(df, split)
assert not set(tr[cfg.COL_HASH]) & set(te[cfg.COL_HASH])               # h1/h2 không bị tách đôi
assert len(tr) + len(te) == len(df) - 1
print("OK")
