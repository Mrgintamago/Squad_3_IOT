# Dữ liệu sandbox 27/10 cho pipeline mô hình

Cùng định dạng dataset gốc: mỗi thư mục con của `runs/` và `benign/` có `<chip>/{strace,sar,pcap}.parquet` (cột, cách
chia cửa sổ như `dataset/<chip>/`; nhãn `Hash`, `MalwareFamily`, `Arch`). **Chỉ để đánh giá ngoài, không train và không
trỏ `DATASET_ROOT` vào đây** (D16); chấm bằng mô hình đã train như `emu/sandbox/experiments/model_scoring_20261027/`
(bỏ hash test của `split_offline.json`). Cách thu và độ giống dataset: `docs/sandbox/05_compare_with_cic.md`,
`emu/sandbox/experiments/dataset_comparison_20261027.md`.

## 1. Mẫu mã độc: `runs/` (≤ 10 hash / chip, cùng hash với dataset, không hash test)

Hash: `emu/sandbox/experiments/responder_20261027/hashes10_4chip.txt` (riêng `*_set160*`: 40 hash / chip phân tầng,
`emu/sandbox/experiments/set300_20261027/hashes160.txt`, chạy đêm 28/10). Mỗi thư mục = 1 lần chạy (36 lần, 407 lượt), mỗi hash 1 lượt.
**Không có hash test** của mô hình (`split_offline.json`, D16): 73 lượt hash test đã bỏ khỏi `runs/`, `runs.csv`,
`run_json/`, `merged/` (bản gốc còn trên Ubuntu). Số KS-D ở cột "Ghi chú" dưới đây là bản cũ còn tính hash test, trừ các
dòng bộ 160; số mới: `emu/sandbox/experiments/dataset_comparison_20261027.md` mục 3.
Danh sách lượt: `runs.csv` (thư mục, chip, hash, lượt, giờ, tập convert, QEMU + cờ chất lượng từ `run.json`:
`status`, `guest_damaged`, `recovered_from_disk`, `strace_cut_byte`, `sar_error`, số cửa sổ / dòng, `quality`, `t_exec_host`);
`run.json` từng lượt: `run_json/<chip>/`. Giờ từng dòng (đo độ trễ phát hiện, dataset không có): `<chip>/{strace,sar,pcap}_time.parquet`
cạnh bảng đặc trưng, cùng số dòng / thứ tự — cột `t` (giây kể từ lúc chạy mẫu), pcap thêm `t_host`
(`docs/sandbox/03_data_for_tam.md` mục 7)
(thông số mạng + responder trong `fake_net`, phần cứng, tải máy chủ, bản code trong `provenance.code_sync`).

| Thư mục | Cấu hình | Ghi chú |
|---|---|---|
| `arm_K3_final`, `arm_K3_rep1`, `arm_K3_rep2` | **ARM tốt nhất**: im lặng + responder RST 5 % · SYN-ACK 2 % · ICMP 5 %; 2 máy / 60 s; QEMU 6.2 | 3 lần chạy y nguyên → đo được nhiễu chạy lại |
| `arm_K2` | ARM, RST 11 % | Trước K‴ |
| `arm_batch1` | ARM, SYN-ACK 0,5 % | Đợt 1: ACK khớp nhưng ít syscall hơn |
| `mips_K4` | **MIPS tốt nhất**: RST 4,4 % · SYN-ACK 0,2 % · ICMP 5 %; 3 máy / 25 s | pcap tốt nhất |
| `mips_K2_final`, `mips_K2_rep1`, `mips_K2_rep2` | MIPS, ICMP 0,3 % | 3 lần chạy y nguyên (nhiễu ±20 % `sendto`) |
| `mips_batch1` | MIPS, ICMP 12 % | Đợt 1 |
| `mipsel_round1` | **MIPSEL**: RST 4,8 % · ICMP 5 % (suy theo MIPS); 3 máy / 25 s | Lần đầu, strace khớp tới từng hash |
| `mipsel_batch1` | MIPSEL, RST 1,5 % | Đợt 1: `recvfrom` khớp hơn, cờ RST / ACK tụt |
| `x86_batch1_1vm` | **x86**: RST 5 % · SYN-ACK 2 % · ICMP 2 %; **1 máy** | strace KS-D 0,017 |
| `x86_round1_3vm` | x86 như trên, 3 máy | Máy IoT x86 chậm: ~½ dataset |
| `arm_batch2` | ARM, SYN-ACK 1 % | Đợt 2: ACK 11 vs 8 % (K‴ 19 %), pcap KS-D 0,198 (K‴ 0,175–0,186) |
| `mips_batch2` | MIPS, ICMP 12 % (chạy lại đợt 1) | pcap 0,195 (đợt 1 0,201, K⁗ 0,212) |
| `mipsel_batch2` | MIPSEL, RST 3 % | strace 0,017 (tốt nhất MIPSEL) |
| `x86_batch2_1vm` | x86, ICMP 15 %, 1 máy | strace 0,014, pcap 0,233 (tốt nhất x86) |
| `arm_set160` | **Bộ 160**, ARM K‴ (như `arm_K3_final`), 31 hash | KS-D 0,126 / 0,113 / 0,173; hash `043794c7` strace gấp 15,6 dataset (bỏ nó: 0,030 / 0,108 / 0,179) |
| `mips_set160` | Bộ 160, MIPS K⁗ (như `mips_K4`), 37 hash | 0,038 / 0,243 / 0,191 |
| `mipsel_set160` | Bộ 160, MIPSEL RST 3 % (như `mipsel_batch2`), 31 hash | 0,022 / 0,251 / 0,196 |
| `x86_set160_1vm` | Bộ 160, x86 ICMP 15 % 1 máy (như `x86_batch2_1vm`), 33 hash | 0,015 / 0,216 / 0,199 |

Các lần chạy đối chiếu / trung gian trong ngày (cùng 10 hash ARM / MIPS; thứ tự và kết quả:
`emu/sandbox/experiments/dataset_comparison_20261027.md`):

| Thư mục | Cấu hình |
|---|---|
| `arm_R1_silent_q82`, `mips_R1_3vm_q82` | Mạng im lặng (chưa responder), QEMU 8.2 |
| `arm_R2_isolated_q82` | Cô lập (không ai trả lời), QEMU 8.2 |
| `mips_R3_1vm_q82` | Im lặng, QEMU 8.2, MIPS 1 máy |
| `arm_A_q62`, `mips_A_q62`, `mips_A_1vm` | Im lặng, QEMU 6.2 (A/B phiên bản) |
| `arm_K`, `mips_K`, `mips_K_1vm` | + responder hiệu chỉnh theo sar (trả lời quá tay, bỏ DNS 72 % ở MIPS) + tshark 3.6 |
| `arm_Kp`, `mips_Kp`, `mips_Kp_1vm` | Hạ tỉ lệ theo `recvfrom` (K′) |
| `mips_K3_2vm` | Cấu hình K″ (chốt MIPS lúc đó), 2 máy |

Hash `ed6baf48…` (MIPS, Generic) hay phá máy IoT (strace cụt, sar hỏng ở nhiều lượt) — cờ trong `run.json`.

## 2. Lành tính: `benign/` (25–26/10, chương trình tự build, toàn bộ nhãn Benign)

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

**Báo sai:** E9 `mirai`, luật "nguồn nào trước" (Tâm đo lại 28/10) báo động **331 / 367 (90 %)** lượt lành tính trong
`benign/`: cô lập 190 / 192 (99 %), INetSim 141 / 175 (81 %); trên lành tính validation của CIC chỉ 14 / 1.491
(0,94 %). Con số "100 %" ghi trước đây (cô lập 180 / 180, INetSim 20 / 20) chỉ đúng với đợt 25/10 (`docs/journal/quang.md`). Câu "không đo được báo nhầm" trong tài liệu đúng với Phần I 27–28/10 (chỉ
chạy mã độc). 29/10 có 1 đợt lành tính nhỏ dưới cấu hình Phần I, cùng hash với `benign/` ở đây
(`emu/sandbox/experiments/benign_part1_20261029/`, chưa xuất vào thư mục này).

## 3. Mô hình chấm sẵn

`emu/sandbox/experiments/model_scoring_20261027/score_e9.py` đã chạy E9 trên cùng hash ở dataset và sandbox (các lần chạy
`arm_K3_rep2`, `mips_K4`, `mipsel_round1`, `x86_round1_3vm`, `x86_batch1_1vm`, đợt 2 + đối chứng chưa responder, bộ 160),
bỏ hash test của mô hình (D16):
- `malfam` (không có lớp Benign → luôn gọi là mã độc, chỉ so họ): cùng họ strace 93–100 %, sar 68–86 %, pcap 71–91 %.
- `mirai` (hash Mirai): sandbox gọi là Mirai strace 100 %, sar 81–100 %, pcap 82–96 % (dataset 100 %); bộ 160 strace
  100 %, sar 85–100 %, pcap 78–89 % (dataset 94–100 %).

Từng lần chấm: `score_e9_detail.csv`, `score_e9_detail_mirai.csv`. Độ lệch từng cột (KS-D, để xếp hạng theo độ quan trọng): `responder_20261027/dist_*.md`,
`repeatability_*.md`, `numbers_table_20261027.md`.

## 4. Số máy IoT (D13 / D14)

D13 đã được thay bằng D14: số máy theo chip như CIC (ARM 2, chip khác 3), trần tính động. x86 1 máy **đang thử**, chưa
chốt; xác nhận (đợt 2 + bộ 300 hash) thì ghi quyết định mới.

## 5. Tập gộp trên Ubuntu: `merged/`

Bản sao `~/sandbox_var/features/` (28/10 00:10): mỗi tập `<tên tập>/<chip>/{strace,sar,pcap}.parquet` gộp mọi lượt cùng cấu
hình, đúng như `sandbox convert` tạo trên Ubuntu (34 tập, 23 MB, 25/10 → 27/10). Tên tập
`_[silent|inetsim][+resp-<6 hex>][+rt][+q62]+hw<vCPU>x<số máy>`: `resp-<hex>` là mã thông số responder của chip đó,
`rt` là lượt có bộ đọc realtime, `selftest` là lượt tự kiểm. `merged.csv` liệt kê từng tập theo chip: số lượt, loại
lượt, khung giờ và thông số responder (đọc từ `run.json`). Thư mục `runs/` ở trên là các lần chạy đã tách theo giờ, nên
dùng `runs/` khi muốn đúng 1 lần chạy. Đã bỏ dòng của hash test (139 lượt ở 28 cặp tập / chip; cột `run` đã trừ).
