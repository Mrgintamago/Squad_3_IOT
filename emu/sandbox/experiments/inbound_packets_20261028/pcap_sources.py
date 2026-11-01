"""Chạy trên Ubuntu, chỉ đọc: tách gói trong network.pcap của 1 lượt theo nguồn (máy mình đi ra / về máy mình / hàng xóm
chép sang / khác) rồi đếm cờ TCP + TTL từng nhóm.   python3 -I pcap_sources.py <thư mục lượt> [...]"""
import collections
import json
import os
import sys

sys.path.insert(0, os.path.expanduser("~/Squad_3_IOC/emu/sandbox/cli"))
from pcapread import PcapStream  # noqa: E402


def packets(path):
    for *_, fr, lt in PcapStream(path).feed():
        if lt == 1:     # Ethernet
            yield fr


def ip4(b):
    return ".".join(map(str, b))


def main(run):
    slot = json.load(open(f"{run}/run.json", encoding="utf-8"))["slot"]
    c = collections.Counter()
    for fr in packets(f"{run}/network.pcap"):
        if len(fr) < 34 or fr[12:14] != b"\x08\x00":
            c["khác", "không IPv4"] += 1
            continue
        ip = fr[14:]
        src, dst, ttl, proto = ip4(ip[12:16]), ip4(ip[16:20]), ip[8], ip[9]
        if dst.startswith("192.168.") and dst.endswith(".3"):
            g = "về máy"
        elif src.startswith("192.168.") and src.endswith(".3"):
            g = "đi ra"     # máy mình hoặc hàng xóm, tách bên dưới theo IP hay gặp nhất
        else:
            g = "khác"
        ihl = (ip[0] & 15) * 4
        if proto == 6 and len(ip) >= ihl + 14:
            fl = ip[ihl + 13]
            k = "SYN" if fl & 0x3f == 0x02 else "RST" if fl & 0x04 else "ACK" if fl & 0x10 else f"tcp{fl:#x}"
        else:
            k = {1: "ICMP", 17: "UDP"}.get(proto, f"p{proto}")
        c[g, src if g == "đi ra" else "", k, ttl] += 1
    srcs = collections.Counter()
    for (g, s, *_), v in c.items():
        if g == "đi ra":
            srcs[s] += v
    return slot, srcs, c


if __name__ == "__main__":
    for run in sys.argv[1:]:
        slot, srcs, c = main(run)
        print(f"## {os.path.basename(run)[:12]} {slot}  nguồn đi ra: {dict(srcs)}")
        agg = collections.Counter()
        for (g, s, *rest), v in c.items():
            if g == "khác" and len(rest) == 0:
                agg[g, "không IPv4", ""] += v
                continue
            k, ttl = rest
            agg[g, s, k] += v
        for key, v in sorted(agg.items(), key=lambda x: -x[1])[:20]:
            print("  ", key, v)
