#!/usr/bin/env python3
"""Dựng lại `sar.out` của máy IoT từ RAM (bộ nhớ tiến trình QEMU) để đọc realtime, rồi giải mã bằng `sadf` ghim bản.

Ý tưởng: `sar -o sar.out` ghi vào page cache của kernel máy IoT NGAY; chỉ việc ghi xuống đĩa mới trễ (dirty_expire
~30 s). Page cache là RAM máy IoT = vùng nhớ QEMU trên Ubuntu. Không đổi gì trong máy IoT.

Cách ghép (thínghiệm experiments/realtime_read/rt_ram.py, kết quả ket_qua_ram_2026-10-21.md):
  - Bố cục (data_start, cỡ bản ghi S, số CPU...) lấy từ FILE ĐĨA khi đã có; chưa có (~18–40 s đầu khi nhiều QEMU chạy
    cùng lúc) thì lấy trang đầu file từ RAM (magic sysstat, giờ tạo file trong lượt này) + cỡ bản ghi theo chip (LAYOUT).
  - Mỗi trang file 4 KB ↔ đúng 1 trang RAM. Ghim trang bằng header bản ghi tìm trong RAM: bản ghi R_STATS có
    ust_time trong cửa sổ thời gian lượt chạy, và offset-trong-trang = offset-file mod 4096. Bản ghi i nằm ở
    data_start + i*S (mọi bản ghi cùng cỡ, cách nhau 1 s trong dataset này).
  - Trang tìm được trong RAM lấy từ RAM (bản mới nhất); đĩa chỉ bù trang RAM không có (đĩa có thể đủ cỡ mà dữ liệu
    chưa ghi: ext4 cấp phát trễ, debugfs đọc ra số 0).
  - Bản ghi > 4 KB (chip ARM, 11.6.0) có "trang nối" không chứa header → chỉ ghép được khi trang đó đã có trên đĩa.
    Vì vậy ARM: phần đuôi chưa ghi đĩa của sar đi theo độ trễ đĩa; mips/mipsel/x86 (bản ghi < 4 KB) realtime đầy đủ.
Chỉ phát các bản ghi dựng liền mạch từ đầu (mọi trang nó phủ đều có), giải mã bằng sadf đúng phiên bản (so khớp từng
giá trị với sadf chạy trong máy IoT: trùng khít — experiments/realtime_read).
"""
import collections
import json
import os
import subprocess

import sarfile

try:
    import numpy as np
except ImportError:                       # setup cài numpy vào venv; thiếu thì không đọc sar từ RAM (vẫn lấy từ đĩa)
    np = None

PAGE = 4096
# Bố cục file sar của image CIC, cố định theo chip (đo trên mọi sar.out tự thu 2026-10-22): (format, data_start, cỡ bản
# ghi). Dùng khi đĩa CHƯA có header (~18–40 s đầu, nhất là khi nhiều QEMU chạy cùng lúc): trang đầu file lấy từ RAM.
LAYOUT = {"arm": (0x2173, 1004, 6732), "mips": (0x2175, 1600, 3100), "mipsel": (0x2175, 1600, 3100),
          "x86": (0x2175, 1600, 3264)}


def have_numpy():
    return np is not None


def _detect_headers(ram, L, lo, hi):
    """Mọi vị trí header R_STATS hợp lý trong RAM → {ust: [offset tuyệt đối...]}. Lọc nhanh bằng bộ tứ (rtype,h,m,s)."""
    a = np.frombuffer(ram, dtype=np.uint8)
    n = len(a)
    ro = 20 if L.fmt == 0x2175 else 40    # offset của record_type trong record_header
    rt, hh, mm, ss = a[ro:n - 3], a[ro + 1:n - 2], a[ro + 2:n - 1], a[ro + 3:n]
    cand = np.nonzero((rt == sarfile.R_STATS) & (hh < 24) & (mm < 60) & (ss <= 61))[0]
    out = collections.defaultdict(list)
    for i in cand:
        off = int(i)
        h = L.rec_header(ram, off)
        if h and h[2] == sarfile.R_STATS and lo <= h[1] <= hi and h[1] % 60 == h[5] and (h[1] // 60) % 60 == h[4]:
            out[h[1]].append(off)
    return out


def _page0_from_ram(ram, hint, since):
    """Trang đầu file sar (magic sysstat ở offset 0, đúng format + data_start của chip, giờ tạo file >= since) mới nhất
    trong RAM, hoặc None."""
    fmt, ds, _ = hint
    best = None
    for e in ("<", ">"):
        mg = sarfile.SYSSTAT_MAGIC.to_bytes(2, "little" if e == "<" else "big")
        i = ram.find(mg)
        while i >= 0:
            if i % PAGE == 0:
                try:
                    L = sarfile.Layout(ram[i:i + PAGE])
                except ValueError:
                    L = None
                if L and L.fmt == fmt and L.data_start == ds and L.file_ust >= since:
                    if best is None or L.file_ust > best[0]:
                        best = (L.file_ust, ram[i:i + PAGE])
            i = ram.find(mg, i + 1)
    return best[1] if best else None


def reconstruct(ram, disk, window=3600, hint=None, since=0):
    """Trả về (bytes file dựng được từ đầu, số bản ghi dùng được, cỡ bản ghi S). disk: nội dung file sar trên đĩa lúc
    này (prefix, dùng cho header + các trang đã ghi). Số bản ghi cần dựng suy ra từ header mới nhất thấy trong RAM.
    hint = LAYOUT[chip], since = giờ (epoch) sớm nhất của file: đĩa chưa có bản ghi nào thì lấy trang đầu từ RAM."""
    if np is None:
        return None, 0, 0
    rec = []
    if disk:
        try:
            L, rec, _ = sarfile.records(disk)
        except ValueError:
            rec = []
    if rec:
        S = rec[0][1]
    elif hint:
        page0 = _page0_from_ram(ram, hint, since)
        if page0 is None:
            return None, 0, 0
        L, S, disk = sarfile.Layout(page0), hint[2], page0
    else:
        return None, 0, 0
    ds = L.data_start
    if S <= 0:
        return disk, len(rec), S
    det = _detect_headers(ram, L, L.file_ust - 10, L.file_ust + window)
    anchors = sorted(u for u in det if any(o % PAGE == ds % PAGE for o in det[u]))
    if not anchors:                                   # không ghim được từ RAM → chỉ phần đã có trên đĩa
        return (disk[:ds + len(rec) * S], len(rec), S) if rec else (None, 0, 0)
    first = anchors[0]
    maxi = max((u - first for u in det if u >= first), default=len(rec) - 1)
    nrec = max(len(rec), maxi + 1)
    npg = (ds + nrec * S + PAGE - 1) // PAGE
    pm = [None] * npg
    for u, offs in det.items():
        i = u - first
        if i < 0:
            continue
        foff = ds + i * S
        for off in offs:
            if foff % PAGE == off % PAGE:
                fp, rp = foff // PAGE, off - (foff % PAGE)
                if 0 <= fp < npg and 0 <= rp and rp + PAGE <= len(ram) and pm[fp] is None:
                    pm[fp] = ram[rp:rp + PAGE]
                break
    # Trang RAM trước (page cache là bản mới nhất), đĩa chỉ bù trang RAM không có: file trên đĩa có thể đã đủ cỡ mà
    # dữ liệu chưa ghi (ext4 cấp phát trễ → debugfs đọc ra số 0), lấy đĩa trước thì sadf hỏng và kẹt tới khi đĩa xong.
    diskpg = len(disk) // PAGE                         # trang header + mọi trang đã có trên đĩa
    for i in range(min(diskpg, npg)):
        if pm[i] is None:
            pm[i] = disk[i * PAGE:(i + 1) * PAGE]
    good = 0                                           # bản ghi liên tục từ đầu mà MỌI trang nó phủ đều có
    for k in range(nrec):
        lo = ds + k * S
        if all(pm[p] is not None for p in range(lo // PAGE, (lo + S - 1) // PAGE + 1)):
            good = k + 1
        else:
            break
    usable = ds + good * S
    out = bytearray()
    for i in range(usable // PAGE + (1 if usable % PAGE else 0)):
        out += pm[i] if pm[i] is not None else b"\0" * PAGE
    return bytes(out[:usable]), good, S


def sadf_json(sadf_bin, path):
    """`sadf -j <file> -- -A` (đủ mọi nhóm, như dataset) → danh sách bản ghi (dict) của sadf, hoặc None nếu lỗi.
    sadf 12.7.9 (bản ra dataset) đọc thẳng file 12.7.5 (cùng format 0x2175); file 11.6.0 của ARM (0x2173) phải nâng
    định dạng bằng `sadf -c` trước. Chạy trong thư mục của sadf để nó đọc ./sysstat.ioconf (tên thiết bị đĩa)."""
    env = dict(os.environ, S_COLORS="never")
    cwd = os.path.dirname(sadf_bin) or "."
    try:
        with open(path, "rb") as f:
            old = sarfile.Layout(f.read(8192)).fmt == 0x2173
    except (OSError, ValueError):
        return None
    if old:
        conv = path + ".c2175"
        with open(conv, "wb") as out:
            if subprocess.run([sadf_bin, "-c", path], cwd=cwd, stdout=out, stderr=subprocess.DEVNULL,
                              env=env).returncode != 0:
                return None
        path = conv
    r = subprocess.run([sadf_bin, "-j", path, "--", "-A"], cwd=cwd, capture_output=True, env=env)
    if r.returncode != 0:
        return None
    try:
        return json.loads(r.stdout)["sysstat"]["hosts"][0]["statistics"]
    except (ValueError, KeyError, IndexError):
        return None


class SarRam:
    """Đọc realtime sar của 1 máy IoT từ RAM, giải mã bằng sadf ghim. Phát mỗi bản ghi (giây) đúng 1 lần."""

    def __init__(self, sadf_bin, chip, tmp, since=0):
        """since: giờ (epoch) sớm nhất file sar của lượt này có thể được tạo (để không nhận nhầm trang file cũ)."""
        self.sadf, self.chip, self.tmp, self.since = sadf_bin, chip, tmp, since
        self.emitted = 0          # số bản ghi đã phát
        self.ok = bool(sadf_bin) and os.path.isfile(sadf_bin) and have_numpy()

    def poll(self, ram, disk, declared_len=0):
        """Trả về (danh sách bản ghi sar mới chưa phát, số bản ghi dựng được). Mỗi bản ghi = dict sadf đã làm phẳng."""
        if not self.ok:
            return [], 0
        recon, good, S = reconstruct(ram, disk, hint=LAYOUT.get(self.chip), since=self.since)
        if not recon or good <= self.emitted:
            return [], good
        with open(self.tmp, "wb") as f:
            f.write(recon)
        stats = sadf_json(self.sadf, self.tmp)
        if stats is None:
            return [], good
        new = stats[self.emitted:good]
        self.emitted = min(good, len(stats))
        return new, good

    def poll_file(self, data):
        """Như poll() nhưng nguồn là bản sao sar.out liền mạch đang lớn dần (forwarder trong máy gửi nguyên byte):
        chỉ giải mã các bản ghi đã nhận đủ byte, phát các bản ghi mới."""
        if not (bool(self.sadf) and os.path.isfile(self.sadf)) or not data:
            return [], 0
        try:
            _, rec, end = sarfile.records(data)
        except ValueError:
            return [], 0
        if not rec or len(rec) - 1 <= self.emitted:      # sadf ra (số bản ghi − 1) dòng: bản ghi đầu không có hiệu
            return [], len(rec)
        with open(self.tmp, "wb") as f:
            f.write(data[:end])
        stats = sadf_json(self.sadf, self.tmp)
        if stats is None:
            return [], len(rec)
        new = stats[self.emitted:]
        self.emitted = len(stats)
        return new, len(rec)
