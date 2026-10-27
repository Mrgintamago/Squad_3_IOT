"""Tóm tắt kết quả REA (str.json / proc.json / meta.txt mỗi mẫu) thành bảng: chạy trên laptop sau khi kéo out/ về.
  python -I -X utf8 summarize.py <out> [pcap_ports.tsv] > ket_qua.md
Chuỗi bảng của Mirai / biến thể bị XOR 1 byte: thử mọi khoá, giữ khoá giải ra nhiều chuỗi dấu hiệu nhất."""
import ipaddress
import json
import os
import re
import sys

OUT = sys.argv[1]
SIGNS = ("/proc/", "busybox", "/bin/", "/dev/", "watchdog", "telnet", "admin", "root", "ogin", "assword", "shell",
         "enable", "system", "/tmp", ".")
FLAGS = {  # dấu hiệu hành vi → chuỗi (không phân biệt hoa thường), tìm trong chuỗi thường + chuỗi đã giải XOR
    "dò mật khẩu Telnet": ("xc3511", "vizxv", "admin", "ogin:", "assword:", "enable", "sh\x00", "telnet"),
    "HTTP flood": ("post /", "get /", "user-agent", "cdn-cgi", "http/1.1"),
    "UDP / TCP flood": ("udpflood", "tcpflood", "synflood", "ackflood", "std", "greip", "vse"),
    "C2 IRC": ("privmsg", "nick ", "join #", "pong"),
    "lệnh C2 kiểu Gafgyt": ("ping", "pong", "killattk", "lolnogtfo", "scanner on", "getlocalip"),
    "DNS / resolv": ("resolv.conf", "8.8.8.8", "8.8.4.4", "1.1.1.1", "nameserver"),
    "killer (/proc)": ("/proc/net/tcp", "/proc/self/exe", "/maps", "/exe"),
    "watchdog": ("watchdog",),
    "tải tiếp (wget / tftp)": ("wget", "tftp", "curl", "/bin/busybox"),
}
IP = re.compile(r"\b(?:\d{1,3}\.){3}\d{1,3}\b")
DOM = re.compile(r"\b[a-z0-9][a-z0-9-]{1,62}(?:\.[a-z0-9-]{1,62})*\.(?:com|net|org|ru|cn|xyz|top|info|biz|io|cc|tk|"
                 r"pw|su|online|site|club|me|us|de|nl|uk|in|br|ga|ml|cf|gq|lol|space|fun|icu|duckdns\.org|ddns\.net)\b", re.I)


def vals(path):
    try:
        return [x.get("value") or x.get("name") or "" for x in json.load(open(path, encoding="utf-8"))["normalized_result"]]
    except (OSError, ValueError, KeyError, TypeError):
        return None


def xor_table(ss):
    best = (0, 0, [])
    for k in range(1, 256):
        dec = ["".join(chr(ord(ch) ^ k) for ch in s) for s in ss]
        dec = [d.rstrip(chr(0)) for d in dec if d and all(32 <= ord(c) < 127 or c in "\r\n\t\0" for c in d)]
        score = sum(any(t in d.lower() for t in SIGNS) for d in dec)
        if score > best[0]:
            best = (score, k, dec)
    return best if best[0] >= 3 else (0, 0, [])


def ips(text):
    out = set()
    for m in IP.findall(text):
        try:
            a = ipaddress.ip_address(m)
        except ValueError:
            continue
        if not (a.is_unspecified or a.is_loopback or str(a).startswith("255.")):
            out.add(m)
    return out


ports = {}
if len(sys.argv) > 2 and os.path.isfile(sys.argv[2]):
    for line in open(sys.argv[2], encoding="utf-8"):
        h, p = line.rstrip("\n").split("\t", 1)
        ports[h] = p

rows = []
for d in sorted(os.listdir(OUT)):
    p = os.path.join(OUT, d)
    if not os.path.isfile(os.path.join(p, "meta.txt")):
        continue
    meta = dict(x.split("=", 1) for x in open(os.path.join(p, "meta.txt"), encoding="utf-8").readline().split())
    ss, pr = vals(os.path.join(p, "str.json")), vals(os.path.join(p, "proc.json"))
    if ss is None:
        rows.append((meta, None, None, None, None, None, None))
        continue
    sc, k, dec = xor_table(ss)
    allt = "\n".join(ss + dec).lower()
    fl = [n for n, ts in FLAGS.items() if sum(t in allt for t in ts) >= (2 if len(ts) > 2 else 1)]
    named = [x for x in (pr or []) if not re.match(r"^(FUN|thunk_FUN|LAB|entry|_?_?[a-z]*_?init|_start)", x)]
    net = sorted(ips("\n".join(ss + dec)))
    doms = sorted({m.group(0).lower() for m in DOM.finditer("\n".join(ss + dec))})
    rows.append((meta, len(ss), len(pr or []), (k, sc), fl, net + doms, named))

print("# Dịch ngược tĩnh bộ mẫu đại diện (REA 6.4.0 + Ghidra 12.1.4)\n")
print("| Chip | Họ | sha | Nén | Chuỗi / hàm | XOR khoá (số chuỗi dấu hiệu) | Dấu hiệu hành vi | IP / domain ghi cứng | Cổng thấy trong pcap (lượt đã chạy) |")
print("|---|---|---|---|---|---|---|---|---|")
for meta, ns, npr, xk, fl, net, named in rows:
    sha = meta["sha256"][:8]
    if ns is None:
        print(f"| {meta['chip']} | {meta['ho']} | {sha} | {meta['nen']} | REA lỗi | | | | {ports.get(meta['sha256'], '')} |")
        continue
    x = f"0x{xk[0]:02x} ({xk[1]})" if xk[0] else "–"
    print(f"| {meta['chip']} | {meta['ho']} | {sha} | {meta['nen']} | {ns} / {npr} | {x} | {', '.join(fl) or '–'} "
          f"| {', '.join(net[:6]) or '–'} | {ports.get(meta['sha256'], '–')} |")
print("\n## Tên hàm còn giữ (mẫu không strip)\n")
for meta, ns, npr, xk, fl, net, named in rows:
    if named and len(named) > 20:
        net_fn = [n for n in named if re.search(r"attack|scan|resolv|dns|table|killer|socket|connect|send|recv|cnc|irc|"
                                               r"flood|telnet|http|udp|tcp|syn|ack", n, re.I)]
        print(f"- {meta['chip']} {meta['ho']} {meta['sha256'][:8]}: {len(named)} tên; mạng: "
              + ", ".join(sorted(set(net_fn))[:40]))
