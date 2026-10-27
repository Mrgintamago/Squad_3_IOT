# Bộ 300 hash phân tầng (27/10) — chờ duyệt, chưa đưa vào script

`hashes300.txt`: 75 mẫu thật / chip, **đúng tỉ lệ họ** của dataset trên từng chip (bỏ Unknown / Benign, chia theo dư lớn
nhất, không có sàn mỗi họ), chỉ hash dataset có đủ sar / pcap / strace (so được từng hash). Theo quy chuẩn so phân phối
(`docs/sandbox/05_so_voi_cic.md` mục 3): mẫu đại diện 300–500, phân tầng đúng tỉ lệ nhóm, xét độ lớn khác biệt chứ không p-value.
Chưa đưa vào script (chưa chắc lặp lại được) → bản đánh giá dưới đây.

Bản đầu (27/10 trưa, `hashes300_san2.txt`) lấy sàn 2 mẫu mỗi họ → Mirai 89–93 % thay vì 96 % — sai quy chuẩn "tỉ lệ nhóm
quan trọng hơn số lượng" nên bỏ. Bản mới trùng 287 / 300 hash bản đầu.

## Có phải "hàng ngon" không (`eval300.py` → `eval300.md`)

So 75 hash mỗi chip với **mọi** hash mã độc của dataset cùng chip theo số đo của từng hash trong dataset (số cửa sổ
strace / pcap / sar, tổng `sendto`), bằng KS-D; mốc là p95 KS-D của 200 bộ 75 hash bốc ngẫu nhiên cùng tỉ lệ họ.

| Chip | Họ | strace | pcap | sar | sendto | hash "chết" bộ / dataset | trùng hashes10 |
|---|---|---|---|---|---|---|---|
| arm | Mirai 72, DarkNexus 2, Generic 1 | 0,119 ≤ 0,137 ✅ | 0,092 ≤ 0,128 ✅ | 0,061 ≤ 0,099 ✅ | 0,062 ≤ 0,104 ✅ | 33 % / 42 % | 8 |
| mips | Mirai 72, DarkNexus 2, Gafgyt 1 | 0,087 ≤ 0,155 ✅ | 0,064 ≤ 0,161 ✅ | 0,076 ≤ 0,139 ✅ | 0,116 ≤ 0,156 ✅ | 4 % / 8 % | 9 |
| mipsel | Mirai 72, DarkNexus 2, Gafgyt 1 | 0,108 ≤ 0,150 ✅ | 0,075 ≤ 0,149 ✅ | 0,046 ≤ 0,130 ✅ | 0,124 ≤ 0,152 ✅ | 3 % / 7 % | 0 |
| x86 | Mirai 72, DarkNexus 2, Gafgyt 1 | 0,075 ≤ 0,137 ✅ | 0,093 ≤ 0,142 ✅ | 0,029 ≤ 0,041 ✅ | 0,089 ≤ 0,136 ✅ | 21 % / 18 % | 0 |

Kết luận: **16/16 số đo không lệch hơn một bộ ngẫu nhiên cùng tỉ lệ họ** → đại diện được dataset trên các số đo này.
Mirai 96 % ở cả 4 chip = dataset. Bộ chứa 17 / 20 hash của `hashes10.txt` (thiếu 3 hash họ hiếm ARM và `ed6baf48`
MIPS Generic — hash hay phá máy IoT, xem audit 27/10).

Điểm cần biết khi duyệt:
- **Chỉ chọn trong mẫu đang có** trên Ubuntu (`samples/queue` + `done`, tải được từ các nguồn) — có thể thiên về mẫu
  phổ biến; bảng trên cho thấy không lệch trên 4 số đo, nhưng không chứng minh được cho mọi đặc trưng.
- Họ dưới ~0,7 % (Agent, Tsunami, Rudedevil…) không có mẫu nào — đúng tỉ lệ thì như vậy.
- Trong họ chọn hash có sha256 nhỏ nhất (ổn định, sha coi như ngẫu nhiên).
- ARM 33 % hash "chết" (pcap ≤ 2 cửa sổ hoặc strace ≤ 20) — dataset ARM cũng 42 %, nên giữ để đúng tỉ lệ.

## Tái lập

- `hashes300.txt` là **bản chuẩn** (đã lưu), không chọn lại: `pick300.py` ổn định nhưng phụ thuộc mẫu có trên Ubuntu
  và `outputs/results/hash_list.csv` lúc chạy.
- `eval300.py` lặp lại được: seed cố định theo chip, duyệt theo thứ tự sắp xếp, chỉ đọc dataset.

```
ssh wang@192.168.252.10 'python3 - ~/Squad_3_IOC/outputs/results/hash_list.csv' < pick300.py > hashes300.txt
python -I -X utf8 eval300.py ../../../../dataset hashes300.txt ../net_silent_20261026/hashes10.txt > eval300.md
```
