"""So 1 lượt chỉnh với mốc bằng thước đầu ra E9 (e9_contrib.py), dùng cho các lượt sau điều tra (dns_aaaa, quảng bá, ARM).
python -I -X utf8 round_compare.py <contrib.parquet> <chip>:<mốc>,<mới>[:benign] ... > <lượt>/compare.md
  mã độc: cùng hash ở mốc, mới và dataset; lành tính (:benign): cùng hash ở mốc và mới, so thêm Benign dataset (ds_benign).

- |Δlogit| = |logit sandbox − logit dataset| cùng hash, cùng (nguồn, tầm), TB theo (hash, tầm) (như shift_report.py).
- Cột đổi nhiều nhất: Σ|đóng góp sb − ds| theo cột gốc ở mốc và ở mới (mỗi nhóm chia số hash), xếp theo giảm / tăng.
- Lành tính: % gọi Mirai (mọi tầm / tầm cuối) và logit Mirai TB; ds_benign = 150 hash Benign train + val / chip.
"""
import re
import sys

import duckdb

sys.stdout.reconfigure(newline="\n")
C = sys.argv[1]
O = C.replace(".parquet", "_out.parquet")
con = duckdb.connect()
con.create_function("base", lambda f: re.sub(r"_(mean|std|max|min|sum|last|first|count|median)(_\d+)?$", "",
                                             re.sub(r"^(strace_sem_|sar_|pcap_)", "", f)), ["VARCHAR"], "VARCHAR")
con.sql(f"CREATE VIEW c AS SELECT * FROM read_parquet('{C}')")
con.sql(f"CREATE VIEW o AS SELECT * FROM read_parquet('{O}')")
TOP = 5
ARGS = [(a.split(":")[0], a.split(":")[1].split(","), a.endswith(":benign")) for a in sys.argv[2:]]


def common(chip, gs):
    lst = ",".join(f"'{g}'" for g in gs)
    return f"""(SELECT hash FROM o WHERE side='sb' AND chip='{chip}' AND "group" IN ({lst})
               GROUP BY hash HAVING count(DISTINCT "group")={len(gs)})"""


print("# So lượt với mốc (thước đầu ra E9, cùng hash)\n")
print("## Mã độc: |Δlogit| sandbox vs dataset\n")
print("`Mirai %` = mirai gọi Mirai trên hash dataset gọi Mirai (cùng tầm). Nhiễu chạy lại (A3): sar mirai 1,4–3,7,"
      " pcap 0,8–1,9, strace ≤ 0,2.\n")
print("| chip | nhóm | hash | strace mirai | sar mirai / malfam | pcap mirai / malfam | Mirai % strace / sar / pcap |")
print("|---|---|---|---|---|---|---|")
for chip, gs, ben in ARGS:
    if ben:
        continue
    lst = ",".join(f"'{g}'" for g in gs)
    df = con.sql(f"""WITH p AS (SELECT s."group" g, s.hash, s.task, s.mod, abs(s.logit - d.logit) dl,
                       (s.pred = 'Mirai')::INT ms, d.pred pd FROM o s JOIN o d ON d."group"='ds' AND d.side='ds'
                       AND s.chip=d.chip AND s.hash=d.hash AND s.task=d.task AND s.mod=d.mod AND s.h=d.h
                       WHERE s.side='sb' AND s.chip='{chip}' AND s."group" IN ({lst}) AND s.hash IN {common(chip, gs)})
        SELECT g, count(DISTINCT hash) n,
          avg(dl) FILTER (mod='strace' AND task='mirai') a0,
          avg(dl) FILTER (mod='sar' AND task='mirai') a, avg(dl) FILTER (mod='sar' AND task='malfam') b,
          avg(dl) FILTER (mod='pcap' AND task='mirai') c, avg(dl) FILTER (mod='pcap' AND task='malfam') d,
          avg(ms) FILTER (mod='strace' AND task='mirai' AND pd='Mirai') e0,
          avg(ms) FILTER (mod='sar' AND task='mirai' AND pd='Mirai') e, avg(ms) FILTER (mod='pcap' AND task='mirai' AND pd='Mirai') f
        FROM p GROUP BY g""").df().set_index("g").reindex(gs)
    for g, r in df.iterrows():
        print(f"| {chip} | {g} | {r.n:.0f} | {r.a0:.2f} | {r.a:.2f} / {r.b:.2f} | {r.c:.2f} / {r.d:.2f} |"
              f" {r.e0 * 100:.0f} / {r.e * 100:.0f} / {r.f * 100:.0f} % |")

print("\n## Mã độc: cột đổi nhiều nhất (mirai, sar + pcap)\n")
print("Σ|đóng góp sb − ds| / hash theo cột gốc; `giá trị` = trung vị mốc / mới / dataset. Âm = mới gần dataset hơn.\n")
for chip, gs, ben in ARGS:
    if ben:
        continue
    b, n = gs[0], gs[-1]
    print(f"**{chip}: {b} → {n}**\n\n| nguồn | cột | mốc | mới | đổi | giá trị mốc / mới / ds |\n|---|---|---|---|---|---|")
    con.sql(f"""CREATE OR REPLACE TABLE cp AS
      WITH s AS (SELECT * FROM c WHERE side='sb' AND chip='{chip}' AND task='mirai' AND mod IN ('sar','pcap')
                 AND "group" IN ('{b}','{n}') AND hash IN {common(chip, [b, n])}),
           d AS (SELECT * FROM c WHERE "group"='ds' AND chip='{chip}' AND task='mirai' AND mod IN ('sar','pcap')
                 AND hash IN {common(chip, [b, n])}),
           d2 AS (SELECT * FROM (VALUES ('{b}'), ('{n}')) t(g) CROSS JOIN d)
      SELECT coalesce(s."group", d2.g) g, coalesce(s.mod, d2.mod) mod, base(coalesce(s.feature, d2.feature)) f,
             coalesce(s.contrib, 0) - coalesce(d2.contrib, 0) dc, s.value vs, d2.value vd
      FROM d2 FULL JOIN s ON s."group"=d2.g AND s.hash=d2.hash AND s.mod=d2.mod AND s.h=d2.h AND s.feature=d2.feature""")
    nh = con.sql(f"SELECT count(*) FROM {common(chip, [b, n])}").fetchone()[0]
    df = con.sql(f"""WITH t AS (SELECT mod, f, sum(abs(dc)) FILTER (g='{b}') / {nh} x, sum(abs(dc)) FILTER (g='{n}') / {nh} y,
                       median(vs) FILTER (g='{b}') vb, median(vs) FILTER (g='{n}') vn, median(vd) vd
                       FROM cp WHERE g IS NOT NULL GROUP BY mod, f)
        SELECT *, coalesce(y, 0) - coalesce(x, 0) dd FROM t""").df()
    df["k"] = df.dd.abs()
    for _, r in df.sort_values("k", ascending=False).head(TOP * 2).iterrows():
        print(f"| {r['mod']} | {r.f} | {r.x:.2f} | {r.y:.2f} | {r.dd:+.2f} | {r.vb:.3g} / {r.vn:.3g} / {r.vd:.3g} |")
    print()

print("## Lành tính: % gọi Mirai (bundle mirai)\n")
print("Cùng hash ở mọi nhóm của dòng; ds_benign không cùng hash. `logit` = logit Mirai TB mọi tầm.\n")
print("| chip | nhóm | hash | Mirai % strace / sar / pcap | tầm cuối | logit strace / sar / pcap |\n|---|---|---|---|---|---|")
for chip, gs, ben in ARGS:
    if not ben:
        continue
    for g in gs + ["ds_benign"]:
        cond = f"hash IN {common(chip, gs)}" if g != "ds_benign" else "TRUE"
        r = con.sql(f"""WITH t AS (SELECT *, max(h) OVER (PARTITION BY hash, mod) hm FROM o
                          WHERE task='mirai' AND chip='{chip}' AND "group"='{g}' AND {cond})
            SELECT count(DISTINCT hash) n,
              avg((pred='Mirai')::INT) FILTER (mod='strace') s1, avg((pred='Mirai')::INT) FILTER (mod='sar') s2,
              avg((pred='Mirai')::INT) FILTER (mod='pcap') s3,
              avg((pred='Mirai')::INT) FILTER (mod='strace' AND h=hm) l1, avg((pred='Mirai')::INT) FILTER (mod='sar' AND h=hm) l2,
              avg((pred='Mirai')::INT) FILTER (mod='pcap' AND h=hm) l3,
              avg(logit) FILTER (mod='strace') g1, avg(logit) FILTER (mod='sar') g2, avg(logit) FILTER (mod='pcap') g3
            FROM t""").df().iloc[0]
        print(f"| {chip} | {g} | {r.n:.0f} | {r.s1 * 100:.0f} / {r.s2 * 100:.0f} / {r.s3 * 100:.0f} % |"
              f" {r.l1 * 100:.0f} / {r.l2 * 100:.0f} / {r.l3 * 100:.0f} % | {r.g1:+.2f} / {r.g2:+.2f} / {r.g3:+.2f} |")
