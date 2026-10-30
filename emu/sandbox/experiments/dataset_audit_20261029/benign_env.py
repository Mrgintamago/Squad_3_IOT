"""Benign vs mã độc NGAY TRONG dataset (train + val, bỏ test D16 và Unknown): các dấu môi trường lúc thu, theo chip.
Mỗi hash lấy phần mô hình nhìn (sar 120 s đầu, pcap 50 cửa sổ đầu), gộp theo hash rồi lấy trung vị / tỉ lệ theo nhãn.
python -I -X utf8 benign_env.py <dataset> <split_offline.json> <hash_list.csv> > benign_env.md
"""
import json
import sys

import duckdb
import pyarrow.parquet as pq

sys.stdout.reconfigure(newline="\n")
DS, SPLIT, HL = sys.argv[1:4]
con = duckdb.connect()
con.sql("CREATE TABLE t(h VARCHAR)")
con.executemany("INSERT INTO t VALUES (?)", [[h] for h in json.load(open(SPLIT, encoding="utf8"))["test"]])
con.sql(f"""CREATE VIEW lab AS SELECT Hash h, CASE WHEN MalwareFamily='Benign' THEN 'Benign' ELSE 'mã độc' END y
            FROM read_csv_auto('{HL}') WHERE MalwareFamily <> 'Unknown' AND Hash NOT IN (SELECT h FROM t)""")
NTP = {"x86": 240}   # kernel.file-nr > ngưỡng = ntpd hoạt động trong cửa sổ (x86: 224 im, 256 có NTP; kiểm pcap thô 30/10)
print("# Benign vs mã độc trong dataset: dấu môi trường lúc thu\n")
print("Train + val, bỏ hash test (D16) và Unknown. sar = 120 s đầu, pcap = 50 cửa sổ đầu; trung vị theo hash rồi trung vị"
      " theo nhãn (`có DNS` = tỉ lệ hash có cửa sổ DNS > 0).\n")
print("| chip | nhãn | hash | `file-nr` | có NTP (x86) | `disk await` ms | CPU MHz | `serial xmtin` /s | pcap `DNS` TB | có DNS |")
print("|---|---|---|---|---|---|---|---|---|---|")
for chip in ("arm", "mips", "mipsel", "x86"):
    thr = NTP.get(chip, 1e9)
    sx = '"serial[0].xmtin"' if 'serial[0].xmtin' in pq.read_schema(f"{DS}/{chip}/sar.parquet").names else 'NULL'   # ARM không có
    df = con.sql(f"""
      WITH s AS (SELECT Hash h, "kernel.file-nr" f, "disk[0].await" aw, "power-management.cpu-frequency[0].frequency" mhz,
                        {sx} sx, epoch(timestamp::TIMESTAMP) ts FROM '{DS}/{chip}/sar.parquet'),
           s2 AS (SELECT *, min(ts) OVER (PARTITION BY h) t0 FROM s),
           sh AS (SELECT h, max(f) mf, median(f) f, avg(aw) aw, median(mhz) mhz, avg(sx) sx FROM s2 WHERE ts - t0 <= 120 GROUP BY h),
           p AS (SELECT Hash h, DNS d, row_number() OVER (PARTITION BY Hash ORDER BY file_row_number) k
                 FROM read_parquet('{DS}/{chip}/pcap.parquet', file_row_number=true)),
           ph AS (SELECT h, avg(d) d, max(d) > 0 anyd FROM p WHERE k <= 50 GROUP BY h)
      SELECT y, count(*) n, median(f) f, round(100 * avg((mf > {thr})::INT), 1) ntp, median(aw) aw, median(mhz) mhz,
             median(sx) sx, avg(d) d, round(100 * avg(anyd::INT)) anyd
      FROM sh JOIN lab USING (h) LEFT JOIN ph USING (h) GROUP BY y ORDER BY y""").fetchall()
    for y, n, f, ntp, aw, mhz, sx, d, anyd in df:
        print(f"| {chip} | {y} | {n} | {f:.0f} | {f'{ntp:.1f} %' if chip in NTP else '—'} | {aw:.2f} | {mhz:.0f} |"
              f" {"—" if sx is None else f"{sx:.2f}"} | {d:.3f} | {anyd:.0f} % |")
