# Độ trễ Wazuh và Splunk sau khi forwarder gửi (2026-10-21)

Script: `do_tre_wazuh_splunk.py`. Cùng 1 máy (container Ubuntu 24.04, 4 vCPU), localhost, **không qua mạng**: Wazuh
manager 4.14.9 (chỉ manager, không có indexer / dashboard như OVA), Splunk Enterprise 9.3.1 (HEC http, token gắn index
`iot_sandbox`). Gửi bằng chính `SyslogSink` / `HecSink` của `cli/realtime.py`.

- Wazuh "thấy" = dòng cảnh báo có trong `alerts.json` (luật `realtime/wazuh_local_rules.xml`). Trên OVA, từ đây còn
  Filebeat → indexer → dashboard: **chưa đo**.
- Splunk "thấy" = search (REST oneshot, cổng 8089, hỏi mỗi 0,2 s) tìm ra.

| | Lần 1 | Lần 2 |
|---|---|---|
| Wazuh, sự kiện lẻ (30 cái, 1/giây): trung vị / p95 / tối đa | 0,14 / 0,18 / 0,23 s | 0,37 / 0,39 / 0,45 s |
| Splunk, sự kiện lẻ (15 cái): trung vị / p95 / tối đa | 0,55 / 0,94 / 0,94 s | 0,55 / 0,56 / 0,62 s |
| Wazuh, dồn 2000 sự kiện: tới khi thấy đủ | 0,33 s (2000/2000) | 0,62 s (2000/2000) |
| Splunk, dồn 2000 sự kiện: tới khi thấy đủ | 1,21 s (2000/2000) | 1,15 s (2000/2000) |

Cả hai dưới 1,5 s, nhỏ so với độ trễ đọc strace/sar từ máy IoT (chuẩn 10–40 s, nhanh 1–6 s: `ket_qua_2026-10-21.md`).
Không mất sự kiện nào ở cả hai. (Lần đo đầu tiên "thiếu 7 sự kiện Wazuh" là lỗi script đo đọc dòng `alerts.json` đang
ghi dở; `alerts.json` có đủ 2000. Đã sửa.)
