"""Lịch chấm, hiệu chỉnh điểm và luật báo động của pipeline sống. Dùng chung cho
`offline/exp_stream.py` (tính theo lô trên dataset) và `realtime/replay.py` (phát lại / chạy sống), để hai bên
cho đúng một kết quả.

Lịch chấm (giống E1): mỗi nguồn có lưới tầm (N syscall, T giây sar, N dòng pcap). Chấm ở tầm h khi đã có đủ h dòng
(sar: khi tới giây T). Nếu bản ghi kết thúc trước tầm lớn nhất: chấm thêm 1 lần lúc kết thúc bằng mô hình của tầm
kế tiếp (lúc đó đã biết bản ghi dừng, đặc trưng = cả bản ghi, đúng như bảng tiền tố).

Giờ của từng dòng: sar có giờ thật (dòng có `sec` từ dòng đầu tới tay lúc sec + 1). strace và pcap không có giờ trong
dataset, nên dùng giả định:
  U   : chia đều các dòng trên thời lượng D của lần chạy (D = số giây sar).
  F50 : một nửa số dòng trong 10 giây đầu, nửa còn lại chia đều phần sau (để xem kết quả nhạy với giả định).
Khi chạy sống thì không cần giả định: giờ là lúc dòng tới.

Điểm "đuôi lỗi" π (nhỏ = đáng ngờ), hiệu chỉnh riêng cho từng (nguồn, tầm) trên VALIDATION:
  mirai : π(p) = (1 + số lần chạy lành tính có P(Mirai) >= p) / (1 + số lành tính)
  malfam: π(p) = (1 + số lần chạy bị đoán SAI họ với độ tin >= p) / (1 + số lần chạy)
Một ngưỡng α chung cho mọi tầm: báo động khi π <= α. α chọn trên validation sao cho tỉ lệ lần chạy lành tính có
báo động (mirai) / lần chạy có báo động đầu tiên sai họ (malfam) <= mục tiêu (1%).

Luật hợp nhất muộn (O5): 'any' = báo khi bất kỳ nguồn nào có π <= α; '2of3' = khi ít nhất 2 nguồn (π mới nhất của
mỗi nguồn) <= α (chỉ cho mirai). Luật 1 nguồn = tên nguồn.
"""
from __future__ import annotations

import numpy as np

from stream_features import WINDOW, cfg

GRIDS = {"strace": list(cfg.PREFIX_STRACE_N), "sar": list(cfg.PREFIX_SAR_T), "pcap": list(cfg.PREFIX_PCAP_N)}
SOURCES = ("strace", "sar", "pcap")
TIME_MODELS = ("U", "F50")
SKIP_SYSCALLS = 100                              # C2: bỏ 100 syscall đầu
SKIP_ROWS = SKIP_SYSCALLS + WINDOW - 1           # dòng đầu tiên có cửa sổ 20 syscall nằm hẳn sau 100 syscall đầu
F50_SECONDS = 10.0


def row_time(k, n, D, tm: str = "U"):
    """Giờ (giây từ lúc bắt đầu) dòng thứ k (đếm từ 1) trong n dòng tới tay, theo giả định tm."""
    k = np.asarray(k, dtype=float)
    if tm == "U" or D <= F50_SECONDS or n < 2:
        return k / n * D
    half = n / 2.0
    return np.where(k <= half, F50_SECONDS * k / half, F50_SECONDS + (D - F50_SECONDS) * (k - half) / (n - half))


def schedule(source: str, n: int, D: float, tm: str = "U", start: int = 0) -> list:
    """Các lần chấm của 1 nguồn trong 1 lần chạy: [(tầm h, giờ t, là lần chấm lúc kết thúc?)].
    n: số dòng của bản ghi (sar: số giây = D). start: bỏ start dòng đầu (C2), tầm đếm từ dòng start."""
    grid = GRIDS[source]
    if source == "sar":
        n_sec = int(round(D))
        out = [(T, float(T), False) for T in grid if T <= n_sec]
        if n_sec < grid[-1]:
            out.append((min(T for T in grid if T > n_sec), float(n_sec), True))
        return out
    m = n - start
    if m <= 0:
        return []
    out = [(h, float(row_time(start + h, n, D, tm)), False) for h in grid if h <= m]
    if m < grid[-1]:
        out.append((min(h for h in grid if h > m), float(D), True))
    return out


class Tail:
    """π(p) = (1 + số điểm lỗi >= p) / (1 + mẫu số)."""

    def __init__(self, err_scores, n_den: int):
        self.s = np.sort(np.asarray(err_scores, dtype=float))
        self.n_den = int(n_den)

    def pi(self, p):
        p = np.asarray(p, dtype=float)
        return (1.0 + len(self.s) - np.searchsorted(self.s, p, side="left")) / (1.0 + self.n_den)


class Decider:
    """Theo dõi 1 lần chạy cho 1 luật. update() trả về thống kê hiện tại (báo động khi <= α) và họ đoán."""

    def __init__(self, rule: str):
        self.rule = rule
        self.latest = {s: (1.0, None) for s in SOURCES}

    def update(self, source: str, pi: float, pred=None):
        if self.rule in SOURCES:
            return (pi, pred) if source == self.rule else (None, None)
        self.latest[source] = (pi, pred)
        if self.rule == "any":
            return pi, pred
        if self.rule == "2of3":
            return sorted(v[0] for v in self.latest.values())[1], None
        raise ValueError(self.rule)


def stat_series(events, rule: str):
    """events: các lần chấm của 1 lần chạy đã xếp theo giờ, mỗi cái (t, source, π, pred, h).
    Trả về mảng (t, stat, pred, h) chỉ ở những lần chấm luật này nhìn thấy."""
    d = Decider(rule)
    out = []
    for t, src, pi, pred, h in events:
        stat, p = d.update(src, pi, pred)
        if stat is not None:
            out.append((t, stat, p, h, src))
    return out


def first_alarm(series, alpha: float):
    """(giờ, họ đoán, tầm, nguồn) của lần đầu stat <= α; giờ = inf nếu không báo."""
    for t, stat, pred, h, src in series:
        if stat <= alpha:
            return t, pred, h, src
    return np.inf, None, None, None


def alpha_for_rate(neg_min_stats, target: float = cfg.TARGET_FPR) -> float:
    """α lớn nhất để tỉ lệ lần chạy âm có min stat <= α không vượt target (mirai: lần chạy lành tính)."""
    m = np.sort(np.asarray(neg_min_stats, dtype=float))
    k = int(np.floor(target * len(m)))            # được phép tối đa k lần chạy âm báo động
    if k >= len(m):
        return 1.0
    return float(np.nextafter(m[k], -np.inf))
