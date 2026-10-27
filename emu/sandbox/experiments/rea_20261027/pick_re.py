"""Chọn mẫu đại diện để dịch ngược tĩnh (chạy trong Ubuntu, chỉ đọc kho mẫu):
  python3 pick_re.py <hash_list.csv> > re_set.txt     (dòng: <chip> <họ> <done|queue> <sha256>)
Mỗi chip × họ của dataset (bỏ Unknown, Benign) lấy tối đa N mẫu có sẵn, ưu tiên mẫu đã chạy (samples/done: có
strace / pcap để đối chiếu), rồi hash dataset đủ 3 nguồn; trong nhóm chọn ổn định theo sha256."""
import csv, os, sys

V = os.path.expanduser("~/sandbox_var/samples")
CHIPS = {"arm": "ARM", "mips": "MIPS", "mipsel": "MIPSEL", "x86": "x86"}
N = 2
info = {r["Hash"].lower(): r for r in csv.DictReader(open(sys.argv[1]))}
for chip, arch in CHIPS.items():
    fam = {}
    for d in ("done", "queue"):
        p = os.path.join(V, d, chip)
        for h in sorted(os.listdir(p)) if os.path.isdir(p) else []:
            r = info.get(h.lower())
            if not r or r["Arch"] != arch or r["MalwareFamily"] in ("Unknown", "Benign"):
                continue
            full = all(r[k] == "1" for k in ("in_sar", "in_pcap", "in_strace"))
            fam.setdefault(r["MalwareFamily"], []).append((d != "done", not full, h, d))
    for f in sorted(fam):
        for _, _, h, d in sorted(fam[f])[:N]:
            print(chip, f, d, h)
