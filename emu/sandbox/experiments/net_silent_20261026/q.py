import sys, pandas as pd
J, DS = sys.argv[1:3]; hs = set(open(J+"/hashes.txt").read().split())
for t in ("strace", "pcap"):
    s = pd.read_parquet(f"{J}/{t}.parquet", columns=["Hash"]); s = s[s.Hash.isin(hs)]
    d = pd.read_parquet(f"{DS}/{t}.parquet", columns=["Hash"], filters=[("Hash","in",list(hs))])
    r = s.groupby("Hash").size() / d.groupby("Hash").size()
    print(t, "bằng (0.9-1.1):", ((r>.9)&(r<1.1)).sum(), " <0.5:", (r<.5).sum(), " >1.1:", (r>1.1).sum(), "/", len(r))
c = ["Hash","cpu-load[0].usr","cpu-load[0].sys","cpu-load[0].idle","queue.ldavg-1"]
s = pd.read_parquet(f"{J}/sar.parquet", columns=c); s = s[s.Hash.isin(hs)]
d = pd.read_parquet(f"{DS}/sar.parquet", columns=c, filters=[("Hash","in",list(hs))])
print("sandbox\n", s.groupby("Hash")[c[1:]].median().median().round(2).to_string())
print("dataset\n", d.groupby("Hash")[c[1:]].median().median().round(2).to_string())
