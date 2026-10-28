"""strace.log → cửa sổ trượt 20 syscall, giống dataset/<chip>/strace.parquet.

Bài báo CIC (tr. 9, mục 3.4.2): mỗi dòng đếm số lần gọi từng syscall trong 20 lần gọi gần nhất, bỏ thời điểm, tham
số, mã trả về, thời gian. Dataset (đọc từ parquet):
  - dòng 1..19 của mỗi mẫu là tổng tích luỹ 1→19 syscall đầu, từ dòng 20 trượt bước 1 → số dòng = số syscall;
    mẫu < 20 syscall thì chỉ có các dòng tích luỹ (ARM lành tính: 16 dòng).
  - Không có cột cho dòng `<... x resumed>`, `+++ exited ...`, `--- SIGxxx ---`: mỗi syscall chỉ đếm 1 lần ở dòng bắt
    đầu (dòng `x(... <unfinished ...>` vẫn đếm là x), dòng resumed / tín hiệu / thoát bỏ qua.
  - Có cột tên cụt (`Call_cloc`, `Call_g`, `Call_wri`): dòng cuối bị cắt khi `kill -9` strace vẫn được đếm theo phần
    chữ còn lại. Ở đây làm y như vậy: tên = chữ sau giờ, tới '(' hoặc hết dòng, chỉ gồm [A-Za-z0-9_].
Syscall không có cột trong dataset của chip vẫn chiếm 1 chỗ trong cửa sổ (là lời gọi thật) nhưng không có cột:
đếm riêng vào `unknown` để xem, không thêm cột.
"""
import collections
import re

WINDOW = 20
_NAME = re.compile(r"[A-Za-z0-9_]+")
_TOD = re.compile(r"(\d\d):(\d\d):(\d\d\.\d{6})")


def syscall_name(line):
    """Tên syscall của 1 dòng `strace -f -tt -T -y -yy`, hoặc None (resumed, tín hiệu, thoát, dòng hỏng)."""
    parts = line.split(None, 2)
    if len(parts) < 3 or not parts[0].isdigit():
        return None
    name = parts[2].split("(", 1)[0]
    return name if _NAME.fullmatch(name) else None


def time_of_day(line):
    """Giờ trong ngày (giây) ở cột 2 của dòng `-tt` (`pid HH:MM:SS.ffffff ...`, đồng hồ máy IoT), hoặc None."""
    parts = line.split(None, 2)
    m = _TOD.fullmatch(parts[1]) if len(parts) > 1 else None   # đủ định dạng: giờ cụt (kill -9) thì bỏ, không đoán
    return int(m[1]) * 3600 + int(m[2]) * 60 + float(m[3]) if m else None


def syscall_names(path, times=None):
    """Danh sách tên syscall theo đúng thứ tự trong file (dòng cuối cụt vẫn tính nếu còn chữ). times: list cho trước
    thì thêm giờ trong ngày của từng syscall (time_of_day, cùng thứ tự, None nếu dòng hỏng giờ)."""
    out = []
    with open(path, "rb") as f:
        for raw in f:
            line = raw.decode("utf-8", "replace")
            n = syscall_name(line)
            if n:
                out.append(n)
                if times is not None:
                    times.append(time_of_day(line))
    return out


def windows(names, columns):
    """names: thứ tự syscall; columns: tên syscall có cột (không tiền tố Call_). Trả về (dòng, unknown) với dòng là
    list[list[int]] theo thứ tự columns, unknown là Counter tên không có cột."""
    idx = {c: i for i, c in enumerate(columns)}
    cur = [0] * len(columns)
    win = collections.deque()
    rows, unknown = [], collections.Counter()
    for n in names:
        j = idx.get(n)
        if j is None:
            unknown[n] += 1
        win.append(j)
        if j is not None:
            cur[j] += 1
        if len(win) > WINDOW:
            old = win.popleft()
            if old is not None:
                cur[old] -= 1
        rows.append(list(cur))
    return rows, unknown
