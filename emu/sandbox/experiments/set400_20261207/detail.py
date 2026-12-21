"""Bảng chi tiết bộ 400 (7/12; chép từ set300_d18_20261102/detail.py, đổi tiền tố nhóm) theo chip × thước × nguồn: bắt Mirai (chỉ họ Mirai), họ khác bị gọi Mirai, lành tính bị
báo nhầm, tầm báo động đầu tiên (trung vị), |Δlogit| mã độc với dataset cùng hash (TB, CI95).
python -I -X utf8 detail.py <groups> <e9_out.parquet> <nosar_out.parquet> > detail.md
  luật nguồn: π nhỏ nhất của nguồn đó qua các tầm <= α_<nguồn>; any: π nhỏ nhất mọi nguồn <= α_any (như alarm.py)."""
import os
import pickle
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "..", ".."))
sys.path[:0] = [os.path.join(ROOT, "src"), os.path.join(ROOT, "src", "realtime")]

import duckdb  # noqa: E402

sys.stdout.reconfigure(newline="\n")
GROUPS, E9_OUT, NOSAR_OUT = sys.argv[1:4]
M = os.path.join(ROOT, "outputs", "models")
RULERS = [("E9", E9_OUT, os.path.join(M, "stream", "bundle_mirai.pkl"), ["strace", "sar", "pcap"]),
          ("không sar", NOSAR_OUT, os.path.join(M, "shortcut", "bo100_nosar", "bundle_mirai.pkl"), ["strace", "pcap"])]
UNIT = {"strace": "syscall", "sar": "s", "pcap": "cửa sổ"}
CHIPS = ["arm", "mips", "mipsel", "x86"]
con = duckdb.connect()
con.sql(f"""CREATE TABLE fam AS SELECT DISTINCT split_part(replace(filename, '\\', '/'), '/', -2) chip, Hash hash, MalwareFamily fam
            FROM read_parquet('{GROUPS.replace(os.sep, "/")}/s400_*/*/strace.parquet', filename=true)""")


def ci(xs):
    r = con.sql(f"SELECT count(*), avg(x), stddev_samp(x) FROM (SELECT unnest({xs}) x)").fetchone()
    n, m, sd = r
    h = 1.96 * (sd or 0) / n ** .5 if n else 0
    return f"{m:.2f} [{m-h:.2f}; {m+h:.2f}]" if n else "—"


print("| Chip | Thước | Nguồn | Bắt Mirai | Họ khác gọi Mirai | Lành tính báo nhầm | Báo động đầu tiên, trung vị (Mirai) | \\|Δlogit\\| mã độc, TB [CI95] |")
print("|---|---|---|---|---|---|---|---|")
for chip in CHIPS:
    for name, out, bundle, mods in RULERS:
        al = pickle.load(open(bundle, "rb"))["alpha_by_tm"]["U"]
        con.sql(f"""CREATE OR REPLACE VIEW o AS SELECT * FROM read_parquet('{out}')
                    WHERE task='mirai' AND chip='{chip}'""".replace("\\", "/"))
        for mod in mods + ["any"]:
            a = al[mod]
            cond = "" if mod == "any" else f"AND mod='{mod}'"
            first = "" if mod == "any" else f", min(h) FILTER (pi <= {a}) fh"
            sel = lambda g: f"""SELECT o.hash, min(pi) mp {first} FROM o WHERE "group"='{g}' {cond} GROUP BY 1"""  # noqa: E731
            mal = con.sql(f"""SELECT f.fam = 'Mirai' mirai, count(*), sum((mp <= {a})::int) {', median(fh)' if first else ''}
                              FROM ({sel(f's400_{chip}')}) s JOIN fam f ON f.chip='{chip}' AND f.hash=s.hash GROUP BY 1""").fetchall()
            ben = con.sql(f"SELECT count(*), sum((mp <= {a})::int) FROM ({sel(f's400_{chip}_benign')})").fetchone()
            r = {m[0]: m for m in mal}
            mi, ot = r.get(True), r.get(False)
            fh = f"{mi[3]:g} {UNIT[mod]}" if first and mi and mi[3] is not None else "—"
            if mod == "any":
                dl = ""
            else:
                xs = [x[0] for x in con.sql(f"""SELECT avg(abs(s.logit - d.logit)) FROM o s JOIN o d ON d."group"='ds' AND
                      d.side='ds' AND s.hash=d.hash AND s.mod=d.mod AND s.h=d.h WHERE s."group"='s400_{chip}' AND s.mod='{mod}'
                      GROUP BY s.hash""").fetchall()]
                dl = ci(xs) + f" (n={len(xs)})"
            print(f"| {chip} | {name} | {mod} | {mi[2]}/{mi[1]} | {ot[2] if ot else 0}/{ot[1] if ot else 0} | "
                  f"{ben[1]}/{ben[0]} | {fh} | {dl} |")
