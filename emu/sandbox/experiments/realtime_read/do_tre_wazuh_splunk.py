#!/usr/bin/env python3
"""Thí nghiệm: độ trễ từ lúc forwarder (cli/realtime.py) gửi tới lúc Wazuh / Splunk "thấy" sự kiện.

  python3 do_tre_wazuh_splunk.py --alerts /var/ossec/logs/alerts/alerts.json --syslog 127.0.0.1:514/tcp \\
      --hec-url http://127.0.0.1:8088/services/collector/event --hec-token-file TOKEN_FILE \\
      --splunk-mgmt 127.0.0.1 --splunk-pw-file PW_FILE --splunk-ca /opt/splunk/etc/auth/cacert.pem

Chạy trên chính máy Wazuh manager (đọc alerts.json) và tới được Splunk. Wazuh: lúc dòng cảnh báo có trong alerts.json
(chưa tính Filebeat → indexer → dashboard). Splunk: lúc search (REST oneshot, cổng 8089) tìm ra. Gửi bằng chính
SyslogSink / HecSink. Đo: 30 sự kiện lẻ (1/giây) và 1 đợt dồn 2000 sự kiện. Kết quả: ket_qua_wazuh_splunk_2026-10-21.md.
Cần luật realtime/wazuh_local_rules.xml trên Wazuh (sự kiện có sandbox.sha256 mới thành cảnh báo).
"""
import argparse
import base64
import json
import os
import ssl
import statistics
import sys
import threading
import time
import urllib.parse
import urllib.request
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "cli"))
import realtime as rt  # noqa: E402

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("--alerts", default="/var/ossec/logs/alerts/alerts.json")
ap.add_argument("--syslog", required=True)
ap.add_argument("--hec-url", required=True)
ap.add_argument("--hec-token-file", required=True)
ap.add_argument("--splunk-mgmt", required=True, help="IP Splunk (cổng 8089)")
ap.add_argument("--splunk-user", default="admin")
ap.add_argument("--splunk-pw-file", required=True)
ap.add_argument("--splunk-ca", required=True, help="CA của Splunk (mặc định /opt/splunk/etc/auth/cacert.pem)")
A = ap.parse_args()
PW = open(A.splunk_pw_file).read().strip()
TOK = open(A.hec_token_file).read().strip()
ALERTS = A.alerts
ctx = ssl.create_default_context(cafile=A.splunk_ca)
ctx.check_hostname = False          # chứng chỉ mặc định của Splunk (CN=SplunkServerDefaultCert), vẫn kiểm chuỗi CA
ctx.verify_flags &= ~ssl.VERIFY_X509_STRICT   # CA mặc định của Splunk thiếu phần mở rộng mà Python 3.13 đòi
auth = "Basic " + base64.b64encode(f"{A.splunk_user}:{PW}".encode()).decode()


def splunk_count(q):
    data = urllib.parse.urlencode({"search": q, "output_mode": "json", "exec_mode": "oneshot", "count": 0}).encode()
    req = urllib.request.Request(f"https://{A.splunk_mgmt}:8089/services/search/jobs", data=data, headers={"Authorization": auth})
    with urllib.request.urlopen(req, context=ctx, timeout=30) as r:
        res = json.loads(r.read()).get("results", [])
    return int(res[0]["c"]) if res else 0


class WazuhTail(threading.Thread):
    """Theo dõi alerts.json, ghi lúc thấy mỗi mã"""
    def __init__(self):
        super().__init__(daemon=True)
        self.seen, self.stop = {}, False
        self.f = open(ALERTS)
        self.f.seek(0, 2)

    def run(self):
        buf = ""
        while not self.stop:
            chunk = self.f.readline()
            if not chunk:
                time.sleep(0.02)
                continue
            buf += chunk
            if not buf.endswith("\n"):        # dòng Wazuh đang ghi dở: chờ phần còn lại
                continue
            line, buf = buf, ""
            t = time.time()
            try:
                a = json.loads(line)
            except ValueError:
                continue
            mid = a.get("data", {}).get("mid")
            if mid and mid not in self.seen:
                self.seen[mid] = t


def ev(mid, run, i):
    return {"@timestamp": rt.now_iso(), "type": "strace", "mid": mid, "run": run, "i": i,
            "sandbox": {"slot": "arm", "chip": "arm", "sha256": "f" * 64}, "syscall": "openat", "raw": "x" * 120}


def stats(xs):
    xs = sorted(xs)
    return {"n": len(xs), "median": round(statistics.median(xs), 2), "p95": round(xs[int(len(xs) * .95) - 1], 2),
            "max": round(xs[-1], 2)} if xs else None


wz = WazuhTail()
wz.start()
sys_sink = rt.SyslogSink(A.syslog)
hec = rt.HecSink(A.hec_url, TOK)

# 1) sự kiện lẻ: 30 cái, 1 cái/giây
run = "single-" + uuid.uuid4().hex[:8]
sent = {}
for i in range(30):
    mid = f"{run}-{i}"
    e = ev(mid, run, i)
    t = time.time()
    sys_sink.send([e])
    hec.send([dict(e, _t=t)])
    sent[mid] = t
    time.sleep(1)
time.sleep(5)
w_lat = [wz.seen[m] - sent[m] for m in sent if m in wz.seen]
# Splunk: với mỗi sự kiện, lúc search thấy = lần poll đầu tiên ra kết quả → đo riêng bằng cách gửi rồi poll ngay
s_lat = []
for i in range(15):
    mid = f"{run}-s{i}"
    e = ev(mid, run, 100 + i)
    t = time.time()
    hec.send([dict(e, _t=t)])
    while time.time() - t < 60:
        if splunk_count(f'search index=* source=iot-sandbox mid="{mid}" earliest=-15m | stats count as c') > 0:
            s_lat.append(time.time() - t)
            break
        time.sleep(0.2)
    time.sleep(0.5)
print("Sự kiện lẻ:")
print("  Wazuh  (tới alerts.json):", stats(w_lat), f"(thấy {len(w_lat)}/30)")
print("  Splunk (search tìm ra):  ", stats(s_lat), f"(thấy {len(s_lat)}/15)")

# 2) đợt dồn 2000 sự kiện (như 1 lượt đọc strace dày)
for name in ("wazuh", "splunk"):
    run = f"burst-{name}-" + uuid.uuid4().hex[:8]
    evs = [ev(f"{run}-{i}", run, i) for i in range(2000)]
    t = time.time()
    if name == "wazuh":
        sys_sink.send(evs)
    else:
        for k in range(0, 2000, 500):
            hec.send([dict(e, _t=t) for e in evs[k:k + 500]])
    t_sent = time.time() - t
    while time.time() - t < 120:
        if name == "wazuh":
            n = sum(1 for m in wz.seen if m.startswith(run))
        else:
            n = splunk_count(f'search index=* source=iot-sandbox run="{run}" earliest=-15m | stats count as c')
        if n >= 2000:
            break
        time.sleep(0.3)
    print(f"Đợt dồn 2000 sự kiện → {name}: gửi xong sau {t_sent:.2f} s, thấy đủ {n}/2000 sau {time.time() - t:.2f} s")
wz.stop = True
sys_sink.close()
