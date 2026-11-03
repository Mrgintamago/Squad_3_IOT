# Bộ 300 + 40 lành tính theo cấu hình D18 / D20, Ubuntu bật mới (2/11)

## 1. Mục đích

- Lượt xác nhận cấu hình chốt trên bộ 300 (75 mã độc / chip, phân tầng theo họ, `set300_20261027/hashes300.txt`).
- Bản xuất mới cho Tâm (`outputs/results/sandbox/20261102/`): lành tính và mã độc cùng khung giờ, giống dạng 20261029. Tâm cần bản này để kiểm giả thuyết "ARM bị báo nhầm vì có hàng xóm".

## 2. Điều kiện

- **Cấu hình D18 / D20:**
  - DNS6 cho mọi chip.
  - Hàng xóm chỉ bật ở MIPS / MIPSEL.
  - ARM không có hàng xóm.
  - x86 chạy 1 máy, tắt `sysntpd`.
- **Trình tự:** mỗi chip chạy 10 lành tính (`dns_aaaa_20261029/benign40.txt`, cùng chương trình với đợt 29/10), rồi 75 mã độc. Các chip chạy lần lượt, convert 1 lần ở cuối (`run_round.sh`).
- **Máy:** Ubuntu tắt hẳn rồi bật lại lúc 11:05 (luật D21). Log VMware không ghi lần tạm dừng nào. Lượt chạy từ 11:11 tới 19:56, đạt 340/340.

**Tốc độ máy IoT** (boot, trung vị, `boot_time.md`). Máy chậm dần về cuối ngày (laptop đang được dùng):

| Chip | 2/11 | Bản xuất 29/10 | Lượt chỉnh nhanh nhất |
|---|---|---|---|
| ARM | 25–26 s | 27–32 s | 22–23 s |
| MIPS | 33–35 s | 46 s | 30–35 s |
| MIPSEL | 34 s, rồi 45 s từ 15h | 44 s | 33 s |
| x86 | 38 s, rồi 45–48 s từ 17h | 42 s | 36–41 s |

## 3. Bảng chi tiết (`detail.md`)

**Cách đọc:**
- Mỗi thước được tính theo từng nguồn:
  - Luật của một nguồn: π nhỏ nhất của nguồn đó qua các tầm ≤ α của nguồn đó.
  - `any`: π nhỏ nhất qua mọi nguồn ≤ α_any. Cách đếm gần đúng này khớp E11 của Tâm: 39/40 và 5/40 ở đợt 29/10.
- "Bắt Mirai" chỉ tính hash họ Mirai (72 / chip). 3 hash / chip còn lại thuộc DarkNexus, Gafgyt hoặc Generic.
- **Báo động đầu tiên:** tầm nhỏ nhất có báo động, trung vị trên các hash Mirai.
  - strace tính bằng số syscall. Thước không sar đếm từ sau 119 syscall đầu.
  - sar tính bằng giây.
  - pcap tính bằng số cửa sổ.
- **|Δlogit|:** độ lệch đầu ra so với cùng hash ở dataset. Nhỏ hơn là giống dataset hơn.
- **pcap giống hệt nhau ở 2 thước** vì mô hình pcap của bundle không sar trùng E9.
- **strace của thước không sar chỉ chấm được hash có hơn 119 syscall:**

  | Chip | Số hash Mirai chấm được |
  |---|---|
  | ARM | 27 |
  | MIPS | 64 |
  | MIPSEL | 65 |
  | x86 | 58 |

| Chip | Thước | Nguồn | Bắt Mirai | Họ khác gọi Mirai | Lành tính báo nhầm | Báo động đầu tiên | \|Δlogit\| mã độc [CI95] |
|---|---|---|---|---|---|---|---|
| ARM | E9 | strace | 72/72 | 3/3 | 10/10 | 2 syscall | 0,00 |
| ARM | E9 | sar | 72/72 | 3/3 | 10/10 | 1 s | 2,04 [1,81; 2,27] |
| ARM | E9 | pcap | 69/72 | 3/3 | 10/10 | 5 cửa sổ | 3,38 [2,91; 3,86] |
| ARM | E9 | **any** | **72/72** | 3/3 | **10/10** | | |
| ARM | không sar | strace | 27/27 | 2/2 | 6/10 | 1 syscall | 1,01 [0,51; 1,52] |
| ARM | không sar | **any** | **67/72** | 3/3 | **4/10** | | |
| MIPS | E9 | strace | 72/72 | 3/3 | 3/10 | 2 syscall | 0,10 |
| MIPS | E9 | sar | 69/69 | 3/3 | 10/10 | 1 s | 5,31 [4,58; 6,04] |
| MIPS | E9 | pcap | 72/72 | 3/3 | 6/10 | 1 cửa sổ | 3,56 [2,98; 4,14] |
| MIPS | E9 | **any** | **72/72** | 3/3 | **10/10** | | |
| MIPS | không sar | strace | 64/64 | 3/3 | 0/10 | 1 syscall | 2,42 [1,41; 3,43] |
| MIPS | không sar | **any** | **72/72** | 3/3 | **1/10** | | |
| MIPSEL | E9 | strace | 72/72 | 3/3 | 3/10 | 2 syscall | 0,07 |
| MIPSEL | E9 | sar | 69/69 | 3/3 | 10/10 | 1 s | 6,78 [5,79; 7,76] |
| MIPSEL | E9 | pcap | 72/72 | 3/3 | 8/10 | 1 cửa sổ | 4,24 [3,60; 4,88] |
| MIPSEL | E9 | **any** | **72/72** | 3/3 | **8/10** | | |
| MIPSEL | không sar | strace | 65/65 | 3/3 | 0/10 | 1 syscall | 2,15 [1,31; 2,99] |
| MIPSEL | không sar | **any** | **72/72** | 3/3 | **2/10** | | |
| x86 | E9 | strace | 72/72 | 3/3 | 3/10 | 2 syscall | 0,03 |
| x86 | E9 | sar | 71/71 | 3/3 | 10/10 | 10 s | 13,12 [11,73; 14,51] |
| x86 | E9 | pcap | 70/72 | 3/3 | 8/10 | 1 cửa sổ | 3,34 [2,84; 3,83] |
| x86 | E9 | **any** | **72/72** | 3/3 | **10/10** | | |
| x86 | không sar | strace | 58/58 | 3/3 | 2/10 | 1 syscall | 1,58 [0,96; 2,20] |
| x86 | không sar | **any** | **70/72** | 3/3 | **2/10** | | |

**Tổng:**

| Thước | Bắt Mirai | Họ khác bị gọi Mirai | Lành tính báo nhầm |
|---|---|---|---|
| E9 | 288/288 | 12/12 | 38/40 |
| Không sar | 281/288 (97,6 %) | 12/12 | 9/40 |

**Nhận xét:**
- **Theo E9, lành tính bị báo gần hết là do sar:** luật sar báo nhầm 10/10 ở mọi chip. Luật strace của E9 chỉ báo nhầm 3/10 ở MIPS / MIPSEL / x86, nhưng ARM 10/10.
- **ARM:** luật pcap riêng đã báo nhầm 10/10 (cả 2 thước). Luật `any` không sar giảm xuống 4/10 là nhờ α_any chặt hơn.
- **Thước không sar ở ARM bắt Mirai kém nhất (67/72).** ARM có ít hash chạy quá 119 syscall (27/72), nên phần lớn ARM chỉ còn pcap để quyết định.
- **x86 sar báo động muộn hơn** (10 s so với 1 s ở các chip khác) và lệch dataset nhiều nhất (13,1). Đây là nguồn còn xa nhất.

## 4. So cặp cùng hash (`eval_e9.md`, `eval_nosar.md`), kiểm chéo KS-D (`ks_check.md`)

Giảm > 0 nghĩa là 2/11 giống dataset hơn. KS-D là TB 15 cột E9 dựa nhiều nhất; ↓ nghĩa là gần dataset hơn.

### Với bản xuất 29/10 (D17), cùng 10 hash mã độc / chip

| Chip | Nguồn | E9 \|Δlogit\| | Giảm [CI95] | KS-D (nền) | KS cùng chiều E9 |
|---|---|---|---|---|---|
| ARM | sar | 2,75 → 1,93 | +0,82 [−0,06; +1,70] | 0,057 → 0,053 (0,065) | ✅ |
| ARM | pcap | 4,26 → 3,01 | +1,26 [+0,01; +2,50] | 0,380 → 0,348 (0,194) | ✅ |
| MIPS | sar | 10,23 → 4,30 | +5,93 [+3,15; +8,70] | 0,134 → 0,110 (0,097) | ✅ |
| MIPS | pcap | 3,69 → 3,30 | +0,39 [−0,99; +1,77] | 0,292 → 0,472 ↑ (0,177) | ❌ (TCP / SYN / Telnet nhiều hơn) |
| MIPSEL | sar | 8,71 → 4,65 | +4,06 [+2,32; +5,80] | 0,162 → 0,125 (0,109) | ✅ |
| MIPSEL | pcap | 1,98 → 2,57 | −0,59 [−1,73; +0,54] | 0,252 → 0,373 ↑ (0,110) | ✅ (cùng xấu đi) |
| x86 | sar | 16,15 → 4,93 | +11,22 [+9,41; +13,03] | 0,193 → 0,163 (0,080) | ✅ |
| x86 | pcap | 6,55 → 3,55 | +3,00 [+1,74; +4,27] | 0,247 → 0,294 ↑ (0,194) | ❌ (`DNS` 0,49 → 0,01 nhưng TCP / SYN xa thêm) |

- **sar:** cả 2 thước cùng nói tốt hơn ở mọi chip.
- **Cột sar đổi nhiều nhất là `queue_ldavg_5 / 15`** (tải trung bình trong máy IoT). Ví dụ MIPS 0,45 → 0,17, x86 0,42 → 0,15. Đây là dấu của tốc độ máy, không phải của cấu hình: bản 29/10 chạy lúc máy chậm (bảng mục 2). Vì vậy mức giảm sar so với 29/10 là cộng của **cấu hình D18 / D20 và máy nhanh hơn**, không tách được.
- **pcap MIPS / MIPSEL / x86:** theo KS xa dataset hơn. Gói quét TCP / SYN / Telnet nhiều hơn dataset, đúng phần "lệch còn lại" ở `05` (SYN quá nhiều). E9 thì chỉ thấy x86 tốt hơn, nhờ hết DNS lặp.

### Với các lượt chỉnh cùng cấu hình (D18 / D20)

| Chip | Lượt cũ → 2/11 | Nguồn | E9 \|Δlogit\| | Giảm [CI95] | KS-D (nền) |
|---|---|---|---|---|---|
| MIPS | DNS6 29/10 → 2/11 (33–37 hash) | sar | 3,25 → 5,98 | −2,73 [−3,61; −1,85] | 0,109 → 0,107 (0,050) |
| MIPS | | pcap | 2,08 → 3,85 | −1,78 [−2,62; −0,93] | 0,320 → 0,289 (0,061) |
| MIPS | | strace sau 119 dòng (không sar) | 0,83 → 2,61 | −1,78 [−3,42; −0,13] | |
| MIPSEL | DNS6 29/10 → 2/11 | sar / pcap | 4,43 → 4,80 / 2,19 → 3,12 | −0,37 / −0,93 [−1,83; −0,03] | |
| ARM | DNS6 29/10 → 2/11 | sar / pcap | 2,47 → 2,19 / 3,77 → 3,22 | +0,28 / +0,55 (CI chứa 0) | |
| x86 | `NTP_OFF` 30–31/10 (phiên nhanh) → 2/11 (44 hash) | sar | 9,05 → 11,40 | −2,35 [−4,77; +0,07] | 0,178 → 0,174 (0,036) |
| x86 | | pcap | 3,06 → 3,20 | −0,14 (CI chứa 0) | 0,334 → 0,314 (0,097) |
| x86 | `NTP_OFF` lần 3 (phiên chạy tiếp từ tạm dừng) → 2/11 | sar | 17,41 → 11,40 | +6,01 [+4,34; +7,68] | |

- **MIPS: E9 thấy xa hơn rõ ở cả 3 nguồn, KS thì thấy ngang hoặc hơi gần hơn.**
  - Cột đổi nhiều nhất: sar `network_softnet_1_total`, `queue_ldavg`; pcap `IAT`, `Rate`.
  - Chưa có lý do ở cấu hình: cùng responder, cùng hàng xóm, cùng tốc độ boot.
  - Nghi do hàng xóm chép gói của bộ mẫu khác chạy cùng lúc (75 hash so với 37). Chưa kiểm.
  - Chênh lệch E9 giữa 2 phiên này (~2–3) ngang mức lợi D18 ở MIPS. Nên một lần so cặp ở MIPS chưa đủ để chốt.
- **x86:** gần phiên nhanh 30–31/10. E9 sar hơi xa hơn (CI chạm 0), KS ngang. Phiên bật mới đưa x86 về mức của phiên nhanh, đúng như luật D21.

### Lành tính, cùng 10 chương trình / chip

| Chip | 29/10 (D17) → 2/11: E9 | Không sar | Mới báo / hết báo (không sar) | Đổi KS-D lớn nhất |
|---|---|---|---|---|
| ARM (bỏ hàng xóm) | 10 → 10 | 4 → 4 | 2 / 2 | sar `queue_ldavg` 0,96 → 0,73 |
| MIPS | 9 → 10 | 0 → 1 | 1 / 0 | pcap `DNS` 0,61 → 0,03, `HTTP` 0,67 → 0,85 |
| MIPSEL | 10 → 8 | 0 → 2 | 2 / 0 | pcap `DNS` 0,68 → 0,05, `HTTP` 0,62 → 0,84 |
| x86 | 10 → 10 | 1 → 2 | 1 / 0 | pcap `DNS` 0,67 → 0,19, `TCP` 0,67 → 0,98 |
| **Tổng** | **39 → 38** | **5 → 9** | **6 / 2** | |

- **Giả thuyết ARM của Tâm** (bỏ hàng xóm làm giảm báo nhầm) **không đứng:** 4/10 → 4/10 theo thước không sar, 10/10 → 10/10 theo E9.
- **DNS6 làm pcap lành tính hết `DNS`** (KS 0,6 → 0,03–0,19), vì Benign dataset có DNS lặp (dấu NTP hỏng). Phần pcap còn lại (HTTP / TCP) vì thế chiếm tỉ trọng lớn hơn và xa dataset hơn. Thước không sar báo nhầm 5 → 9/40, cùng hướng với `ruler_nosar_20261102` (lượt DNS6 11/40).
- Lành tính vẫn là bộ tự sinh, chưa giống CIC. Chỉ đọc theo chiều thay đổi, không đọc mức tuyệt đối.

## 5. Kết luận

1. **20261102 là bản xuất hiện hành**, gồm 288 Mirai + 12 họ khác + 40 lành tính, theo cấu hình chốt.
   - So với 29/10: sar gần dataset hơn 2–3 lần ở MIPS / MIPSEL / x86, cả E9 và KS đều thấy. Một phần mức giảm là do máy nhanh hơn.
   - pcap: theo KS, MIPS / MIPSEL / x86 vẫn có quá nhiều gói quét TCP / SYN. Đây là việc của responder (`05`, "Còn làm" mục 5).
2. **Bắt Mirai:** E9 288/288; luật không sar 281/288 (ARM 67/72 là thấp nhất, vì strace ARM thường ngắn hơn 120 syscall).
3. **Giả thuyết ARM không đứng.** Báo nhầm ARM nằm ở chính lưu lượng / syscall của chương trình lành tính (luật pcap 10/10,
   strace sau 119 dòng 6/10), không ở hàng xóm.
4. **MIPS:** E9 và KS ngược nhau giữa 2 phiên cùng cấu hình. Quyết định ở MIPS cần thấy được qua 2 phiên và qua cả 2 thước.

## 6. Tái lập

```bash
tmux new -d -s sbxrun 'bash run_round.sh'                                                    # Ubuntu bật mới, ~8,8 h
ssh <ubuntu> 'python3 - ~/sandbox_var sample benign' < ../dataset_compare_20261026/export_runs.py   # lọc started ≥ 2026-11-02T11:00
python -I -X utf8 ../dataset_audit_20261029/materialize.py <kéo về> <groups> "s300_arm=silent+resp-4635c3+dns6+q62+hw8x2" "s300_mips=silent+resp-443482+nb-9eb7bc+dns6+q62+hw8x3" "s300_mipsel=silent+resp-6049c2+nb-81e7e8+dns6+q62+hw8x3" "s300_x86=silent+resp-ba7666+dns6+ntpoff+q62+hw8x1" + 4 nhóm lành tính (tiền tố model-claude-haiku-5-5+)
python -I -X utf8 ../dataset_audit_20261029/e9_contrib.py s300.parquet s300_<chip>=<groups>/s300_<chip> s300_<chip>_benign=<groups>/s300_<chip>_benign:benign …
E9_BUNDLE=../../../../outputs/models/shortcut/bo100_nosar python -I -X utf8 ../dataset_audit_20261029/e9_contrib.py s300_nosar.parquet <như trên> d29_<chip>_malware_…=<20261029/runs/…>
# gộp với r8_out (E9) / nosar_out (ruler_nosar_20261102), bỏ dòng ds trùng → e9_all_out / nosar_all_out
python -I -X utf8 evaluate.py <e9_all_out.parquet> ../../../../outputs/models/stream/bundle_mirai.pkl strace,sar,pcap > eval_e9.md
python -I -X utf8 evaluate.py <nosar_all_out.parquet> ../../../../outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl strace,pcap > eval_nosar.md
python -I -X utf8 detail.py <groups> <e9_all_out.parquet> <nosar_all_out.parquet> > detail.md
python -I -X utf8 ../dataset_audit_20261029/ks_check.py <e9_all_out.parquet> d29_…=<20261029/runs/…> s300_…=<groups>/s300_… dns6_mips=… ntpoff_x86=… -- arm:d29_arm_malware_nb,s300_arm … mips:dns6_mips,s300_mips x86:ntpoff_x86,s300_x86 arm:d29_arm_benign_nb,s300_arm_benign:benign … > ks_check.md
for c in arm mips mipsel x86; do ssh <ubuntu> "python3 - ~/sandbox_var $c 20261102" < ../ntp_x86_20261030/boot_time.py; done > boot_time.md
python -I -X utf8 ../responder_20261027/export_for_tam.py <kéo về> runs_20261102.txt ../../../../outputs/results/sandbox/20261102 "arm|benign=arm_benign" … (8 thư mục)
```
