"""Kiểm bộ chuyển convert/ bằng dữ liệu dựng tay biết trước kết quả, và bằng chính dataset.

    ~/sandbox_var/venv/bin/python -m unittest discover -s emu/sandbox/convert/tests -v
(cần dpkt, pyarrow như venv của sandbox). Test dùng dataset/ chỉ chạy khi có dataset trong repo.
"""
import importlib.util
import json
import math
import os
import struct
import sys
import socket
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
CONV = os.path.dirname(HERE)
REPO = os.path.normpath(os.path.join(CONV, "..", "..", ".."))
sys.path.insert(0, CONV)
sys.path.insert(0, os.path.join(os.path.dirname(CONV), "cli"))

import dpkt  # noqa: E402
import pcap_windows as pw  # noqa: E402
import pcapread  # noqa: E402
import runs  # noqa: E402
import sar_agent  # noqa: E402
import sar_table  # noqa: E402
import strace_windows as sw  # noqa: E402


class TestStraceLine(unittest.TestCase):
    def test_names(self):
        cases = {
            '1234  12:00:01.000001 read(3, "abc", 3) = 3 <0.000010>': "read",
            "1234  12:00:01.000002 wait4(-1,  <unfinished ...>": "wait4",
            "1234  12:00:01.000003 <... wait4 resumed>[{WIFEXITED(s)}], 0, NULL) = 99 <0.1>": None,
            "1234  12:00:01.000004 --- SIGCHLD {si_signo=SIGCHLD} ---": None,
            "1234  12:00:01.000005 +++ exited with 0 +++": None,
            "1234  12:00:01.000006 cloc": "cloc",                       # dòng cuối bị cắt khi kill -9
            "1234  12:00:0": None,                                       # cắt giữa giờ
            "1234  12:00:01.000007 syscall_0x193(0x1, 0x2) = -1 ENOSYS": "syscall_0x193",
            "": None,
        }
        for line, want in cases.items():
            self.assertEqual(sw.syscall_name(line), want, line)

    def test_time_of_day(self):
        self.assertAlmostEqual(sw.time_of_day("948   17:35:44.549973 execve(\"./exec\") = 0"), 63344.549973)
        self.assertIsNone(sw.time_of_day("1234  12:00:0"))              # cắt giữa giờ
        self.assertIsNone(sw.time_of_day(""))
        self.assertAlmostEqual(runs.since(5.0, 86395.0), 10.0)          # qua nửa đêm
        self.assertAlmostEqual(runs.since(63343.5, 63344.5), -1.0)       # trước mốc (sar bật trước strace)
        self.assertAlmostEqual(runs.sar_tod("2026-10-27 17:35:45"), 63345.0)


class TestStraceWindows(unittest.TestCase):
    def test_cumulative_then_sliding(self):
        names = [f"s{i % 3}" for i in range(25)]
        rows, unk = sw.windows(names, ["s0", "s1", "s2"])
        self.assertEqual(len(rows), 25)                    # số dòng = số syscall
        for i in range(19):
            self.assertEqual(sum(rows[i]), i + 1)          # 19 dòng đầu tích luỹ
        for i in range(19, 25):
            self.assertEqual(sum(rows[i]), 20)             # từ dòng 20: đúng 20 syscall gần nhất
        last20 = names[5:25]
        self.assertEqual(rows[24], [last20.count("s0"), last20.count("s1"), last20.count("s2")])
        self.assertEqual(unk, {})

    def test_short_file(self):
        rows, _ = sw.windows(["a"] * 16, ["a"])
        self.assertEqual([r[0] for r in rows], list(range(1, 17)))   # ARM lành tính trong dataset: 16 dòng

    def test_unknown_keeps_slot(self):
        rows, unk = sw.windows(["x"] * 20 + ["a"], ["a"])
        self.assertEqual(unk["x"], 20)
        self.assertEqual(rows[-1], [1])                    # cửa sổ cuối: 19 x (không cột) + 1 a

    @unittest.skipUnless(os.path.isfile(os.path.join(REPO, "dataset", "x86", "strace.parquet")), "không có dataset")
    @unittest.skipUnless(importlib.util.find_spec("pandas"), "không có pandas (chỉ test cần; venv sandbox không cài)")
    def test_reproduce_dataset(self):
        """Dựng lại chuỗi syscall của vài mẫu dataset từ dòng tích luỹ + hiệu 2 dòng liền nhau, rồi tính lại cửa
        sổ bằng bộ chuyển: phải ra đúng từng dòng của dataset."""
        import pyarrow.parquet as pq
        f = pq.ParquetFile(os.path.join(REPO, "dataset", "x86", "strace.parquet"))
        b = f.read_row_group(0).to_pandas()
        calls = [c for c in b.columns if c.startswith("Call_")]
        checked = 0
        for _h, d in b.groupby("Hash", sort=False):
            v = d[calls].values.astype(int)
            if len(v) < 40 or len(v) > 3000:
                continue
            seq, prev = [], [0] * len(calls)
            for k, row in enumerate(v):
                add = [i for i in range(len(calls)) if row[i] - (prev[i] if k < 20 else prev[i] - (seq[k - 20] == i))
                       > 0] if k >= 20 else [i for i in range(len(calls)) if row[i] - prev[i] > 0]
                if len(add) != 1:
                    break
                seq.append(add[0])
                prev = list(row)
            else:
                rows, _ = sw.windows([calls[i][5:] for i in seq], [c[5:] for c in calls])
                self.assertEqual([list(r) for r in v], rows)
                checked += 1
            if checked >= 5:
                break
        self.assertGreaterEqual(checked, 1)


def eth(payload, etype=0x0800):
    return dpkt.ethernet.Ethernet(src=b"\x02" * 6, dst=b"\x04" * 6, type=etype, data=payload).pack()


def ipv4(p, data, ttl=64, src="192.168.61.3", dst="192.168.61.1"):
    import socket
    ip = dpkt.ip.IP(src=socket.inet_aton(src), dst=socket.inet_aton(dst), p=p, ttl=ttl, data=data)
    ip.len = len(ip)
    return ip


def write_pcap(path, pkts, nano=False):
    """pkts: list (ts giây float, khung). nano=True: pcapng if_tsresol=9 như tshark 4.x."""
    with open(path, "wb") as f:
        if not nano:
            f.write(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1))
            for ts, b in pkts:
                sec, usec = int(ts), round((ts - int(ts)) * 1e6)
                f.write(struct.pack("<IIII", sec, usec, len(b), len(b)) + b)
            return
        shb = struct.pack("<IIIHHq", 0x0A0D0D0A, 28, 0x1A2B3C4D, 1, 0, -1) + struct.pack("<I", 28)
        opt = struct.pack("<HHB3x", 9, 1, 9) + struct.pack("<HH", 0, 0)
        idb_body = struct.pack("<HHI", 1, 0, 262144) + opt
        idb = struct.pack("<II", 1, 12 + len(idb_body)) + idb_body + struct.pack("<I", 12 + len(idb_body))
        f.write(shb + idb)
        for ts, b in pkts:
            t = round(ts * 1e9)
            pad = b + b"\0" * ((4 - len(b) % 4) % 4)
            body = struct.pack("<IIIII", 0, t >> 32, t & 0xFFFFFFFF, len(b), len(b)) + pad
            f.write(struct.pack("<II", 6, 12 + len(body)) + body + struct.pack("<I", 12 + len(body)))


class TestPcap(unittest.TestCase):
    def packets(self):
        t0 = 1_700_000_000.0
        udp_dns = eth(ipv4(17, dpkt.udp.UDP(sport=40000, dport=53, data=b"q" * 20)))
        tcp_syn = eth(ipv4(6, dpkt.tcp.TCP(sport=40001, dport=80, flags=0x02, off=8,
                                           opts=b"\x02\x04\x05\xb4\x01\x01\x04\x02\x01\x03\x03\x07")))
        arp = eth(dpkt.arp.ARP().pack(), etype=0x0806)
        icmp = eth(ipv4(1, dpkt.icmp.ICMP(type=8, data=dpkt.icmp.ICMP.Echo(id=1, seq=1, data=b"p" * 8))))
        v6 = eth(b"\x60" + b"\0" * 39, etype=0x86DD)    # IPv6: bản gốc bỏ qua
        seq = [udp_dns, tcp_syn, arp, icmp] * 3 + [v6]
        return [(t0 + 0.1 * i, b) for i, b in enumerate(seq)]

    def test_hand_values(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "x.pcap")
            pk = self.packets()
            write_pcap(p, pk)
            ends = []
            win, skipped = pw.windows_of(p, ends=ends)
        self.assertEqual(skipped, 0)
        self.assertEqual(len(win), 2)                      # 12 gói IPv4/ARP → 10 + 2; gói IPv6 bị bỏ
        self.assertEqual(len(ends), 2)                     # giờ gói cuối từng cửa sổ (file giờ pcap_time)
        self.assertAlmostEqual(ends[0], pk[9][0], places=5)
        self.assertAlmostEqual(ends[1], pk[11][0], places=5)   # gói IPv6 (thứ 13) không vào cửa sổ nào
        w0, w1 = win
        self.assertEqual(w0["Number"], 10)
        self.assertEqual(w1["Number"], 2)
        # cửa sổ 1: dns, syn, arp, icmp, dns, syn, arp, icmp, dns, syn
        self.assertAlmostEqual(w0["UDP"], 0.3)
        self.assertAlmostEqual(w0["TCP"], 0.3)
        self.assertAlmostEqual(w0["ARP"], 0.2)
        self.assertAlmostEqual(w0["ICMP"], 0.2)
        self.assertAlmostEqual(w0["IPv"], 0.8)
        self.assertAlmostEqual(w0["LLC"], 0.8)             # LLC = IPv (đặc điểm bản gốc)
        self.assertAlmostEqual(w0["DNS"], 0.3)
        self.assertAlmostEqual(w0["HTTP"], 0.3)
        self.assertEqual(w0["syn_count"], 3)
        self.assertAlmostEqual(w0["syn_flag_number"], 0.3)
        self.assertAlmostEqual(w0["Header_Length"], (3 * 8 + 3 * 32) / 10)
        self.assertAlmostEqual(w0["Time_To_Live"], 64 * 0.8)
        self.assertEqual(w0["Protocol Type"], 6)           # mode: 17, 6 cùng 3 lần → lấy nhỏ hơn
        sizes = [len(b) for _, b in pk[:10]]
        self.assertEqual(w0["Tot sum"], sum(sizes))
        self.assertEqual((w0["Min"], w0["Max"]), (min(sizes), max(sizes)))
        self.assertAlmostEqual(w0["Rate"], 10 / 0.9, places=4)   # giờ epoch kiểu float: sai số ~1e-6
        self.assertAlmostEqual(w0["IAT"], 0.09, places=6)   # gói đầu IAT 0, 9 gói sau 0,1 s
        self.assertEqual(w1["Protocol Type"], 0)           # arp (0) và icmp (1) mỗi loại 1 gói: hoà → lấy nhỏ hơn
        self.assertAlmostEqual(w1["IAT"], 0.1, places=6)

    def test_one_packet_window(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "x.pcap")
            write_pcap(p, self.packets()[:11])
            win, _ = pw.windows_of(p)
        w = win[-1]
        self.assertEqual(w["Number"], 1)
        self.assertTrue(math.isinf(w["Rate"]))             # dataset: Rate=inf ở cửa sổ 1 gói
        self.assertTrue(math.isnan(w["Std"]) and math.isnan(w["Variance"]))

    def test_nano_pcapng_same_as_pcap(self):
        with tempfile.TemporaryDirectory() as d:
            a, b = os.path.join(d, "a.pcap"), os.path.join(d, "b.pcapng")
            pk = [(1_700_000_000.123456789 + i * 0.010000777, x) for i, (_, x) in enumerate(self.packets())]
            write_pcap(a, [(int(t * 1e6) / 1e6, x) for t, x in pk])     # tcpdump: cắt về micro giây
            write_pcap(b, pk, nano=True)
            self.assertEqual(pw.windows_of(a)[0], pw.windows_of(b)[0])
            st = pcapread.PcapStream(b).feed()
            self.assertEqual(st[0][:2], (1_700_000_000, 123456))

    def test_split_10mb(self):
        old = pw.SPLIT_BYTES
        try:
            pw.SPLIT_BYTES = 24 + 3 * 100                  # file con ~3 gói: mỗi file làm lại IAT và cửa sổ
            with tempfile.TemporaryDirectory() as d:
                p = os.path.join(d, "x.pcap")
                write_pcap(p, self.packets()[:12])
                ends = []
                win, _ = pw.windows_of(p, ends=ends)
        finally:
            pw.SPLIT_BYTES = old
        self.assertGreater(len(win), 2)
        self.assertEqual(len(ends), len(win))              # cửa sổ bị cắt vì chia file vẫn có giờ, không lệch dòng
        self.assertEqual(sum(w["Number"] for w in win), 12)

    def test_agent_filter(self):
        f = eth(ipv4(6, dpkt.tcp.TCP(sport=40002, dport=8012, flags=0x18, data=b"x" * 100),
                     dst="192.168.61.2"))
        other = eth(ipv4(6, dpkt.tcp.TCP(sport=40003, dport=8012), dst="192.168.61.9"))
        skip = pw.agent_skip((8012, 8013), ("192.168.61.3", "192.168.61.2"))
        self.assertTrue(skip(f))
        self.assertFalse(skip(other))                       # cổng trùng nhưng không phải tới IP worker


class TestSarAgent(unittest.TestCase):
    """Trừ forwarder khỏi sar: pcap dựng tay, giờ máy IoT chậm hơn giờ pcap 3 s."""
    VM, WK, LAG = "192.168.61.3", "192.168.61.2", 3

    def build(self):
        t0, pk, fw = 1_700_000_000, [], {}
        def tcp(sport, dport, flags, src, dst, data=b""):
            return eth(ipv4(6, dpkt.tcp.TCP(sport=sport, dport=dport, flags=flags, data=data), src=src, dst=dst))
        # 2 kết nối forwarder mở ở giây 1, đóng (FIN) ở giây 9; giữa đó số gói gửi đổi theo giây để dò được lệch
        for i, (sp, dp) in enumerate(((40010, 8012), (40011, 8013))):
            pk.append((t0 + 0.2 + 0.1 * i, tcp(sp, dp, 0x02, self.VM, self.WK)))
            pk.append((t0 + 0.25 + 0.1 * i, tcp(dp, sp, 0x12, self.WK, self.VM)))
        for sec in range(2, 9):
            for k in range(sec % 4 + 1):
                ts = t0 + sec - 1 + 0.1 + 0.2 * k
                pk.append((ts, tcp(40010, 8012, 0x18, self.VM, self.WK, b"x" * 100)))
                pk.append((ts + 0.05, tcp(8012, 40010, 0x10, self.WK, self.VM)))
        for i, (sp, dp) in enumerate(((40010, 8012), (40011, 8013))):
            pk.append((t0 + 8.5 + 0.1 * i, tcp(sp, dp, 0x11, self.VM, self.WK)))
        pk.append((t0 + 4.5, eth(ipv4(17, dpkt.udp.UDP(sport=5000, dport=53, data=b"q"), dst="192.168.61.1"))))
        pk.sort()
        for ts, b in pk:
            e = dpkt.ethernet.Ethernet(b)
            if e.data.dst == socket.inet_aton(self.WK) or e.data.src == socket.inet_aton(self.WK):
                d = fw.setdefault(math.ceil(ts), {"tx": 0, "rx": 0})
                d["tx" if e.data.src == socket.inet_aton(self.VM) else "rx"] += 1
        recs = []
        for sec in range(t0 - 2, t0 + 12):
            n = fw.get(sec, {"tx": 0, "rx": 0})
            other = 1 if sec == t0 + 5 else 0
            open_ = 2 if t0 + 1 <= sec <= t0 + 9 else 0
            ts = time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(sec - self.LAG))
            recs.append({"timestamp": ts, "interval": 1,
                         "network.net-dev[0].iface": "lo", "network.net-dev[0].txpck": 5.0,
                         "network.net-dev[1].iface": "eth0", "network.net-dev[1].txpck": float(n["tx"] + other),
                         "network.net-dev[1].rxpck": float(n["rx"]),
                         "network.net-ip.orq": float(n["tx"] + other), "network.net-tcp.iseg": float(n["rx"]),
                         "network.softnet[0].total": 2.0 * n["rx"], "network.softnet[1].total": 2.0 * n["rx"],
                         "network.net-sock.tcpsck": 1 + open_, "network.net-sock.totsck": 10 + open_})
        return pk, recs

    def test_correct(self):
        pk, recs = self.build()
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "network.pcap")
            write_pcap(p, pk)
            res = sar_agent.correct(recs, p, (8012, 8013), self.VM, self.WK, ("eth0", "br-lan"))
        self.assertTrue(res["applied"])
        self.assertEqual(res["clock_shift_s"], self.LAG)
        self.assertEqual(res["conns"], 2)
        self.assertEqual(res["agent_pkts_in_sar_rows"]["tx"] + res["agent_pkts_in_sar_rows"]["rx"], res["agent_pkts"])
        self.assertEqual(res["clamped_cells"], 0)
        self.assertEqual([r["network.net-dev[1].txpck"] for r in recs], [1.0 if i == 7 else 0.0 for i in range(14)])
        self.assertTrue(all(r["network.net-dev[0].txpck"] == 5.0 for r in recs))         # lo không đụng
        for col in ("network.net-dev[1].rxpck", "network.net-tcp.iseg", "network.softnet[0].total",
                    "network.softnet[1].total"):
            self.assertEqual({r[col] for r in recs}, {0.0}, col)
        self.assertEqual({r["network.net-sock.tcpsck"] for r in recs}, {1})
        self.assertEqual({r["network.net-sock.totsck"] for r in recs}, {10})

    def test_no_pcap(self):
        self.assertFalse(sar_agent.correct([], "/không/có", (8012,), self.VM, self.WK, ("eth0",))["applied"])


class TestRules(unittest.TestCase):
    def run_dir(self, d, head, files=("strace.log", "sar.out", "network.pcap")):
        for f in files:
            with open(os.path.join(d, f), "w") as fh:
                fh.write(head if f == "strace.log" else "x")

    def test_bad_reason(self):
        with tempfile.TemporaryDirectory() as d:
            self.run_dir(d, "1  12:00:00.000001 execve(\"./exec\") = 0\n")
            self.assertIsNone(runs.bad_reason(d))
        with tempfile.TemporaryDirectory() as d:
            self.run_dir(d, "1  12:00:00.000001 execve(\"./exec\") = 0\n", files=("strace.log", "sar.out"))
            self.assertIn("network.pcap", runs.bad_reason(d))
        for bad in ("= -1 ENOSYS (Function not implemented)", "= -1 EFAULT (Bad address)", "= -1 EINTR (Interrupted)"):
            with tempfile.TemporaryDirectory() as d:
                self.run_dir(d, "1  12:00:00.0 execve() = 0\n" * 4 + f"1  12:00:00.1 foo() {bad}\n")
                self.assertIsNotNone(runs.bad_reason(d), bad)
            with tempfile.TemporaryDirectory() as d:          # chỉ xét 5 dòng đầu
                self.run_dir(d, "1  12:00:00.0 execve() = 0\n" * 5 + f"1  12:00:00.1 foo() {bad}\n")
                self.assertIsNone(runs.bad_reason(d), bad)

    def test_quality(self):
        ok = {"host_during": {"steal_pct": 1.0}}
        self.assertEqual(runs.quality("arm", {"sar": {"rows": 119}}, ok), [])
        self.assertEqual(runs.quality("arm", {"sar": {"rows": 110}}, ok), ["sar_thieu_dong:110"])
        self.assertEqual(runs.quality("mips", {"sar": {"rows": 95}}, ok), [])        # MIPS thiếu dòng như dataset
        self.assertEqual(runs.quality("x86", {"sar": {"rows": 120}}, {"host_during": {"steal_pct": 9.5}}), ["steal:9.5"])
        self.assertEqual(runs.quality("x86", {"sar": {"error": "x", "rows": 0}}, {}), ["sar_thieu_dong:0"])

    def test_subset(self):
        base = {"chip": "mips", "provenance": {"vcpu": 8, "qemu": ["QEMU emulator version 8.2.2 (Debian)"]},
                "dispatch": {"slots": {"mips": ["mips", "mips-2", "mips-3"]}}, "fake_net": {"silent": True}}
        self.assertEqual(runs.subset(base), "silent+hw8x3")                     # tập cũ giữ tên
        q62 = dict(base, provenance={"vcpu": 8, "qemu": ["QEMU emulator version 6.2.0 (Debian 1:6.2+dfsg)"]})
        self.assertEqual(runs.subset(q62), "silent+q62+hw8x3")
        r1 = dict(q62, fake_net={"silent": True, "redirect": {"responder": {"mips": "rst=0.044", "arm": "rst=0.11"}}})
        r2 = dict(q62, fake_net={"silent": True, "redirect": {"responder": {"mips": "rst=0.55", "arm": "rst=0.11"}}})
        self.assertRegex(runs.subset(r1), r"^silent\+resp-[0-9a-f]{6}\+q62\+hw8x3$")
        self.assertNotEqual(runs.subset(r1), runs.subset(r2))                   # đổi tỉ lệ = tập khác
        self.assertEqual(runs.subset(dict(r1, chip="arm")), runs.subset(dict(r2, chip="arm")))   # chip khác không đổi
        h1 = dict(r1, fake_net=dict(r1["fake_net"], neighbors={"mips": "0.322"}))
        self.assertRegex(runs.subset(h1), r"^silent\+resp-[0-9a-f]{6}\+nb-[0-9a-f]{6}\+q62\+hw8x3$")   # hàng xóm: tập riêng
        self.assertEqual(runs.subset(dict(h1, chip="arm")), runs.subset(dict(r1, chip="arm")))  # chip không bật: như cũ
        d6 = dict(h1, fake_net=dict(h1["fake_net"], dns_aaaa="nodata"))
        self.assertRegex(runs.subset(d6), r"^silent\+resp-[0-9a-f]{6}\+nb-[0-9a-f]{6}\+dns6\+q62\+hw8x3$")   # DNS AAAA: tập riêng
        n0 = dict(d6, fake_net=dict(d6["fake_net"], ntp_off="x86"))
        self.assertEqual(runs.subset(n0), runs.subset(d6))                        # chip khác: như cũ
        self.assertIn("+dns6+ntpoff+q62+", runs.subset(dict(n0, chip="x86")))   # tắt NTP: tập riêng
        nl = dict(d6, chip="x86", fake_net=dict(d6["fake_net"], ntp_late="x86"))
        self.assertIn("+dns6+ntplate+q62+", runs.subset(nl))                     # hoãn NTP: tập riêng
        self.assertEqual(runs.subset(dict(base, fake_net=None)), "hw8x3")         # cô lập
        t = sorted(runs.test_hashes())[0]                                         # hash test của mô hình (D16)
        self.assertEqual(runs.subset(dict(q62, sha256=t.upper())), "silent+q62+sealed+hw8x3")   # tập kín, riêng
        self.assertEqual(runs.subset(dict(q62, sha256="0" * 64)), "silent+q62+hw8x3")
        b = dict(r1, kind="benign", note="benign claude-haiku-5-5/haiku_0007")      # lành tính tự build: tập model-…
        self.assertRegex(runs.subset(b), r"^model-claude-haiku-5-5\+silent\+resp-[0-9a-f]{6}\+q62\+hw8x3$")
        self.assertEqual(runs.label_of("0" * 64, "benign"), "Benign")
        self.assertEqual(runs.label_of("0" * 64, "sample"), "Unknown")


class TestSarFlatten(unittest.TestCase):
    def test_names(self):
        rec = {"timestamp": {"date": "2026-01-16", "time": "00:13:05", "utc": 1, "interval": 1},
               "cpu-load": [{"cpu": "all", "usr": 1.0}],
               "network": {"net-dev": [{"iface": "lo", "rxpck": 0.0}, {"iface": "eth0", "rxpck": 2.0}]},
               "power-management": {"cpu-frequency": [{"number": "all", "frequency": 0.0}]}}
        f = sar_table.flatten(rec)
        self.assertEqual(f["timestamp"], "2026-01-16 00:13:05")
        self.assertEqual(f["interval"], 1)
        self.assertEqual(f["cpu-load[0].usr"], 1.0)
        self.assertEqual(f["network.net-dev[1].rxpck"], 2.0)
        self.assertEqual(f["power-management.cpu-frequency[0].number"], "all")

    def test_schema_files(self):
        n = {}
        for c in ("arm", "mips", "mipsel", "x86"):
            with open(os.path.join(CONV, "schema", f"{c}_sar.json")) as fh:
                n[c] = len(json.load(fh)["columns"])
        self.assertEqual(n, {"arm": 463, "mips": 394, "mipsel": 394, "x86": 411})


if __name__ == "__main__":
    unittest.main()
