# Journal — zantumm

> Vấn đề, bài học, câu hỏi mở của zantumm. Mới nhất ở **trên cùng**. Chỉ zantumm sửa file này.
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

## 2026-10-20 — Đọc trực tiếp dataset, thêm giao diện xem dữ liệu (zantumm)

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

## 2026-10-20 — Đối chiếu review "Early, Explainable … at the Edge" với repo (zantumm)

**Bối cảnh:** Nhận một review tài liệu (27 nguồn) viết khi chưa xem repo; các con số 1.147 đặc trưng, 0,99 acc, ~0,70 macro-F1, chéo ARM là số nhóm tự báo.
**Vấn đề / quyết định:** Lưu nguyên văn vào `docs/research_notes/Tổng quan tài liệu/`, thêm phụ lục A đối chiếu từng giả định với code thay vì sửa ngay báo cáo tổng hợp. Không sửa code trong lần này.
**Đã thử:** Không chạy lại được (container không có `dataset/`, `outputs/`).
**Kết luận / bài học:** Code đã đúng ở chia theo Hash và fit trên train. Lỗ hổng nặng nhất: SHAP/permutation tính trên `X_test`, mà README đề xuất chọn top-K từ đó → chọn đặc trưng bằng tập test. Tiếp theo: FP Mirai chưa tách lành tính/họ khác, cột thiếu theo kiến trúc bị điền mean (có thể là nguyên nhân sụp đổ chéo kiến trúc), inner join loại Hash thiếu nguồn mà không đếm, std dùng 2 quy ước (ddof=1 và 0).
**Câu hỏi mở:** Con số "87,1% Mirai ngủ bị bỏ sót" ở mục 4 báo cáo tổng hợp chưa thấy trong tóm tắt preprint [11] của review — cần mở lại PDF. Nhóm có muốn sửa A2 #1–#6 trước khi train lại không.
