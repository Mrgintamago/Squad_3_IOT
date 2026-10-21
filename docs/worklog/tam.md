# Worklog — Tâm

> 1 dòng / buổi: việc đã làm, link commit/PR/issue, số giờ. Mới nhất ở **trên cùng**.
> Chỉ Tâm sửa file này. Lý do / bài học → `docs/journal/tam.md`. Quyết định chung → `docs/DECISIONS.md`.

| Ngày | Việc đã làm | Kết quả / link | Giờ |
|------|-------------|----------------|-----|
| 2026-10-21 | Pipeline offline 8/8: viết + chạy `explain` (T4/T5) và `response` (E5) theo `docs/offline_pipeline_specs.md` (làm cùng Claude) | `src/offline/exp_explain.py`: test macro-F1 0,795, top-1 SHAP `strace_sem_mmap_max`, Jaccard top-20 SHAP~gain 0,29, giữa kiến trúc TB 0,11 (chỉ 1 đặc trưng chung cả 4), không cờ lối tắt độ dài, SHAP 1 mẫu ~13 ms vs dự đoán ~10 ms. `src/offline/exp_response.py`: chính sách 2/3 chặn 100% Mirai test ở mốc N=5, chặn nhầm 0,75% lành tính, precision ở tỉ lệ cơ sở 1% = 0,57 (kế thừa lối tắt 2 syscall khởi động của exp_early). Chưa phản biện độc lập | 1h |
| 2026-10-20 | Pipeline offline (không cần máy ảo): phần nền + 6/8 thí nghiệm | `src/offline/` (features DuckDB, splits theo Hash, zoo, metrics), `src/run_offline.py`; đã chạy audit, benchmark, modality, early, crossarch, select (K*=200, mô hình gọn 400 KB, test macro-F1 0,834 vs đầy đủ 0,758, CI chồng nhau); explain/response CHƯA viết (đặc tả ở `docs/offline_pipeline_specs.md`); chưa phản biện độc lập | 3h |
| 2026-10-20 | Thêm giao diện xem dataset chạy local | `src/dataset_viewer.py` (Streamlit + DuckDB, 4 tab: tổng quan, dữ liệu theo Hash, diễn biến, so sánh kiến trúc), `.streamlit/config.toml` (chỉ localhost). Đã chạy thử đủ 4 kiến trúc × 3 nguồn, không lỗi; trang STRACE 30 triệu dòng mở trong < 1 giây | 0,7h |
| 2026-10-20 | Lưu review "Early, Explainable IoT Malware Detection at the Edge" và đối chiếu với `src/` | `docs/research_notes/Tổng quan tài liệu/early_explainable_edge_review.md` (nguyên văn + phụ lục A: 10 lỗ hổng code chưa xử lý, 4 chỗ cần sửa báo cáo tổng hợp). Không sửa code, chưa chạy trên dữ liệu thật | 0,5h |
