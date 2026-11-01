# Dữ liệu sandbox 29/10: lành tính + mã độc cùng khung giờ, cấu hình Phần I chốt (D17)

Dành cho pipeline mô hình (Tâm): đo **báo nhầm trên lành tính** và **độ nhận ra mã độc** khi dữ liệu đi qua sandbox.

**Đọc trước 3 điều:**

1. **Chỉ để đánh giá ngoài** (D16): không train / fine-tune, không trỏ `DATASET_ROOT` vào đây. Không có hash test của
   `split_offline.json`.
2. Mỗi chip 10 lành tính rồi 10 mã độc **chạy liền nhau, cùng cấu hình, cùng máy chủ**. Hai nhóm chỉ khác nhãn, không
   khác ngày / phần cứng / số máy (khác các so sánh lành tính 25–26/10 với mã độc 27–28/10).
3. **Lành tính lệch lớp Benign của dataset chủ yếu do chương trình** (LLM khác GPT-4.1-mini của CIC), không do môi
   trường sandbox: cùng 10 chương trình chạy cô lập / INetSim / Phần I cách dataset gần như bằng nhau ở strace / sar.
   Báo nhầm trên các thư mục `*_benign_*` không đổ được cho sandbox (mục 5).

## 1. Dùng nhanh

Mỗi thư mục trong `runs/` có cùng bố cục `dataset/` (`<chip>/{strace,sar,pcap}.parquet`, đúng cột và cách chia cửa sổ),
nên đọc bằng hàm sẵn có của pipeline:

```python
from src.offline.exp_shift import _load_root          # nhánh dev; đổi cfg.DATASET_ROOT tạm thời rồi trả lại
base, pre = _load_root("outputs/results/sandbox/20261029/runs/arm_benign_nb")
```

Hoặc đọc thẳng:

```python
import pandas as pd
R = "outputs/results/sandbox/20261029"
strace = pd.read_parquet(f"{R}/runs/x86_malware_1vm/x86/strace.parquet")          # Hash, MalwareFamily, Arch + cột dataset
t = pd.read_parquet(f"{R}/runs/x86_malware_1vm/x86/strace_time.parquet")          # cùng số dòng / thứ tự: cột t (giây từ lúc chạy mẫu)
runs = pd.read_csv(f"{R}/runs.csv")                                               # 1 dòng / lượt: điều kiện + cờ chất lượng
```

## 2. Nội dung

```
20261029/
├── runs/<thư mục>/<chip>/{strace,sar,pcap}.parquet       bảng đặc trưng, như dataset/<chip>/
│                         {strace,sar,pcap}_time.parquet  giờ từng dòng (đo độ trễ phát hiện; dataset không có)
├── runs.csv                                              thư mục, chip, hash, lượt, giờ, tập convert, QEMU, cờ chất lượng
└── run_json/<chip>/<lượt>.json                           toàn bộ điều kiện của từng lượt
```

| Thư mục | Giờ 29/10 | Số máy cùng lúc | Họ | Hash mã độc train / val |
|---|---|---|---|---|
| `arm_benign_nb` / `arm_malware_nb` | 10:38–10:53 / 10:53–11:07 | 2, cách 60 s | Benign 10 / Mirai 10 | 8 / 2 |
| `mips_benign_nb` / `mips_malware_nb` | 11:07–11:19 / 11:19–11:31 | 3, cách 25 s | Benign 10 / Mirai 9, DarkNexus 1 | 8 / 2 |
| `mipsel_benign_nb` / `mipsel_malware_nb` | 11:31–11:44 / 11:44–11:56 | 3, cách 25 s | Benign 10 / Mirai 9, DarkNexus 1 | 7 / 3 |
| `x86_benign_1vm` / `x86_malware_1vm` | 13:56–14:26 / 14:26–14:56 | 1 | Benign 10 / Mirai 9, DarkNexus 1 | 8 / 2 |

Mỗi hash 1 lượt. Hash lành tính là chương trình tự build, không có trong dataset. Hash mã độc có trong dataset (so được
từng hash, cột train / val để tách "trong mẫu" khi chấm).

## 3. Điều kiện chạy

| | ARM / MIPS / MIPSEL | x86 |
|---|---|---|
| Mạng | Im lặng + responder (DNS trả đủ; RST / SYN-ACK / ICMP unreachable cho một phần đích, tỉ lệ đo từ dataset), cô lập hoàn toàn | Như bên trái |
| Máy hàng xóm | **Có**: chép gói đi ra của máy cùng chip sang máy kia với xác suất ARM 0,206 / MIPS 0,322 / MIPSEL 0,225 (như CIC chung mạng lớp 2) | **Không** (gói nhận vượt dataset 3,5 lần) |
| Chung | QEMU 6.2 / tshark 3.6, 8 vCPU, không realtime, mỗi mẫu 1 máy sạch | |

Ở `run.json`: `kind` (`benign` / `sample`), `note` (mô hình sinh lành tính), `fake_net` (mạng, responder, `neighbors`
nếu bật), `convert.subset` (tên tập: `model-claude-haiku-5-5+…` = lành tính, `nb-…` = có hàng xóm, `hw8x<số máy>`),
`provenance` (QEMU, bản code), `host_at_start` / `host_during` (tải máy chủ), `t_exec_host`. Giải thích tên tập:
[`docs/sandbox/03_data_for_tam.md`](../../../../docs/sandbox/03_data_for_tam.md) mục 2; kiến trúc mạng và máy hàng xóm:
[`docs/sandbox/01_architecture.md`](../../../../docs/sandbox/01_architecture.md) mục 3.4.

## 4. Mẫu

**Lành tính.** Chương trình C sinh bằng claude-haiku-5-5 theo prompt dựng lại từ bài báo CIC
([`emu/sandbox/benign/prompt.md`](../../../../emu/sandbox/benign/prompt.md): gửi tới IP nội bộ + tên miền ngoài, ghi /tmp,
chạy ~120 s), 1 chương trình / tác vụ IoT / chip (10 tác vụ: đọc cảm biến gửi telemetry, ghi log rồi đồng bộ, kiểm
firmware, gom tin MQTT…). Lành tính gốc của CIC (GPT-4.1-mini) không công bố → không chạy được 80 hash
`t6_benign_cic_train_val.txt`.

Build lại ra **đúng sha256 cũ** → cùng hash với `../20261027/benign/model-claude-haiku-5-5` (cô lập, 25/10) và
`model-claude-haiku-5-5+inetsim` (ARM / MIPS / MIPSEL; x86 chỉ có cô lập): so được cùng chương trình qua 3 môi trường.
Hash → chương trình / tác vụ: `emu/sandbox/experiments/benign_part1_20261029/manifest_20261029.tsv`.

**Mã độc.** 10 hash / chip phân tầng theo họ: ARM / MIPS / MIPSEL từ 99 hash đã so cặp nhiều lượt
(`benign_part1_20261029/malware30.txt`), x86 10 / 20 hash của bộ 160 (`malware_x86_10.txt`).

## 5. Độ giống dataset

KS-D trung bình strace / sar / pcap (0 = trùng phân phối). Chi tiết từng đặc trưng:
[`benign_part1_20261029/README.md`](../../../../emu/sandbox/experiments/benign_part1_20261029/README.md) mục "Nhận xét".

| Chip | Mã độc, so dataset **cùng hash** | Lành tính, so **cả lớp Benign** dataset (train + val) |
|---|---|---|
| ARM | 0,048 / 0,157 / 0,199 | 0,075 / 0,060 / 0,445 |
| MIPS | 0,087 / 0,262 / 0,247 | 0,080 / 0,078 / 0,380 |
| MIPSEL | 0,057 / 0,311 / 0,245 | 0,078 / 0,089 / 0,353 |
| x86 | 0,028 / 0,289 / 0,246 | 0,075 / 0,092 / 0,345 |

**Không so 2 cột với nhau:** mã độc so cùng hash, lành tính so với chương trình khác; KS-D TB của lành tính thấp vì
nhiều cột luôn 0 ở cả 2 phía — cột lệch nhất của lành tính tới 0,6–0,97.

**Mã độc — mô hình sẽ thấy gì:**

- **strace gần dataset nhất** (11–15 / 15 đặc trưng trong dao động của chính dataset). Hình dạng khớp nhưng ít việc
  hơn: số cửa sổ / hash 0,45–0,8 dataset, `sendto` 0,4–0,6; `recvfrom` gấp 1,5–3 (trừ x86). Dự kiến nguồn strace ít bị
  ảnh hưởng nhất.
- **sar lệch ở gói mạng:** gói nhận (`net-dev[1].rxpck`) chỉ ~½ dataset (ARM 0,9 vs 3,7 gói/s, MIPS 7,0 vs 17,2, MIPSEL
  8,9 vs 14,6, x86 1,1 vs 8,3), gói gửi ~½; `proc`, `paging.fault` cũng lệch.
- **pcap lệch nhiều nhất**, do thiếu gói trả lời của Internet thật: tỉ lệ SYN cao hơn (0,79–0,88 vs 0,66–0,71, trừ
  x86), RST / ACK thấp ở MIPS / MIPSEL (~0,02 vs 0,08–0,10) nhưng ACK cao ở ARM / x86 (0,14 vs 0,08), ICMP thấp, TTL
  thấp hơn ~2–3. **x86 DNS 0,165 vs 0,002** (lặp lại từ 28/10) — lệch lớn nhất còn lại của x86.
- Chạy lại cùng hash, cùng cấu hình (đêm / ngày; x86 hôm nay / bộ 160) chênh 0,01–0,04 → số ổn định.

**Lành tính — mô hình sẽ thấy gì:**

- strace: `Call_sendto`, `socket`, `close`, `setsockopt`, `fcntl64` lệch 0,55–0,77 → chương trình LLM dùng mạng nhiều
  hơn lành tính CIC. Như nhau ở cô lập / INetSim / Phần I.
- sar: `memory.commit`, `anonpg`, `pgtbl`, `queue.ldavg-*` lệch 0,7–0,97 (bộ nhớ / tải khác); cũng có ở cô lập. x86
  `cpu-frequency` lệch 1,00 ở mọi điều kiện (nghi do giả lập, chưa kiểm).
- pcap: cô lập 0,26–0,33 → Phần I 0,35–0,45: có mạng thì chương trình kết nối được, nhiều gói TCP / ACK (ARM `ack`
  0,01 → 0,93). `DHCP` luôn trong nhóm lệch nhất.
- Hệ quả: báo nhầm cao trên `*_benign_*` cần đọc là "mô hình tách được lành tính LLM khỏi lành tính CIC", không phải
  "sandbox làm hỏng lành tính". Muốn đo báo nhầm sạch cần lành tính gần CIC hơn.

## 6. Chất lượng

80 / 80 lượt `status = done`, `guest_damaged = 0`, `recovered_from_disk = 0`. Cần biết:

| Thư mục | Hash | Vấn đề | Ảnh hưởng |
|---|---|---|---|
| `mipsel_malware_nb` | `0199a9ee` | `sar_error`: sadf 12.7.9 không đọc được `sar.out` (máy IoT ghi bằng sysstat 12.7.5); `strace_cut_byte` 871 (đuôi strace là byte rỗng, đã cắt) | **Không có dòng sar** → bảng sar thư mục này 9 hash; strace / pcap đủ (11 679 cửa sổ strace) |
| `x86_benign_1vm` | `0906143b`, `e3bb0f01` / `66bac2af` | sar 118 / 112 dòng thay vì 120 (`quality`) | Thiếu vài giây cuối |
| `x86_malware_1vm` | `005d6aab` | sar 118 dòng | Như trên |

Khi chấm theo hash, nhớ hash `0199a9ee` thiếu nguồn sar (pipeline ghép 3 nguồn theo `Hash` sẽ bỏ hoặc để trống).

**Tốc độ máy chủ** (boot máy IoT, trung vị, so với lượt máy chủ rảnh cùng chip / số máy): ARM 27–32 s (rảnh 22–24),
MIPS 46 (30–38), MIPSEL 44 (33–41), x86 42 (37–41). Buổi sáng 29/10 chậm hơn lượt rảnh ~10–30 %. Lành tính và mã độc
cùng chip chạy liền nhau ở cùng tốc độ, nên so 2 nhóm trong 1 chip vẫn công bằng. Từ 31/10 mới biết máy IoT chậm ảnh
hưởng mạnh (nguyên nhân chính: Ubuntu chạy tiếp từ trạng thái tạm dừng của VMware) (D20, `docs/sandbox/05_compare_with_cic.md` mục 4c).

## 7. Chưa làm

- Chấm E9 trên thư mục này (Tâm).
- Sau bản xuất này, cấu hình chốt đã đổi (chưa xuất bản mới):
  - D18: DNS AAAA NODATA mọi chip (hết `sysntpd` hỏi DNS lặp, x86 DNS 0,165 → ~0), hàng xóm chỉ MIPS / MIPSEL (ARM
    bỏ), x86 1 máy.
  - D19: x86 tắt `sysntpd` trước khi đo.
  - D20: đo bằng \|Δlogit\| E9 kèm KS-D. Thước dựa vào chính E9, nên kết quả đánh giá E9 trên dữ liệu sandbox mới cần ghi
    hạn chế này.
  - Tập nên dùng: [`docs/sandbox/03_data_for_tam.md`](../../../../docs/sandbox/03_data_for_tam.md) mục 2.
- Chỉnh responder theo chip (RST / ACK / SYN, ICMP), mỗi lượt đổi 1 thứ, chưa chạy.
- Lượt chính trên bộ 300 / cả hàng đợi sau khi khớp.
- Không xuất ở đây (còn trên Ubuntu, số ở README thí nghiệm): x86 3 máy và 3 máy + hàng xóm buổi sáng (đối chiếu, không
  phải cấu hình chốt).

## 8. Tái lập

Khung giờ từng thư mục: `emu/sandbox/experiments/benign_part1_20261029/runs_20261029.txt`; chạy, phân tích, xuất:
mục "Tái lập" của [`benign_part1_20261029/README.md`](../../../../emu/sandbox/experiments/benign_part1_20261029/README.md).
Quyết định: `docs/DECISIONS.md` D7, D15, D16, D17 (bản xuất này); D18–D20 (sau bản xuất).
