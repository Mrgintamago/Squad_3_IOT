"""Đánh giá lại cấu hình (D17) bằng thước đầu ra mô hình, CÙNG hash giữa các nhóm.
python -I -X utf8 same_hash.py <contrib.parquet> [<chip>:<nhóm>,<nhóm> ...] > same_hash.md"""
import sys
import duckdb
sys.stdout.reconfigure(newline="\n")
O = sys.argv[1].replace(".parquet", "_out.parquet")
con = duckdb.connect()
con.sql(f"""CREATE TABLE p AS SELECT s."group" g, s.chip, s.hash, s.task, s.mod, s.h, abs(s.logit-d.logit) dl,
            (s.pred='Mirai')::INT ms, s.pred=d.pred same, d.pred pd
            FROM read_parquet('{O}') s JOIN read_parquet('{O}') d ON d.side='ds' AND d."group"='ds'
            AND s.chip=d.chip AND s.hash=d.hash AND s.task=d.task AND s.mod=d.mod AND s.h=d.h WHERE s.side='sb'""")
SETS = [("arm", ["arm_set160", "nb1_arm", "nb2_arm"]), ("mips", ["mips_set160", "nb1_mips", "nb2_mips"]),
        ("mipsel", ["mipsel_set160", "nb1_mipsel", "nb2_mipsel"]),
        ("x86", ["x86_set160_1vm", "d29_x86_malware_1vm", "x86_3vm_day", "x86_3vm_nb_day"])]
if sys.argv[2:]:                                  # <chip>:<nhóm>,<nhóm>,... thay bộ mặc định
    SETS = [(a.split(":")[0], a.split(":")[1].split(",")) for a in sys.argv[2:]]
print("# Cấu hình so cùng hash (thước đầu ra E9)\n")
print("|Δlogit| TB sandbox vs dataset (mirai / malfam); `Mirai %` = mirai gọi Mirai (hash Mirai, dataset gọi Mirai);"
      " `cùng họ` = malfam cùng kết luận. Chỉ các hash có ở MỌI nhóm của dòng chip.\n")
print("| chip | nhóm | hash | sar mirai / malfam | pcap mirai / malfam | Mirai % sar / pcap | cùng họ sar / pcap |\n|---|---|---|---|---|---|---|")
for chip, gs in SETS:
    lst = ",".join(f"'{g}'" for g in gs)
    common = f"(SELECT hash FROM p WHERE chip='{chip}' AND g IN ({lst}) GROUP BY hash HAVING count(DISTINCT g)={len(gs)})"
    df = con.sql(f"""SELECT g, count(DISTINCT hash) n,
        avg(dl) FILTER (mod='sar' AND task='mirai') a, avg(dl) FILTER (mod='sar' AND task='malfam') b,
        avg(dl) FILTER (mod='pcap' AND task='mirai') c, avg(dl) FILTER (mod='pcap' AND task='malfam') d,
        avg(ms) FILTER (mod='sar' AND task='mirai' AND pd='Mirai') e, avg(ms) FILTER (mod='pcap' AND task='mirai' AND pd='Mirai') f,
        avg(same::INT) FILTER (mod='sar' AND task='malfam') x, avg(same::INT) FILTER (mod='pcap' AND task='malfam') y
        FROM p WHERE chip='{chip}' AND g IN ({lst}) AND hash IN {common} GROUP BY g""").df().set_index("g").loc[gs]
    for g, r in df.iterrows():
        print(f"| {chip} | {g} | {r.n} | {r.a:.2f} / {r.b:.2f} | {r.c:.2f} / {r.d:.2f} | {r.e*100:.0f} / {r.f*100:.0f} % | {r.x*100:.0f} / {r.y*100:.0f} % |")
