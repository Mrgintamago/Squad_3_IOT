"""network.pcap → cửa sổ 10 gói, giống dataset/<chip>/pcap.parquet (39 đặc trưng + Hash, MalwareFamily, Arch).

Bài báo CIC (tr. 9) dùng `pcap2csv` của CICIoT2023 (Neto và cộng sự, Sensors 23(13):5941, 2023). Danh sách 39 cột của
dataset trùng đúng thứ tự cột trong `Feature_extraction.py` bản "ts + 39 đặc trưng" của CICIoT2023 (có IGMP,
Time_To_Live). Bản đối chiếu: repo yejinhan11/edge_ai_iot_ids_optimization commit 4162854,
data/legacy/pcap2csv_metadata_v1/ (README ở đó ghi Feature_extraction.py giữ nguyên bản chính thức). Không chép code
(không rõ giấy phép): viết lại đúng logic, kiểm bằng convert/tests (chạy bản gốc trên cùng pcap rồi so từng ô).

Logic của bản gốc (đã kiểm với dataset: Rate=inf và Std/Variance=NaN ở cửa sổ 1 gói, LLC luôn = IPv, ARP+IPv=1):
  - Pipeline: `tcpdump -r X -w split -C 10` (cắt file 10.000.000 byte, pcap micro giây), mỗi file con tính riêng
    (IAT, cửa sổ làm lại từ đầu), rồi nối CSV. Ở đây mô phỏng đúng chỗ cắt (đếm byte như tcpdump ghi), giữ thứ tự thời
    gian (bản gốc nối theo os.listdir, thứ tự không cố định).
  - Chỉ lấy gói Ethernet IPv4 hoặc ARP. Mỗi gói 1 dòng; cứ 10 dòng liền nhau (không chồng) thành 1 cửa sổ, cửa sổ cuối
    thiếu vẫn giữ.
  - Cửa sổ: trung bình mọi cột của các gói, trừ: Protocol Type = mode (nhỏ nhất nếu hoà); ack/syn/fin/rst_count = tổng;
    Tot sum/Min/Max/AVG/Std/Variance của độ dài khung (Std, Variance ddof=1); Number = số gói;
    Rate = số gói / (ts lớn nhất − ts nhỏ nhất).
  - Từng gói: Header_Length = 8 (UDP) / 20 + độ dài option (TCP) / 0; Time_To_Live = ip.ttl; cờ TCP; cổng → HTTP 80,
    HTTPS 443, DNS 53, Telnet 23, SMTP 25 (chỉ TCP), SSH 22, IRC 21, DHCP 67↔68 (UDP); ICMP proto 1, IGMP proto 2;
    IPv = 1 với IPv4; LLC = 1 với mọi gói IPv4 (lỗi của bản gốc: `type(x == dpkt.llc)` luôn đúng);
    IAT = ts − ts của gói IPv4/ARP trước đó (gói đầu: 0); Tot size = len(khung).
"""
import math
import os
import socket
import sys

import dpkt

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "cli"))
import pcapread  # noqa: E402  (đọc pcap/pcapng, giờ quy về micro giây như tcpdump)

FEATURES = ["Header_Length", "Protocol Type", "Time_To_Live", "Rate", "fin_flag_number", "syn_flag_number",
            "rst_flag_number", "psh_flag_number", "ack_flag_number", "ece_flag_number", "cwr_flag_number",
            "ack_count", "syn_count", "fin_count", "rst_count", "HTTP", "HTTPS", "DNS", "Telnet", "SMTP", "SSH", "IRC",
            "TCP", "UDP", "DHCP", "ARP", "ICMP", "IGMP", "IPv", "LLC", "Tot sum", "Min", "Max", "AVG", "Std",
            "Tot size", "IAT", "Number", "Variance"]
WINDOW = 10
SPLIT_BYTES = 10 * 1000 * 1000      # tcpdump -C 10
PCAP_HDR, REC_HDR = 24, 16


def packet_row(ts, buf):
    """Dòng 1 gói (dict theo FEATURES, kèm 'ts'), hoặc None nếu gói không phải IPv4/ARP (bản gốc bỏ qua)."""
    try:
        eth = dpkt.ethernet.Ethernet(buf)
    except Exception:  # noqa: BLE001  (bản gốc: dpkt không đọc được thì bỏ gói)
        return None
    if eth.type not in (dpkt.ethernet.ETH_TYPE_IP, dpkt.ethernet.ETH_TYPE_ARP):
        return None
    r = dict.fromkeys(FEATURES, 0)
    r["ts"] = ts
    flags = [0] * 8
    if eth.type == dpkt.ethernet.ETH_TYPE_IP:
        ip = eth.data
        r["IPv"] = 1
        r["LLC"] = 1
        r["Protocol Type"] = ip.p
        r["Time_To_Live"] = ip.ttl
        pp = ip.data
        r["UDP"] = 1 if type(pp) is dpkt.udp.UDP else 0
        r["TCP"] = 1 if type(pp) is dpkt.tcp.TCP else 0
        if ip.p == 1:
            r["ICMP"] = 1
        elif ip.p == 2:
            r["IGMP"] = 1
        if type(pp) is dpkt.udp.UDP:
            sp, dp = pp.sport, pp.dport
            r["Header_Length"] = 8
            r["DHCP"] = 1 if (sp, dp) in ((67, 68), (68, 67)) else 0
            r["DNS"] = 1 if 53 in (sp, dp) else 0
        elif type(pp) is dpkt.tcp.TCP:
            sp, dp = pp.sport, pp.dport
            r["Header_Length"] = pp.__hdr_len__ + len(pp.opts)
            flags = [1 if pp.flags & b else 0 for b in (0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80)]
            ports = (sp, dp)
            r["HTTP"] = 1 if 80 in ports else 0
            r["HTTPS"] = 1 if 443 in ports else 0
            r["SSH"] = 1 if 22 in ports else 0
            r["IRC"] = 1 if 21 in ports else 0
            r["SMTP"] = 1 if 25 in ports else 0
            r["Telnet"] = 1 if 23 in ports else 0
            r["ack_count"], r["syn_count"], r["fin_count"], r["rst_count"] = flags[4], flags[1], flags[0], flags[2]
    else:
        r["ARP"] = 1
    (r["fin_flag_number"], r["syn_flag_number"], r["rst_flag_number"], r["psh_flag_number"], r["ack_flag_number"],
     _urg, r["ece_flag_number"], r["cwr_flag_number"]) = flags
    r["Tot size"] = len(buf)
    r["Number"] = 1
    return r


def summarize(rows):
    """1 cửa sổ (≤ 10 dòng gói) → dict 39 đặc trưng, theo đúng cách bản gốc thay cột sau khi lấy trung bình."""
    n = len(rows)
    out = {c: sum(r[c] for r in rows) / n for c in FEATURES}
    counts = {}
    for r in rows:
        counts[r["Protocol Type"]] = counts.get(r["Protocol Type"], 0) + 1
    top = max(counts.values())
    out["Protocol Type"] = min(k for k, v in counts.items() if v == top)
    for c in ("ack_count", "syn_count", "fin_count", "rst_count"):
        out[c] = sum(r[c] for r in rows)
    sizes = [r["Tot size"] for r in rows]
    mean = sum(sizes) / n
    var = sum((x - mean) ** 2 for x in sizes) / (n - 1) if n > 1 else float("nan")
    out.update({"Tot sum": sum(sizes), "Min": min(sizes), "Max": max(sizes), "AVG": mean,
                "Std": math.sqrt(var) if n > 1 else float("nan"), "Variance": var, "Number": n})
    dur = max(r["ts"] for r in rows) - min(r["ts"] for r in rows)
    out["Rate"] = n / dur if dur else float("inf")
    return out


class Windower:
    """Nạp dần từng gói (thứ tự trong pcap), ra từng cửa sổ ngay khi đủ 10 gói IPv4/ARP: dùng được cả cho
    `sandbox convert` lẫn đọc realtime. Mô phỏng cả chỗ cắt file 10 MB của `tcpdump -C 10` (mỗi file con làm lại từ đầu).
    skip(pkt) -> True: bỏ gói trước mọi bước (vd gói của forwarder trong máy), như thể không có trong pcap."""

    def __init__(self, skip=None):
        self.skip = skip
        self.rows, self.last_ts, self.size = [], 0.0, PCAP_HDR
        self.ends = []                              # giờ gói cuối (epoch, đồng hồ pcap) của từng cửa sổ đã ra, cùng thứ tự

    def _flush(self):
        out = [summarize(self.rows)] if self.rows else []
        if self.rows:
            self.ends.append(max(r["ts"] for r in self.rows))
        self.rows = []
        return out

    def feed(self, sec, usec, buf):
        if self.skip and self.skip(buf):
            return []
        out = []
        if self.size > SPLIT_BYTES:                 # tcpdump mở file con mới trước khi ghi gói này
            out += self._flush()
            self.last_ts, self.size = 0.0, PCAP_HDR
        self.size += REC_HDR + len(buf)
        ts = sec + usec / 1e6                       # như dpkt.pcap.Reader trên pcap micro giây
        r = packet_row(ts, buf)
        if r is None:
            return out
        if self.last_ts == 0:
            self.last_ts = ts
        r["IAT"] = ts - self.last_ts
        self.last_ts = ts
        self.rows.append(r)
        if len(self.rows) == WINDOW:
            out += self._flush()
        return out

    def finish(self):
        """Cửa sổ cuối thiếu gói (bản gốc vẫn giữ)."""
        return self._flush()


def agent_skip(ports, ips):
    """Bộ lọc gói của forwarder trong máy: TCP giữa đúng 2 IP (máy IoT, worker) có cổng nằm trong ports."""
    ipb = {socket.inet_aton(x) for x in ips}

    def skip(buf):
        try:
            eth = dpkt.ethernet.Ethernet(buf)
        except Exception:  # noqa: BLE001
            return False
        ip = eth.data
        if eth.type != dpkt.ethernet.ETH_TYPE_IP or type(ip.data) is not dpkt.tcp.TCP:
            return False
        if {ip.src, ip.dst} != ipb:
            return False
        return ip.data.sport in ports or ip.data.dport in ports
    return skip


def windows_of(path, skip=None, ends=None):
    """Mọi cửa sổ của 1 file pcap/pcapng (list dict). Trả thêm số gói bị bỏ do skip. ends: list cho trước thì thêm giờ
    gói cuối (epoch) của từng cửa sổ, cùng thứ tự."""
    w = Windower()
    if ends is not None:
        w.ends = ends
    st = pcapread.PcapStream(path)
    out, skipped = [], 0
    for sec, usec, buf, lt in st.feed():
        if lt != 1:                                 # chỉ Ethernet (tap0); dpkt.ethernet của bản gốc cũng vậy
            continue
        if skip and skip(buf):
            skipped += 1
            continue
        out += w.feed(sec, usec, buf)
    return out + w.finish(), skipped
