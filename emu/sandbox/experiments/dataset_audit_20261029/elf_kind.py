"""C1: kiểu build của mẫu (chạy trên Ubuntu, CHỈ ĐỌC header / byte, không chạy mẫu):
tĩnh / động (PT_INTERP), trình nạp, thư viện cần (DT_NEEDED), dấu UPX, gợi ý thư viện C theo chuỗi.
ssh <ubuntu> 'python3 - ~/sandbox_var/samples ~/sandbox_var/benign/build' < elf_kind.py > elf_kind.tsv
"""
import os
import re
import subprocess
import sys

HEX = re.compile(r"^[0-9a-f]{64}$")
HINTS = [("uclibc", b"uClibc"), ("musl", b"musl"), ("glibc", b"GLIBC_"), ("go", b"Go build ID"),
         ("dietlibc", b"diet libc")]
print("name\tsrc\tmachine\ttype\tlink\tinterp\tneeded\tupx\tlibc\tsize")
seen = set()
for root in sys.argv[1:]:
    for d, _, fs in os.walk(root):
        for f in sorted(fs):
            p = os.path.join(d, f)
            benign = "benign" in root
            if (not benign and not HEX.match(f)) or (benign and not f.startswith(("claude", "gpt", "llm"))):
                continue
            key = f if not benign else os.path.relpath(p, root)
            if key in seen:
                continue
            seen.add(key)
            try:
                head = open(p, "rb").read()
            except OSError:
                continue
            if head[:4] != b"\x7fELF":
                continue
            r = subprocess.run(["readelf", "-h", "-l", "-d", "-W", p], capture_output=True, text=True, timeout=20).stdout
            mach = (re.search(r"Machine:\s+(.+)", r) or [None, "?"])[1].strip()
            typ = (re.search(r"Type:\s+(\S+)", r) or [None, "?"])[1]
            interp = (re.search(r"Requesting program interpreter: ([^\]]+)", r) or [None, ""])[1]
            needed = ",".join(re.findall(r"\(NEEDED\)\s+Shared library: \[([^\]]+)\]", r))
            link = "dynamic" if interp or needed else "static"
            upx = int(b"UPX!" in head)
            libc = ",".join(n for n, s in HINTS if s in head) or "-"
            src = "benign" if benign else os.path.relpath(d, root).split(os.sep)[0]
            print(f"{key}\t{src}\t{mach}\t{typ}\t{link}\t{interp}\t{needed}\t{upx}\t{libc}\t{len(head)}")
