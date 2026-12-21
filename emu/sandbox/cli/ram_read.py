#!/usr/bin/env python3
"""Đọc realtime strace của máy IoT từ RAM (bộ nhớ tiến trình QEMU, /proc/<pid>/mem), không đổi gì trong máy IoT.

`strace -o /strace.log` ghi vào page cache của kernel máy IoT NGAY; ghi xuống đĩa mới trễ (dirty_expire ~30 s). Page
cache là RAM máy IoT = vùng nhớ ẩn danh lớn (= -m) của tiến trình QEMU. Quét vùng đó tìm các dòng dạng
"PID  HH:MM:SS.uuuuuu ..." (đúng định dạng `strace -f -tt -T`). Cần quyền đọc /proc/<pid>/mem (root).

Dòng vắt qua 2 trang 4 KB (các trang 1 file không liền nhau trong RAM) KHÔNG ghép ở đây (ghép dễ sai ~1/6000 dòng):
chỉ nhận dòng nằm trọn trong 1 trang, dòng đầu trang nhận khi PID đã gặp ở dòng chắc chắn. ~4–5% dòng còn lại lấy sau
từ file đĩa / strace.log thật (cli/realtime.py đối chiếu cuối lượt). Thí nghiệm: experiments/realtime_read/rt_ram.py.
"""
import ctypes
import os
import re

try:
    import numpy as np
except ImportError:          # không có numpy thì đọc trọn vùng như cũ
    np = None

PAGE = 4096
# strace in PID canh trái rộng 5 ("%-5d "): PID 3 chữ số (ARM) có 3 dấu cách, PID 5 chữ số chỉ 1 → " +"
HEAD = re.compile(rb"^(\d{1,7}) +(\d\d:\d\d:\d\d\.\d{6}) ")
HINT = re.compile(rb"\d +\d\d:\d\d:\d\d\.\d{6} ")   # lọc nhanh: trang có ít nhất 1 "PID giờ" kiểu strace -tt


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


class _Iov(ctypes.Structure):
    _fields_ = [("base", ctypes.c_void_p), ("len", ctypes.c_size_t)]


try:
    _libc = ctypes.CDLL(None, use_errno=True)
    _vm_readv = _libc.process_vm_readv
    _vm_readv.restype = ctypes.c_ssize_t
except (OSError, AttributeError):
    _vm_readv = None


def read_region(pid, region, chunk=8 << 20):
    """Đọc trọn vùng RAM máy IoT thành bytes (buf[0] = đầu vùng, canh trang). None nếu không đọc được.
    process_vm_readv nhanh gấp ~10 lần /proc/<pid>/mem (đo 2026-10-25: 128 MB 0,06 s so với 0,6 s; đọc mỗi giây nên
    cách cũ ăn gần trọn 1 nhân, giành CPU của QEMU). Đoạn nào readv lỗi thì đọc lại bằng /proc/<pid>/mem."""
    a, b = region
    try:
        m = open(f"/proc/{pid}/mem", "rb", buffering=0)
    except OSError:
        return None
    out = bytearray(b - a)
    cbuf = (ctypes.c_char * len(out)).from_buffer(out)
    with m:
        for base in range(a, b, chunk):
            n = min(chunk, b - base)
            if _vm_readv is not None:
                lo, rm = _Iov(ctypes.addressof(cbuf) + base - a, n), _Iov(base, n)
                if _vm_readv(pid, ctypes.byref(lo), 1, ctypes.byref(rm), 1, 0) == n:
                    continue
            m.seek(base)
            try:
                out[base - a:base - a + n] = m.read(n).ljust(n, b"\0")
            except OSError:
                pass                               # để trống (0) như trước
    del cbuf
    return bytes(out)


class DirtyReader:
    """Đọc RAM máy IoT theo trang vừa bị ghi thay vì trọn vùng mỗi lần (đo 2026-10-25: mỗi giây chỉ ~17 % trang đổi;
    đọc + dò trọn vùng tốn ~0,5 s CPU/giây mỗi máy, 3 máy là 1,5 nhân giành của QEMU). Kernel đánh dấu soft-dirty
    (bit 55 của /proc/<pid>/pagemap) cho trang tiến trình QEMU ghi kể từ lần xoá (echo 4 > clear_refs). Lần đầu đọc trọn.
    poll() → (bản sao RAM, các trang vừa đổi nối liền canh trang) hoặc None nếu QEMU đã tắt.
    giới hạn: trang bị ghi đúng lúc giữa đọc pagemap và xoá cờ thì lỡ tới lần ghi sau; dòng strace lỡ được bù từ đĩa /
    strace.log thật như dòng vắt trang. Kernel không có soft-dirty thì đọc trọn vùng như cũ."""

    def __init__(self, pid, region):
        self.pid, self.region = pid, region
        self.mirror = None
        self.soft = True

    def _clear(self):
        try:
            with open(f"/proc/{self.pid}/clear_refs", "w") as f:
                f.write("4")
        except OSError:
            self.soft = False

    def poll(self):
        a, b = self.region
        if self.mirror is None or not self.soft or np is None:
            if self.soft:
                self._clear()
            buf = read_region(self.pid, self.region)
            if buf is None:
                return None
            self.mirror = bytearray(buf)
            return self.mirror, buf
        try:
            with open(f"/proc/{self.pid}/pagemap", "rb") as f:
                f.seek(a // PAGE * 8)
                pm = np.frombuffer(f.read((b - a) // PAGE * 8), dtype="<u8")
        except OSError:
            return None
        self._clear()
        idx = np.flatnonzero(pm & (1 << 55))
        if len(idx) == 0:
            return self.mirror, b""
        # gom trang liền nhau thành đoạn, đọc từng đoạn vào bản sao
        cut = np.flatnonzero(np.diff(idx) != 1) + 1
        cbuf = (ctypes.c_char * len(self.mirror)).from_buffer(self.mirror)
        try:
            for run in np.split(idx, cut):
                lo, hi = a + int(run[0]) * PAGE, a + (int(run[-1]) + 1) * PAGE
                n = hi - lo
                if _vm_readv is not None and _vm_readv(self.pid, ctypes.byref(_Iov(ctypes.addressof(cbuf) + lo - a, n)),
                                                       1, ctypes.byref(_Iov(lo, n)), 1, 0) == n:
                    continue
                got = read_region(self.pid, (lo, hi))
                if got is None:
                    return None
                self.mirror[lo - a:hi - a] = got
        finally:
            del cbuf
        return self.mirror, b"".join(bytes(self.mirror[int(i) * PAGE:(int(i) + 1) * PAGE]) for i in idx)


def scan_buf(buf):
    """Tập các dòng strace trọn vẹn (bytes, có '\\n') thấy trong buf. buf[0] phải trùng ranh giới trang (đầu vùng RAM
    canh trang). Dòng vắt qua 2 trang (~4–5 %): trang của file trong page cache không nằm liền nhau trong RAM, nên xếp
    các trang có dòng strace theo giờ dòng trọn đầu tiên (= thứ tự trong file), nối mẩu cuối trang này với mẩu đầu
    trang kế; chỉ nhận khi ra đúng dạng "PID giờ", PID có thật và giờ nằm giữa 2 trang. Dòng dài hơn 1 trang thì không
    nối được (bù từ đĩa như cũ)."""
    found, maybe, pages = set(), [], []
    for i in range(0, len(buf), PAGE):
        pg = buf[i:i + PAGE]
        if b"\n" not in pg or not HINT.search(pg):
            continue
        parts = pg.split(b"\n")
        head, mids, tail = parts[0], parts[1:-1], parts[-1]
        full = [ln for ln in mids if b"\x00" not in ln and HEAD.match(ln)]   # dòng nằm trọn trong 1 trang: chắc chắn
        for ln in full:
            found.add(ln + b"\n")
        if b"\x00" not in head and HEAD.match(head):
            maybe.append(head)                   # đầu trang: xét sau khi biết PID có thật
        if full:
            pages.append((HEAD.match(full[0]).group(2), HEAD.match(full[-1]).group(2), head, tail))
    pids = {HEAD.match(x).group(1) for x in found}
    for h in maybe:
        if HEAD.match(h).group(1) in pids:
            found.add(h + b"\n")
    pages.sort()
    for (_f1, l1, _h1, t1), (f2, _l2, h2, _t2) in zip(pages, pages[1:]):
        if not t1 or b"\x00" in t1 or b"\x00" in h2 or f2 < l1:
            continue
        j = t1 + h2
        m = HEAD.match(j)
        if m and m.group(1) in pids and l1 <= m.group(2) <= f2:
            found.add(j + b"\n")
    return found
