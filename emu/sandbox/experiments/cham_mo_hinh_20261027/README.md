# Mô hình E9 (train trên dataset gốc) có nhìn dữ liệu sandbox như dataset không? (27/10)

Mục đích Phần I: dữ liệu sandbox giống dataset để **mô hình train trên dataset** nhận ra được. Phép thử trực tiếp: cho
chính mô hình chấm **cùng hash** ở dataset và ở sandbox, so kết luận.

## Cách làm

`cham_e9.py`: dùng nguyên code của Tâm (`src/realtime`: `replay.Scorer`, `stream_features.SourceState` / `Assembler`,
lưới tầm `stream_policy.GRIDS`), không sửa gì. Mỗi lần chạy, mỗi nguồn strace / sar / pcap: đẩy dòng theo thứ tự, chấm ở
từng tầm như pipeline sống. So từng (hash, nguồn, tầm): mô hình có ra cùng kết luận không, chênh π. Lần chạy đem chấm:
`lan_cham.txt`.

| Mô hình | Lớp | Đo được gì | Kết quả |
|---|---|---|---|
| `bundle_malfam.pkl` (mặc định) | Mirai / DarkNexus / Gafgyt / Generic — **không có Benign** (`src/offline/data.py`: train chỉ dòng mã độc) | Chỉ "đoán **cùng họ** với dataset". Không đo được "nhận ra mã độc": mọi đầu vào, kể cả lành tính, đều bị gọi là mã độc | `cham_e9.md`, `cham_e9_chi_tiet.csv` |
| `bundle_mirai.pkl` (`--task mirai`) | Benign / Mirai | "Gọi là **Mirai**" trên hash nhãn Mirai (7 / chip), sandbox vs dataset | `cham_e9_mirai.md`, `cham_e9_chi_tiet_mirai.csv` |

```
python -I -X utf8 cham_e9.py <thư mục kéo về như phan_tich.sh> lan_cham.txt > cham_e9.md
python -I -X utf8 cham_e9.py <thư mục kéo về như phan_tich.sh> lan_cham.txt --task mirai > cham_e9_mirai.md
```

40 hash (10 / chip, 28 Mirai): 25 thuộc **train** của mô hình (dataset "trong mẫu"), 8 val, 7 test → báo tách theo phần.

## Kết quả

Mọi tầm, cấu hình tốt nhất từng chip (ARM chốt K‴, MIPS K⁗, MIPSEL lần 1 / đợt 2, x86 1 máy đợt 1 / đợt 2):

| | strace | sar | pcap |
|---|---|---|---|
| malfam: đoán **cùng họ** với dataset — ARM | 100 % | 85 % | 90–91 % |
| — MIPS | 93 % | 78–79 % | 71 % |
| — MIPSEL | 100 % | 84–85 % | 89 % |
| — x86 1 máy | 98 % | 71 % | 79–80 % |
| mirai, hash Mirai: gọi là Mirai, sandbox (dataset 97–100 %) — ARM | 100 % | 100 % | 92–97 % |
| — MIPS | 100 % | 93–96 % | 83–85 % |
| — MIPSEL | 100 % | 88–98 % | 85–88 % |
| — x86 1 máy | 100 % | 84–91 % | 75–80 % |

- **strace**: mô hình ra cùng kết luận như dataset gần như mọi lúc (cùng họ 93–100 %, gọi đúng Mirai 100 %).
- **sar / pcap**: tụt ở MIPS và x86, đúng những chỗ phân phối còn lệch (`responder_20261027/bang_so_20261027.md`). Ở
  tầm cuối, sandbox vẫn gọi Mirai 86–100 % số hash.
- Responder giúp phát hiện Mirai trên MIPS: so với lần chưa có responder (R1), sar tăng từ 80 % lên 93–96 %, pcap từ 78 % lên
  83–85 %. Ở ARM, pcap tăng từ 94 % lên 97 %. Đoán họ bằng malfam thì gần như không đổi.
- x86 3 máy (sar 69 %, pcap 71 %) kém hơn 1 máy (84–91 %, 75–80 %).

### Bộ 160 (28/10, 40 hash / chip phân tầng, cấu hình tốt nhất mỗi chip)

`cham_e9_bo160.md`, `cham_e9_bo160_mirai.md` (+ `cham_e9_chi_tiet_bo160*.csv`); khung giờ ở cuối `lan_cham.txt`.

| Mọi tầm (tầm cuối) | strace | sar | pcap |
|---|---|---|---|
| malfam cùng họ | 99–100 % | 95–97 % | 94–97 % |
| mirai gọi Mirai, sandbox (38 hash Mirai / chip) | 100 % | 86–100 % (92–100 %) | 80–88 % (97–100 %) |
| mirai gọi Mirai, dataset | 100 % | 100 % | 91–100 % (92–100 %) |

- Ở tầm cuối (kết luận cả lượt) sandbox gọi Mirai 92–100 % như dataset. pcap ở tầm giữa vẫn thấp nhất (x86 80 %, ARM 88 %).
- malfam cao hơn bộ 10 hash vì bộ 160 có 38 / 40 hash Mirai (họ đa số), không phải vì sandbox khớp hơn.
- Theo phần tập chia (mirai, mọi tầm): hash test 92–97 %, val 82–98 %, train 91–97 % → không phải chỉ nhận ra hash đã thấy lúc train.

## Giới hạn

- malfam: "100 % mã độc" là đúng hiển nhiên do thiết kế, không phải kết quả. Chỉ dùng malfam để so họ.
- mirai: chỉ 7 hash Mirai / chip; không có lành tính trong lần chấm này nên không đo được báo nhầm. 25 / 40 hash mô hình
  đã thấy lúc train (phía dataset).
- Chấm theo từng tầm, chưa áp luật báo động (`Decider`, α) của pipeline sống.
