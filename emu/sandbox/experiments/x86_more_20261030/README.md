# x86: thêm hash cho DNS6 (30/10)

Lượt 1 thấy x86 sar giảm 13,03 → 10,14 trên 20 hash, nhưng so cặp từng hash thì CI95 −0,12 … 5,91 (chưa chắc), cần ≈ 44
hash. Chạy thêm 24 hash, 1 máy, không hàng xóm:
- 13 hash bộ 160 chưa có DNS6 (`malware24.txt` phần đầu): chỉ chạy DNS6, mốc là bộ 160 (28/10);
- 11 Mirai sống mới của bộ 300 (`malware_new11.txt`): chạy cả mốc và DNS6.

`run_round.sh`, 14:28–16:06: 35 / 35 đạt, `sandbox.conf` / `responder.conf` trả lại. 0 hash test.

**Kết luận: DNS6 không làm x86 gần dataset hơn.** Cái quyết định độ lệch x86 là `sysntpd` có chạy trong 120 s đo hay
không, và DNS6 không đổi được việc đó. Mức giảm ở lượt 1 là do mốc 20 hash tình cờ nhiều lượt có NTP.

## Kết quả (`compare.md`, \|Δlogit\| `mirai` so cùng hash dataset)

| Phần | Hash | sar mốc → DNS6 | pcap mốc → DNS6 |
|---|---|---|---|
| 20 hash lượt 1 | 20 | 13,03 → 10,14 | 5,45 → 5,56 |
| 13 hash bộ 160 | 13 | 6,54 → 15,46 | 4,50 → 7,28 |
| 11 hash mới | 11 | 9,50 → 7,30 | 2,82 → 2,99 |
| **Cả 44** | 44 | **10,23 → 11,00** | 4,31 → 4,90 |

So cặp 44 hash: sar giảm −0,77, CI95 −3,09 … +1,55; pcap −0,91, CI95 −2,25 … +0,42 → không khác.

## NTP trong cửa sổ đo mới là nguyên nhân

Có NTP = `kernel_file_nr` 256 (dataset 224) và pcap `DNS` cao.

| Nhóm | Có NTP | Hash | sar | pcap | sar gọi Mirai |
|---|---|---|---|---|---|
| Mốc | không | 16 | 6,16 | 4,11 | 99 % |
| Mốc | có | 28 | 12,56 | 4,74 | 78 % |
| DNS6 | không | 19 | 5,93 | 2,58 | 99 % |
| DNS6 | có | 25 | 14,85 | 7,58 | 68 % |

Lượt có NTP lệch sar gấp đôi. DNS6 không đổi tỉ lệ có NTP (28 / 44 so với 25 / 44). Có NTP hay không phụ thuộc thứ tự
trong đợt, không phụ thuộc hash: cùng 9 hash mới có NTP ở đầu đợt mốc (14:28–14:48) nhưng không ở cuối đợt DNS6
(15:42–16:03). Máy chủ rảnh suốt đợt (CPU 85–96 % idle), nên chưa rõ vì sao.

Hướng tiếp: làm `sysntpd` không chạy trong cửa sổ đo ở x86 (tắt trong ảnh, hoặc chờ nó xong rồi mới chạy mẫu). Đây là
đổi ảnh khách, chưa làm.

## Tái lập

```
ssh <ubuntu> 'python3 - ~/sandbox_var sample' < ../dataset_compare_20261026/export_runs.py   # lọc x86, 30/10 từ 14h, 2 tập dưới
python -I -X utf8 ../dataset_audit_20261029/materialize.py <kéo về> <groups> "more_base_x86=silent+resp-ba7666+q62+hw8x1" "more_dns6_x86=silent+resp-ba7666+dns6+q62+hw8x1"
python -I -X utf8 ../dataset_audit_20261029/e9_contrib.py more.parquet more_base_x86=<groups>/more_base_x86 more_dns6_x86=<groups>/more_dns6_x86
# gộp với r3 (lượt 3): x86_base44 = x86_set160_1vm + more_base_x86, x86_dns6_44 = dns6_x86 + more_dns6_x86; ds thêm hash mới
python -I -X utf8 ../dataset_audit_20261029/round_compare.py r4.parquet x86:x86_base44,x86_dns6_44 > compare.md
```
