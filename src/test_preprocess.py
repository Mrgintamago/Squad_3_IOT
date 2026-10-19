"""Kiểm tra: tập test không ảnh hưởng gì tới contract. Chạy: python test_preprocess.py"""

import numpy as np
import pandas as pd

import config as cfg
from preprocess import fit_transform, transform


def make(rows):
    return pd.DataFrame(rows, columns=[cfg.COL_HASH, cfg.COL_LABEL, "a", "b[0]", "const"])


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
print("OK")
