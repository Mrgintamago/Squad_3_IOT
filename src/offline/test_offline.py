"""
Kiểm tra nhanh phần nền của pipeline offline (in "OK" nếu đạt). Chạy từ src/:
    python -m offline.test_offline

- tên syscall gộp đúng giữa kiến trúc
- bảng tiền tố nhân quả: chỉ dùng tối đa N dòng đầu, và khớp bảng cả lần chạy khi N >= độ dài
- split không có Hash nào ở 2 phía, giữ lại kiến trúc đúng, học thêm ít mẫu đúng số lượng
- chỉ số: tách báo nhầm Mirai, ngưỡng theo FPR
"""

import numpy as np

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


if __name__ == "__main__":
    full = features.load_full()
    df = data.aligned(full)
    test_semantic_names()
    test_prefix_causal(full)
    test_splits(df)
    test_metrics()
    print(f"OK ({len(df):,} Hash aligned)")
