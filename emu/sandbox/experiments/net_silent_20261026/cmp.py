import sys, numpy as np, pandas as pd
J = sys.argv[1]; DS = sys.argv[2]
hs = set(open(J + "/hashes.txt").read().split())
out = {}
for t in ("strace", "sar", "pcap"):
    s = pd.read_parquet(f"{J}/{t}.parquet"); s = s[s.Hash.isin(hs)]
    d = pd.read_parquet(f"{DS}/{t}.parquet", filters=[("Hash", "in", list(hs))])
    out[t] = (s, d)
    cs, cd = s.groupby("Hash").size(), d.groupby("Hash").size()
    both = cs.index.intersection(cd.index)
    r = (cs[both] / cd[both])
    print(f"\n== {t}: sandbox {s.Hash.nunique()} hash, dataset {d.Hash.nunique()} hash, chung {len(both)}")
    print(f"  dòng/hash sandbox trung vị {cs[both].median():.0f}, dataset {cd[both].median():.0f}; tỉ lệ sb/ds trung vị {r.median():.2f}, p10 {r.quantile(.1):.2f}, p90 {r.quantile(.9):.2f}")
    print(f"  cột: sandbox {s.shape[1]}, dataset {d.shape[1]}, khác: thiếu {sorted(set(d.columns)-set(s.columns))[:5]} thừa {sorted(set(s.columns)-set(d.columns))[:5]}")
    print(f"  thứ tự cột trùng: {list(s.columns)==list(d.columns)}")

# strace: vector tần suất syscall theo hash, cosine
s, d = out["strace"]
calls = [c for c in d.columns if c.startswith("Call_") and c in s.columns]
fs = s.groupby("Hash")[calls].sum(); fd = d.groupby("Hash")[calls].sum()
both = fs.index.intersection(fd.index)
a = fs.loc[both].values.astype(float); b = fd.loc[both].values.astype(float)
a /= a.sum(1, keepdims=True); b /= b.sum(1, keepdims=True)
cos = (a*b).sum(1) / np.linalg.norm(a, axis=1) / np.linalg.norm(b, axis=1)
print(f"\n== strace phân bố syscall/hash: cosine trung vị {np.median(cos):.3f}, p10 {np.quantile(cos,.1):.3f}, min {cos.min():.3f}")
top = pd.Series(b.mean(0) - a.mean(0), index=calls).sort_values()
print("  dataset nhiều hơn:", ", ".join(f"{k[5:]} {v*100:+.1f}%" for k, v in top[::-1][:6].items()))
print("  sandbox nhiều hơn:", ", ".join(f"{k[5:]} {-v*100:+.1f}%" for k, v in top[:6].items()))
fam = s.groupby("Hash").MalwareFamily.first()
low = pd.Series(cos, index=both).sort_values()[:5]
print("  hash lệch nhất:", ", ".join(f"{h[:10]}({fam.get(h)}) {v:.2f}" for h, v in low.items()))

# sar: trung vị theo hash rồi so
s, d = out["sar"]
num = [c for c in d.columns if c in s.columns and pd.api.types.is_numeric_dtype(d[c])]
ms = s.groupby("Hash")[num].median(); md = d.groupby("Hash")[num].median()
both = ms.index.intersection(md.index)
keys = [c for c in num if any(k in c for k in ("%user", "%system", "%idle", "kbmemused", "%memused", "runq-sz", "ldavg-1", "cswch", "proc/s", "rxpck", "txpck", "intr"))]
print(f"\n== sar trung vị theo hash (chung {len(both)}):")
for c in keys[:25]:
    x, y = ms.loc[both, c].median(), md.loc[both, c].median()
    print(f"  {c[:60]:60s} sandbox {x:12.2f}  dataset {y:12.2f}")
# cột lệch nhiều nhất (theo |log tỉ lệ|)
rat = {}
for c in num:
    x, y = ms.loc[both, c].median(), md.loc[both, c].median()
    if y and x and abs(y) > 1e-6: rat[c] = np.log10(abs(x) / abs(y))
rs = pd.Series(rat).sort_values()
print("  lệch nhất (log10 sb/ds):", ", ".join(f"{k[:40]} {v:+.2f}" for k, v in pd.concat([rs[:5], rs[-5:]]).items()))
print(f"  cột |log10|>0.3 (lệch >2x): {(rs.abs()>0.3).sum()}/{len(rs)}")

# pcap
s, d = out["pcap"]
num = [c for c in d.columns if c in s.columns and pd.api.types.is_numeric_dtype(d[c])]
both = set(s.Hash) & set(d.Hash)
print(f"\n== pcap ({len(both)} hash chung):")
for c in num[:42]:
    x, y = s[s.Hash.isin(both)][c].mean(), d[d.Hash.isin(both)][c].mean()
    if abs(y) > 1e-9 and abs(np.log10(max(abs(x),1e-9)/abs(y))) > 0.3:
        print(f"  {c:30s} sandbox {x:12.3f} dataset {y:12.3f}")
cs, cd = s.groupby("Hash").size(), d.groupby("Hash").size()
print(f"  hash có pcap: sandbox {len(cs)}, dataset {len(cd)}; hash dataset có mà sandbox 0: {len(set(cd.index)-set(cs.index))}")
