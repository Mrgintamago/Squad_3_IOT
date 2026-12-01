# Bàn giao cho Thuyên: kết quả D22 trên sandbox và số để sửa README 8 / BCDK

> Quang, 1/12/2026. Trả lời phần việc Thuyên giao cho Quang ở README mục 8.1 (nhánh `feature/analysis`, commit 5efd737).
> Đọc mục 1 trước; mục 3 là bảng số để sửa thẳng vào README 8 và `reports/BCDK_A02.docx`.

## 1. Tóm tắt

| Việc Thuyên giao | Kết quả | Chi tiết |
|---|---|---|
| Chạy C và F trên sandbox, báo tỉ lệ báo nhầm lành tính, chia lượt theo Hash 2 nửa | **Xong. Không bộ nào hơn mốc `bo100_nosar` (D19).** F 19/40, C 14–29/40 lành tính bị báo động (báo ngay ở syscall khởi động); F bỏ 100 syscall đầu 8/40 nhưng bỏ lọt 26 % Mirai | `outputs/results/offline/fset_sandbox/README.md` |
| Kiểm luồng strace sống sinh được cột strace dùng chung của F, tên chuẩn hoá như dataset | **Xong. 276/276 cột ở cả 4 chip**, tập lời gọi trùng tệp pha 2 | cùng README, mục "Luồng strace sống"; `live_cols.json` |
| Thu đủ 3 nguồn dạng thô | Vẫn vậy (D14) | — |
| Không đưa cột SAR môi trường vào bundle | Bundle chạy sống không dùng sar (D19) | — |
| (Việc của Tâm) So C với `bo100_nosar` | Đã so trong cùng thí nghiệm: `bo100_nosar` hơn | như trên |

**Cần Thuyên làm:** (1) duyệt **D23** trong `docs/DECISIONS.md` (đề xuất: giữ `bo100_nosar`); (2) sửa README 8 và BCDK theo mục 3;
(3) gộp `main` về `feature/analysis` trước khi làm tiếp (mục 5).

## 2. Kết quả chính (đợt 2/11, nửa "chọn" theo Hash; luật báo động `any`, qua đường chạy sống)

| Bộ | Lành tính bị báo động | Mirai bắt được (mọi lượt Mirai) | Trung vị tới báo động |
|---|---|---|---|
| **`bo100_nosar` (mốc, đang chạy sống)** | **5/23** | **151/155** | 5,1 s |
| F | 11/23 | 155/155 | 0,08 s |
| F bỏ 100 syscall đầu | 5/23 | 109/155 (46 lượt strace < 119 dòng, không có pcap bù) | 7,5 s |
| C | 17/23 | 155/155 | 0,08 s |
| C bỏ 100 syscall đầu | 17/23 | 128/155 | 4,4 s |

- Mốc chấm lại khớp số đã báo cáo (3/11: 10/40, 36/37; 2/11: 9/40, 281/288) → đường chấm đáng tin.
- C vs F: đợt 2/11 nghiêng F (ít hơn 6 lượt), đợt 3/11 nghiêng C (16/40 so với 19/40) → **chưa phân biệt được**.
- Nửa "giữ lại" (17 lành tính, 133 Mirai) cùng chiều; chưa dùng để chọn.
- Ngưỡng α của mọi bộ chọn trên val CIC (báo nhầm val 0,5–0,9 %), không chọn trên sandbox.
- Hạn chế: 40 chương trình lành tính lặp lại ở cả 3 đợt (chênh 1–2 lượt là nhiễu); mã độc sandbox đều là hash train / val của
  CIC (D16 giữ test kín), nên nửa "giữ lại" chỉ mới thật ở phía lành tính; chọn trên sandbox là ngoại lệ có kiểm soát của D16.

## 3. Số để sửa README 8 và BCDK_A02

| Chỗ | Đang ghi | Sửa thành | Nguồn |
|---|---|---|---|
| BCDK 3.7 (đoạn "máy biên được chuyển vào chính máy ảo Ubuntu…") | Máy biên trong máy ảo Ubuntu chạy sandbox | Máy biên trên **laptop**, nhận luồng NDJSON qua đường hầm `ssh -R 9900` (laptop mở, không mở cổng nào); CPU của Ubuntu để dành cho thiết bị IoT. Bộ thu thập trên Ubuntu đọc RAM của tiến trình QEMU | `docs/sandbox/01_architecture.md` mục 1–2 |
| BCDK 4.8.1 (điều kiện đo) | 30 s phân tích, container 4 nhân, máy ảo 4 vCPU / 8 GB | **120 s** như CIC; máy ảo Ubuntu 8 vCPU / 12 GB, không KVM | D14, `docs/sandbox/01_architecture.md` |
| BCDK Bảng 4.9 | strace p50 ~1 s, p99 3–4 s; 3 máy x86 dòng đầu 3,9 s, sar 5,5 s | Giữ dòng đo cũ nếu ghi rõ là lượt thử; thêm: bộ đọc tốn **40–75 % một vCPU mỗi thiết bị**; báo động chạy sống trễ hơn phát lại **trung vị 0,9 s** (p10–p90 0,5–6 s); truyền ~3 ms, chấm ~1 ms; dòng strace đầu tới tay sau trung vị 1,2 s | `outputs/results/sandbox/20261103/README.md` |
| BCDK 4.8.1 (kết quả sandbox), 4.10, 4.11, README 8.4 | "báo động ít nhất một lần trong 90,2 % của 367 lượt lành tính…", "kết quả âm", "đo thời gian phát hiện trên sandbox là bước tiếp theo" | `bo100_nosar` (D19): đợt 2/11 (bộ đọc tắt) lành tính 9/40, Mirai 281/288; **chạy sống 3/11 lành tính 10/40 (ARM 8/10), Mirai 36/37, trung vị 4,8 s theo giờ Ubuntu, ≤ 10 s 25/37 (ARM 1/10)**; 29/10: 5/40. Ghi theo phiên: ARM 4/10 ở 2/11, 8/10 ở 3/11 cùng cấu hình | `outputs/results/sandbox/20261102`, `20261103`; D19 (phần review) |
| README 8.1 (mốc) | 90,2 % (main), 72,8 % (bỏ SAR), 59,9 % (bỏ SAR và 119 lời gọi đầu) | Các số này là bundle cũ trên đợt 27/10 (lành tính 25–26/10, 30 s); thay bằng dòng trên | — |
| README 8.1 (bảng việc) | Quang: chạy C và F; kiểm cột F của luồng sống | ✅ xong, xem mục 1 | — |
| README 8.4 | "Bộ nền chưa được kiểm chứng trên sandbox" | Đã chấm: C, F không hơn `bo100_nosar` (D23 đề xuất) | `outputs/results/offline/fset_sandbox/README.md` |
| BCDK (bìa) | Chỉ ghi Quang, Tâm | Thêm Thuyên (trang thông tin nhóm đã có 3 người) | — |

Những chỗ đã khớp, giữ nguyên: thu đủ 3 nguồn; bỏ cột SAR môi trường; lành tính sinh bằng LLM; sar đọc từ RAM khớp `sadf`
(42/42, 43/43); phân công (Quang sandbox, Tâm bundle).

## 4. Lưu ý khi chốt D23 (để ghi vào DECISIONS)

- Chọn F là bỏ pcap. Thiết bị thật không chạy được strace (BCDK đoạn 1391 cũng nói strace tốn kém, có thể bị chống theo dõi);
  pcap là phần triển khai được ở gateway. Đây nên là một tiêu chí, không chỉ số báo nhầm.
- F / C bản đầy đủ vẫn dính chỉ báo khởi động (README 8.2 đã cảnh báo): báo ở cửa sổ syscall đầu.
- Nếu nhóm cần bộ nền cho bài họ mã độc (không phải báo động): F bỏ 100 syscall đầu, kèm pcap.

## 5. Git

- Remote đã dọn (1/12): còn `main`, `dev` (Tâm), `feature/analysis` (Thuyên), `feature/realtime` (Quang). `main` = cả 3 nhánh
  gộp lại, không xung đột, pytest đạt. Không mất commit nào; trạng thái trước khi dọn giữ ở tag `backup/*-20261201` (máy Quang).
- Trước khi làm tiếp: `git fetch && git merge origin/main` trên `feature/analysis`.
- Kết quả trong tài liệu này nằm trên `feature/realtime` (và `main` khi Quang đẩy sang).

## 6. Chạy lại

```bash
python src/offline/exp_fset_sandbox.py --train      # ~8 phút: 4 bundle C / F + chấm toàn bản ghi
python src/offline/exp_fset_sandbox.py --score      # phát lại 3 đợt × 5 bộ qua live.py
python src/offline/exp_fset_sandbox.py --summary    # luật chọn, summary.json
python src/realtime/check_live_fcols.py             # cột F của luồng sống
```

Danh sách cột đọc từ `outputs/results/offline/final_features/final_features{,_F}.json` của Thuyên (`src/offline/fset_lists.py`);
đổi danh sách thì `fsets.json` ghi dấu vân tay mới. Bundle ở `outputs/models/fset_sandbox/` (không lên git, chạy `--train` để
dựng lại).
