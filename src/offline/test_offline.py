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


def test_shift_columns_main_nonet():
    cols = ["Hash", "strace_sem_open_mean", "sar_cpu_all_usr_mean",
            "sar_network_net_dev_0_rxpck_mean", "sar_interrupts_sum_intr_s_max", "pcap_TCP_mean"]
    assert data.shift_columns(cols, "main") == cols
    assert data.shift_columns(cols, "nonet") == ["Hash", "strace_sem_open_mean",
                                                 "sar_cpu_all_usr_mean", "pcap_TCP_mean"]
    assert data.shift_columns([], "main") == [] and data.shift_columns([], "nonet") == []


def test_shift_columns_no_inbound():
    giu = ["sar_network_net_dev_0_txpck_mean", "sar_network_net_dev_1_txkB_std_1",
           "sar_network_net_sock_tcpsck_max", "sar_network_net_sock6_udp6sck_mean",
           "sar_network_net_tcp_active_mean", "sar_network_net_tcp_oseg_mean",
           "sar_network_net_udp_odgm_mean", "sar_network_net_ip_orq_mean",
           "pcap_syn_count_mean", "strace_sem_sendto_mean", "sar_cpu_all_usr_mean", "Hash"]
    bo = ["sar_network_net_dev_0_rxpck_mean", "sar_network_net_dev_0_txcmp_mean",
          "sar_network_net_tcp_iseg_mean", "sar_network_net_udp_idgm_mean",
          "sar_network_net_eicmp_idstunr_mean", "sar_interrupts_sum_intr_s_mean",
          "pcap_rst_count_mean", "pcap_ICMP_max", "pcap_ack_flag_number_std",
          "strace_sem_recvfrom_mean", "strace_sem_recv_max", "strace_sem_recvmsg_std"]
    # trộn giữ/bỏ để kiểm cả nội dung lẫn thứ tự giữ lại
    cols = [giu[0], bo[0], giu[1], bo[1], giu[2], bo[2], giu[3], bo[3], giu[4], bo[4],
            giu[5], bo[5], giu[6], bo[6], giu[7], bo[7], giu[8], bo[8], giu[9], bo[9],
            giu[10], bo[10], giu[11], bo[11]]
    assert data.shift_columns(cols, "no_inbound") == giu
    # sar_network_net_dev_10_txpck_max_2 -> tên gốc ..._dev_10_txpck -> vẫn giữ
    assert data.shift_columns(["sar_network_net_dev_10_txpck_max_2"], "no_inbound") == \
        ["sar_network_net_dev_10_txpck_max_2"]


def test_shift_columns_mean_only_robust():
    cols = ["Hash", "a_mean", "a_std", "a_max", "b_mean_1", "b_std_1", "b_max_1"]
    assert data.shift_columns(cols, "mean_only") == ["Hash", "a_mean", "b_mean_1"]
    assert data.shift_columns(
        ["pcap_rst_count_mean", "pcap_TCP_mean", "pcap_TCP_max",
         "strace_sem_open_std", "strace_sem_open_mean"], "robust") == \
        ["pcap_TCP_mean", "strace_sem_open_mean"]


def test_shift_columns_unknown():
    with pytest.raises(ValueError):
        data.shift_columns(["Hash"], "xyz")


def test_ks_by_column():
    a = pd.DataFrame({"x": [1.0, 2.0, 3.0], "y": [0.0, 0.0, 0.0], "z": [np.nan, np.nan, np.nan]})
    b = pd.DataFrame({"x": [1.0, 2.0, 3.0], "y": [5.0, 5.0, 5.0], "z": [1.0, 2.0, 3.0]})
    ks = metrics.ks_by_column(a, b, ["x", "y", "z"])
    assert list(ks.index) == ["x", "y", "z"] and ks.name == "ks"
    assert ks["x"] == 0.0 and ks["y"] == 1.0 and np.isnan(ks["z"])
    assert metrics.ks_by_column(a, b, []).empty


def test_agreement():
    a = pd.DataFrame({"fset": ["m", "m", "m", "r"], "Hash": ["h1", "h2", "h3", "h1"],
                      "pred": ["Mirai", "Gafgyt", "Mirai", "Mirai"]})
    b = pd.DataFrame({"fset": ["m", "m", "m", "r"], "Hash": ["h1", "h2", "h4", "h1"],
                      "pred": ["Mirai", "Mirai", "Mirai", "Mirai"]})
    tot = metrics.agreement(a, b, ["fset", "Hash"])
    assert list(tot.columns) == ["n", "n_agree", "rate"] and len(tot) == 1
    assert tot.loc[0, "n"] == 3 and tot.loc[0, "n_agree"] == 2
    assert tot.loc[0, "rate"] == pytest.approx(2 / 3)

    g = metrics.agreement(a, b, ["fset", "Hash"], by=["fset"])
    assert list(g.columns) == ["fset", "n", "n_agree", "rate"]
    assert list(g["fset"]) == ["m", "r"]
    assert list(g["n"]) == [2, 1] and list(g["n_agree"]) == [1, 1]
    assert list(g["rate"]) == [0.5, 1.0]

    # không dòng nào ghép được -> n 0, rate NaN
    rong = metrics.agreement(a.iloc[:0], b, ["fset", "Hash"]).loc[0]
    assert (rong["n"], rong["n_agree"]) == (0, 0) and np.isnan(rong["rate"])


def test_add_shift_features_values():
    df = pd.DataFrame({
        "Hash": ["a", "b", "c"],
        "sar_network_net_dev_0_txpck_mean": [1.0, 0.0, np.nan],
        "sar_network_net_dev_1_txpck_mean": [3.0, 0.0, np.nan],
        "sar_network_net_dev_0_txkB_mean": [2.0, 1.0, np.nan],
        "sar_network_net_dev_1_txkB_mean": [6.0, 1.0, np.nan],
        "sar_cpu_load_0_usr_mean": [30.0, 0.0, np.nan],
        "sar_cpu_load_0_sys_mean": [10.0, 0.0, 5.0],
        "strace_sem_sendto_mean": [2.0, 0.0, np.nan],
        "strace_sem_socket_mean": [1.0, np.nan, np.nan],
    })
    cols_before = list(df.columns)
    out = data.add_shift_features(df)

    # không sửa df gốc, giữ Hash và thứ tự dòng
    assert list(df.columns) == cols_before
    assert list(out["Hash"]) == ["a", "b", "c"]
    assert list(out.columns) == cols_before + list(data.SHIFT_ENG_COLS)

    # a: 8 kB / 4 gói -> 2.0; b: 0 gói -> NaN; c: toàn NaN -> NaN
    assert out.loc[0, "sar_eng_tx_kB_per_pck_mean"] == pytest.approx(2.0)
    assert np.isnan(out.loc[1, "sar_eng_tx_kB_per_pck_mean"])
    assert np.isnan(out.loc[2, "sar_eng_tx_kB_per_pck_mean"])
    # a: 10 / (30 + 10) -> 0.25; b: 0 / 0 -> NaN; c: usr NaN -> NaN
    assert out.loc[0, "sar_eng_cpu_sys_share_mean"] == pytest.approx(0.25)
    assert np.isnan(out.loc[1, "sar_eng_cpu_sys_share_mean"])
    assert np.isnan(out.loc[2, "sar_eng_cpu_sys_share_mean"])
    # a: 2 + 1 -> 3.0; b: 0 + thiếu -> 0.0; c: toàn NaN -> 0.0
    assert list(out["strace_sem_eng_net_out_mean"]) == [3.0, 0.0, 0.0]
    for c in data.SHIFT_ENG_COLS:
        assert out[c].dtype == "float32"


def test_add_shift_features_missing_columns():
    out = data.add_shift_features(pd.DataFrame({"Hash": ["a"]}))
    assert list(out.columns) == ["Hash"] + list(data.SHIFT_ENG_COLS)
    assert np.isnan(out.loc[0, "sar_eng_tx_kB_per_pck_mean"])
    assert np.isnan(out.loc[0, "sar_eng_cpu_sys_share_mean"])
    assert out.loc[0, "strace_sem_eng_net_out_mean"] == 0.0


def test_add_shift_features_kept_by_robust():
    cols = list(data.SHIFT_ENG_COLS)
    assert data.shift_columns(cols, "robust") == cols
    assert data.feature_columns(cols, "sar") == cols[:2]
    assert data.feature_columns(cols, "strace") == cols[2:]


def test_sar_activity_columns():
    cols = ["Hash", "sar_filesystems_0_Iused_max_1", "sar_cpu_load_0_usr_mean",
            "sar_memory_memused_mean", "sar_process_and_context_switch_proc_std",
            "sar_kernel_dentunusd_std", "sar_hugepages_hugfree_mean",
            "sar_swap_kbswpfree_max", "sar_power_cpu_0_MHz_mean", "sar_serial_0_rcvin_mean",
            "sar_interrupts_19_all_mean", "sar_network_net_dev_1_txpck_mean",
            "n_avail_sar", "strace_sem_open_mean", "pcap_TCP_mean"]
    assert data.sar_activity_columns(cols) == [
        "Hash", "sar_cpu_load_0_usr_mean", "sar_process_and_context_switch_proc_std",
        "sar_interrupts_19_all_mean", "sar_network_net_dev_1_txpck_mean",
        "n_avail_sar", "strace_sem_open_mean", "pcap_TCP_mean"]


def test_sar_activity_columns_edge():
    assert data.sar_activity_columns([]) == []
    # nhận cả generator, không chỉ list
    assert data.sar_activity_columns(c for c in ["sar_memory_x_mean", "sar_cpu_y_mean"]) == \
        ["sar_cpu_y_mean"]
    # nhóm viết hoa: regex không khớp -> giữ nguyên
    assert data.sar_activity_columns(["sar_X_mean"]) == ["sar_X_mean"]


def test_sar_activity_columns_bo_them_nhom():
    cols = ["Hash", "sar_disk_0_await_mean", "sar_memory_memused_mean", "sar_cpu_load_0_usr_mean"]
    # mặc định giữ disk (như E11 'activity')
    assert data.sar_activity_columns(cols) == ["Hash", "sar_disk_0_await_mean", "sar_cpu_load_0_usr_mean"]
    # bỏ thêm nhóm disk (lối tắt đợt thu: disk await Benign ~5x mã độc)
    assert data.sar_activity_columns(cols, data.SAR_STATE_GROUPS + data.SAR_BATCH_GROUPS) == \
        ["Hash", "sar_cpu_load_0_usr_mean"]


def test_e11_combine_nhom_khong_sar():
    from offline import exp_shortcut as S
    rows = pd.DataFrame({"fset": ["main", "main", "main", "bo100", "activity"],
                         "source": ["strace", "sar", "pcap", "strace", "sar"],
                         "pi": [0.1, 0.2, 0.3, 0.4, 0.5]})
    out = S._combine(rows)
    # luật không sar: strace của biến thể gốc + pcap của 'main', không có dòng sar
    for fset, strace_pi in (("main_nosar", 0.1), ("bo100_nosar", 0.4)):
        g = out[out["fset"] == fset].set_index("source")["pi"].to_dict()
        assert g == {"strace": strace_pi, "pcap": 0.3}
    # nhóm cũ không đổi: bo100 = strace bo100 + sar, pcap của main
    assert out[out["fset"] == "bo100"].set_index("source")["pi"].to_dict() == {"strace": 0.4, "sar": 0.2, "pcap": 0.3}


def test_e11_bundle_ghep_nhu_combine():
    from offline import exp_shortcut as S
    models = {("main", "strace", 1): "ms", ("main", "sar", 1): "ma", ("main", "pcap", 1): "mp",
              ("bo100", "strace", 1): "bs", ("activity", "sar", 1): "as"}
    # bundle bo100_nosar: strace bo100 + pcap main, không sar
    assert S._bundles(models)["bo100_nosar"]["mirai"] == {("strace", 1): "bs", ("pcap", 1): "mp"}


def test_giu_hash_train_val():
    from offline import exp_shift as X
    pre = {("sar", 1): pd.DataFrame({"Hash": ["a", "b", "c", "d"], "x": [1, 2, 3, 4]})}
    out = X._keep_trainval(pre, {"a": "train", "b": "val", "c": "test"})
    assert out[("sar", 1)].to_dict("list") == {"Hash": ["a", "b"], "x": [1, 2]}


def test_e12_chia_phan_cv():
    from offline import exp_cv as C
    hs = [f"h{i:02d}" for i in range(30)]
    base = pd.DataFrame({"Hash": hs, "MalwareFamily": ["A", "B"] * 15})
    split = {"train": hs[:18], "val": hs[18:24], "test": hs[24:], "split_id": "x"}
    folds = C.fold_splits(base, split, n_folds=3)
    assert len(folds) == 3
    vals = [set(f["val"]) for f in folds]
    assert set().union(*vals) == set(hs[:24]) and sum(map(len, vals)) == 24      # val của các phần chia hết train + val
    for f in folds:
        assert not set(f["train"]) & set(f["val"])
        assert set(f["train"]) | set(f["val"]) == set(hs[:24])                  # Hash test không vào phần nào
        assert f["test"] == split["test"]
        assert sorted(base.set_index("Hash").loc[f["val"], "MalwareFamily"]) == ["A"] * 4 + ["B"] * 4   # phân tầng


def test_e13_hai_lan_lien():
    from offline import exp_persist as T
    s = [(1.0, 0.5), (2.0, 0.001), (3.0, 0.2), (4.0, 0.002), (5.0, 0.003)]   # (giờ, π)
    assert T.x2_stat([x for _, x in s]) == 0.003          # cặp liền nhau tốt nhất: (0,002; 0,003)
    assert T.first_x2(s, 0.003) == 5.0 and T.first_x2(s, 0.0025) == np.inf
    assert T.x2_stat([0.001]) == 1.0                       # < 2 lần chấm: không bao giờ báo


def test_e13_xao_tron_giu_gia_tri_moi_tam():
    from offline import exp_persist as T
    ev = pd.DataFrame({"Hash": ["a", "a", "b", "b", "c"], "source": ["pcap", "strace", "pcap", "strace", "pcap"],
                       "h": 1, "order": [0, 1, 0, 1, 0], "pi": [0.1, 0.2, 0.3, 0.4, 0.5]})
    out = T.shuffle_slots(ev, np.random.default_rng(0))
    for key, g in ev.groupby(["source", "h"]):
        assert sorted(out[(out["source"] == key[0]) & (out["h"] == key[1])]["pi"]) == sorted(g["pi"])
    assert out[["Hash", "source", "h", "order"]].equals(ev[["Hash", "source", "h", "order"]])


def test_e13_hang_xom_cua_lan_cham_muc_bao_dong():
    from offline import exp_persist as T
    ev = pd.DataFrame({"Hash": ["a"] * 4 + ["b"] * 2, "order": [0, 1, 2, 3, 0, 1],
                       "pi": [0.1, 0.001, 0.01, 0.5, 0.001, 0.002]})
    r = T.neighbour_stat(ev, 0.0015)
    # a: mức báo động ở order 1 -> hàng xóm 0,1 và 0,01; b: order 0 -> hàng xóm 0,002 (b không có 2 lần liền ở 0,0015)
    assert (r["n_hit"], r["n_runs_hit"], r["n_neighbours"], r["share_x2"]) == (2, 2, 3, 0.0)
    assert np.isclose(r["nb_log10_median"], np.log10(0.01))


def _alarm_rows(fset, task, rule, feasible, tm):
    return [{"fset": fset, "task": task, "rule": rule, "time_model": tm, "group": g, "fpr_run": 0.0,
             "caught_by_10s": 0.0, "wrong_first_alarm": 0.0, "feasible": feasible} for g in ("tat_ca", "ho_macro")]


def test_e10_summary_luat_khong_kha_thi_khong_ghi_so():
    # α không khả thi = luật không bao giờ báo: tỉ lệ 0 là giả, ghi None (E10 no_inbound / mean_only)
    from offline import exp_shift as X
    qual = pd.DataFrame({"fset": ["f", "g"], "task": "malfam", "val": 0.5, "n_features": 10})
    alarm = pd.DataFrame(_alarm_rows("f", "mirai", "any", False, X.TM) + _alarm_rows("g", "mirai", "any", True, X.TM))
    agree = pd.DataFrame(columns=["fset", "by", "chips", "agree", "correct_sb", "n"])
    noise = pd.DataFrame(columns=["fset", "n_agree", "n"])
    sb = pd.DataFrame({"fset": ["f", "g"], "kind": "benign", "y": X.BENIGN, "run": "r",
                       "alarm_any_sum": 0, "alarm_any_size": 5})
    out = X._summary(qual, alarm, agree, noise, sb, ["f", "g"])
    assert out["f"]["val_mirai_any_feasible"] is False
    assert out["f"]["val_mirai_any_fpr_run"] is None and out["f"]["sb_benign_alarm_any"] is None
    assert out["f"]["sb_benign_n_runs"] == 5
    assert out["g"]["val_mirai_any_fpr_run"] == 0.0 and out["g"]["sb_benign_alarm_any"] == 0.0


def test_e11_summary_luat_khong_kha_thi_khong_ghi_so():
    from offline import exp_shift as X
    from offline import exp_shortcut as S
    qual = pd.DataFrame(columns=["fset", "source", "h", "auc"])
    alarm = pd.DataFrame([row for rule, ok in (("strace", True), ("sar", True), ("pcap", False), ("any", True))
                          for row in _alarm_rows("main", "mirai", rule, ok, X.TM)])
    sb = pd.DataFrame([{"fset": "main", "kind": "benign", "y": X.BENIGN, "run": "r",
                        **{f"alarm_{r}_{c}": v for r in ("strace", "sar", "pcap", "any") for c, v in (("sum", 1), ("size", 5))}}])
    first = pd.DataFrame(columns=["fset", "source", "share_by_h2"])
    r = S._summary(qual, alarm, sb, first, set())["main"]
    assert r["val_pcap_feasible"] is False and r["val_pcap_fpr_run"] is None and r["sb_benign_pcap_alarm"] is None
    assert r["val_any_fpr_run"] == 0.0 and r["sb_benign_any_alarm"] == 0.2


SANDBOX_RUN = cfg.sandbox_1027_dir("malware", cfg.SANDBOX_MAIN_RUNS["ARM"])


def test_thu_muc_sandbox_trong_config_ton_tai():
    # dữ liệu sandbox nằm trong git: thiếu thư mục = đã đổi tên mà chưa sửa config.py (8676dc8 làm E10 / E11 dừng)
    runs = set(cfg.SANDBOX_MAIN_RUNS.values()) | {r for v in cfg.SANDBOX_REPEAT_RUNS.values() for r in v}
    dirs = [cfg.sandbox_1027_dir("malware", r) for r in sorted(runs)]
    dirs += [cfg.sandbox_1027_dir("benign"), cfg.SANDBOX_1029_RUNS_DIR]
    assert [d for d in dirs if not os.path.isdir(d)] == []


def test_loai_lan_chay_sandbox_theo_ten_thu_muc():
    # đợt 2/11 và 3/11 có arm_benign / arm_malware (không có hậu tố): kiểm "_benign_" coi arm_benign là mã độc
    cases = {"arm_benign": "benign", "arm_malware": "malware", "mips_benign_nb": "benign",
             "mipsel_malware_nb": "malware", "x86_benign_1vm": "benign", "x86_malware_1vm": "malware"}
    assert {r: cfg.sandbox_run_kind(r) for r in cases} == cases
    with pytest.raises(ValueError):
        cfg.sandbox_run_kind("arm_K3_final")          # tên không theo mẫu: báo lỗi, không đoán


@pytest.fixture
def sandbox_hashes(tmp_path, monkeypatch):
    """DATASET_ROOT trỏ vào 1 lần chạy sandbox (chỉ ARM, 10 Hash); CACHE_DIR tạm đã có bảng của dataset/ gốc.
    Trả về tập Hash của lần chạy sandbox."""
    if not os.path.isdir(SANDBOX_RUN):        # dữ liệu nằm trong git nên báo lỗi, không bỏ qua
        pytest.fail(f"không có dữ liệu sandbox {SANDBOX_RUN}: sửa tên thư mục SANDBOX_* trong config.py")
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


def test_fset_lists_va_chia_nua():
    """Bộ C / F của D22 tách đúng nguồn; chia nửa sandbox theo Hash tất định (spec 002, FR-003)."""
    from offline import fset_lists as FL
    c, f = FL.load("C"), FL.load("F")
    assert {m: len(v) for m, v in c["by_source"].items()} == {"strace": 40, "pcap": 22}
    assert {m: len(v) for m, v in f["by_source"].items()} == {"strace": 276} and len(f["syscalls"]) == 92
    hs = [f"{i:064x}" for i in range(200)]
    assert [FL.half(h) for h in hs] == [FL.half(h) for h in hs]
    assert 60 < sum(FL.half(h) == "select" for h in hs) < 140
