import sys, pandas as pd
J, DS = sys.argv[1:3]; hs = list(set(open(J+"/hashes.txt").read().split()))
d = pd.read_parquet(f"{DS}/pcap.parquet", filters=[("Hash","in",hs)])
s = pd.read_parquet(f"{J}/pcap.parquet"); s = s[s.Hash.isin(hs)]
print([c for c in d.columns][:45])
cols = [c for c in ["syn_flag_number","rst_flag_number","ack_flag_number","TCP","UDP","DNS","HTTP","HTTPS","Telnet","SSH","IRC","SMTP","ICMP","DHCP","ARP","Rate","Tot sum"] if c in d.columns]
print(pd.DataFrame({"dataset": d[cols].mean(), "sandbox": s[cols].mean()}).round(3).to_string())
