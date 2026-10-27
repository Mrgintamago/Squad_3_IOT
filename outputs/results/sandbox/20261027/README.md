# Dữ liệu sandbox 27/10 cho pipeline mô hình

Cùng định dạng dataset gốc: mỗi thư mục con của `lan/` và `lanh_tinh/` có `<chip>/{strace,sar,pcap}.parquet` (cột, cách
chia cửa sổ như `dataset/<chip>/`; nhãn `Hash`, `MalwareFamily`, `Arch`). Muốn chạy pipeline trên 1 lần chạy: trỏ
`DATASET_ROOT` vào thư mục đó. Cách thu và độ giống dataset: `docs/sandbox/05_so_voi_cic.md`,
`emu/sandbox/experiments/bao_cao_so_dataset_20261027.md`.

## 1. Mẫu mã độc: `lan/` (10 hash / chip, cùng hash với dataset)

Hash: `emu/sandbox/experiments/responder_20261027/hashes10_4chip.txt`. Mỗi thư mục = 1 lần chạy (28 lần, 280 lượt), mỗi hash 1 lượt.
Danh sách lượt: `lan_chay.csv` (thư mục, chip, hash, lượt, giờ, tập convert, QEMU); `run.json` từng lượt: `run_json/<chip>/`
(thông số mạng + responder trong `fake_net`, phần cứng, tải máy chủ, bản code trong `provenance.code_sync`).

| Thư mục | Cấu hình | Ghi chú |
|---|---|---|
| `arm_K3_chot`, `arm_K3_lap1`, `arm_K3_lap2` | **ARM tốt nhất**: im lặng + responder RST 5 % · SYN-ACK 2 % · ICMP 5 %; 2 máy / 60 s; QEMU 6.2 | 3 lần chạy y nguyên → đo được nhiễu chạy lại |
| `arm_K2` | ARM, RST 11 % | Trước K‴ |
| `arm_dot1` | ARM, SYN-ACK 0,5 % | Đợt 1: ACK khớp nhưng ít syscall hơn |
| `mips_K4` | **MIPS tốt nhất**: RST 4,4 % · SYN-ACK 0,2 % · ICMP 5 %; 3 máy / 25 s | pcap tốt nhất |
| `mips_K2_chot`, `mips_K2_lap1`, `mips_K2_lap2` | MIPS, ICMP 0,3 % | 3 lần chạy y nguyên (nhiễu ±20 % `sendto`) |
| `mips_dot1` | MIPS, ICMP 12 % | Đợt 1 |
| `mipsel_lan1` | **MIPSEL**: RST 4,8 % · ICMP 5 % (suy theo MIPS); 3 máy / 25 s | Lần đầu, strace khớp tới từng hash |
| `mipsel_dot1` | MIPSEL, RST 1,5 % | Đợt 1: `recvfrom` khớp hơn, cờ RST / ACK tụt |
| `x86_dot1_1may` | **x86**: RST 5 % · SYN-ACK 2 % · ICMP 2 %; **1 máy** | strace KS-D 0,017 |
| `x86_lan1_3may` | x86 như trên, 3 máy | Máy IoT x86 chậm: ~½ dataset |

Các lần chạy đối chiếu / trung gian trong ngày (cùng 10 hash ARM / MIPS; thứ tự và kết quả:
`emu/sandbox/experiments/bao_cao_so_dataset_20261027.md`):

| Thư mục | Cấu hình |
|---|---|
| `arm_R1_im_lang_q82`, `mips_R1_3may_q82` | Mạng im lặng (chưa responder), QEMU 8.2 |
| `arm_R2_co_lap_q82` | Cô lập (không ai trả lời), QEMU 8.2 |
| `mips_R3_1may_q82` | Im lặng, QEMU 8.2, MIPS 1 máy |
| `arm_A_q62`, `mips_A_q62`, `mips_A_1may` | Im lặng, QEMU 6.2 (A/B phiên bản) |
| `arm_K`, `mips_K`, `mips_K_1may` | + responder hiệu chỉnh theo sar (trả lời quá tay, bỏ DNS 72 % ở MIPS) + tshark 3.6 |
| `arm_Kp`, `mips_Kp`, `mips_Kp_1may` | Hạ tỉ lệ theo `recvfrom` (K′) |
| `mips_K3_2may` | Cấu hình K″ (chốt MIPS lúc đó), 2 máy |

Hash `ed6baf48…` (MIPS, Generic) hay phá máy IoT (strace cụt, sar hỏng ở nhiều lượt) — cờ trong `run.json`.

## 2. Lành tính: `lanh_tinh/` (25–26/10, chương trình tự build, toàn bộ nhãn Benign)

| Thư mục | Mạng | Hash / chip (ARM, MIPS, MIPSEL, x86) |
|---|---|---|
| `model-claude-haiku-5-5` | Cô lập (đợt đêm 25/10, có bộ đọc realtime) | 46, 34, 34, 34 |
| `model-llm-handwritten` | Cô lập | 4, 4, 4, 4 |
| `model-llm-prompted` | Cô lập | 7, 7, 7, 7 |
| `model-claude-haiku-5-5+inetsim` | INetSim | 27, 24, 21, 1 |
| `model-gpt-5.6-luna+inetsim` | INetSim | 20, 20, 20, 5 |
| `model-llm-handwritten+inetsim` | INetSim | 4, 4, 4, 2 |
| `model-llm-prompted+inetsim` | INetSim | 7, 7, 7, 2 |

Chỉ có features (bản kéo về laptop 26/10 07:24); log thô và `run.json` các lượt này đã xoá trên Ubuntu khi gỡ chức năng
lành tính (27/10). Cấu hình lúc đó khác hiện tại: QEMU 8.2, 4 máy / chip, mạng cô lập hoặc INetSim (chưa có responder).

**Báo sai:** E9 báo động **100 %** lượt lành tính sandbox (cô lập 180 / 180, INetSim 20 / 20), đoán gần như mọi thứ là
Mirai (`docs/journal/quang.md`, 25–26/10). Câu "không đo được báo nhầm" trong tài liệu chỉ đúng với Phần I hiện tại (từ
27/10 chỉ chạy mã độc).

## 3. Mô hình chấm sẵn

`emu/sandbox/experiments/cham_mo_hinh_20261027/cham_e9.py` đã chạy E9 trên cùng hash ở dataset và sandbox (các lần chạy
`arm_K3_lap2`, `mips_K4`, `mipsel_lan1`, `x86_lan1_3may`, `x86_dot1_1may` + đối chứng chưa responder): coi là mã độc
100 % lần chấm ở cả hai; đoán cùng họ strace 93–100 %, sar 71–85 %, pcap 71–90 %. Từng lần chấm:
`cham_e9_chi_tiet.csv`. Độ lệch từng cột (KS-D, để xếp hạng theo độ quan trọng): `responder_20261027/dist_*.md`,
`lap_lai_*.md`, `bang_so_20261027.md`.

## 4. Số máy IoT (D13 / D14)

D13 đã được thay bằng D14: số máy theo chip như CIC (ARM 2, chip khác 3), trần tính động. x86 1 máy **đang thử**, chưa
chốt; xác nhận (đợt 2 + bộ 300 hash) thì ghi quyết định mới.
