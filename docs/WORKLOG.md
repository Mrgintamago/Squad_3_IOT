# Worklog nhóm — tổng hợp tuần

> Chi tiết từng buổi nằm ở `docs/worklog/<tên>.md` (mỗi người 1 file, không conflict).
> File này chỉ tóm tắt **cuối tuần**, luân phiên mỗi tuần 1 người viết.

## Mẫu

```
## Tuần N (YYYY-MM-DD → YYYY-MM-DD) — người tổng hợp: <tên>
| Người | Phần phụ trách | Đã xong | Đang làm / bị chặn |
| Tiến độ so với kế hoạch (reports/ mục 10): ...
```

---

## Tuần 2 (2026-10-19 → 2026-10-25) — người tổng hợp: Tâm

| Người | Phần phụ trách | Đã xong | Đang làm / bị chặn |
|---|---|---|---|
| Quang | `src/` pipeline cũ, báo cáo kiến trúc, giả lập QEMU (`emu/`) | Sửa `src/` theo REVIEW (contract, split theo Hash), báo cáo tổng hợp, đưa image QEMU vào repo, đổi `src/README.md` → `src/WALKTHROUGH.md` (6 buổi, xem `worklog/quang.md`) | Chưa train lại pipeline cũ |
| Tâm | Định hướng nghiên cứu (`docs/research_notes/Tâm/`), pipeline offline (`src/offline/`), dataset viewer, review tài liệu | Review + đối chiếu repo, `dataset_viewer.py`, pipeline offline 8/8 thí nghiệm (thêm `explain`, `response` ngày 21/10), phản biện độc lập (`docs/review/phan_bien_doc_lap_offline.md`) và đã sửa hết theo phản biện + thử xử lý mất cân bằng (`exp_robust`) (6 buổi, xem `worklog/tam.md`) | Xem lại mục 6b báo cáo phản biện; quyết định có dùng ngưỡng theo lớp / gộp "Khác" không |
| Thuyên | (cập nhật phần phụ trách) | | Chưa có entry worklog |
