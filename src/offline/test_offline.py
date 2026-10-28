"""
Kiểm tra nhanh phần nền của pipeline offline (in "OK" nếu đạt). Chạy từ src/:
    python -m offline.test_offline

- tên syscall gộp đúng giữa kiến trúc
- bảng tiền tố nhân quả: chỉ dùng tối đa N dòng đầu, và khớp bảng cả lần chạy khi N >= độ dài
- split không có Hash nào ở 2 phía, giữ lại kiến trúc đúng, học thêm ít mẫu đúng số lượng
- chỉ số: tách báo nhầm Mirai, ngưỡng theo FPR
- cache đặc trưng theo DATASET_ROOT: thư mục dữ liệu khác không đọc nhầm cache của dataset/ gốc, không ghi đè tập chia
  (chỉ chạy bằng pytest)
"""

import json
import os

import numpy as np
import pandas as pd
import pytest

import config as cfg
from offline import data, features, metrics, splits


def test_semantic_names():
    cases = {"Call_chown32": "chown", "Call_fstat64": "fstat", "Call_clock_gettime64": "clock_gettime",
             "Call_clock_nanosleep_time64": "clock_nanosleep", "Call__llseek": "lseek",
             "Call__newselect": "select", "Call_rt_sigaction": "sigaction", "Call_openat": "open",
             "Call_set_tls": "set_thread_area", "Call_mmap2": "mmap", "Call_wait4": "wait4",
             "Call_epoll_create1": "epoll_create1", "Call_dup2": "dup2"}
    for col, want in cases.items():
        assert features.semantic_name(col) == want, (col, features.semantic_name(col), want)
    assert len(features.truncated_calls()) == 23


def test_prefix_causal(full):
    rng = np.random.default_rng(0)
    for n in (1, 20, 1000):
        pre = features.load_prefix("strace", n).merge(full[["Hash", "n_strace"]], on="Hash")
        assert (pre["n_avail_strace"] == np.minimum(n, pre["n_strace"])).all(), f"strace N={n}"
    # N >= độ dài bản ghi -> thống kê tiền tố = thống kê cả lần chạy
    pre = features.load_prefix("strace", 1000).merge(full, on="Hash", suffixes=("", "_full"))
    short = pre[pre["n_strace"] <= 1000].iloc[rng.choice((pre["n_strace"] <= 1000).sum(), 200, replace=False)]
    for c in [c for c in pre.columns if c.startswith("strace_sem_") and not c.endswith("_full")][:60]:
        assert np.allclose(short[c], short[f"{c}_full"], atol=1e-4), c
    for n in (1, 10):
        sar = features.load_prefix("sar", n).merge(full[["Hash", "n_sar"]], on="Hash")
        # SAR có lúc 2 dòng cùng 1 giây (interval = 0) nên chỉ kiểm không vượt độ dài thật
        assert (sar["n_avail_sar"] <= sar["n_sar"]).all(), f"sar T={n}"
        assert (sar["n_avail_sar"] <= n).mean() > 0.95, f"sar T={n}: quá nhiều Hash vượt T dòng"
        pc = features.load_prefix("pcap", n).merge(full[["Hash", "n_pcap"]], on="Hash")
        assert (pc["n_avail_pcap"] == np.minimum(n, pc["n_pcap"])).all(), f"pcap N={n}"


def test_splits(df):
    s = splits.get_split(df)
    tr, va, te = set(s["train"]), set(s["val"]), set(s["test"])
    assert not (tr & va) and not (tr & te) and not (va & te)
    assert tr | va | te == set(df["Hash"])
    assert abs(len(te) / len(df) - cfg.TEST_SIZE) < 0.01
    for arch in cfg.ARCHITECTURES:
        lo = splits.loao(df, arch)
        assert set(lo["test"]) == set(df.loc[df["Arch"] == arch, "Hash"])
        assert not (set(lo["train"]) | set(lo["val"])) & set(lo["test"])
        fs = splits.few_shot(df, lo, 0.01)
        assert fs["n_moved"] == int(np.ceil(0.01 * len(lo["test"])))
        assert not set(fs["train"]) & set(fs["test"])


def test_metrics():
    t = ["Mirai", "Mirai", "Benign", "Gafgyt", "Benign"]
    p = ["Mirai", "Benign", "Mirai", "Mirai", "Benign"]
    b = metrics.mirai_breakdown(t, p)
    assert (b["tp"], b["fn"], b["fp_benign"], b["fp_other_family"]) == (1, 1, 1, 1)
    neg = np.arange(100) / 100
    tau = metrics.threshold_at_fpr(neg, 0.05)
    assert (neg > tau).mean() <= 0.05


SANDBOX_RUN = os.path.join(cfg.PROJECT_ROOT, "outputs", "results", "sandbox", "20261027", "lan", "arm_K3_chot")


@pytest.fixture
def sandbox_hashes(tmp_path, monkeypatch):
    """DATASET_ROOT trỏ vào 1 lần chạy sandbox (chỉ ARM, 10 Hash); CACHE_DIR tạm đã có bảng của dataset/ gốc.
    Trả về tập Hash của lần chạy sandbox."""
    if not os.path.isdir(SANDBOX_RUN):
        pytest.skip(f"không có dữ liệu sandbox {SANDBOX_RUN}")
    cache = tmp_path / "cache"
    (cache / "prefix").mkdir(parents=True)
    goc = pd.DataFrame({"Hash": ["hash_cua_dataset_goc"]})
    goc.to_parquet(cache / "features_full.parquet")
    goc.to_parquet(cache / "prefix" / "sar_1.parquet")
    (cache / "feature_meta.json").write_text(json.dumps({"cua": "dataset_goc"}))
    monkeypatch.setattr(cfg, "CACHE_DIR", str(cache))
    monkeypatch.setattr(cfg, "DATASET_ROOT", SANDBOX_RUN)
    monkeypatch.setattr(cfg, "ARCHITECTURES", ["ARM"])
    return set(pd.read_parquet(os.path.join(SANDBOX_RUN, "arm", "sar.parquet"), columns=["Hash"])["Hash"])


def test_load_full_doc_dung_dataset_root(sandbox_hashes):
    assert set(features.load_full()["Hash"]) == sandbox_hashes


def test_feature_meta_doc_dung_dataset_root(sandbox_hashes):
    assert list(features.feature_meta()["sar_cols"]) == ["ARM"]


def test_load_prefix_doc_dung_dataset_root(sandbox_hashes):
    assert set(features.load_prefix("sar", 1)["Hash"]) == sandbox_hashes


def test_get_split_khong_ghi_de_tap_chia_khi_dataset_root_khac(sandbox_hashes, tmp_path, monkeypatch):
    path = tmp_path / "split_offline.json"
    goc = {"train": ["hash_cua_dataset_goc"], "val": [], "test": [], "split_id": "goc"}
    path.write_text(json.dumps(goc))
    monkeypatch.setattr(cfg, "OFFLINE_SPLIT_PATH", str(path))
    df = pd.read_parquet(os.path.join(SANDBOX_RUN, "arm", "sar.parquet"), columns=["Hash", "Arch", "MalwareFamily"])
    with pytest.raises(ValueError, match="DATASET_ROOT"):
        splits.get_split(df.drop_duplicates("Hash"))
    assert json.loads(path.read_text()) == goc


if __name__ == "__main__":
    full = features.load_full()
    df = data.aligned(full)
    test_semantic_names()
    test_prefix_causal(full)
    test_splits(df)
    test_metrics()
    print(f"OK ({len(df):,} Hash aligned)")
