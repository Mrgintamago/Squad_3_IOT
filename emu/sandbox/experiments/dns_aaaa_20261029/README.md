# Lượt 1: DNS AAAA trả NODATA thay vì REFUSED (29/10)

Lượt chỉnh đầu tiên sau điều tra `dataset_audit_20261029` (mục C5, D). Đổi đúng 1 thứ so với cấu hình chốt D17:
dnsmasq trả AAAA bằng NOERROR rỗng (`--local=/#/`, `DNS_AAAA=nodata`, tập `+dns6`) thay vì REFUSED.

**Kết luận:** mã độc gần dataset hơn ở MIPS / MIPSEL / x86 (sar `mirai` |Δlogit| −24 đến −55 %), ARM không đổi
(ARM không có `sysntpd`, đúng như dự đoán, coi là đối chứng). Lành tính x86 / MIPSEL bị đẩy về Mirai mạnh hơn, vì
dataset Benign mang dấu NTP hỏng mà dataset mã độc không có (lối tắt đợt thu, mục 3). Giữ DNS6 làm nền cho lượt 2.

## 1. Chạy

- `run_round.sh` trên Ubuntu, 17:46–21:50 29/10: mỗi chip 10 lành tính (`benign40.txt`, cùng hash đợt 29/10) rồi
  mã độc (`malware.txt`: ARM 31, MIPS 37, MIPSEL 31 cùng hash hàng xóm lượt 2; x86 20 cùng hash bảng x86 điều tra).
  0 hash test. x86 1 máy (`TAM_CONF="SLOTS_X86=1"`), còn lại như D17 (responder + hàng xóm).
- 159 / 159 đạt, 0 lỗi. Sau đợt: `responder.conf` trả lại (0 dòng `NB_ON=1`, 0 `DNS_AAAA=nodata`), `SLOTS_X86=3`.
- Mốc so: `nb2_*` (hàng xóm lượt 2, 29/10 sáng), `x86_set160_1vm` (bộ 160, 28/10), lành tính `d29_*` (29/10 trưa).

## 2. Kết quả (thước đầu ra E9, `compare.md`)

| chip | sar mirai mốc → DNS6 | pcap mirai mốc → DNS6 | Mirai % sar | Cột kéo về dataset |
|---|---|---|---|---|
| ARM | 2,06 → 2,47 | 3,88 → 3,75 | 100 → 100 | — (trong nhiễu) |
| MIPS | 7,35 → **3,31** | 3,23 → **2,08** | 94 → 98 | `memory_dirty`, `softnet_1_total` 5,1 → 8,8 (ds 22,7), `cswch` 594 → 719 (ds 798), `ldavg` |
| MIPSEL | 6,88 → **4,48** | 2,32 → 2,19 | 93 → 99 | `cswch`, `ldavg_5` 0,32 → 0,26 (ds 0,21), `softnet` |
| x86 | 13,03 → 10,14 | 5,22 → 4,89 | 77 → 83 | `kernel_file_nr` 256 → 224 (ds 224), `ldavg`, pcap `DNS` 0,30 → 0 (ds 0) |

Nhiễu chạy lại (A3): sar 1,4–3,7, pcap 0,8–1,9. MIPS vượt nhiễu; MIPSEL, x86 cùng chiều, sát nhiễu. strace không đổi
(≤ 0,14). Cột xấu đi: x86 pcap `TCP` 0,33 → 0,45 (ds 0,26), vì phân giải được tên nên mã độc kết nối nhiều hơn.

Lành tính (% gọi Mirai, sar / pcap mọi tầm; Benign dataset 0–1 %):

| chip | mốc | DNS6 | Cột đẩy về Mirai |
|---|---|---|---|
| ARM | 72 / 81 | 38 / 70 | (trong nhiễu, ARM không đổi DNS) |
| MIPS | 35 / 38 | 35 / 23 | — |
| MIPSEL | 38 / 25 | 60 / 48 | pcap `TCP` 0,28 → 0,59, `syn`, sar `ldavg` 0,55 → 0,21 |
| x86 | 48 / 33 | **100 / 80** | pcap `TCP` 0,30 → 0,70, sar `kernel_file_nr` 256 → 224, `ldavg_5` 0,42 → 0,20 |

## 3. Lối tắt mới trong dataset: Benign mang dấu NTP hỏng

Trung vị cột liên quan NTP (bảng mirai, mọi tầm):

| cột | chip | ds mã độc | ds Benign | sb mã độc mốc → DNS6 | sb lành mốc → DNS6 |
|---|---|---|---|---|---|
| pcap `DNS` | MIPS | 0,07 | 0,17 | 0,20 → 0,01 | 0,40 → 0,14 |
| pcap `DNS` | MIPSEL | 0,09 | 0,22 | 0,20 → 0,01 | 0,50 → 0,02 |
| pcap `DNS` | x86 | 0 | 0,09 | 0,18 → 0 | 0,41 → 0,04 |
| sar `kernel_file_nr` | x86 | 224 | 256 | 251 → 224 | 256 → 224 |
| sar `ldavg_5` | x86 | 0,19 | 0,34 | 0,31 → 0,26 | 0,48 → 0,23 |

Ở CIC, Benign hỏi DNS nhiều hơn và x86 mở nhiều file hơn mã độc, đúng dấu của `sysntpd` hỏi lại khi phân giải hỏng.
Đợt thu Benign có lẽ thiếu DNS / NTP, đợt mã độc thì có. E9 học dấu này: sandbox sửa DNS xong thì giống trạng thái
mã độc CIC, lành tính bị gọi Mirai. Không giả theo nhãn (mỗi điều kiện 1 môi trường, D7); ghi vào việc cho Tâm cùng
`disk[0].*` / MHz (điều tra C2).

## 4. Quyết định

Giữ `DNS_AAAA=nodata` cho lượt 2 (mã độc là mục tiêu so cặp, 3 / 4 chip gần hơn, ARM không đổi). Chưa đổi mặc định
repo; chốt cùng D18 sau lượt 3. Lượt 2: `experiments/broadcast_20261029/`.

## Tái lập

```
ssh <ubuntu> 'python3 - ~/sandbox_var sample benign' < ../dataset_compare_20261026/export_runs.py | grep +dns6 > index.jsonl
# kéo runs/<chip>/<lượt>/features theo index (tar qua ssh), rồi:
python -I -X utf8 ../dataset_audit_20261029/materialize.py <kéo về> <groups> "dns6_mips=silent+resp-443482+nb-9eb7bc+dns6+q62+hw8x3" …
python -I -X utf8 ../dataset_audit_20261029/e9_contrib.py dns6.parquet dns6_mips=<groups>/dns6_mips … dns6_mips_benign=…:benign …
# gộp với contrib của điều tra (bỏ ds / ds_benign của lần mới), rồi:
python -I -X utf8 ../dataset_audit_20261029/round_compare.py r1.parquet arm:nb2_arm,dns6_arm … x86:d29_x86_benign_1vm,dns6_x86_benign:benign > compare.md
```
