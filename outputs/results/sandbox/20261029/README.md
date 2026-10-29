# Dữ liệu sandbox 29/10: lành tính + mã độc cùng khung giờ, cấu hình Phần I chốt (D17)

Cùng định dạng dataset gốc: `runs/<thư mục>/<chip>/{strace,sar,pcap}.parquet` (cột, cách chia cửa sổ như
`dataset/<chip>/`; nhãn `Hash`, `MalwareFamily`, `Arch`) kèm `{strace,sar,pcap}_time.parquet` (giờ từng dòng, cùng số
dòng / thứ tự). **Chỉ để đánh giá ngoài, không train và không trỏ `DATASET_ROOT` vào đây** (D16). **Không có hash test**
của `split_offline.json`.

Mỗi chip: 10 lành tính rồi 10 mã độc **chạy liền nhau, cùng cấu hình**, mỗi đợt 1 thư mục (D7). Danh sách lượt + cờ chất
lượng: `runs.csv`; `run.json` từng lượt: `run_json/<chip>/` (`kind` = `benign` / `sample`, `fake_net` ghi mạng, responder
và `neighbors` nếu bật; tên tập convert ở `convert.subset`). Khung giờ: `emu/sandbox/experiments/benign_part1_20261029/runs_20261029.txt`.

| Thư mục | Giờ 29/10 | Cấu hình | Họ |
|---|---|---|---|
| `arm_benign_nb` / `arm_malware_nb` | 10:38–10:53 / 10:53–11:07 | Im lặng + responder + máy hàng xóm, 2 máy / 60 s | Benign 10 / Mirai 10 |
| `mips_benign_nb` / `mips_malware_nb` | 11:07–11:19 / 11:19–11:31 | Như trên, 3 máy / 25 s | Benign 10 / Mirai 9, DarkNexus 1 |
| `mipsel_benign_nb` / `mipsel_malware_nb` | 11:31–11:44 / 11:44–11:56 | Như trên, 3 máy / 25 s | Benign 10 / Mirai 9, DarkNexus 1 |
| `x86_benign_1vm` / `x86_malware_1vm` | 13:56–14:26 / 14:26–14:56 | Im lặng + responder, **1 máy, không hàng xóm** | Benign 10 / Mirai 9, DarkNexus 1 |

Chung: QEMU 6.2 / tshark 3.6, 8 vCPU, không realtime. 80 / 80 lượt `done`; 4 lượt sar thiếu dòng (cột `quality`).

## Lành tính

- Chương trình claude-haiku-5-5 tự build (`emu/sandbox/benign/`), 1 chương trình / tác vụ IoT / chip (10 tác vụ của
  `benign/prompt.md`). Build lại ra **đúng sha256 cũ** → cùng hash với `../20261027/benign/model-claude-haiku-5-5`
  (cô lập) và `…+inetsim` (ARM / MIPS / MIPSEL; x86 chỉ có cô lập). Hash → chương trình / tác vụ:
  `emu/sandbox/experiments/benign_part1_20261029/manifest_20261029.tsv`, danh sách `benign40.txt`.
- Lành tính gốc của CIC (GPT-4.1-mini) không công bố → không chạy được.

## Mã độc

10 hash / chip phân tầng theo họ, cùng hash với dataset: ARM / MIPS / MIPSEL từ 99 hash đã so cặp (`malware30.txt`),
x86 10 / 20 hash của bộ 160 (`malware_x86_10.txt`).

## Độ giống dataset (KS-D TB strace / sar / pcap, cùng hash)

| Chip | Mã độc so với dataset cùng hash | Lành tính so với Benign dataset (train + val) |
|---|---|---|
| ARM | 0,048 / 0,157 / 0,199 | 0,075 / 0,060 / 0,445 |
| MIPS | 0,087 / 0,262 / 0,247 | 0,080 / 0,078 / 0,380 |
| MIPSEL | 0,057 / 0,311 / 0,245 | 0,078 / 0,089 / 0,353 |
| x86 | 0,028 / 0,289 / 0,246 | 0,075 / 0,092 / 0,345 |

strace / sar của lành tính cách Benign dataset gần như **như nhau ở cô lập, INetSim và Phần I** → lệch do chương trình
LLM, không do môi trường. Chi tiết: `emu/sandbox/experiments/benign_part1_20261029/README.md`, `benign_compare.md`.

Không xuất ở đây (còn trên Ubuntu, số trong README thí nghiệm): x86 3 máy và 3 máy + hàng xóm của đợt sáng (không phải
cấu hình chốt).
