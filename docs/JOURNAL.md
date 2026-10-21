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
