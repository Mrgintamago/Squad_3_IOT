# Dựng BCDK_A03.docx

- `figs.py`: vẽ lại các hình h_*.png (old_*.png lấy nguyên từ BCDK_A02.docx).
- `content.py`: toàn bộ nội dung chữ, bảng, hình của báo cáo. Trích dẫn viết dạng `[@khóa]`; `REFS_EN`/`REFS_WEB` là danh sách `(khóa, tài liệu)`, `build.py` đổi khóa thành số thứ tự và báo lỗi nếu có khóa lạ hoặc tài liệu không được trích.
- `build.py` + `xmlkit.py`: chép BCDK_A02.docx (giữ bìa, trang phê duyệt, lời cảm ơn, lời cam đoan, bảng phân công, style, header/footer, section), thay phần thân bằng `content.py`.
- `pages.py`: đọc PDF để điền số trang vào mục lục và danh mục bảng/hình.

Chạy: giải nén BCDK_A02.docx vào `orig/`, đặt hình vào `figs/`, rồi `python3 build.py A03.docx [pages.json]`, đổi sang PDF bằng LibreOffice, `python3 pages.py A03.pdf entries.json pages.json` và dựng lại lần hai. Trong Word có thể bấm F9 để cập nhật mục lục.
