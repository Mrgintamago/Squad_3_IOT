# Bộ 300 hash phân tầng (27/10, chọn lại 28/10) — chờ duyệt, chưa đưa vào script

`hashes300.txt`: 75 mẫu thật / chip, **đúng tỉ lệ (họ, chết / sống)** của dataset trên từng chip (bỏ Unknown / Benign,
chia theo dư lớn nhất), chỉ hash dataset có đủ sar / pcap / strace (so được từng hash), **không có hash test** của mô hình.
Theo quy chuẩn so phân phối (`docs/sandbox/05_so_voi_cic.md` mục 3): mẫu đại diện 300–500, phân tầng đúng tỉ lệ nhóm, xét
độ lớn khác biệt chứ không p-value. Chưa đưa vào script → bản đánh giá dưới đây.

Các bản:

| Bản | Khác gì | Vì sao bỏ |
|---|---|---|
| `hashes300_san2.txt` (27/10 trưa) | Sàn 2 mẫu mỗi họ → Mirai 89–93 % thay vì 96 % | Sai "tỉ lệ nhóm quan trọng hơn số lượng" |
| 27/10 chiều (trong git) | Chỉ theo họ, sha256 nhỏ nhất trong họ | Có 57 hash **test** của mô hình (`split_offline.json`, D4): test chỉ mở 1 lần (đã mở 22/10), sandbox chấm lại là nhìn test lần nữa — Tâm 28/10 |
| 28/10, chỉ bỏ test | Như trên, bỏ hash test | ARM trượt strace 0,173 / `sendto` 0,115 (> p95): hash "chết" 27 % vs dataset 42 % |
| **28/10 (hiện tại)** | Bỏ test + phân tầng thêm chết / sống | — |

Bản hiện tại trùng 241 / 300 bản 27/10 chiều; chứa 132 / 160 hash của `hashes160.txt` (lượt đêm 28/10 chạy trên bản
27/10 chiều, gồm 28 hash test — giữ nguyên làm bản ghi lượt đã chạy; chấm mô hình thì bỏ hash test).

## Tập test kín: `hashes300_test_kin.txt` (60 hash, 15 / chip)

Hash **chỉ thuộc phần test** của `split_offline.json`, chọn cùng cách (họ, chết / sống; `pick300.py ... --test 15`).
Theo Tâm (D16): chạy được nhưng **để riêng làm tập test kín cho E9 huấn luyện lại — không so phân phối, không chấm mô
hình, không gửi kết quả**. Convert tự đưa các lượt này vào tập `…+testkin+…` (`convert/runs.py` `subset`), `phan_tich.sh`
bỏ chúng khỏi `index.jsonl` → không lẫn vào phân tích. Không chạy `eval300.py` trên tập này (cũng là so phân phối).

## Có phải "hàng ngon" không (`eval300.py` → `eval300.md`)

So 75 hash mỗi chip với **mọi** hash mã độc của dataset cùng chip theo số đo của từng hash trong dataset (số cửa sổ
strace / pcap / sar, tổng `sendto`), bằng KS-D; mốc là p95 KS-D của 200 bộ 75 hash bốc ngẫu nhiên cùng tỉ lệ họ.

| Chip | Họ | strace | pcap | sar | sendto | hash "chết" bộ / dataset | trùng hashes10 |
|---|---|---|---|---|---|---|---|
| arm | Mirai 72, DarkNexus 2, Generic 1 | 0,108 ≤ 0,137 ✅ | 0,113 ≤ 0,128 ✅ | 0,061 ≤ 0,099 ✅ | 0,055 ≤ 0,104 ✅ | 43 % / 42 % | 5 |
| mips | Mirai 72, DarkNexus 2, Gafgyt 1 | 0,113 ≤ 0,155 ✅ | 0,089 ≤ 0,161 ✅ | 0,105 ≤ 0,139 ✅ | 0,102 ≤ 0,156 ✅ | 8 % / 8 % | 9 |
| mipsel | Mirai 72, DarkNexus 2, Gafgyt 1 | 0,080 ≤ 0,150 ✅ | 0,059 ≤ 0,149 ✅ | 0,045 ≤ 0,130 ✅ | 0,074 ≤ 0,152 ✅ | 7 % / 7 % | 0 |
| x86 | Mirai 72, DarkNexus 2, Gafgyt 1 | 0,079 ≤ 0,137 ✅ | 0,051 ≤ 0,142 ✅ | 0,029 ≤ 0,041 ✅ | 0,105 ≤ 0,136 ✅ | 17 % / 18 % | 0 |

Kết luận: **16/16 số đo không lệch hơn một bộ ngẫu nhiên cùng tỉ lệ họ** → đại diện được dataset trên các số đo này.
Mirai 96 % ở cả 4 chip = dataset; tỉ lệ hash "chết" = dataset.

Điểm cần biết khi duyệt:
- **Chỉ chọn trong mẫu đang có** trên Ubuntu (`samples/queue` + `done`, tải được từ các nguồn, `co_tren_ubuntu.txt`) —
  có thể thiên về mẫu phổ biến (ARM có trên Ubuntu: 36 % chết, dataset 42 %); phân tầng chết / sống bù phần này.
- Họ dưới ~0,7 % (Agent, Tsunami, Rudedevil…) không có mẫu nào — đúng tỉ lệ thì như vậy.
- Trong nhóm chọn hash có sha256 nhỏ nhất (ổn định, sha coi như ngẫu nhiên).
- "Chết" (pcap ≤ 2 cửa sổ hoặc strace ≤ 20 trong dataset) ghi sau tên họ trong `hashes300.txt` (`# Mirai chết`), nên
  `pick_con.py` cũng giữ đúng tỉ lệ này khi lấy bộ con.

## Tái lập

- `hashes300.txt` là **bản chuẩn** (đã lưu). `pick300.py` ổn định, chạy trên laptop (cần `dataset/`), đọc danh sách mẫu
  trên Ubuntu lúc chọn (`co_tren_ubuntu.txt`, đã lưu) → chạy lại với file đó ra đúng bộ này.
- `eval300.py` lặp lại được: seed cố định theo chip, duyệt theo thứ tự sắp xếp, chỉ đọc dataset.

```
ssh wang@192.168.252.10 'cd ~/sandbox_var/samples && find queue done -mindepth 2 -maxdepth 2 | awk -F/ "\$3 ~ /^[0-9a-f]{64}\$/ {print \$2, \$3}" | sort -u' > co_tren_ubuntu.txt
python -I -X utf8 pick300.py ../../../../outputs/results/hash_list.csv co_tren_ubuntu.txt ../../../../outputs/results/offline/split_offline.json ../../../../dataset > hashes300.txt
python -I -X utf8 eval300.py ../../../../dataset hashes300.txt ../net_silent_20261026/hashes10.txt > eval300.md
python -I -X utf8 pick_con.py hashes300.txt 40 > hashes_con40.txt   # bộ con 40 hash / chip, cùng tỉ lệ
```
