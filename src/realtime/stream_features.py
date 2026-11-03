"""Đặc trưng tiền tố CỘNG DỒN, dùng chung cho phát lại dataset, chạy sống và huấn luyện (thay đổi O4).

Mỗi lần chạy (run_id) có 1 trạng thái cho mỗi nguồn. Mỗi dòng mới (1 cửa sổ 20 syscall, 1 giây sar, 1 dòng pcap) cập
nhật trạng thái trong O(số cột); lúc nào cũng lấy ra được vector đặc trưng của những gì đã thấy. Công thức giống hệt
`offline.features` (bảng tiền tố):
  - 3 thống kê mỗi cột: trung bình, độ lệch chuẩn tổng thể (ddof = 0), lớn nhất.
  - strace: cột `Call_*` gộp theo tên ngữ nghĩa (`features.semantic_name`), bỏ 23 cột tên bị cắt cụt; tên không có ở
    chip này = 0.
  - sar, pcap: inf/NaN coi là thiếu; cột chưa có giá trị nào = NaN.
  - Tên cột ra: strace_sem_<tên>_<mean|std|max>, sar_<tên>_..., pcap_<tên>_... như bảng tiền tố.
Test so khớp với `features.load_prefix`: src/realtime/test_stream_features.py.

Thêm `SyscallWindow`: từ tên syscall từng dòng strace sống dựng lại đúng dòng của dataset (đếm mỗi syscall trong 20
dòng gần nhất, theo description.xlsx). `parse_strace_line` tách tên syscall từ 1 dòng `strace -f -tt -T -y -yy`.
"""
from __future__ import annotations

import os
import re
import sys
from collections import Counter, deque
from functools import lru_cache

import numpy as np
import pandas as pd

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import config as cfg  # noqa: E402
from offline import features as F  # noqa: E402

WINDOW = 20                       # strace: mỗi dòng dataset = số lần mỗi syscall trong 20 syscall gần nhất
STATS = ("mean", "std", "max")
SOURCES = ("strace", "sar", "pcap")


# ----------------------------------------------------------------------
# Mô tả cột của 1 nguồn trên 1 chip
# ----------------------------------------------------------------------
class Spec:
    """Cột vào (theo dataset của chip) và tên đặc trưng ra (theo bảng tiền tố) của 1 nguồn."""

    def __init__(self, mod: str, arch: str):
        self.mod, self.arch = mod, arch
        path = cfg.get_arch_paths(arch)[mod]
        if mod == "strace":
            self.raw_cols = [c for c in F._schema(path) if c.startswith(cfg.STRACE_CALL_PREFIX)]
            groups = F._sem_groups(self.raw_cols, set(F.truncated_calls()))
            self.names = [F.clean_name(n) for n in groups]
            pos = {c: i for i, c in enumerate(self.raw_cols)}
            # ma trận gộp: dòng thô (cột Call_*) @ M = dòng theo tên ngữ nghĩa
            self.member = np.zeros((len(self.raw_cols), len(self.names)))
            for j, members in enumerate(groups.values()):
                for c in members:
                    self.member[pos[c], j] = 1.0
            # tên syscall như trong log -> chỉ số cột ngữ nghĩa (None: cột bị cắt cụt, không thành đặc trưng)
            self.call_to_sem = {c[len(cfg.STRACE_CALL_PREFIX):]: None for c in self.raw_cols}
            for j, members in enumerate(groups.values()):
                for c in members:
                    self.call_to_sem[c[len(cfg.STRACE_CALL_PREFIX):]] = j
            self.in_cols, self.prefix, self.guard = self.names, "strace_sem_", False
        else:
            self.in_cols = F._numeric_cols(path, exclude=("interval",) if mod == "sar" else ())
            self.names = [F.clean_name(c) for c in self.in_cols]
            self.prefix, self.guard = f"{mod}_", True
        # Tên trùng sau clean_name (VD filesystems[0].Iused và filesystems[0].%Iused): DuckDB đặt tên lần 2 là
        # "<tên>_1" trong bảng tiền tố, làm y hệt để khớp cột
        seen, self.out_names = {}, []
        for n in self.names:
            for s in STATS:
                name = f"{self.prefix}{n}_{s}"
                k = seen.get(name, 0)
                seen[name] = k + 1
                self.out_names.append(name if k == 0 else f"{name}_{k}")

    def rows(self, df: pd.DataFrame) -> np.ndarray:
        """Dòng của dataset (DataFrame của 1 lần chạy) -> ma trận vào theo self.in_cols."""
        if self.mod == "strace":
            return df[self.raw_cols].to_numpy(dtype=np.float64) @ self.member
        return df[self.in_cols].to_numpy(dtype=np.float64)


@lru_cache(maxsize=None)
def spec(mod: str, arch: str) -> Spec:
    return Spec(mod, arch)


# ----------------------------------------------------------------------
# Thống kê cộng dồn
# ----------------------------------------------------------------------
class RunningStats:
    """mean / std (ddof = 0) / max cộng dồn cho k cột (Welford), bỏ qua giá trị thiếu nếu guard."""

    def __init__(self, k: int, guard: bool):
        self.guard = guard
        self.rows = 0
        self.n = np.zeros(k)
        self.mean = np.zeros(k)
        self.m2 = np.zeros(k)
        self.max = np.full(k, -np.inf)

    def push(self, x: np.ndarray):
        self.rows += 1
        if self.guard:
            ok = np.isfinite(x)
            if not ok.all():
                self._push_masked(x, ok)
                return
        self.n += 1
        d = x - self.mean
        self.mean += d / self.n
        self.m2 += d * (x - self.mean)
        np.maximum(self.max, x, out=self.max)

    def _push_masked(self, x, ok):
        x = x[ok]
        self.n[ok] += 1
        d = x - self.mean[ok]
        self.mean[ok] += d / self.n[ok]
        self.m2[ok] += d * (x - self.mean[ok])
        self.max[ok] = np.maximum(self.max[ok], x)

    def vector(self, fill=np.nan) -> np.ndarray:
        """[c1_mean, c1_std, c1_max, c2_mean, ...] như bảng tiền tố; cột chưa có giá trị = fill."""
        seen = self.n > 0
        with np.errstate(invalid="ignore", divide="ignore"):
            std = np.sqrt(np.maximum(self.m2 / self.n, 0.0))
        out = np.column_stack([np.where(seen, self.mean, fill), np.where(seen, std, fill),
                               np.where(seen, self.max, fill)])
        return out.ravel()


class SourceState:
    """Trạng thái 1 nguồn của 1 lần chạy."""

    def __init__(self, mod: str, arch: str):
        self.spec = spec(mod, arch)
        self.stats = RunningStats(len(self.spec.in_cols), self.spec.guard)

    @property
    def n_rows(self) -> int:
        return self.stats.rows

    def push(self, row: np.ndarray):
        self.stats.push(np.asarray(row, dtype=np.float64))

    def vector(self) -> np.ndarray:
        # strace: syscall chưa thấy = 0 (bảng tiền tố điền 0); sar/pcap: chưa có = NaN
        return self.stats.vector(fill=0.0 if self.spec.mod == "strace" else np.nan).astype(np.float32)

    def features(self) -> dict:
        return dict(zip(self.spec.out_names, self.vector()))


class Assembler:
    """Xếp vector của 1 nguồn theo đúng thứ tự cột mà mô hình đã học (cột không có ở chip này: 0 / NaN)."""

    def __init__(self, model_cols: list, mod: str, arch: str):
        sp = spec(mod, arch)
        pos = {n: i for i, n in enumerate(sp.out_names)}
        self.idx = np.array([pos.get(c, -1) for c in model_cols])
        self.missing = self.idx < 0
        self.fill = np.float32(0.0 if mod == "strace" else np.nan)

    def __call__(self, vec: np.ndarray) -> np.ndarray:
        out = vec[np.where(self.missing, 0, self.idx)]
        out[self.missing] = self.fill
        return out


# ----------------------------------------------------------------------
# strace sống: dòng log -> tên syscall -> dòng kiểu dataset
# ----------------------------------------------------------------------
# "1234 12:00:00.123456 openat(AT_FDCWD, ...) = 3 <0.000050>"; có thể có "[pid 1234]" thay cho "1234 "
_LINE = re.compile(r"^(?:\[pid\s+)?(\d+)\]?\s+(?:\d\d:\d\d:\d\d(?:\.\d+)?\s+)?([A-Za-z_][A-Za-z0-9_]*)\(")


def parse_strace_line(line: str):
    """(pid, tên syscall) hoặc None cho dòng không phải lời gọi mới ('<... resumed>', '--- SIG', '+++ exited').
    Giả định (chưa đối chiếu được với code tách của CIC): mỗi syscall tính 1 lần ở dòng bắt đầu, kể cả
    '<unfinished ...>'; dòng '<... resumed>' không tính."""
    m = _LINE.match(line)
    return (int(m.group(1)), m.group(2)) if m else None


class SyscallWindow:
    """Dựng lại dòng của dataset: sau mỗi syscall, đếm từng tên trong WINDOW syscall gần nhất."""

    def __init__(self, arch: str, window: int = WINDOW):
        self.spec = spec("strace", arch)
        self.window = window
        self.recent = deque()
        self.count = Counter()
        self.unknown = Counter()      # tên không có cột trong dataset của chip này (không thành đặc trưng)

    def push(self, name: str) -> np.ndarray:
        """Thêm 1 syscall, trả về dòng theo tên ngữ nghĩa (đưa thẳng vào SourceState('strace'))."""
        self.recent.append(name)
        self.count[name] += 1
        if len(self.recent) > self.window:
            old = self.recent.popleft()
            self.count[old] -= 1
            if not self.count[old]:
                del self.count[old]
        if name not in self.spec.call_to_sem:
            self.unknown[name] += 1
        row = np.zeros(len(self.spec.names))
        for n, k in self.count.items():
            j = self.spec.call_to_sem.get(n)
            if j is not None:
                row[j] += k
        return row

    def raw_row(self) -> dict:
        """Dòng thô theo cột Call_* (để so với dataset)."""
        return {f"{cfg.STRACE_CALL_PREFIX}{n}": k for n, k in self.count.items()}


def syscalls_from_rows(raw: np.ndarray, cols: list, window: int = WINDOW, unknown: str = None) -> list:
    """Suy ngược dãy tên syscall từ các dòng cửa sổ của dataset (dùng để kiểm SyscallWindow).
    Dòng i - dòng i-1 = +1 ở syscall mới, -1 ở syscall vừa rời cửa sổ; bằng 0 hết = syscall mới trùng syscall rời.
    unknown: tên giữ chỗ cho syscall không có cột (dữ liệu sandbox: convert vẫn cho nó 1 chỗ trong cửa sổ); không +1 nào
    mà có -1, hoặc chưa đủ cửa sổ -> syscall mới là `unknown`. Mặc định None: báo lỗi như cũ."""
    names, prev = [], np.zeros(raw.shape[1])
    for i in range(len(raw)):
        d = raw[i] - prev
        plus = np.flatnonzero(d > 0)
        if len(plus) == 1 and d[plus[0]] == 1:
            names.append(cols[plus[0]][len(cfg.STRACE_CALL_PREFIX):])
        elif len(plus) == 0 and i >= window and not (unknown is not None and (d < 0).any()):
            names.append(names[i - window])
        elif len(plus) == 0 and unknown is not None:
            names.append(unknown)
        else:
            raise ValueError(f"dòng {i}: không suy ra được syscall (hiệu {d[d != 0]})")
        prev = raw[i]
    return names


# ----------------------------------------------------------------------
# Đọc các lần chạy của dataset (để phát lại / huấn luyện)
# ----------------------------------------------------------------------
def load_runs(mod: str, arch: str, hashes, max_rows: int = None, start_row: int = 0, cols: list = None) -> dict:
    """{Hash: DataFrame các dòng của lần chạy, đúng thứ tự file}. sar thêm cột 'sec' (giây từ dòng đầu, như
    bảng tiền tố). max_rows/start_row: chỉ lấy dòng k với start_row <= k < start_row + max_rows.
    cols: chỉ đọc các cột này (VD pcap ["Number", "IAT"] cho đồng hồ pcap); mặc định mọi cột vào của nguồn."""
    import duckdb
    path = cfg.get_arch_paths(arch)[mod]
    sp = spec(mod, arch)
    if cols is None:
        cols = sp.raw_cols if mod == "strace" else sp.in_cols
    if mod == "sar" and "timestamp" not in cols:
        cols = list(cols) + ["timestamp"]
    sel = ", ".join('r."' + c.replace('"', '""') + '"' for c in cols)
    src = f"read_parquet('{path}', file_row_number=true)"
    con = duckdb.connect()
    con.register("want", pd.DataFrame({"Hash": list(hashes)}))
    cond = f"r.file_row_number - st.s >= {start_row}"
    if max_rows:
        cond += f" AND r.file_row_number - st.s < {start_row + max_rows}"
    # như features._prefix_*: tìm dòng đầu của từng Hash trước (chỉ đọc 2 cột), rồi chỉ lấy các cột cần
    df = con.sql(f"""
        WITH st AS (SELECT Hash, min(file_row_number) s FROM {src}
                    WHERE Hash IN (SELECT Hash FROM want) GROUP BY Hash)
        SELECT r.Hash, r.file_row_number - st.s AS k, {sel}
        FROM {src} r JOIN st USING (Hash) WHERE {cond} ORDER BY r.Hash, k""").df()
    con.close()
    if mod == "sar":
        ts = pd.to_datetime(df["timestamp"])
        df["sec"] = (ts - ts.groupby(df["Hash"]).transform("min")).dt.total_seconds()
        df = df.sort_values(["Hash", "sec", "k"], kind="stable")
    return {h: g.reset_index(drop=True) for h, g in df.groupby("Hash", sort=False)}
