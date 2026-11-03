"""So cặp |Δlogit| bài mirai (sandbox vs cùng hash ở dataset, TB các tầm; cặp mốc / mới cùng hash) cho D18 / D20 và
nhiễu chạy lại x86: python -I -X utf8 paired.py <x_out.parquet của e9_contrib.py> [nguồn ...]"""
import sys

import duckdb

sys.stdout.reconfigure(newline="\n")

OUT = sys.argv[1]
MODS = sys.argv[2:] or ["strace", "pcap"]
con = duckdb.connect()
con.sql(f"""CREATE VIEW o0 AS SELECT * FROM read_parquet('{OUT}') WHERE task='mirai'""")
# nhóm ghép như ks_cmd.txt: x86_dns6_44 = dns6_x86 + more_dns6_x86, x86_base44 = x86_set160_1vm + more_base_x86
con.sql("""CREATE VIEW o AS SELECT * FROM o0 UNION ALL
  SELECT * REPLACE ('x86_dns6_44' AS "group") FROM o0 WHERE "group" IN ('dns6_x86','more_dns6_x86') UNION ALL
  SELECT * REPLACE ('x86_base44' AS "group") FROM o0 WHERE "group" IN ('x86_set160_1vm','more_base_x86')""")

PAIRS = [  # (quyết định, chip, mốc, mới)
    ("D18 DNS6", "arm", "nb2_arm", "dns6_arm"), ("D18 DNS6", "mips", "nb2_mips", "dns6_mips"),
    ("D18 DNS6", "mipsel", "nb2_mipsel", "dns6_mipsel"), ("D18 DNS6", "x86", "x86_base44", "x86_dns6_44"),
    ("D18 quảng bá", "mips", "dns6_mips", "bc_mips"), ("D18 quảng bá", "mipsel", "dns6_mipsel", "bc_mipsel"),
    ("D18 quảng bá", "arm", "dns6_arm", "bc_arm"), ("D18 quảng bá", "x86", "dns6_x86", "bc_x86"),
    ("D18 ARM hàng xóm", "arm", "nb2_arm", "arm_set160"),
    ("D18 x86 3 máy", "x86", "dns6_x86", "nbd_x86"),
    ("D20 NTP_OFF", "x86", "x86_dns6_44", "ntpoff_x86"), ("D20 NTP_OFF r2", "x86", "dns6_x86_r2", "ntpoff_x86_r2"),
    ("D20 NTP_OFF r3", "x86", "dns6_x86_r3", "ntpoff_x86_r3"), ("NTP_LATE", "x86", "x86_dns6_44", "ntplate_x86"),
    ("nhiễu DNS6 1→2", "x86", "x86_dns6_44", "dns6_x86_r2"), ("nhiễu DNS6 2→3", "x86", "dns6_x86_r2", "dns6_x86_r3"),
    ("nhiễu off 1→2", "x86", "ntpoff_x86", "ntpoff_x86_r2"), ("nhiễu off 2→3", "x86", "ntpoff_x86_r2", "ntpoff_x86_r3"),
]
print("| Quyết định | Chip | Mốc → mới | Nguồn | n | Mốc | Mới | Giảm | CI95 |")
print("|---|---|---|---|---|---|---|---|---|")
for dec, chip, b, n in PAIRS:
    for mod in MODS:
        r = con.sql(f"""WITH p AS (SELECT s."group" g, s.hash, avg(abs(s.logit - d.logit)) dl FROM o s JOIN o d
              ON d."group"='ds' AND d.side='ds' AND s.chip=d.chip AND s.hash=d.hash AND s.mod=d.mod AND s.h=d.h
              WHERE s.side='sb' AND s.chip='{chip}' AND s.mod='{mod}' AND s."group" IN ('{b}','{n}')
              GROUP BY 1, 2),
            w AS (SELECT hash, max(dl) FILTER (g='{b}') xb, max(dl) FILTER (g='{n}') xn FROM p GROUP BY hash HAVING count(*)=2)
            SELECT count(*), avg(xb), avg(xn), avg(xb-xn), stddev_samp(xb-xn) FROM w""").fetchone()
        k, mb, mn, m, sd = r
        if not k:
            print(f"| {dec} | {chip} | {b} → {n} | {mod} | 0 | | | | |")
            continue
        se = (sd or 0) / k ** .5
        print(f"| {dec} | {chip} | {b} → {n} | {mod} | {k} | {mb:.2f} | {mn:.2f} | {m:+.2f} | [{m-1.96*se:+.2f}, {m+1.96*se:+.2f}] |")
