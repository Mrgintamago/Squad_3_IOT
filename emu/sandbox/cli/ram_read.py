#!/usr/bin/env python3
"""Đọc realtime strace của máy IoT từ RAM (bộ nhớ tiến trình QEMU, /proc/<pid>/mem), không đổi gì trong máy IoT.

`strace -o /strace.log` ghi vào page cache của kernel máy IoT NGAY; ghi xuống đĩa mới trễ (dirty_expire ~30 s). Page
cache là RAM máy IoT = vùng nhớ ẩn danh lớn (= -m) của tiến trình QEMU. Quét vùng đó tìm các dòng dạng
"PID  HH:MM:SS.uuuuuu ..." (đúng định dạng `strace -f -tt -T`). Cần quyền đọc /proc/<pid>/mem (root).

Dòng vắt qua 2 trang 4 KB (các trang 1 file không liền nhau trong RAM) KHÔNG ghép ở đây (ghép dễ sai ~1/6000 dòng):
chỉ nhận dòng nằm trọn trong 1 trang, dòng đầu trang nhận khi PID đã gặp ở dòng chắc chắn. ~4–5% dòng còn lại lấy sau
từ file đĩa / strace.log thật (cli/realtime.py đối chiếu cuối lượt). Thí nghiệm: experiments/realtime_read/rt_ram.py.
"""
import os
import re

PAGE = 4096
HEAD = re.compile(rb"^(\d{1,7})  (\d\d:\d\d:\d\d\.\d{6}) ")


def qemu_pid(image_path):
    """PID tiến trình qemu-system-* đang chạy máy IoT này: cmdline chứa đường dẫn root.ext4 của mẫu (duy nhất mỗi mẫu)."""
    want = image_path.encode()
    for d in os.listdir("/proc"):
        if not d.isdigit():
            continue
        try:
            comm = open(f"/proc/{d}/comm", "rb").read()
            if not comm.startswith(b"qemu"):
                continue
            if want in open(f"/proc/{d}/cmdline", "rb").read():
                return int(d)
        except OSError:
            continue
    return None


def ram_bytes_of(pid):
    """-m <MB> trong cmdline QEMU (cỡ RAM máy IoT khai báo)."""
    try:
        cmd = open(f"/proc/{pid}/cmdline", "rb").read().split(b"\0")
    except OSError:
        return 128 << 20
    for i, a in enumerate(cmd):
        if a == b"-m" and i + 1 < len(cmd):
            try:
                return int(cmd[i + 1]) << 20
            except ValueError:
                pass
    return 128 << 20


def ram_region(pid, ram_sz):
    """(start, end) RAM máy IoT: vùng ẩn danh rw (không x) nhỏ nhất mà >= cỡ RAM khai báo. Vùng ẩn danh LỚN NHẤT
    thường là bộ đệm mã dịch của QEMU (TCG), không phải RAM máy IoT."""
    best = None
    try:
        maps = open(f"/proc/{pid}/maps")
    except OSError:
        return None
    for ln in maps:
        f = ln.split()
        if len(f) < 5 or not f[1].startswith("rw") or "x" in f[1] or (len(f) >= 6 and f[5].strip()):
            continue
        a, b = (int(x, 16) for x in f[0].split("-"))
        if b - a >= ram_sz and (best is None or b - a < best[1] - best[0]):
            best = (a, b)
    return best


def read_region(pid, region, chunk=8 << 20):
    """Đọc trọn vùng RAM máy IoT thành bytes (buf[0] = đầu vùng, canh trang). None nếu không đọc được."""
    a, b = region
    try:
        m = open(f"/proc/{pid}/mem", "rb", buffering=0)
    except OSError:
        return None
    out = bytearray()
    with m:
        for base in range(a, b, chunk):
            m.seek(base)
            try:
                out += m.read(min(chunk, b - base))
            except OSError:
                out += b"\0" * min(chunk, b - base)
    return bytes(out)


def scan_buf(buf):
    """Tập các dòng strace trọn vẹn (bytes, có '\\n') thấy trong buf. Bỏ dòng vắt trang (lấy sau từ đĩa).
    buf[0] phải trùng ranh giới trang (đầu vùng RAM canh trang)."""
    found, maybe = set(), []
    for i in range(0, len(buf), PAGE):
        pg = buf[i:i + PAGE]
        if b"  " not in pg or b"\n" not in pg:
            continue
        parts = pg.split(b"\n")
        head, mids = parts[0], parts[1:-1]
        for ln in mids:                          # dòng nằm trọn trong 1 trang: chắc chắn
            if b"\x00" not in ln and HEAD.match(ln):
                found.add(ln + b"\n")
        if b"\x00" not in head and HEAD.match(head):
            maybe.append(head)                   # đầu trang: xét sau khi biết PID có thật
    pids = {HEAD.match(x).group(1) for x in found}
    for h in maybe:
        if HEAD.match(h).group(1) in pids:
            found.add(h + b"\n")
    return found
