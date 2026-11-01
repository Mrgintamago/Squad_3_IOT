# Mô hình E9 (train trên dataset gốc) có nhìn dữ liệu sandbox như dataset không? (27/10)

Mục đích Phần I: dữ liệu sandbox giống dataset để **mô hình train trên dataset** nhận ra được. Phép thử trực tiếp: cho
chính mô hình chấm **cùng hash** ở dataset và ở sandbox, so kết luận.

## Cách làm

`score_e9.py`: dùng nguyên code của Tâm (`src/realtime`: `replay.Scorer`, `stream_features.SourceState` / `Assembler`,
lưới tầm `stream_policy.GRIDS`), không sửa gì. Mỗi lần chạy, mỗi nguồn strace / sar / pcap: đẩy dòng theo thứ tự, chấm ở
từng tầm như pipeline sống. So từng (hash, nguồn, tầm): mô hình có ra cùng kết luận không, chênh π. Lần chạy đem chấm:
`scoring_runs.txt`.

| Mô hình | Lớp | Đo được gì | Kết quả |
|---|---|---|---|
| `bundle_malfam.pkl` (mặc định) | Mirai / DarkNexus / Gafgyt / Generic — **không có Benign** (`src/offline/data.py`: train chỉ dòng mã độc) | Chỉ "đoán **cùng họ** với dataset". Không đo được "nhận ra mã độc": mọi đầu vào, kể cả lành tính, đều bị gọi là mã độc | `score_e9.md`, `score_e9_detail.csv` |
| `bundle_mirai.pkl` (`--task mirai`) | Benign / Mirai | "Gọi là **Mirai**" trên hash nhãn Mirai, sandbox vs dataset | `score_e9_mirai.md`, `score_e9_detail_mirai.csv` |

```
python -I -X utf8 score_e9.py <thư mục kéo về như analyze.sh> scoring_runs.txt > score_e9.md
python -I -X utf8 score_e9.py <thư mục kéo về như analyze.sh> scoring_runs.txt --task mirai > score_e9_mirai.md
```

**Bỏ hash test** của `split_offline.json` ở cả 2 phía (D16: test chỉ mở 1 lần, đã mở 22/10 → sandbox không nhìn lại).
27/10: 40 hash (10 / chip) − 7 test = 33 (25 train, 8 val; Mirai 5–7 / chip). So theo cặp cùng hash nên hash mô hình
đã thấy lúc train vẫn so được; báo tách train / val.

## Kết quả

Mọi tầm, cấu hình tốt nhất từng chip (ARM chốt K‴, MIPS K⁗, MIPSEL lần 1 / đợt 2, x86 1 máy đợt 1 / đợt 2), không hash test:

| | strace | sar | pcap |
|---|---|---|---|
| malfam: đoán **cùng họ** với dataset — ARM | 100 % | 86 % | 88–91 % |
| — MIPS | 93 % | 78–79 % | 71 % |
| — MIPSEL | 100 % | 80 % | 85 % |
| — x86 1 máy | 98 % | 68 % | 77 % |
| mirai, hash Mirai: gọi là Mirai, sandbox (dataset 100 %) — ARM | 100 % | 100 % | 92–96 % |
| — MIPS | 100 % | 93–96 % | 83–85 % |
| — MIPSEL | 100 % | 81–97 % | 82–86 % |
| — x86 1 máy | 100 % | 83–90 % | 82–83 % |

- **strace**: mô hình ra cùng kết luận như dataset gần như mọi lúc (cùng họ 93–100 %, gọi đúng Mirai 100 %).
- **sar / pcap**: tụt ở MIPS và x86, đúng những chỗ phân phối còn lệch (`responder_20261027/numbers_table_20261027.md`). Ở
  tầm cuối, sandbox vẫn gọi Mirai 83–100 % số hash.
- Responder giúp phát hiện Mirai trên MIPS: so với lần chưa có responder (R1), sar 80 → 93–96 %, pcap 78 → 83–85 %. ARM
  pcap không đổi (96 %). Đoán họ bằng malfam gần như không đổi.
- x86 3 máy (sar 72 %, pcap 69 %) kém hơn 1 máy (83–90 %, 82–83 %).

### Bộ 160 (28/10, 40 hash / chip phân tầng, cấu hình tốt nhất mỗi chip)

`score_e9_set160.md`, `score_e9_set160_mirai.md` (+ `score_e9_detail_set160*.csv`); khung giờ ở cuối `scoring_runs.txt`.

| Mọi tầm (tầm cuối) | strace | sar | pcap |
|---|---|---|---|
| malfam cùng họ | 99–100 % | 94–97 % | 93–96 % |
| mirai gọi Mirai, sandbox (29–35 hash Mirai / chip) | 100 % | 85–100 % (94–100 %) | 78–89 % (97–100 %) |
| mirai gọi Mirai, dataset | 100 % | 100 % | 94–100 % (97–100 %) |

- Không hash test: 132 / 160 hash (28 hash test của bộ 160 bỏ khi chấm; bộ 300 chọn lại 28/10 không còn hash test).
- Ở tầm cuối (kết luận cả lượt) sandbox gọi Mirai 94–100 % như dataset. pcap ở tầm giữa vẫn thấp nhất (x86 78 %, MIPSEL 84 %).
- malfam cao hơn bộ 10 hash vì bộ 160 gần như toàn Mirai (họ đa số), không phải vì sandbox khớp hơn.
- Theo phần tập chia (mirai, mọi tầm): train 91–98 %, val 82–98 % → hash mô hình chưa thấy lúc fit (val) không tụt rõ.

## Giới hạn

- malfam: "100 % mã độc" là đúng hiển nhiên do thiết kế, không phải kết quả. Chỉ dùng malfam để so họ.
- mirai: 27/10 chỉ 5–7 hash Mirai / chip; không có lành tính trong lần chấm này nên không đo được báo nhầm. Phần lớn
  hash thuộc train của mô hình (phía dataset là "trong mẫu"); không có hash test (D16).
- Chấm theo từng tầm, chưa áp luật báo động (`Decider`, α) của pipeline sống.
