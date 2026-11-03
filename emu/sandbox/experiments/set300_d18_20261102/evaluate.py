"""Bộ 300 D18 (2/11), 1 thước / lần: báo động mã độc / lành tính, |Δlogit| mã độc theo chip, so cặp với đợt cũ cùng hash.
python -I -X utf8 evaluate.py <_out.parquet của e9_contrib.py, đã gộp nhóm cũ> <bundle_mirai.pkl> <nguồn,...>"""
import os
import pickle
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "..", ".."))
sys.path[:0] = [os.path.join(ROOT, "src"), os.path.join(ROOT, "src", "realtime")]

import duckdb  # noqa: E402

OUT, BUNDLE, MODS = sys.argv[1], sys.argv[2], sys.argv[3].split(",")
sys.stdout.reconfigure(newline="\n")
a = pickle.load(open(BUNDLE, "rb"))["alpha_by_tm"]["U"]["any"]
con = duckdb.connect()
con.sql(f"CREATE VIEW o AS SELECT * FROM read_parquet('{OUT}') WHERE task='mirai'")

print("### Báo động (luật any)\n\n| Nhóm | n | Báo động |\n|---|---|---|")
for g, n, k in con.sql(f"""SELECT "group", count(*), sum((mp <= {a})::int) FROM (SELECT "group", hash, min(pi) mp FROM o
        WHERE side='sb' AND "group" LIKE 's300%' GROUP BY ALL) GROUP BY 1 ORDER BY 1""").fetchall():
    print(f"| {g} | {n} | {k}/{n} |")

print("\n### |Δlogit| mã độc với dataset cùng hash (TB các tầm, TB hash)\n\n| Chip | n | " + " | ".join(MODS) + " |\n|---|---|" + "---|" * len(MODS))
for chip in ("arm", "mips", "mipsel", "x86"):
    vals = []
    for mod in MODS:
        r = con.sql(f"""WITH p AS (SELECT s.hash, avg(abs(s.logit - d.logit)) dl FROM o s JOIN o d ON d."group"='ds' AND
              d.side='ds' AND s.chip=d.chip AND s.hash=d.hash AND s.mod=d.mod AND s.h=d.h
              WHERE s."group"='s300_{chip}' AND s.mod='{mod}' GROUP BY 1) SELECT count(*), avg(dl) FROM p""").fetchone()
        vals.append(r)
    print(f"| {chip} | {max(v[0] for v in vals)} | " + " | ".join(f"{v[1]:.2f}" if v[1] is not None else "—" for v in vals) + " |")

PAIRS = [("arm", "d29_arm_malware_nb", "s300_arm"), ("mips", "d29_mips_malware_nb", "s300_mips"),
         ("mipsel", "d29_mipsel_malware_nb", "s300_mipsel"), ("x86", "d29_x86_malware_1vm", "s300_x86"),
         ("arm", "dns6_arm", "s300_arm"), ("mips", "dns6_mips", "s300_mips"), ("mipsel", "dns6_mipsel", "s300_mipsel"),
         ("x86", "ntpoff_x86", "s300_x86"), ("x86", "ntpoff_x86_r3", "s300_x86")]
print("\n### So cặp cùng hash: đợt cũ → 2/11 (giảm > 0 = 2/11 giống dataset hơn)\n\n| Chip | Cũ → 2/11 | Nguồn | n | Cũ | 2/11 | Giảm | CI95 |\n|---|---|---|---|---|---|---|---|")
for chip, b, n in PAIRS:
    for mod in MODS:
        r = con.sql(f"""WITH p AS (SELECT s."group" g, s.hash, avg(abs(s.logit - d.logit)) dl FROM o s JOIN o d
              ON d."group"='ds' AND d.side='ds' AND s.chip=d.chip AND s.hash=d.hash AND s.mod=d.mod AND s.h=d.h
              WHERE s.side='sb' AND s.chip='{chip}' AND s.mod='{mod}' AND s."group" IN ('{b}','{n}') GROUP BY 1, 2),
            w AS (SELECT hash, max(dl) FILTER (g='{b}') xb, max(dl) FILTER (g='{n}') xn FROM p GROUP BY hash HAVING count(*)=2)
            SELECT count(*), avg(xb), avg(xn), avg(xb-xn), stddev_samp(xb-xn) FROM w""").fetchone()
        k, mb, mn, m, sd = r
        if not k:
            continue
        se = (sd or 0) / k ** .5
        print(f"| {chip} | {b} → {n} | {mod} | {k} | {mb:.2f} | {mn:.2f} | {m:+.2f} | [{m-1.96*se:+.2f}, {m+1.96*se:+.2f}] |")

print("\n### Lành tính cùng 10 chương trình / chip: báo động đợt cũ → 2/11\n\n| Chip | Cũ → 2/11 | n | Cũ | 2/11 | mới báo / hết báo |\n|---|---|---|---|---|---|")
for chip, b in [("arm", "d29_arm_benign_nb"), ("mips", "d29_mips_benign_nb"), ("mipsel", "d29_mipsel_benign_nb"),
                ("x86", "d29_x86_benign_1vm"), ("arm", "dns6_arm_benign"), ("mips", "dns6_mips_benign"),
                ("mipsel", "dns6_mipsel_benign"), ("x86", "dns6_x86_benign"), ("x86", "ntpoff_x86_benign")]:
    n = f"s300_{chip}_benign"
    r = con.sql(f"""WITH s AS (SELECT "group" g, hash, min(pi) mp FROM o WHERE "group" IN ('{b}','{n}') GROUP BY ALL),
          w AS (SELECT hash, max(mp) FILTER (g='{b}') pb, max(mp) FILTER (g='{n}') pn FROM s GROUP BY hash HAVING count(*)=2)
          SELECT count(*), sum((pb<={a})::int), sum((pn<={a})::int), sum((pb>{a} AND pn<={a})::int),
                 sum((pb<={a} AND pn>{a})::int) FROM w""").fetchone()
    if r[0]:
        print(f"| {chip} | {b} → {n} | {r[0]} | {r[1]} | {r[2]} | {r[3]} / {r[4]} |")
