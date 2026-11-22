"""
Các mô hình dùng trong pipeline offline, cùng 1 cách gọi:

    m = zoo.build("lgbm").fit(X_train, y_train)
    y_pred = m.predict(X_test)                 # nhãn dạng chuỗi
    p = m.proba(X_test, "Mirai")               # xác suất của 1 lớp

Từ đơn giản đến phức tạp: majority (luôn đoán lớp đông nhất), logreg, tree
(cây nông, độ sâu 6), rf, xgb, lgbm. Siêu tham số RF/XGB/LGBM giống
src/models.py để so được với pipeline cũ. Mọi mô hình đều cân bằng lớp
(class_weight='balanced' hoặc sample_weight tương đương).

Thiếu dữ liệu (NaN, VD cột SAR không có ở 1 kiến trúc): XGBoost/LightGBM tự
xử lý; các mô hình còn lại điền trung vị HỌC TRÊN TRAIN (SimpleImputer trong pipeline).
"""

import pickle

import numpy as np
from lightgbm import LGBMClassifier
from sklearn.dummy import DummyClassifier
from sklearn.ensemble import RandomForestClassifier
from sklearn.impute import SimpleImputer
from sklearn.linear_model import LogisticRegression
from sklearn.pipeline import make_pipeline
from sklearn.preprocessing import LabelEncoder, StandardScaler
from sklearn.tree import DecisionTreeClassifier
from sklearn.utils.class_weight import compute_sample_weight
from xgboost import XGBClassifier

import config as cfg

MODELS = ("majority", "logreg", "tree", "rf", "xgb", "lgbm")


def _estimator(name: str, n_jobs: int, seed: int, **kw):
    if name == "majority":
        return DummyClassifier(strategy="most_frequent")
    if name == "logreg":
        return make_pipeline(SimpleImputer(strategy="median", keep_empty_features=True), StandardScaler(),
                             LogisticRegression(max_iter=kw.get("max_iter", 2000), class_weight="balanced"))
    if name == "tree":
        return make_pipeline(SimpleImputer(strategy="median", keep_empty_features=True),
                             DecisionTreeClassifier(max_depth=kw.get("max_depth", 6),
                                                    class_weight="balanced", random_state=seed))
    if name == "rf":
        return make_pipeline(SimpleImputer(strategy="median", keep_empty_features=True),
                             RandomForestClassifier(n_estimators=kw.get("n_estimators", 300),
                                                    max_depth=kw.get("max_depth"), class_weight="balanced",
                                                    n_jobs=n_jobs, random_state=seed))
    if name == "xgb":
        return XGBClassifier(n_estimators=kw.get("n_estimators", 300), max_depth=kw.get("max_depth", 8),
                             learning_rate=kw.get("learning_rate", 0.1), tree_method="hist",
                             n_jobs=n_jobs, random_state=seed, verbosity=0)
    if name == "lgbm":
        return LGBMClassifier(n_estimators=kw.get("n_estimators", 300), learning_rate=kw.get("learning_rate", 0.1),
                              max_depth=kw.get("max_depth", 8), num_leaves=kw.get("num_leaves", 31),
                              class_weight="balanced", n_jobs=n_jobs, random_state=seed, verbose=-1,
                              deterministic=True, force_row_wise=True)
    raise ValueError(f"mô hình không hợp lệ: {name} (chọn trong {MODELS})")


class Model:
    def __init__(self, name: str, n_jobs: int = cfg.N_JOBS, seed: int = cfg.OFFLINE_SEED, **kw):
        self.name, self.kw = name, kw
        self.est = _estimator(name, n_jobs, seed, **kw)
        self.le = LabelEncoder()

    @property
    def classes_(self):
        return list(self.le.classes_)

    def fit(self, X, y):
        y_enc = self.le.fit_transform(np.asarray(y, dtype=object))
        if self.name == "xgb":
            self.est.fit(X, y_enc, sample_weight=compute_sample_weight("balanced", y_enc))
        else:
            self.est.fit(X, y_enc)
        return self

    def predict(self, X):
        return self.le.inverse_transform(np.asarray(self.est.predict(X)).astype(int))

    def predict_proba(self, X):
        return self.est.predict_proba(X)

    def proba(self, X, label: str):
        """Xác suất của 1 lớp (0 nếu lớp đó không có trong train)."""
        if label not in self.classes_:
            return np.zeros(len(X))
        return self.predict_proba(X)[:, self.classes_.index(label)]

    @property
    def booster(self):
        """Mô hình gốc (bỏ lớp Pipeline) - dùng cho SHAP / feature_importances_."""
        return self.est[-1] if hasattr(self.est, "steps") else self.est

    def size_bytes(self) -> int:
        b = self.booster
        if self.name == "lgbm":
            return len(b.booster_.model_to_string().encode())
        if self.name == "xgb":
            return len(b.get_booster().save_raw("ubj"))
        return len(pickle.dumps(self.est))


def build(name: str, **kw) -> Model:
    return Model(name, **kw)
