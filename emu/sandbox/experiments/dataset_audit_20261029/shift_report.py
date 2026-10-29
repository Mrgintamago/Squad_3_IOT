"""B1 / B2 / A3 từ e9_contrib.py: E9 nhìn sandbox khác dataset ở đâu, tính bằng đơn vị đầu ra của mô hình.
python -I -X utf8 shift_report.py <contrib.parquet> > shift_report.md

- Thước đo nhóm: |Δlogit| = |logit sandbox − logit dataset| cùng hash, cùng (nguồn, tầm); mirai: logit Mirai,
  malfam: logit họ thật. Trung bình theo (hash, tầm) của từng nguồn. Nhiễu (A3): cùng thước giữa các lần chạy y nguyên.
- Cột gây lệch: Σ |Δđóng góp| theo cột gốc (bỏ tiền tố / hậu tố gộp), phần trăm của tổng; dấu = trung bình Δ (mirai:
  + là đẩy về Mirai).
- Lành tính: không có cặp → so trung bình đóng góp (và % gọi là Mirai) với Benign dataset cùng chip (ds_benign).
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
REPS = {"arm": ["arm_K3_final", "arm_K3_rep1", "arm_K3_rep2"], "mips": ["mips_K2_final", "mips_K2_rep1", "mips_K2_rep2"]}
TOP = 6


def table(sql, fmt):
    df = con.sql(sql).df()
    for _, r in df.iterrows():
        print(fmt(r))
    return df


# ---------------------------------------------------------------- B1 + A3: mã độc, cùng hash
print("# E9 nhìn sandbox khác dataset ở đâu (đơn vị đầu ra mô hình)\n")
print("## 1. Mã độc cùng hash: lệch đầu ra theo nhóm, nguồn (B1)\n")
print("|Δlogit| TB (hash × tầm). `Mirai sb / ds`: % lần chấm `mirai` gọi là Mirai (chỉ hash Mirai). `cùng họ`: % lần"
      " chấm `malfam` ra cùng họ ở 2 bên. Nhiễu (mục 2) là mức sàn: dưới đó không phân biệt được với chạy lại.\n")
con.sql("""CREATE TABLE pair AS SELECT s.group AS g, s.chip, s.hash, s.task, s.mod, s.h,
           abs(s.logit - d.logit) AS dl, s.pred AS ps, d.pred AS pd
           FROM o s JOIN o d ON d.group = 'ds' AND d.side = 'ds' AND s.chip = d.chip AND s.hash = d.hash
                                AND s.task = d.task AND s.mod = d.mod AND s.h = d.h
           WHERE s.side = 'sb'""")
print("| nhóm | chip | hash | strace mirai / malfam | sar mirai / malfam | pcap mirai / malfam | Mirai sb / ds (strace, sar, pcap) | cùng họ (strace, sar, pcap) |")
print("|---|---|---|---|---|---|---|---|")
table("""SELECT g, chip, count(DISTINCT hash) n,
  avg(dl) FILTER (mod='strace' AND task='mirai') a1, avg(dl) FILTER (mod='strace' AND task='malfam') a2,
  avg(dl) FILTER (mod='sar' AND task='mirai') b1, avg(dl) FILTER (mod='sar' AND task='malfam') b2,
  avg(dl) FILTER (mod='pcap' AND task='mirai') c1, avg(dl) FILTER (mod='pcap' AND task='malfam') c2,
  avg((ps='Mirai')::INT) FILTER (task='mirai' AND pd='Mirai' AND mod='strace') m1s,
  avg((ps='Mirai')::INT) FILTER (task='mirai' AND pd='Mirai' AND mod='sar') m2s,
  avg((ps='Mirai')::INT) FILTER (task='mirai' AND pd='Mirai' AND mod='pcap') m3s,
  avg((ps=pd)::INT) FILTER (task='malfam' AND mod='strace') f1, avg((ps=pd)::INT) FILTER (task='malfam' AND mod='sar') f2,
  avg((ps=pd)::INT) FILTER (task='malfam' AND mod='pcap') f3
  FROM pair GROUP BY g, chip ORDER BY chip, g""",
      lambda r: f"| {r.g} | {r.chip} | {r.n} | {r.a1:.2f} / {r.a2:.2f} | {r.b1:.2f} / {r.b2:.2f} | {r.c1:.2f} / {r.c2:.2f} |"
                f" {r.m1s * 100:.0f}, {r.m2s * 100:.0f}, {r.m3s * 100:.0f} % | {r.f1 * 100:.0f}, {r.f2 * 100:.0f}, {r.f3 * 100:.0f} % |")

print("\n## 2. Nhiễu chạy lại (A3): cùng thước giữa các lần chạy y nguyên\n")
print("| chip | cặp | hash | strace mirai / malfam | sar mirai / malfam | pcap mirai / malfam |\n|---|---|---|---|---|---|")
for chip, gs in REPS.items():
    for i in range(len(gs)):
        for j in range(i + 1, len(gs)):
            table(f"""SELECT count(DISTINCT a.hash) n,
              avg(abs(a.logit-b.logit)) FILTER (a.mod='strace' AND a.task='mirai') a1, avg(abs(a.logit-b.logit)) FILTER (a.mod='strace' AND a.task='malfam') a2,
              avg(abs(a.logit-b.logit)) FILTER (a.mod='sar' AND a.task='mirai') b1, avg(abs(a.logit-b.logit)) FILTER (a.mod='sar' AND a.task='malfam') b2,
              avg(abs(a.logit-b.logit)) FILTER (a.mod='pcap' AND a.task='mirai') c1, avg(abs(a.logit-b.logit)) FILTER (a.mod='pcap' AND a.task='malfam') c2
              FROM o a JOIN o b USING (chip, hash, task, mod, h) WHERE a.group='{gs[i]}' AND b.group='{gs[j]}'""",
                  lambda r: f"| {chip} | {gs[i]} – {gs[j]} | {r.n} | {r.a1:.2f} / {r.a2:.2f} | {r.b1:.2f} / {r.b2:.2f} | {r.c1:.2f} / {r.c2:.2f} |")

# ---------------------------------------------------------------- cột gây lệch (mã độc)
print("\n## 3. Cột gây lệch đầu ra (mã độc cùng hash, gộp mọi nhóm cấu hình chốt)\n")
print("Nhóm cấu hình chốt: bộ 160, hàng xóm lượt 2, đợt 29/10. Σ|Δđóng góp| theo cột gốc; `%` = phần của tổng nguồn;"
      " `Δ` = TB (sandbox − dataset), mirai: + là đẩy về Mirai; `giá trị sb / ds` = trung vị giá trị đặc trưng.\n")
FINAL = "('arm_set160','mips_set160','mipsel_set160','x86_set160_1vm','nb2_arm','nb2_mips','nb2_mipsel'," \
        "'d29_arm_malware_nb','d29_mips_malware_nb','d29_mipsel_malware_nb','d29_x86_malware_1vm')"
con.sql(f"""CREATE TABLE cp AS
  WITH s AS (SELECT * FROM c WHERE side='sb' AND "group" IN {FINAL}), d AS (SELECT * FROM c WHERE "group"='ds')
  SELECT coalesce(s.chip, d.chip) chip, coalesce(s.task, d.task) task, coalesce(s.mod, d.mod) mod,
         base(coalesce(s.feature, d.feature)) f, coalesce(s.contrib, 0) - coalesce(d.contrib, 0) dc, s.value vs, d.value vd
  FROM s FULL JOIN d ON s.chip=d.chip AND s.hash=d.hash AND s.task=d.task AND s.mod=d.mod AND s.h=d.h AND s.feature=d.feature
  WHERE coalesce(s.hash, d.hash) IN (SELECT DISTINCT hash FROM c WHERE side='sb' AND "group" IN {FINAL})""")
for task in ("mirai", "malfam"):
    for chip in ("arm", "mips", "mipsel", "x86"):
        print(f"**{task} · {chip}**\n\n| nguồn | cột | % | Δ | giá trị sb / ds |\n|---|---|---|---|---|")
        table(f"""WITH t AS (SELECT mod, f, sum(abs(dc)) a, avg(dc) m, median(vs) vs, median(vd) vd FROM cp
                  WHERE task='{task}' AND chip='{chip}' GROUP BY mod, f),
                  r AS (SELECT *, a / sum(a) OVER (PARTITION BY mod) p, row_number() OVER (PARTITION BY mod ORDER BY a DESC) k FROM t)
                  SELECT * FROM r WHERE k <= {TOP} ORDER BY mod, k""",
              lambda r: f"| {r['mod']} | {r.f} | {r.p * 100:.0f} | {r.m:+.3f} | {r.vs:.3g} / {r.vd:.3g} |")
        print()

# ---------------------------------------------------------------- B2: lành tính
print("## 4. Lành tính (B2): % gọi là Mirai và cột đẩy về Mirai, so Benign dataset\n")
print("`Mirai %` theo nguồn (strace, sar, pcap) trên mọi tầm; ds_benign = 150 hash Benign train + val / chip.\n")
print("| nhóm | chip | hash | Mirai % strace | sar | pcap | tầm cuối strace / sar / pcap |\n|---|---|---|---|---|---|---|")
table("""WITH t AS (SELECT *, max(h) OVER (PARTITION BY "group", chip, hash, mod) hm FROM o WHERE task='mirai'
                   AND ("group" LIKE 'b27_%' OR "group" LIKE 'd29_%benign%' OR "group" LIKE '%benign%' OR "group"='ds_benign'))
         SELECT "group" g, chip, count(DISTINCT hash) n,
           avg((pred='Mirai')::INT) FILTER (mod='strace') s1, avg((pred='Mirai')::INT) FILTER (mod='sar') s2,
           avg((pred='Mirai')::INT) FILTER (mod='pcap') s3,
           avg((pred='Mirai')::INT) FILTER (mod='strace' AND h=hm) l1, avg((pred='Mirai')::INT) FILTER (mod='sar' AND h=hm) l2,
           avg((pred='Mirai')::INT) FILTER (mod='pcap' AND h=hm) l3
         FROM t GROUP BY g, chip ORDER BY chip, g""",
      lambda r: f"| {r.g} | {r.chip} | {r.n} | {r.s1 * 100:.0f} | {r.s2 * 100:.0f} | {r.s3 * 100:.0f} |"
                f" {r.l1 * 100:.0f} / {r.l2 * 100:.0f} / {r.l3 * 100:.0f} |")
print("\n**Cột đẩy lành tính Phần I (đợt 29/10) về Mirai so với Benign dataset** — Δ = TB đóng góp (lành sb) − TB"
      " (Benign ds), theo cột gốc; mỗi (hash, tầm) 1 điểm, cột vắng = 0.\n")
con.sql("""CREATE TABLE bc AS SELECT chip, mod, base(feature) f, "group" g, sum(contrib) sc, median(value) mv
           FROM c WHERE task='mirai' AND ("group" LIKE 'd29_%benign%' OR "group"='ds_benign') GROUP BY ALL""")
con.sql("""CREATE TABLE bn AS SELECT "group" g, chip, mod, count(*) n FROM o WHERE task='mirai'
           AND ("group" LIKE 'd29_%benign%' OR "group"='ds_benign') GROUP BY ALL""")
for chip in ("arm", "mips", "mipsel", "x86"):
    print(f"**{chip}**\n\n| nguồn | cột | Δ đóng góp (→ Mirai +) | giá trị sb / ds |\n|---|---|---|---|")
    table(f"""WITH x AS (SELECT b.mod, b.f, sum(CASE WHEN b.g LIKE 'd29%' THEN b.sc / n.n END) s, sum(CASE WHEN b.g='ds_benign' THEN b.sc / n.n END) d,
                   max(CASE WHEN b.g LIKE 'd29%' THEN mv END) vs, max(CASE WHEN b.g='ds_benign' THEN mv END) vd
                  FROM bc b JOIN bn n ON n.g=b.g AND n.chip=b.chip AND n.mod=b.mod WHERE b.chip='{chip}' GROUP BY b.mod, b.f),
                 r AS (SELECT *, coalesce(s,0)-coalesce(d,0) dd, row_number() OVER (PARTITION BY mod ORDER BY coalesce(s,0)-coalesce(d,0) DESC) k FROM x)
              SELECT * FROM r WHERE k <= 5 ORDER BY mod, k""",
          lambda r: f"| {r['mod']} | {r.f} | {r.dd:+.3f} | {r.vs:.3g} / {r.vd:.3g} |")
    print()
