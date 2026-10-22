"""Đọc dần network.pcap do tshark ghi (pcapng hoặc pcap), dùng chung cho realtime (cli/realtime.py) và convert/.

Giờ gói quy về micro giây, cắt bớt phần lẻ: tshark 4.x (Ubuntu 24.04) ghi pcapng nano giây (`if_tsresol` = 9), còn
CIC dùng tshark 3.6 (micro giây) và pipeline đặc trưng của CIC/CICIoT2023 đi qua `tcpdump -r … -w` (pcap micro giây)
rồi `dpkt.pcap.Reader` (ts = giây + micro giây / 1e6). Trả về đúng dạng đó để số đo (IAT, Rate) khớp.
Bỏ block / gói ghi dở ở cuối file (đọc tiếp lần sau).
"""
import struct


def _units(byte):
    """Số đơn vị mỗi giây theo option if_tsresol của pcapng (mặc định 10^6)."""
    return (2 ** (byte & 0x7F)) if byte & 0x80 else 10 ** byte


class PcapStream:
    def __init__(self, path):
        self.path, self.off, self.kind, self.e = path, 0, None, "<"
        self.ifunits = []        # pcapng: đơn vị giờ của từng card theo thứ tự IDB trong section
        self.linktypes = []
        self.pcap_nano = False

    def feed(self):
        """Các gói mới: list (sec, usec, bytes, linktype)."""
        try:
            with open(self.path, "rb") as f:
                f.seek(self.off)
                data = f.read()
        except OSError:
            return []
        out, pos = [], 0
        if self.kind is None:
            if len(data) < 24:
                return []
            magic = data[:4]
            if magic in (b"\xd4\xc3\xb2\xa1", b"\xa1\xb2\xc3\xd4", b"\x4d\x3c\xb2\xa1", b"\xa1\xb2\x3c\x4d"):
                self.kind = "pcap"
                self.e = "<" if magic in (b"\xd4\xc3\xb2\xa1", b"\x4d\x3c\xb2\xa1") else ">"
                self.pcap_nano = magic in (b"\x4d\x3c\xb2\xa1", b"\xa1\xb2\x3c\x4d")
                self.linktypes = [struct.unpack(self.e + "I", data[20:24])[0]]
                pos = 24
            else:
                self.kind = "pcapng"
        e = self.e
        while True:
            if self.kind == "pcap":
                if pos + 16 > len(data):
                    break
                sec, frac, incl = struct.unpack(e + "III", data[pos:pos + 12])
                if pos + 16 + incl > len(data):
                    break
                usec = frac // 1000 if self.pcap_nano else frac
                out.append((sec, usec, data[pos + 16:pos + 16 + incl], self.linktypes[0]))
                pos += 16 + incl
                continue
            if pos + 12 > len(data):
                break
            if data[pos:pos + 4] == b"\x0a\x0d\x0d\x0a":          # Section Header Block: thứ tự byte của section
                self.e = e = "<" if data[pos + 8:pos + 12] == b"\x4d\x3c\x2b\x1a" else ">"
                self.ifunits, self.linktypes = [], []
            btype, blen = struct.unpack(e + "II", data[pos:pos + 8])
            if blen < 12 or pos + blen > len(data):
                break
            if btype == 1:                                         # Interface Description Block
                lt = struct.unpack(e + "H", data[pos + 8:pos + 10])[0]
                units, o = 10 ** 6, pos + 16
                while o + 4 <= pos + blen - 4:
                    code, ln = struct.unpack(e + "HH", data[o:o + 4])
                    if code == 0:
                        break
                    if code == 9 and ln >= 1:
                        units = _units(data[o + 4])
                    o += 4 + ((ln + 3) // 4) * 4
                self.ifunits.append(units)
                self.linktypes.append(lt)
            elif btype == 6:                                       # Enhanced Packet Block
                ifid, hi, lo, cap = struct.unpack(e + "IIII", data[pos + 8:pos + 24])
                units = self.ifunits[ifid] if ifid < len(self.ifunits) else 10 ** 6
                t = (hi << 32) | lo
                sec, rem = divmod(t, units)
                out.append((sec, rem * 10 ** 6 // units, data[pos + 28:pos + 28 + cap],
                            self.linktypes[ifid] if ifid < len(self.linktypes) else 1))
            pos += blen
        self.off += pos
        return out
