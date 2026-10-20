# Journal — Squad_3_IOT

> **Ghi gì:** quyết định, lý do, vấn đề gặp phải, cách giải, bài học, câu hỏi còn mở.
> **Không ghi:** danh sách việc làm → để vào `docs/WORKLOG.md`.
> Mục mới nhất ở **trên cùng**. Copy khối mẫu bên dưới cho mỗi entry.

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

## 2026-10-20 — Chung một tập test cho mọi mô hình (Quang)

**Bối cảnh:** REVIEW lần 2 (#2): LSTM tự chia train/test riêng, mô hình cây chia theo dòng, cả hai ghi chung `tree_models_comparison.csv` → F1 không so được với nhau (T3).
**Vấn đề / quyết định:** Chia **theo Hash** một lần trong `train_tree_models.py`, ghi `outputs/results/split.json` (`split_id` = sha1 của danh sách Hash test); LSTM đọc lại file này thay vì tự chia. LSTM vì vậy chỉ học trên Hash có đủ SAR+PCAP+STRACE (giống cây) — chấp nhận ít dữ liệu hơn để so công bằng. `select_best_model` cảnh báo nếu bảng có nhiều `split_id`. Gom siêu tham số vào `models.py` thay vì để `cross_architecture_test.py` import script khác. SHAP/permutation luôn chọn mô hình cây tốt nhất (`candidates=TREE_MODEL_FILES`).
**Đã thử:** Kiểm STRACE (MIPS): không có cột thời gian, chỉ `Hash/MalwareFamily/Arch` + 127 `Call_*`; 29.993.871 dòng, 4.308 Hash, đúng 4.308 khối liền nhau → mỗi Hash được ghi liền một mạch.
**Kết luận / bài học:** "Cùng tập test" phải được ghi ra file và có mã (`split_id`) thì mới kiểm được; nói miệng "cùng random_state" là chưa đủ vì hai script lọc dữ liệu khác nhau trước khi chia.
**Câu hỏi mở:** Thứ tự dòng trong khối của mỗi Hash có đúng là thứ tự thời gian không — cần xác nhận với mô tả dataset trước khi tính TTD (T7). Chưa kiểm 3 kiến trúc còn lại. Chưa có test so khớp C và Python.

## 2026-10-20 — Báo cáo "tham khảo Tâm" nhưng chưa xử lý hết cản trở (Quang)

**Bối cảnh:** User hỏi báo cáo tổng hợp đã giải quyết các cản trở trong `docs/research_notes/Tâm/tom_tat_nghien_cuu_trien_khai.md` chưa.
**Vấn đề / quyết định:** Rà ra báo cáo chỉ *nhắc* phần lớn cản trở chứ không đưa vào kế hoạch: mô hình chỉ PCAP và E4 chéo kiến trúc bị để "làm thêm"; sơ đồ gọi OpenWrt là gateway nhưng chấm bằng đặc trưng syscall (mâu thuẫn điểm 2 của Tâm); thiếu anti-tracing, rollback, kịch bản theo họ, vòng phản hồi, đo toàn đường. Quyết định tách demo thành B1 host-assisted và B2 chỉ PCAP, đưa E1–E4 vào phải làm, thêm bảng "cản trở → cách xử lý → nơi" ở mục 2 để truy vết.
**Đã thử:** Không có.
**Kết luận / bài học:** Ghi "theo Tâm" ở phần lý thuyết chưa đủ; mỗi cản trở phải có dòng tương ứng trong kế hoạch (mục 10), nếu không thì coi như chưa xử lý. Bảng truy vết giúp kiểm lại nhanh.
**Câu hỏi mở:** Bộ dữ liệu có phát hành PCAP gốc không (ảnh hưởng B2 tính đặc trưng trên gateway hay vẫn phát lại). B2 nhóm theo địa chỉ thiết bị — cần xác nhận parquet PCAP còn cột IP nguồn. Thời gian tăng khoảng 3 ngày (bước 2b + B2).

## 2026-10-20 — Gom tiền xử lý về 1 chỗ để chuẩn bị xuất sang C (Quang)

**Bối cảnh:** REVIEW kiến trúc chỉ ra tiền xử lý viết 3 lần, 3 bản khác nhau; muốn xuất mô hình sang C thì C phải tạo đúng vector đặc trưng như Python.
**Vấn đề / quyết định:** Chỉ fit (mean điền NaN, lọc NZV, danh sách nhãn) trên train trong `preprocess.fit_transform`, kết quả là `contract` dạng dict → lưu `outputs/models/feature_contract.json` để C đọc. `data_loader` không điền NaN nữa. Đổi tên cache thành `tabular_raw_*` để không dùng nhầm cache cũ đã rò rỉ. LSTM: chia theo Hash rồi mới fit `StandardScaler`.
**Đã thử:** Lần đầu sửa xong thì user yêu cầu roll back để xem lại, sau đó làm lại y hệt.
**Kết luận / bài học:** Hold-out cây trước đây dùng mean toàn bộ dữ liệu rồi `fillna(0)` → số liệu cũ hơi lạc quan; khi chạy lại, kết quả có thể giảm nhẹ, đó là số đúng hơn chứ không phải lỗi.
**Quyết định thêm:** Đã thử chạy lại `train_tree_models.py` rồi dừng giữa chừng (lúc đang đọc STRACE, chưa ghi file nào): dự án đang ở mức nghiên cứu, chưa train lại.
**Câu hỏi mở:** Chưa chạy lại pipeline trên dữ liệu thật, số liệu cũ (nếu có) vẫn là số bị rò rỉ. Scaler của LSTM chưa vào contract — cần khi xuất LSTM. Test "C và Python cùng nhãn" chưa viết.
