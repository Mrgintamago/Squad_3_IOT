# Journal — Tâm

> Vấn đề, bài học, câu hỏi mở của Tâm. Mới nhất ở **trên cùng**. Chỉ Tâm sửa file này.
> Quyết định ảnh hưởng cả nhóm → ghi thêm 1 dòng vào `docs/DECISIONS.md` (qua PR).

## Mẫu

```markdown
## YYYY-MM-DD — <Tiêu đề ngắn> (<Tên>)

**Bối cảnh:** đang làm gì, vì sao.
**Vấn đề / quyết định:** gặp gì, chọn phương án nào.
**Đã thử:** cái gì không chạy và tại sao.
**Kết luận / bài học:** điều cần nhớ lần sau.
**Câu hỏi mở:** việc chưa rõ, cần hỏi GVHD / nhóm.
```

---

## 2026-10-28 — E10: lệch miền CIC → sandbox nằm ở họ hiếm, không ở đặc trưng (Tâm)

**Bối cảnh:** Trước khi huấn luyện lại E9, cần biết bỏ / đổi đặc trưng nào thì mô hình theo tầm (học trên CIC) đoán dữ liệu sandbox của Quang giống dataset. Viết `src/offline/exp_shift.py` (E10), 7 nhóm đặc trưng; chỉ train + validation, không mở test, Hash test của sandbox để làm tập test kín.
**Vấn đề / quyết định:** Đo trên lần chạy tốt nhất mỗi chip (31 Hash train + val, 10 / chip trừ Hash test), nhiễu chạy lại từ `arm_K3_*`, `mips_K2_*`. Nhóm "robust" (bỏ tín hiệu đến + chỉ giữ `_mean`, 111 đặc trưng thay vì 696) là ứng viên: validation CIC gần như giữ nguyên, độ khớp sandbox +1,4 điểm (KTC 95 % theo Hash: 0,0 đến 3,5 điểm).
**Đã thử:**
- Bỏ mạng (`nonet`), bỏ tín hiệu đến (`no_inbound`), chỉ `_mean`, chọn theo KS (`lowshift`), 3 đặc trưng bất biến tốc độ (`engineered`): độ khớp sandbox vs CIC chỉ đổi ≤ 1,5 điểm (85 → 86 %). `engineered` làm tụt bắt ≤ 10 s trên validation CIC (75 % so với 83 %).
- Giả thuyết "thứ tự card mạng khác" sai: cùng bố cục `dev_1` / `dev_3`; khác ở lượng gửi mỗi giây (MIPS 14 so với 22 gói/s).
**Kết luận / bài học:**
- Nhiễu chạy lại nhỏ (98–99 % cùng họ giữa 2 lần chạy y nguyên) → lệch là thật, không phải nhiễu (H3 sai).
- Mirai: cùng họ 100 % ở cả 3 nguồn, mọi nhóm đặc trưng. Toàn bộ chỗ lệch ở họ hiếm (9 Hash: DarkNexus 4, Gafgyt 4, Generic 1): sar / pcap ở sandbox bị đoán thành Mirai 120 / 126 lần chấm, trong khi trên CIC đúng 78–88 %. Khớp với "không có C2 thì họ hiếm không lộ hành vi riêng" (H4). Chọn / đổi đặc trưng không sửa được hành vi bị thiếu.
- Không phụ thuộc tầm (H5 sai): pcap ~77 %, sar 74–77 % ở mọi tầm.
- Lành tính sandbox: mọi nhóm đặc trưng vẫn báo động 90–95 % lần chạy (luật sar báo gần hết). Bỏ đặc trưng không chữa được báo nhầm lành tính.
- Bảng tiền tố có dòng ở MỌI tầm (Hash ngắn lặp lại phần đã có), còn lúc chạy sống chỉ chấm tới hết bản ghi + 1 lần lúc kết thúc. Đếm báo động trên bảng tiền tố mà không lọc theo `stream_policy.schedule` thì đếm thừa (pcap lành tính 261 thay vì 247). Sau khi lọc, đường offline và đường sống (bundle 'robust' qua `replay.Scorer`) khớp từng con số.
- Với `no_inbound`, `mean_only`: α của luật "nguồn nào trước" (mirai) không khả thi → luật không bao giờ báo, đừng đọc FPR 0 là cải thiện.
**Câu hỏi mở:** Giả lập C2 cho họ hiếm (Quang, ưu tiên thấp trước đây) có đáng nâng lên không? Lành tính dưới cấu hình Phần I. Lặp lại E10 trên bộ 300 hash (n hiện tại quá nhỏ: 9 Hash họ hiếm, 2 ở val).

## 2026-10-20 — Đọc trực tiếp dataset, thêm giao diện xem dữ liệu (Tâm)

**Bối cảnh:** `main` vừa đưa `dataset/` và `outputs/` lên repo; cần hiểu dữ liệu trước khi sửa pipeline.
**Vấn đề / quyết định:** Viết `src/dataset_viewer.py` (Streamlit + DuckDB, chỉ localhost) để cả nhóm tự xem, thay vì in từng lát bằng script. DuckDB lọc theo `file_row_number` nên trang STRACE 30 triệu dòng mở < 1 giây.
**Đã thử:** `OFFSET` lớn trên STRACE mất ~50 giây; lọc theo khoảng `file_row_number` chỉ 0,1–0,4 giây.
**Kết luận / bài học:**
- STRACE: cửa sổ 20 syscall **trượt từng syscall một** (19 dòng đầu mỗi Hash tổng 1..19, hai dòng liền nhau khác đúng 1 lời gọi) → số dòng ≈ số syscall, thứ tự dòng = thứ tự syscall, **không có timestamp**. SAR có `timestamp` mỗi giây (~120 giây/mẫu); PCAP không có cột thời gian.
- Nhãn "Unknown" (2.647 Hash) trùng khớp đúng các Hash không có STRACE. Sau inner join còn 17.023 Hash: Benign 55%, Mirai 43%, các họ khác < 2%. Không Hash nào ở 2 kiến trúc.
- ARM bất thường: Mirai trung vị 34 syscall (MIPS 4.580), tỉ lệ Telnet 0,02 (các kiến trúc khác ~0,5–0,67). Suy từ CSV: ≥ 1.801/1.945 mẫu lành tính ARM bị đoán là Mirai khi giữ ARM lại để test.
- 181 tên `Call_*`, chỉ 87 có ở cả 4 kiến trúc; 15 cột tên bị cắt cụt (`Call_g`, `Call_gett`, ...).
- `outputs/` là kết quả pipeline cũ (cache `tabular_merged_*`, không còn NaN, không có `split_id`), chưa phải của code hiện tại.
**Câu hỏi mở:** Vì sao bản ghi ARM ngắn và Mirai ARM gần như không quét? `set_tid_address_mean` (đứng đầu SHAP) có phải chỉ phản ánh độ dài bản ghi không — cần baseline chỉ dùng số dòng.

## 2026-10-20 — Đối chiếu review "Early, Explainable … at the Edge" với repo (Tâm)

**Bối cảnh:** Nhận một review tài liệu (27 nguồn) viết khi chưa xem repo; các con số 1.147 đặc trưng, 0,99 acc, ~0,70 macro-F1, chéo ARM là số nhóm tự báo.
**Vấn đề / quyết định:** Lưu nguyên văn vào `docs/research_notes/Tổng quan tài liệu/`, thêm phụ lục A đối chiếu từng giả định với code thay vì sửa ngay báo cáo tổng hợp. Không sửa code trong lần này.
**Đã thử:** Không chạy lại được (container không có `dataset/`, `outputs/`).
**Kết luận / bài học:** Code đã đúng ở chia theo Hash và fit trên train. Lỗ hổng nặng nhất: SHAP/permutation tính trên `X_test`, mà README đề xuất chọn top-K từ đó → chọn đặc trưng bằng tập test. Tiếp theo: FP Mirai chưa tách lành tính/họ khác, cột thiếu theo kiến trúc bị điền mean (có thể là nguyên nhân sụp đổ chéo kiến trúc), inner join loại Hash thiếu nguồn mà không đếm, std dùng 2 quy ước (ddof=1 và 0).
**Câu hỏi mở:** Con số "87,1% Mirai ngủ bị bỏ sót" ở mục 4 báo cáo tổng hợp chưa thấy trong tóm tắt preprint [11] của review — cần mở lại PDF. Nhóm có muốn sửa A2 #1–#6 trước khi train lại không.
