# Bộ đặc trưng C và F của D22 trên sandbox (Quang, 1/12/2026)

Việc bàn giao trong README mục 8.1 của Thuyên (nhánh `feature/analysis`, commit 5efd737): (1) chạy C và F trên sandbox, báo
tỉ lệ báo động nhầm lành tính; (2) kiểm luồng strace sống có cho đủ cột của F. Số ở đây để nhóm chốt **D23**. Chưa có gì được
chốt; dòng D23 ở cuối là **đề xuất chờ duyệt**.

## Cách đo

- **Bộ:** F (276 cột strace dùng chung), F_bo100 (F, strace bỏ 100 syscall đầu = chấm từ dòng 119), C (40 strace + 22 pcap),
  C_bo100, và mốc **bo100_nosar** (bundle đang chạy sống, D19; không huấn luyện lại).
- **Mô hình:** theo tầm như E11 (`exp_shortcut`): LightGBM của E9, train trên CIC train, ngưỡng α chọn trên CIC val để ≤ 1 %
  lượt lành tính báo động (giờ strace U). Báo nhầm trên val của mọi bộ: 0,5–0,9 % (`fsets.json`).
- **Chấm:** qua **đúng đường chạy sống** (`live.py`, luật `any`): đợt 3/11 phát lại luồng NDJSON thật; đợt 2/11 và 29/10 dựng
  NDJSON từ bảng pha 2 (`exp_sandbox_live.run_events` của Tâm). Kiểm mốc: bo100_nosar ra đúng số đã báo cáo (3/11: lành tính
  10/40, Mirai 36/37; 2/11: 9/40, 281/288).
- **Đếm:** chỉ bài Mirai / lành tính. Phát hiện Mirai tính trên **mọi** lượt Mirai: lượt không chấm được (strace < 119 dòng
  mà bộ không có pcap để bù) là bỏ lọt khi chạy thật. Không có hash test nào trong 3 đợt (D16). Không gộp đợt (D7).
- **Hai nửa theo Hash** (`fset_lists.half`): nửa "chọn" (23 lành tính, 155 Mirai ở 2/11) để ra quyết định, nửa "giữ lại"
  (17, 133) chưa dùng để chọn. Đợt 2/11 là đợt quyết định, 3/11 kiểm lại, 29/10 tham khảo (clarify 1/12).

## Kết quả chính (theo tầm, luật `any`)

Đợt 2/11, **nửa chọn** (lành tính bị báo động / lành tính; Mirai bắt được / mọi lượt Mirai; trung vị giây tới báo động):

| Bộ | Lành tính báo nhầm | Mirai phát hiện | Trung vị | Ghi chú |
|---|---|---|---|---|
| **bo100_nosar (mốc)** | **5/23** | **151/155** | 5,1 s | |
| F | 11/23 | 155/155 | 0,08 s | báo ngay ở cửa sổ syscall đầu |
| F_bo100 | 5/23 | 109/155 | 7,5 s | 46 lượt Mirai không chấm được (strace ngắn, không có pcap) |
| C | 17/23 | 155/155 | 0,08 s | báo ngay ở cửa sổ syscall đầu |
| C_bo100 | 17/23 | 128/155 | 4,4 s | |

Cả đợt (mọi lượt):

| Bộ | 2/11 lành tính | 2/11 Mirai | 3/11 lành tính | 3/11 Mirai | 29/10 lành tính | 29/10 Mirai |
|---|---|---|---|---|---|---|
| bo100_nosar | 9/40 | 281/288 | 10/40 | 36/37 | 5/40 | 37/37 |
| F | 19/40 | 288/288 | 19/40 | 37/37 | 19/40 | 37/37 |
| F_bo100 | 8/40 | 214/288 | 8/40 | 30/37 | 8/40 | 30/37 |
| C | 29/40 | 288/288 | 16/40 | 37/37 | 14/40 | 37/37 |
| C_bo100 | 31/40 | 241/288 | 16/40 | 34/37 | 12/40 | 36/37 |

Theo chip (2/11, cả đợt): F báo nhầm 10/10 lành tính ARM; F_bo100 chỉ chấm được 27/72 Mirai ARM (strace ARM ngắn); C và
C_bo100 báo nhầm 7–10/10 ở mọi chip (`table_main.csv`).

## Đọc kết quả

1. **Không bộ nào hơn mốc `bo100_nosar` đang chạy sống.** Mốc báo nhầm ít nhất (ngang F_bo100) mà vẫn bắt 97 % Mirai.
2. **F và C bản đầy đủ báo ngay ở cửa sổ syscall đầu (0,08–1,2 s)**: mô hình dựa vào chỉ báo khởi động / liên kết động mà
   README 8.2 đã cảnh báo, nên lành tính tự build bị báo nhầm nhiều (F 19/40, C 14–29/40).
3. **Bỏ 100 syscall đầu giúp F nhưng mất Mirai:** F_bo100 báo nhầm ngang mốc, nhưng lượt Mirai ít syscall (nhiều ở ARM) không
   chấm được vì F không có pcap. Mốc bo100_nosar có pcap nên vẫn bắt được các lượt này.
4. **C kém trên sandbox ở cả hai biến thể:** 22 cột pcap của C (Telnet, Header_Length, TTL…) lệch dataset nhiều nhất (KS D
   pcap 0,26–0,40, ĐATN 3.8), làm lành tính bị báo nhầm 7–10/10 mỗi chip.
5. **Luật chọn C vs F (spec FR-012) trên nửa chọn 2/11:** F hơn C 6 lượt báo nhầm, phát hiện ngang → F; nhưng **đợt 3/11
   ngược chiều** (C 16/40 so với F 19/40). C_bo100 vs F_bo100: chưa phân biệt (F_bo100 báo nhầm ít hơn nhưng bắt Mirai thấp hơn
   12,3 điểm %). Chi tiết `summary.json`.

## Luồng strace sống cho đủ cột của F (US2)

`check_live_fcols.py` trên đợt 3/11 (20 lượt / chip, ghép luồng sống với bảng pha 2 cùng lượt):

- Đường sống sinh **276/276** cột F ở cả 4 chip; tập lời gọi của F thấy trong luồng sống **trùng hoàn toàn** pha 2 (ARM 51,
  MIPS 55, MIPSEL 50, x86 49 lời gọi; không thiếu, không thừa).
- Lệch giá trị lớn nhất: `strace_sem_sendto_max` MIPS 0,65 (đếm trong cửa sổ 20 syscall); còn lại ≤ 0,4 (`live_vs_phase2.csv`).
- 3 tên lạ trong luồng sống (`opclose`, `readread`, `ren`): 2 dòng strace dính nhau khi đọc RAM, không có cột nên bị bỏ qua.
- C: đường sống thiếu đúng 1 cột ở ARM (`strace_sem_time_std`) và x86 (`strace_sem_cacheflush_mean`), lời gọi của kiến trúc
  khác, điền 0 như lúc huấn luyện.

Kết luận: nếu chọn F, phía sandbox / đường sống **không phải sửa gì**.

## Chấm toàn bản ghi (phụ)

1 mô hình / bộ trên đặc trưng cả bản ghi (như LOAO của Thuyên), α trên val. Lành tính báo nhầm: C 31–40/40, F 10–11/40; Mirai
36/36–281/281 cả hai (`table_whole.csv`). Cùng chiều với kết quả theo tầm: C kém hơn F trên sandbox.

## Hạn chế

- Ít lành tính: 40 chương trình / đợt (23 ở nửa chọn), và **cùng 40 chương trình** ở cả 3 đợt, nên 3 đợt không độc lập về
  phía lành tính. Chênh 1–2 lượt là trong nhiễu.
- Mã độc trên sandbox đều là hash train / val của CIC (D16 giữ test kín): nửa "giữ lại" chỉ là dữ liệu mới thật ở phía lành
  tính, không phải phía mã độc.
- Chọn bộ đặc trưng trên sandbox là một ngoại lệ có kiểm soát của D16 ("sandbox chỉ đánh giá ngoài"); D23 cần ghi rõ.
- F không có pcap: thiết bị thật không chạy strace được (ĐATN 3.10, BCDK 1391), pcap là phần triển khai được ở gateway; chọn F
  là bỏ hướng đó.

## Ghi chú cho README 8.1 / BCDK 4.8.1 của Thuyên

Mốc "báo động nhầm 90,2 % (main), 72,8 % (bỏ SAR), 59,9 % (bỏ SAR và 119 lời gọi đầu)" là bundle cũ trên đợt sandbox 27/10
(lành tính 25–26/10, 30 s phân tích). Số mới của cùng thiết kế `bo100_nosar` (D19): 2/11 lành tính 9/40, Mirai 281/288;
chạy sống 3/11 10/40, 36/37, trung vị 4,8 s (theo giờ Ubuntu); 29/10 5/40.

## Đề xuất D23 (chờ duyệt)

> **D23 (đề xuất, chờ Tâm, Thuyên duyệt):** Giữ thiết kế `bo100_nosar` (strace bỏ 100 syscall đầu + pcap, không sar) cho bài
> báo động Mirai / lành tính. Trên sandbox (3 đợt, đường chạy sống), C và F đều không hơn mốc: F / C bản đầy đủ báo nhầm 14–29/40
> do chỉ báo khởi động; F_bo100 báo nhầm ngang mốc nhưng bỏ lọt 26 % Mirai (không có pcap); C_bo100 báo nhầm 12–31/40. Nếu
> nhóm vẫn cần một trong hai bộ D22 làm bộ nền cho bài họ mã độc, dùng F_bo100 kèm pcap thay vì F đơn. Chọn trên sandbox là ngoại lệ
> D16 có kiểm soát (2 nửa theo Hash); nửa giữ lại chưa dùng.

## Chạy lại

```bash
python src/offline/exp_fset_sandbox.py --train      # ~8 phút: 4 bundle + chấm toàn bản ghi
python src/offline/exp_fset_sandbox.py --score      # phát lại 3 đợt × 5 bộ qua live.py
python src/offline/exp_fset_sandbox.py --summary    # luật chọn, summary.json
python src/realtime/check_live_fcols.py             # US2: cột F của luồng sống
```

Bundle ở `outputs/models/fset_sandbox/<bộ>/` (không lên git). NDJSON dựng lại và JSONL của `live.py` ở
`outputs/cache/fset_sandbox/`. Mã: `src/offline/exp_fset_sandbox.py`, `src/offline/fset_lists.py`,
`src/realtime/check_live_fcols.py`; test `test_fset_lists_va_chia_nua` trong `src/offline/test_offline.py`.

| Tệp | Nội dung |
|---|---|
| `fsets.json` | cột, α, AUC val, báo nhầm val của từng bộ |
| `horizon_val.csv`, `alarm_val.csv` | chất lượng theo tầm, luật báo động trên val CIC |
| `runs.csv`, `scores_stream.csv` | 1 dòng / lượt (× bộ): gốc, nửa, báo động, giờ, nguồn, tầm |
| `table_main.csv` | bộ × đợt × nửa × chip |
| `scores_whole.csv`, `table_whole.csv` | chấm toàn bản ghi |
| `summary.json` | luật chọn từng cặp, số theo nửa |
| `live_cols.csv`, `live_vs_phase2.csv`, `live_cols.json` | US2 |
