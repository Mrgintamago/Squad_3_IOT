# Worklog — Squad_3_IOT

> **Ghi gì:** việc đã làm, ngắn gọn, có link commit/file. Mỗi buổi làm việc 1 dòng.
> **Không ghi:** suy nghĩ, lý do, bài học → để vào `docs/JOURNAL.md`.
> Mục mới nhất ở **trên cùng**.

## Mẫu

```
| YYYY-MM-DD | Tên | Việc đã làm | Kết quả / link | Giờ |
```

---

## Tuần 2 (2026-10-19 → 2026-10-25)

| Ngày | Người | Việc đã làm | Kết quả / link | Giờ |
|------|-------|-------------|----------------|-----|
| 2026-10-20 | Quang | Thay `README.md` bằng bản dịch mới; đổi `src/README.md` → `src/WALKTHROUGH.md`; sửa tài liệu cho khớp repo; đổi tên còn sót IOC → IOT | README: mục 4 ghi số liệu cũ (chưa train lại), cây thư mục đúng file trên git; WALKTHROUGH: đủ 10 bước chạy và file output; JOURNAL/WORKLOG/REVIEW đổi tên `Squad_3_IOT`; comment `config.py` bỏ `data/raw`; `ioc_infer` → `iot_infer` | 0,5h |
| 2026-10-20 | Quang | Đưa image QEMU của CIC vào repo, rà soát 6 Q giả lập theo Windows/WSL2/Docker/Linux | `emu/cic_images/` (4 kiến trúc, Apache-2.0); `emu/README.md`: phiên bản OpenWrt/kernel, lệnh QEMU, quy trình 2 pha của CIC, bảng Q1–Q6 theo môi trường, lý do bỏ Q4, việc còn thiếu cho script. Đã thử biên dịch chéo 4 kiến trúc + qemu-user; chưa boot được image | 1h |
| 2026-10-20 | Quang | Sửa tiếp `src/` theo REVIEW lần 2 (#2, #4, SHAP, docstring, test) | `split.json` chia theo Hash dùng chung cho cây + LSTM, bảng so sánh có `split_id`/`n_test`; `models.py` gom `build_*` + `select_best_model`; SHAP luôn lấy mô hình cây tốt nhất; `test_preprocess.py` thêm test chia Hash, OK; README cập nhật. Chưa train lại | 1h |
| 2026-10-20 | Quang | Cập nhật `README.md` + `src/README.md` khớp code sau khi sửa theo REVIEW | Mục 3 (bước 1–8) mô tả `fit_transform`/contract, cache `tabular_raw_*`; mục 5 đánh dấu #1–#3 đã sửa; `src/README.md` sửa đường dẫn `dataset/`, `requirements.txt`, thêm `test_preprocess.py` | 0,2h |
| 2026-10-20 | Quang | Sửa kiến trúc trong báo cáo tổng hợp cho khớp đủ các cản trở Tâm nêu | `reports/Báo cáo tổng hợp - Kiến trúc phát hiện mã độc IoT.md`: bảng cản trở → cách xử lý (mục 2), sơ đồ B1 host-assisted/B2 chỉ PCAP + vòng phản hồi, E3/E4 thành phải làm, mục 5a/5b, độ trễ toàn đường, bước 2b; sơ đồ render OK bằng mmdc | 0,5h |
| 2026-10-20 | Quang | Sửa `src/` theo `docs/200lab/code-architecture/REVIEW.md` (#1–#4 + lỗi tên thư mục kiến trúc) | `preprocess.fit_transform/transform` + `feature_contract.json`; đường dẫn, `TREE_MODEL_FILES` vào `config.py`; test `src/test_preprocess.py` OK (chưa commit, chưa chạy lại trên dữ liệu thật) | 1h |

## Tuần 1 (2026-10-12 → 2026-10-18)

| Ngày | Người | Việc đã làm | Kết quả / link | Giờ |
|------|-------|-------------|----------------|-----|
| | | | | |
