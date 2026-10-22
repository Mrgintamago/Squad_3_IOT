#!/usr/bin/env python3
"""Bố cục file sa (`sar -o`) của sysstat, đủ để tìm ranh giới từng bản ghi (record) mà không cần sadf.

Hai định dạng gặp trong image CIC:
  - 11.6.0 (FORMAT_MAGIC 0x2173): chip ARM.
  - 12.7.5 (FORMAT_MAGIC 0x2175): MIPS, MIPSEL, x86.
Cấu trúc lấy từ `sa.h` của đúng hai bản (sysstat/sysstat, commit ghim trong setup/sandbox_env.sh). Chỉ cần đọc, không
ghi. Dùng cho đọc realtime từ RAM (cli/sar_ram.py): header lấy từ file đĩa (luôn đúng, có sớm), thân bản ghi ghép từ
RAM theo header.
"""
import struct

SYSSTAT_MAGIC = 0xD596
R_STATS, R_RESTART, R_COMMENT = 1, 2, 3
MAGIC_SIZE = 76            # sizeof(struct file_magic): cả 11.6.0 và 12.7.5 đều 76 byte
MAX_COMMENT_LEN = 64


class Layout:
    """Đọc file_magic + file_header + bảng file_activity ở đầu file sa. Biết cỡ từng bản ghi để tách."""

    def __init__(self, buf):
        if len(buf) < MAGIC_SIZE:
            raise ValueError("thiếu byte header sar")
        for e in "<>":
            sm, fm = struct.unpack_from(e + "HH", buf, 0)
            if sm == SYSSTAT_MAGIC and fm in (0x2173, 0x2175):
                break
        else:
            raise ValueError("không phải file sa (thiếu magic sysstat)")
        self.e, self.fmt = e, fm
        self.version = "%d.%d.%d" % tuple(buf[4:7])
        (self.hdr_size,) = struct.unpack_from(e + "I", buf, 8)
        if not 64 <= self.hdr_size <= 1024:
            raise ValueError("header_size lạ")
        h = MAGIC_SIZE
        if len(buf) < h + self.hdr_size:
            raise ValueError("thiếu byte file_header")
        if fm == 0x2175:
            # struct file_header: sa_ust_time(8) sa_hz(8,aligned8) sa_cpu_nr(4,aligned8) sa_act_nr(4) sa_year(4)
            #                     act_types_nr[3] rec_types_nr[3] act_size(4) rec_size(4) extra_next(4) ...
            self.cpu_nr, self.act_nr = struct.unpack_from(e + "II", buf, h + 16)
            self.act_size, self.rec_size, extra = struct.unpack_from(e + "III", buf, h + 52)
            if extra or self.act_size != 36 or self.rec_size != 24:
                raise ValueError("file_header 12.x lạ")
            self.vol_nr = 0
            (self.file_ust,) = struct.unpack_from(e + "Q", buf, h)
        else:
            # 11.x: sa_ust_time(8,aligned8) sa_last_cpu_nr(4,aligned8) sa_act_nr(4) sa_vol_act_nr(4) ...
            self.cpu_nr, self.act_nr, self.vol_nr = struct.unpack_from(e + "III", buf, h + 8)
            self.act_size, self.rec_size = 20, 48     # file_activity 20 byte; record_header 48 byte (long 4 byte)
            if buf[h + 23] != 4:                      # sa_sizeof_long: chỉ hỗ trợ image 32-bit (ARM)
                raise ValueError("chỉ hỗ trợ sysstat 11.6.0 với long 4 byte")
            (self.file_ust,) = struct.unpack_from(e + "I", buf, h)
        if not 1 <= self.act_nr <= 64:
            raise ValueError("sa_act_nr lạ")
        off = h + self.hdr_size
        if len(buf) < off + self.act_nr * self.act_size:
            raise ValueError("thiếu bảng file_activity")
        self.acts = []
        for _ in range(self.act_nr):
            if fm == 0x2175:
                aid, magic, nr, nr2, has_nr, size = struct.unpack_from(e + "IIiiii", buf, off)
            else:
                aid, magic, nr, nr2, size = struct.unpack_from(e + "IIiii", buf, off)
                has_nr = 0
            if not (0 <= nr <= 1 << 16 and 0 < nr2 <= 1 << 16 and 0 < size <= 1 << 16):
                raise ValueError("file_activity lạ")
            self.acts.append([aid, nr, nr2, size, has_nr])
            off += self.act_size
        self.data_start = off

    def rec_header(self, buf, off):
        """(uptime, ust_time, record_type, hour, minute, second) hoặc None nếu thiếu byte."""
        e = self.e
        if off < 0 or off + self.rec_size > len(buf):
            return None
        if self.fmt == 0x2175:
            up, ust, extra, rt, hh, mm, ss = struct.unpack_from(e + "QQIBBBB", buf, off)
            return (up, ust, rt, hh, mm, ss)
        up, = struct.unpack_from(e + "Q", buf, off)
        ust, = struct.unpack_from(e + "I", buf, off + 32)
        rt, hh, mm, ss = buf[off + 40:off + 44]
        return (up, ust, rt, hh, mm, ss)

    def plausible(self, hdr, prev_ust=None):
        up, ust, rt, hh, mm, ss = hdr
        if rt not in (R_STATS, R_RESTART, R_COMMENT) or ss > 61 or mm > 59 or hh > 23:
            return False
        if ust % 60 != ss % 60 or (ust // 60) % 60 != mm:
            return False
        lo = prev_ust if prev_ust is not None else self.file_ust - 86400
        return lo <= ust <= lo + (3600 if prev_ust is not None else 2 * 86400)

    def rec_size_at(self, buf, off, hdr, acts):
        """Cỡ bản ghi bắt đầu ở off. None = chưa đủ byte, -1 = hỏng."""
        rt = hdr[2]
        p = off + self.rec_size
        if rt == R_COMMENT:
            return self.rec_size + MAX_COMMENT_LEN
        if rt == R_RESTART:
            return self.rec_size + (4 if self.fmt == 0x2175 else self.vol_nr * 20)
        for aid, nr, nr2, size, has_nr in acts:
            if has_nr:
                if p + 4 > len(buf):
                    return None
                nr, = struct.unpack_from(self.e + "i", buf, p)
                if not 0 <= nr <= 1 << 16:
                    return -1
                p += 4
            p += size * nr * nr2
        return p - off

    def restart_update(self, buf, off, acts):
        """R_RESTART của 11.x mang lại số CPU mới (đổi cỡ bản ghi sau đó). 12.x chỉ ghi 1 số, không đổi bảng."""
        if self.fmt != 0x2173:
            return
        p = off + self.rec_size
        for i in range(self.vol_nr):
            if p + 20 * i + 12 > len(buf):
                return
            aid, _m, nr = struct.unpack_from(self.e + "IIi", buf, p + 20 * i)
            for a in acts:
                if aid and a[0] == aid:
                    a[1] = nr


def records(buf):
    """Duyệt file sa liền mạch (vd từ đĩa): trả về (Layout, [(off, size, hdr)], hết_ở_offset)."""
    L = Layout(buf)
    acts = [list(a) for a in L.acts]
    out, off, prev = [], L.data_start, None
    while True:
        h = L.rec_header(buf, off)
        if h is None or not L.plausible(h, prev):
            break
        n = L.rec_size_at(buf, off, h, acts)
        if n is None or n < 0 or off + n > len(buf):
            break
        if h[2] == R_RESTART:
            L.restart_update(buf, off, acts)
        out.append((off, n, h))
        off += n
        prev = h[1]
    return L, out, off
