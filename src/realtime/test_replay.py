"""Test pytest cho replay.Scorer / Pipeline với bundle bỏ dòng strace đầu và thiếu nguồn (E11 bo100_nosar)."""
import os
import pickle
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import replay as R  # noqa: E402
import stream_features as SF  # noqa: E402
import stream_policy as P  # noqa: E402


class FakeScorer:
    """Chỉ có mô hình strace, bỏ 3 dòng strace đầu; π = 0 ở mọi lần chấm."""
    alpha = {"any": 0.5}
    sources = {"strace"}
    strace_start = 3

    def assemble(self, mod, h, arch, vec):
        return vec

    def score(self, mod, h, X):
        return np.zeros(len(X)), np.array(["Mirai"] * len(X), dtype=object)


def _state(pipe):
    run = {"run_id": "r", "arch": "ARM", "text": False, "D": 10.0, "sar_need": {}}
    return R.RunState(run, pipe.rules, pipe.scorer.strace_start)


def test_scorer_doc_bundle_o_thu_muc_khac(tmp_path):
    b = {"models": {("strace", 1): {}, ("pcap", 1): {}}, "alpha_by_tm": {"U": {"any": 0.1}, "F50": {}},
         "strace_start": 119}
    with open(tmp_path / "bundle_mirai.pkl", "wb") as f:
        pickle.dump(b, f)
    s = R.Scorer("mirai", model_dir=str(tmp_path))
    assert s.strace_start == 119 and s.sources == {"strace", "pcap"} and s.alpha == {"any": 0.1}


def test_pipeline_bo_dong_strace_dau():
    pipe = R.Pipeline(FakeScorer(), ["any"])
    st = _state(pipe)
    row = np.zeros(len(SF.spec("strace", "ARM").in_cols))
    fired = [len(pipe._handle(st, "strace", R.ROW, row)) for _ in range(3 + P.GRIDS["strace"][0])]
    assert fired == [0, 0, 0, 1]                         # 3 dòng bỏ, chấm tầm đầu ở dòng thứ 4
    assert st.src["strace"].n_rows == P.GRIDS["strace"][0]


def test_pipeline_bo_qua_nguon_khong_co_mo_hinh():
    pipe = R.Pipeline(FakeScorer(), ["any"])
    st = _state(pipe)
    row = np.zeros(len(SF.spec("sar", "ARM").in_cols))
    assert pipe._handle(st, "sar", R.ROW, (row, 0.0)) == [] and st.src["sar"].n_rows == 0
    assert pipe._handle(st, "sar", R.END, None) == []


def test_pipeline_khong_cham_luc_ket_thuc_khi_khong_con_dong():
    # như stream_policy.schedule: không còn dòng nào sau khi bỏ thì không có lần chấm (kể cả lúc kết thúc)
    pipe = R.Pipeline(FakeScorer(), ["any"])
    st = _state(pipe)
    row = np.zeros(len(SF.spec("strace", "ARM").in_cols))
    for _ in range(2):
        pipe._handle(st, "strace", R.ROW, row)
    assert pipe._handle(st, "strace", R.END, None) == []


def test_pipeline_bo_dong_strace_dau_khi_nhan_dong_log():
    # đường live.py: strace tới dạng dòng log, pipeline tự dựng cửa sổ 20 rồi mới bỏ dòng
    pipe = R.Pipeline(FakeScorer(), ["any"])
    st = _state(pipe)
    st.win = SF.SyscallWindow("ARM")
    lines = [f"1000 12:00:00.{i:06d} read(0x1) = 0" for i in range(3 + P.GRIDS["strace"][0])]
    assert [len(pipe._handle(st, "strace", R.ROW, x)) for x in lines] == [0, 0, 0, 1]


def test_pipeline_khong_bo_dong_khi_bundle_e9():
    class E9(FakeScorer):
        strace_start = 0
        sources = set(P.SOURCES)
    pipe = R.Pipeline(E9(), ["any"])
    st = _state(pipe)
    row = np.zeros(len(SF.spec("strace", "ARM").in_cols))
    assert len(pipe._handle(st, "strace", R.ROW, row)) == 1           # tầm 1 chấm ngay dòng đầu, như trước


def test_syscalls_from_rows_syscall_khong_co_cot():
    cols = ["Call_read", "Call_open"]
    seq = ["read", "?", "open", "read", "?"]                          # '?' = syscall không có cột
    win, rows = [], []
    for n in seq:
        win = (win + [n])[-2:]
        rows.append([win.count("read"), win.count("open")])
    names = SF.syscalls_from_rows(np.array(rows, dtype=float), cols, window=2, unknown="?")
    assert names == seq
