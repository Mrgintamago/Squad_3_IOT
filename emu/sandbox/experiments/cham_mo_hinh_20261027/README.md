# Mô hình E9 (train trên dataset gốc) có nhìn dữ liệu sandbox như dataset không? (27/10)

Mục đích Phần I: dữ liệu sandbox giống dataset để **mô hình train trên dataset** nhận ra được. Phép thử trực tiếp: cho
chính mô hình chấm **cùng hash** ở dataset và ở sandbox, so kết luận.

## Cách làm

`cham_e9.py`: dùng nguyên code của Tâm (`src/realtime`: `replay.Scorer` với `outputs/models/stream/bundle_malfam.pkl`,
`stream_features.SourceState` / `Assembler`, lưới tầm `stream_policy.GRIDS`), không sửa gì. Mỗi lần chạy, mỗi nguồn
strace / sar / pcap: đẩy dòng theo thứ tự, chấm ở từng tầm như pipeline sống. So từng (hash, nguồn, tầm): mô hình đoán
cùng họ không, có coi là mã độc (khác Benign) không, chênh π. Lần chạy đem chấm: `lan_cham.txt`; kết quả `cham_e9.md`,
từng lần chấm `cham_e9_chi_tiet.csv`.

```
python -I -X utf8 cham_e9.py <thư mục kéo về như phan_tich.sh> lan_cham.txt > cham_e9.md
```

40 hash (10 / chip): 25 thuộc **train** của mô hình (dataset "trong mẫu"), 8 val, 7 test → báo tách theo phần.

## Kết quả

| | strace | sar | pcap |
|---|---|---|---|
| Mô hình coi là mã độc (sandbox / dataset) | 100 % / 100 % | 100 % / 100 % | 100 % / 100 % |
| Đoán **cùng họ** với dataset — ARM chốt | 100 % | 85 % | 90 % |
| — MIPS chốt (K⁗) | 93 % | 78 % | 71 % |
| — MIPSEL lần 1 | 100 % | 85 % | 89 % |
| — x86 1 máy | 98 % | 71 % | 80 % |
| TB chênh điểm π | ≤ 0,001 | 0,003–0,005 | 0,012–0,016 |

- **Mô hình nhận ra mã độc ở 100 % lần chấm trên sandbox**, như trên dataset — ở cả 4 chip, cả 3 nguồn.
- Đoán họ: strace gần như luôn cùng kết luận (93–100 %); sar / pcap lệch nhiều hơn (67–90 %), đúng chỗ phân phối còn lệch.
- Lần chạy chưa có responder (R1) cho kết quả gần như giống lần chốt (ARM 100 / 88 / 89 % vs 100 / 85 / 90 %): với 10
  hash / chip, các chỉnh phía mạng chưa đổi kết luận của mô hình. Nhóm hash thuộc val / test cùng họ 83–100 %.

## Giới hạn

- 10 hash / chip, toàn mã độc (không đo được báo nhầm lành tính); 25 / 40 hash mô hình đã thấy lúc train (phía dataset).
- Chấm theo từng tầm, chưa áp luật báo động (`Decider`, α) của pipeline sống.
