# Worklog — Tâm

> 1 dòng / buổi: việc đã làm, link commit/PR/issue, số giờ. Mới nhất ở **trên cùng**.
> Chỉ Tâm sửa file này. Lý do / bài học → `docs/journal/tam.md`. Quyết định chung → `docs/DECISIONS.md`.

| Ngày | Việc đã làm | Kết quả / link | Giờ |
|------|-------------|----------------|-----|
| 2026-10-21 | Kiến trúc pipeline thời gian thực (T7), bản 2: cả 3 nguồn sống qua forwarder; đo forwarder, độ lệch sar và dư âm trong máy MIPS thật (QEMU, image CIC); đo tải dữ liệu và tốc độ từng khối; kế hoạch đo TTD, chống lối tắt, thay đổi offline | `docs/research_notes/Tâm/kien_truc_pipeline_thoi_gian_thuc.md`, `src/realtime/`, `outputs/results/realtime/`; không cần đa luồng (1 vòng lặp sự kiện), `tail -F` + `nc` trễ ~0,6 s nhưng lưu lượng forwarder hiện trong cột mạng của sar; bộ phát lại và `exp_stream.py` đang làm | 5h |
| 2026-10-20 | Pipeline offline (không cần máy ảo): phần nền + 6/8 thí nghiệm | `src/offline/` (features DuckDB, splits theo Hash, zoo, metrics), `src/run_offline.py`; đã chạy audit, benchmark, modality, early, crossarch, select (K*=200, mô hình gọn 400 KB, test macro-F1 0,834 vs đầy đủ 0,758, CI chồng nhau); explain/response CHƯA viết (đặc tả ở `docs/offline_pipeline_specs.md`); chưa phản biện độc lập | 3h |
| 2026-10-20 | Thêm giao diện xem dataset chạy local | `src/dataset_viewer.py` (Streamlit + DuckDB, 4 tab: tổng quan, dữ liệu theo Hash, diễn biến, so sánh kiến trúc), `.streamlit/config.toml` (chỉ localhost). Đã chạy thử đủ 4 kiến trúc × 3 nguồn, không lỗi; trang STRACE 30 triệu dòng mở trong < 1 giây | 0,7h |
| 2026-10-20 | Lưu review "Early, Explainable IoT Malware Detection at the Edge" và đối chiếu với `src/` | `docs/research_notes/Tổng quan tài liệu/early_explainable_edge_review.md` (nguyên văn + phụ lục A: 10 lỗ hổng code chưa xử lý, 4 chỗ cần sửa báo cáo tổng hợp). Không sửa code, chưa chạy trên dữ liệu thật | 0,5h |
