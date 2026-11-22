"""
Chia dữ liệu THEO HASH (mỗi Hash là 1 dòng trong mọi bảng của pipeline offline,
nên chia theo dòng của bảng = chia theo Hash, không Hash nào ở 2 phía).

- main: train 64% / validation 16% / test 20%, phân tầng theo (họ, kiến trúc).
  Validation dùng để chọn đặc trưng, K, ngưỡng; test chỉ dùng để báo cáo.
- loao: giữ lại 1 kiến trúc làm test; 3 kiến trúc còn lại chia train/validation.
- few_shot: từ tập loao, chuyển 1 tỉ lệ nhỏ Hash của kiến trúc test sang train.
"""

import hashlib
import json
import math
import os

import numpy as np
import pandas as pd
from sklearn.model_selection import StratifiedGroupKFold, StratifiedKFold, train_test_split

import config as cfg


def _strata(df: pd.DataFrame, min_count: int = 4) -> pd.Series:
    """Khóa phân tầng họ|kiến trúc; nhóm quá nhỏ lùi về họ, vẫn nhỏ thì gom 'rare'."""
    key = df["MalwareFamily"].astype(str) + "|" + df["Arch"].astype(str)
    small = key.map(key.value_counts()) < min_count
    key[small] = df.loc[small, "MalwareFamily"].astype(str)
    small = key.map(key.value_counts()) < min_count
    key[small] = "rare"
    return key


def _split_id(test: list) -> str:
    return hashlib.sha1("\n".join(sorted(test)).encode()).hexdigest()[:8]


MAX_GROUP_IN_EVAL = 100   # nhóm bản ghi giống hệt lớn hơn ngưỡng này luôn vào train (tránh nhóm khổng lồ làm lệch val/test)


def make_group_split(df: pd.DataFrame, seed: int = cfg.OFFLINE_SEED) -> dict:
    """Như make_split nhưng các Hash có bản ghi strace giống hệt (cùng strace_sig) luôn ở CÙNG một phần.
    Nhóm có > MAX_GROUP_IN_EVAL Hash (VD 1.662 Hash lành tính ARM chung 1 bản ghi) đưa hẳn vào train; phần còn lại chia
    theo nhóm, phân tầng (họ, kiến trúc), test ~20% và val ~20% phần dư của phần không bị ép vào train.
    Kích thước thực tế chỉ xấp xỉ 64/16/20 và test thiếu các bản ghi trùng cỡ lớn (ghi trong kết quả)."""
    df = df.reset_index(drop=True)
    strata, groups = _strata(df).to_numpy(), df["strace_sig"].to_numpy()
    size = pd.Series(groups).map(pd.Series(groups).value_counts()).to_numpy()
    forced, free = np.flatnonzero(size > MAX_GROUP_IN_EVAL), np.flatnonzero(size <= MAX_GROUP_IN_EVAL)

    rng = np.random.default_rng(seed)

    def first_fold(sub_idx):
        # StratifiedGroupKFold xếp nhóm lớn vào cùng một vị trí fold dù đổi seed, nên chọn NGẪU NHIÊN fold làm phần giữ lại
        cv = StratifiedGroupKFold(5, shuffle=True, random_state=seed)
        folds = list(cv.split(np.zeros(len(sub_idx)), strata[sub_idx], groups[sub_idx]))
        a, b = folds[int(rng.integers(5))]
        return sub_idx[a], sub_idx[b]

    rest, test = first_fold(free)
    train, val = first_fold(rest)
    train = np.concatenate([train, forced])
    h = df["Hash"].to_numpy()
    return {"seed": seed, "mode": "grouped", "max_group_in_eval": MAX_GROUP_IN_EVAL, "n_forced_train": int(len(forced)),
            "split_id": _split_id(list(h[test])),
            "train": sorted(h[train]), "val": sorted(h[val]), "test": sorted(h[test])}


def make_split(df: pd.DataFrame, seed: int = cfg.OFFLINE_SEED) -> dict:
    if cfg.OFFLINE_SPLIT_MODE == "grouped":
        return make_group_split(df, seed)
    h = df["Hash"].to_numpy()
    rest, test = train_test_split(h, test_size=cfg.TEST_SIZE, random_state=seed, stratify=_strata(df))
    rest_df = df[df["Hash"].isin(set(rest))]
    train, val = train_test_split(rest_df["Hash"].to_numpy(), test_size=cfg.OFFLINE_VAL_SIZE,
                                  random_state=seed, stratify=_strata(rest_df))
    return {"seed": seed, "split_id": _split_id(list(test)),
            "train": sorted(train), "val": sorted(val), "test": sorted(test)}


def get_split(df: pd.DataFrame, force: bool = False) -> dict:
    """Split chính, ghi ở outputs/results/offline/split_offline.json để mọi thí nghiệm dùng chung."""
    if not cfg.is_default_dataset_root():
        raise ValueError(f"DATASET_ROOT = {cfg.DATASET_ROOT} không phải dataset/ gốc: split chính ({cfg.OFFLINE_SPLIT_PATH}) "
                         "chỉ dành cho dataset gốc (D4), không tạo hay ghi đè cho dữ liệu khác.")
    if os.path.exists(cfg.OFFLINE_SPLIT_PATH) and not force:
        with open(cfg.OFFLINE_SPLIT_PATH, encoding="utf-8") as f:
            split = json.load(f)
        if set(split["train"]) | set(split["val"]) | set(split["test"]) == set(df["Hash"]):
            return split
    split = make_split(df)
    with open(cfg.OFFLINE_SPLIT_PATH, "w", encoding="utf-8") as f:
        json.dump(split, f, indent=0)
    return split


def apply(df: pd.DataFrame, split: dict):
    """(train, val, test) - mỗi phần là DataFrame con theo danh sách Hash của split."""
    return tuple(df[df["Hash"].isin(set(split[k]))].reset_index(drop=True)
                 for k in ("train", "val", "test"))


def masks(hashes, split: dict):
    """Mảng bool train/val/test cho 1 dãy Hash bất kỳ (VD info['Hash'] của get_xy)."""
    hashes = pd.Series(hashes)
    return tuple(hashes.isin(set(split[k])).to_numpy() for k in ("train", "val", "test"))


def loao(df: pd.DataFrame, held_arch: str, seed: int = cfg.OFFLINE_SEED) -> dict:
    """Leave-one-architecture-out: test = toàn bộ Hash của held_arch."""
    src = df[df["Arch"] != held_arch]
    train, val = train_test_split(src["Hash"].to_numpy(), test_size=cfg.OFFLINE_VAL_SIZE,
                                  random_state=seed, stratify=_strata(src))
    test = sorted(df.loc[df["Arch"] == held_arch, "Hash"])
    return {"seed": seed, "held_arch": held_arch, "split_id": _split_id(test),
            "train": sorted(train), "val": sorted(val), "test": test}


def few_shot(df: pd.DataFrame, split: dict, frac: float, seed: int = cfg.OFFLINE_SEED) -> dict:
    """Chuyển ceil(frac * |test|) Hash của kiến trúc test sang train (phân tầng theo họ nếu được)."""
    test_df = df[df["Hash"].isin(set(split["test"]))]
    k = max(1, math.ceil(frac * len(test_df)))
    labels = test_df["MalwareFamily"]
    strat = labels if labels.value_counts().min() >= 2 and k >= labels.nunique() else None
    try:
        moved, _ = train_test_split(test_df["Hash"].to_numpy(), train_size=k, random_state=seed, stratify=strat)
    except ValueError:
        moved = np.random.default_rng(seed).choice(test_df["Hash"].to_numpy(), size=k, replace=False)
    moved = set(moved)
    return {**split, "few_shot_frac": frac, "n_moved": len(moved),
            "train": sorted(set(split["train"]) | moved),
            "test": sorted(set(split["test"]) - moved)}


def kfold(y, n_splits: int = 5, seed: int = cfg.OFFLINE_SEED):
    """Chia k phần phân tầng theo nhãn (dùng TRONG tập train, VD để xếp hạng đặc trưng)."""
    return list(StratifiedKFold(n_splits, shuffle=True, random_state=seed).split(np.zeros(len(y)), y))
