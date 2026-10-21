# Intent: thiết kế lại hệ thống phát hiện mã độc IoT theo yêu cầu GVHD (Python trên môi trường ảo hóa) - Draft

2026-10-20 · Trạng thái: **đã duyệt 2026-10-20**.

## Vấn đề và bằng chứng

- **Yêu cầu mới của GVHD (2026-10-20):** mô hình ML chạy trên môi trường ảo hóa, chỉ dùng Python, không dùng C/C++/C#.
  Đặt mô hình ở thiết bị biên là đề xuất của Tâm (`docs/research_notes/Tâm/tom_tat_nghien_cuu_trien_khai.md`).
- **`spec.md` hiện tại trái yêu cầu này:** T7 thiết kế bằng C (`detectord`, TL2cgen sinh `model.c`, `make parity`,
  `build_cross.sh`), đo trên 2 chip ARM và MIPSEL.
- **`reports/Báo cáo tổng hợp - Kiến trúc phát hiện mã độc IoT.md`** viết Phần B theo hướng xuất mô hình sang C
  (`detectord`, TL2cgen); mục 7a và 7d bàn riêng về C.
- **`docs/200lab/code-architecture/REVIEW.md`** (lần 2) lấy "xuất mô hình sang C và kiểm tra khớp với Python" làm một
  trong 4 thay đổi sắp tới để chấm kiến trúc code.
- **Đã đo, chạy Python thay C là khả thi** (máy ảo OpenWrt của CIC trên QEMU, mô hình LightGBM 100 cây, 50 đặc trưng,
  dữ liệu tổng hợp, xuất bằng `m2cgen.export_to_python` ra file 415 KB chỉ cần `import math`):

  | Máy ảo | Python | Thời gian chấm 1 cửa sổ (số đo trên giả lập) | RAM đỉnh | Khớp LightGBM |
  |---|---|---|---|---|
  | ARM (OpenWrt 18.06.1) | 3.6.12 | p50 0,9–1,1 ms, p99 2,3–3,7 ms | 18 MB | lệch tối đa 5,6e-17 trên 200 dòng |
  | MIPSEL (OpenWrt SNAPSHOT) | 3.11.16 | p50 0,3–0,9 ms, p99 2,3–2,9 ms | 6–20 MB | lệch tối đa 5,6e-17 trên 200 dòng |

  Cả hai máy ảo đã chạy trọn luồng: cài Python bằng `install.sh`, mở cổng 9000, một `detector.py` thử nghiệm nhận 20
  cửa sổ từ laptop và trả 20 kết quả khớp LightGBM. Lần nạp mô hình đầu tiên trên MIPSEL mất khoảng 7 giây.
- **Phần môi trường đã sửa xong:** `emu/` và `README.md` mục 6 (commit `581ed78`, chưa push): chọn máy ảo khi cài,
  ARM là thiết bị biên chính, gói Python của OpenWrt thay cho toolchain C.

## Kết quả mong muốn

1. `spec.md` mới: yêu cầu R1… kiểm được bằng test, thiết kế, mức quy mô, bảo mật 5 mảng, rủi ro, done-check, nguồn. Đáp ứng T1–T7 của req; T7 chạy bằng Python trên thiết bị biên ARM.
2. `plan.md`: file thay đổi, thứ tự làm, test chứng minh từng yêu cầu.
3. Báo cáo tổng hợp cập nhật theo spec mới, bỏ hẳn phần C/C++/C#.
4. `REVIEW.md` cập nhật: thay đổi sắp tới (c) đổi thành "xuất mô hình sang Python thuần và kiểm tra khớp".

## Phải / không bao giờ

- **Phải:** `docs/req.png` là chuẩn; mô hình chạy trong máy ảo OpenWrt (thiết bị biên) bằng Python của OpenWrt, chỉ
  thư viện chuẩn; dữ liệu đưa vào là cửa sổ phát lại từ `dataset/*.parquet`; ARM là thiết bị biên chính, MIPSEL,
  MIPS, x86 là mở rộng; mọi thời gian đo trong QEMU ghi là "số đo trên giả lập".
- **Không bao giờ:** dùng C/C++/C#; chạy mẫu mã độc thật; coi thời gian đo trong QEMU là thời gian trên thiết bị
  thật; nhận là hệ thống "chạy trực tiếp trên thiết bị IoT" (Tâm: thiết bị IoT nằm ngoài phạm vi).

## Người và hệ thống bị ảnh hưởng

- Nhóm Squad_3 (người build), GVHD và hội đồng (người chấm).
- File: `docs/200lab/system-design/spec.md`, `plan.md` (mới), báo cáo tổng hợp trong `reports/`,
  `docs/200lab/code-architecture/REVIEW.md`. `emu/` và `README.md` mục 6 đã sửa, chỉ đối chiếu lại.

## Không làm trong lần này

- Viết code `detector.py`, `replay_feeder.py`, `export_model.py` (thuộc bước Build sau khi duyệt `plan.md`).
- Sửa `src/` (tiền xử lý, train). Các vấn đề trong `REVIEW.md` vẫn giữ nguyên thứ tự xử lý.
- Thu dữ liệu mới bằng máy ảo; chạy thử Python trên MIPS và x86.

## Đã chốt theo req và Tâm

1. **SHAP (T4) chạy trên máy chủ, thiết bị biên chỉ chấm điểm và báo động.** Req chỉ yêu cầu "sử dụng SHAP/LIME để
   giải thích kết quả phát hiện", không nói chạy ở đâu. Tâm (bảng 3 tầng) xếp "trích xuất đặc trưng và suy luận bằng
   mô hình rút gọn" vào thiết bị biên, còn "huấn luyện, giải thích mô hình bằng SHAP, huấn luyện lại" vào máy chủ; Tâm
   cũng ghi: nếu SHAP chạy bất đồng bộ thì báo cáo riêng độ trễ giải thích. Python của OpenWrt không có numpy, shap,
   lightgbm, nên cách này cũng là cách khả thi. Demo vẫn hiển thị cảnh báo kèm các đặc trưng SHAP hàng đầu như Tâm đề xuất, phần hiển thị
   nằm trên máy chủ.
2. **Mô hình chạy trên thiết bị biên là mô hình chỉ dùng pcap.** Tâm: "mô hình tại gateway chỉ sử dụng lưu lượng mạng
   (PCAP-only)", "phương án khả thi nhất để triển khai vì gateway có thể quan sát lưu lượng mạng mà không cần can thiệp
   vào thiết bị IoT", và thiết kế demo dùng "bộ phân loại PCAP-only". Mô hình đầy đủ (strace, sar, pcap) train ở T3 dùng
   để so sánh; chạy mô hình đầy đủ trên thiết bị biên (có thiết bị hỗ trợ) là mở rộng.

3. **Báo cáo tổng hợp, spec và REVIEW bỏ hẳn C/C++/C#** (chốt 2026-10-20, theo GVHD): không giữ mục "phương án
   đã bỏ"; chỉ ghi một dòng rằng đề tài không dùng C/C++/C# theo yêu cầu GVHD.

## Câu hỏi còn mở

none — 3 câu đã chốt ở mục trên.
