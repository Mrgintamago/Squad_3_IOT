# Đợt lành tính + mã độc cùng khung giờ, cấu hình Phần I (29/10 10:38–12:58, x86 chạy lại 13:56–14:56)

Yêu cầu của Tâm (báo nhầm E9 `mirai` trên lành tính): chạy lành tính LLM dưới cấu hình Phần I, cùng khung giờ với một đợt
mã độc, mỗi đợt 1 tập riêng (D7), điều kiện ghi trong `run.json`. Lành tính gốc của CIC (GPT-4.1-mini) không công bố nên
không chạy được 80 hash `t6_benign_cic_train_val.txt`.

Cấu hình: im lặng + responder + máy hàng xóm (lượt 2, `inbound_packets_20261028/` mục 6), QEMU 6.2 / tshark 3.6, 8 vCPU.
130/130 lượt đạt, 0 hash test. `run_batch.sh` (mỗi chip: lành tính rồi mã độc liền nhau; convert 1 lần cuối).

| Bước | Chip | Lượt | Tập |
|---|---|---|---|
| 1–3 | ARM / MIPS / MIPSEL | 10 lành tính + 10 mã độc mỗi chip | `_model-claude-haiku-5-5+silent+resp-…+nb-…+q62+hw8x{2,3}` / `_silent+resp-…+nb-…+q62+hw8x{2,3}` |
| 4 | x86 | 20 mã độc, 3 máy, không hàng xóm (đối chứng) | `_silent+resp-ba7666+q62+hw8x3` |
| 5 | x86 | 10 lành tính + 20 mã độc, 3 máy + hàng xóm | `_model-…+nb-51d0e4+q62+hw8x3` / `_silent+resp-ba7666+nb-51d0e4+q62+hw8x3` |
| 6 | x86 | **Chạy lại đúng cấu hình chốt** (`run_x86.sh`): 10 lành tính + 10 mã độc (`malware_x86_10.txt`), 1 máy, không hàng xóm | `_model-claude-haiku-5-5+silent+resp-ba7666+q62+hw8x1` / `_silent+resp-ba7666+q62+hw8x1` |

Xuất cho Tâm (cấu hình chốt, bước 1–3 và 6, 80 lượt): `outputs/results/sandbox/20261029/`; khung giờ `runs_20261029.txt`.

## Chọn mẫu

- **Lành tính** (`pick_benign.py` → `benign40.txt`): 1 chương trình claude-haiku-5-5 / tác vụ IoT (10 tác vụ của
  `benign/prompt.md`) / chip. ARM / MIPS / MIPSEL: cả 10 đã chạy ở lượt cô lập và INetSim 24–26/10; x86 chỉ có lượt cô lập.
- `benign/build.sh` build lại ra **đúng sha256 cũ 257/257** (`manifest_20261029.tsv`) → ánh xạ hash → chương trình khôi
  phục được, ghép cặp theo hash với lượt 24–26/10.
- **Mã độc** (`pick_subset.py`): 10 / chip từ 99 hash đã so cặp (bộ 160, lượt hàng xóm 1, 2) → `malware30.txt`; x86 20
  hash của bộ 160 → `malware_x86_20.txt`. Giữ tỉ lệ họ.

## Kết quả

KS-D TB strace / sar / pcap so với dataset cùng hash (`analyze.sh`), cùng hash ở mọi cột.

**Mã độc ARM–MIPSEL, lặp lại lượt 2 (đêm) vào ban ngày, cùng cấu hình, 10 hash / chip:**

| Chip | Lượt 2 (đêm 29/10) | Đợt này (ngày 29/10) |
|---|---|---|
| ARM | 0,032 / 0,128 / 0,195 | 0,048 / 0,157 / 0,199 |
| MIPS | 0,076 / 0,236 / 0,288 | 0,087 / 0,262 / 0,247 |
| MIPSEL | 0,024 / 0,268 / 0,266 | 0,057 / 0,311 / 0,245 |

Chênh 0,01–0,04: mức nhiễu chạy lại với 10 hash. pcap ổn định / tốt hơn chút; strace MIPSEL nhích lên nhiều nhất. Convert
giữ lượt mới nhất của mỗi hash trong tập → 30 hash này trong tập `+nb-` nay là lượt ban ngày.

**x86, 20 hash:**

| | KS-D strace / sar / pcap | cửa sổ pcap / hash (ds 129,6) | rxpck gói/s (ds 6,67) | syn % (ds 58) |
|---|---|---|---|---|
| Bộ 160: 1 máy | 0,015 / 0,245 / 0,228 | — | — | — |
| 3 máy | 0,020 / 0,299 / 0,238 | 40 | 0,86 | 48 |
| 3 máy + hàng xóm (p 0,944) | 0,020 / 0,238 / **0,393** | **318** | **23,7** | **79** |

- 3 máy kém 1 máy ở cả 3 bảng → x86 giữ 1 máy.
- Hàng xóm x86 **vượt xa** dataset: gói nhận gấp 3,5, cửa sổ pcap gấp 2,5, TTL / Header_Length / syn lệch nặng.
  `pcap_sources.py`: một máy quét mạnh (3 238 SYN / lượt) chép sang 2 máy kia với p 0,944 → chiếm hết pcap. Không có vòng
  chép lại (bản chép mang IP nguồn máy khác, bị lọc). p x86 đo từ dataset nhưng tải tự gửi của x86 sandbox khác hẳn
  (strace chỉ ~1/3 dataset) nên không dùng được → x86 **không bật hàng xóm**, 1 máy như bộ 160.
- Hệ quả: 10 lành tính x86 buổi sáng ở điều kiện 3 máy + hàng xóm → **chạy lại 13:56–14:56 đúng cấu hình chốt** (bước 6).

**x86 chạy lại, 1 máy không hàng xóm, 10 hash** (cùng 10 hash ở mọi cột):

| | KS-D strace / sar / pcap | cửa sổ strace / hash (ds 32 172) | `recvfrom` / hash (ds 236) |
|---|---|---|---|
| Bộ 160 1 máy (28/10 02:42) | 0,017 / 0,263 / 0,235 | 24 306 | 236 |
| 3 máy (sáng) | 0,017 / 0,306 / 0,250 | 11 004 | 0 |
| 3 máy + hàng xóm (sáng) | 0,014 / 0,257 / 0,364 | 12 178 | 6 |
| **1 máy (chạy lại 14:26)** | 0,028 / 0,289 / 0,246 | 14 630 | 170 |

Chạy lại 1 máy chênh bộ 160 0,01–0,03 (mức nhiễu chạy lại 10 hash); sar / pcap vẫn hơn 3 máy, `recvfrom` gần dataset
(3 máy gần như 0). Lượng strace x86 dao động mạnh giữa các lượt (14,6k vs 24,3k cửa sổ / hash, cùng cấu hình).

**Lành tính** (`benign_compare.py` → `benign_compare.md`): cùng 10 hash / chip ở 3 điều kiện, so với lớp Benign của dataset
(hash train + val). KS-D TB trên mọi cột số (cột 0 kéo trung bình xuống; xem cột lệch nhất trong file):

| Chip | strace cô lập / INetSim / Phần I | sar | pcap |
|---|---|---|---|
| ARM | 0,073 / 0,074 / 0,075 | 0,062 / 0,061 / 0,060 | 0,330 / 0,418 / 0,445 |
| MIPS | 0,077 / 0,079 / 0,080 | 0,073 / 0,076 / 0,078 | 0,263 / 0,367 / 0,380 |
| MIPSEL | 0,075 / 0,077 / 0,078 | 0,079 / 0,088 / 0,089 | 0,267 / 0,344 / 0,353 |
| x86 (1 máy, chạy lại) | 0,071 / — / 0,075 | 0,102 / — / 0,092 | 0,278 / — / 0,345 |

x86 3 máy + hàng xóm (sáng): 0,075 / 0,089 / 0,392 → 1 máy kéo pcap về gần cô lập hơn, strace / sar như nhau.

- **strace / sar của lành tính cách Benign dataset gần như như nhau ở cả 3 điều kiện**; các cột lệch nhất giống nhau
  (`Call_sendto`, `Call_socket`, `Call_close` KS-D 0,6–0,77; sar `memory.commit`, `queue.ldavg-*`) → lệch do **chương
  trình** (LLM khác, nhiều mạng hơn lành tính CIC), không do môi trường. Có mạng (INetSim / Phần I) thì pcap xa hơn cô
  lập (chương trình kết nối được, có HTTP / ACK).
- Báo nhầm E9: Tâm chấm (Phần I chưa vào mô hình). Số trên gợi ý: nếu báo nhầm ở Phần I gần cô lập / INetSim thì nguồn là
  chương trình LLM.

## Nhận xét so dataset

Mã độc cùng hash (`dist_malware30_day.md`, `dist_x86_rerun.md`), cấu hình chốt, 10 hash / chip:

| | ARM sb / ds | MIPS sb / ds | MIPSEL sb / ds | x86 sb / ds |
|---|---|---|---|---|
| KS-D strace / sar / pcap | 0,048 / 0,157 / 0,199 | 0,087 / 0,262 / 0,247 | 0,057 / 0,311 / 0,245 | 0,028 / 0,289 / 0,246 |
| strace ✅ / ⚠️ / ❌ (15 đặc trưng) | 12 / 2 / 1 | 11 / 3 / 1 | 13 / 2 / 0 | 13 / 2 / 0 |
| cửa sổ strace / hash | 3 545 / 5 774 | 4 317 / 5 339 | 13 728 / 26 538 | 14 630 / 32 172 |
| `sendto` / hash | 8 769 / 20 130 | 11 761 / 21 955 | 18 853 / 29 400 | 3 617 / 9 483 |
| `recvfrom` / hash | 893 / 593 | 458 / 216 | 704 / 220 | 170 / 236 |
| rxpck card mạng (gói/s) | 0,90 / 3,74 | 7,02 / 17,21 | 8,94 / 14,59 | 1,10 / 8,32 |
| txpck card mạng (gói/s) | 4,49 / 9,62 | 6,48 / 15,36 | 8,93 / 18,23 | 3,00 / 4,85 |
| syn | 0,786 / 0,691 | 0,860 / 0,660 | 0,882 / 0,706 | 0,530 / 0,615 |
| rst | 0,039 / 0,057 | 0,021 / 0,103 | 0,015 / 0,079 | 0,124 / 0,082 |
| ack | 0,141 / 0,079 | 0,022 / 0,098 | 0,016 / 0,077 | 0,140 / 0,081 |
| ICMP | 0,024 / 0,052 | 0,019 / 0,076 | 0,021 / 0,063 | 0,042 / 0,058 |
| DNS | 0,003 / 0,013 | 0,067 / 0,027 | 0,055 / 0,030 | **0,165 / 0,002** |
| TTL | 64,6 / 67,2 | 63,8 / 66,5 | 63,7 / 66,6 | 64,7 / 65,5 |

- **strace** gần dataset nhất: hình dạng khớp (hầu hết ✅), nhưng ít việc hơn (cửa sổ 0,45–0,8, `sendto` 0,4–0,6
  dataset) và `recvfrom` gấp 1,5–3 (trừ x86): responder trả lời đủ để mã độc đọc, nhưng mã độc gửi ít hơn.
- **sar**: lệch chính là gói mạng, nhận / gửi ~½ dataset; hàng xóm đã kéo MIPS / MIPSEL rxpck từ ~1 lên 7–9 gói/s.
  `proc`, `paging.fault` ❌ ở cả 4 chip. MIPSEL sar chỉ 9 hash (`0199a9ee` sadf không đọc được `sar.out`).
- **pcap**: thiếu gói trả lời của Internet thật → SYN chiếm phần lớn, TTL thấp hơn ~2–3, ICMP thấp. RST / ACK lệch
  ngược chiều theo chip: MIPS / MIPSEL thấp ~4–5 lần, ARM / x86 ACK gấp ~1,8 → chỉnh responder riêng từng chip.
- **x86 DNS 0,165 vs 0,002** (28/10 0,149): lệch lớn nhất còn lại của x86. Giả thuyết chưa kiểm: phân giải được nhưng
  kết nối tới IP đó không ai trả lời → phân giải lại liên tục.

Lành tính so cả lớp Benign (`benign_compare.md`): KS-D TB thấp chỉ vì nhiều cột luôn 0 ở cả 2 phía; cột lệch nhất:

- strace `Call_sendto` / `socket` / `close` / `setsockopt` / `fcntl64` 0,55–0,77 ở cả cô lập / INetSim / Phần I →
  chương trình LLM dùng mạng nhiều hơn lành tính CIC.
- sar `memory.commit` / `anonpg` / `pgtbl`, `queue.ldavg-*` 0,7–0,97, cũng có ở cô lập. Môi trường làm xấu thêm: MIPS
  `memory.kstack` 0,13 → 0,72, MIPSEL `ldavg-5` 0,56 → 0,83. x86 `cpu-frequency` 1,00 ở mọi điều kiện (nghi do giả
  lập, chưa kiểm).
- pcap cô lập 0,26–0,33 → Phần I 0,35–0,45: có mạng thì chương trình kết nối được, nhiều TCP / ACK (ARM `ack` 0,01 →
  0,93). `DHCP` luôn trong nhóm lệch nhất (giả thuyết: pcap lành tính CIC chủ yếu gói nền, của mình chủ yếu TCP do
  chương trình).
- → báo nhầm của E9 trên lành tính Phần I không đổ được cho môi trường; muốn đo báo nhầm sạch cần lành tính gần CIC hơn.

## Tái lập

```
python -I -X utf8 pick_benign.py manifest_20261029.tsv > benign40.txt
python -I -X utf8 ../set300_20261027/pick_subset.py <99 hash so cặp> 10 > malware30.txt
tmux new -d -s sbxrun 'bash run_batch.sh'                                     # trên Ubuntu
bash ../responder_20261027/analyze.sh <tmp> 2026-10-29T10:30 Squad_3_IOC/emu/sandbox/experiments/benign_part1_20261029/malware30.txt
python -I -X utf8 benign_compare.py <features _model-claude-haiku-5-5+silent… kéo về> > benign_compare.md
tmux new -d -s sbxrun 'bash run_x86.sh'                                       # x86 chạy lại, trên Ubuntu
INDEX=index_x86_rerun.jsonl bash ../responder_20261027/analyze.sh <tmp>         # → dist_x86_rerun.md
INDEX=index_malware30_day.jsonl bash ../responder_20261027/analyze.sh <tmp>     # → dist_malware30_day.md
# index_20261029.jsonl = export_runs.py sample benign, từ 29/10 10:30, bỏ hash test
python -I -X utf8 ../responder_20261027/export_for_tam.py <tmp> runs_20261029.txt ../../../../outputs/results/sandbox/20261029 "arm|benign_nb=arm_benign_nb" …
```
