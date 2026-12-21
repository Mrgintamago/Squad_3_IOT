# MỞ ĐẦU VÀ KẾT LUẬN (bản nháp đợt 4a, 21/12/2026)

> Mở đầu: giữ khung của báo cáo ngắn, chỉ sửa chỗ lệch thuật ngữ, lệch nội dung đã chốt và cập nhật "Kết cấu" theo
> Chương 1–3 mới. Kết luận: viết lại theo các quyết định S8 (ghi cả 0,795 và 0,840), bước 3, 6, 7 (hướng phát triển),
> 1.8 (lệch miền). Phần nằm giữa hai dấu `<!-- MỞ ĐẦU -->` và `<!-- KẾT LUẬN -->` là nội dung đưa vào docx.

<!-- MỞ ĐẦU -->

## 1. Lý do chọn đề tài

Thiết bị IoT như camera IP, bộ định tuyến, đầu ghi hình được triển khai với số lượng lớn nhưng thường có cấu hình yếu,
ít được cập nhật và hay giữ mật khẩu mặc định. Các họ mã độc như Mirai đã lợi dụng điểm yếu này để chiếm hàng trăm
nghìn thiết bị và dùng chúng tấn công từ chối dịch vụ [1]. Một hướng tiếp cận là dùng học máy trên dữ liệu hành vi (lời
gọi hệ thống, tài nguyên hệ thống, lưu lượng mạng) thu được khi chạy mẫu. Các công trình về botnet IoT phần lớn dùng dữ
liệu lưu lượng mạng như N-BaIoT [14] hoặc CICIoT2023 [15], một số hướng tới phát hiện sớm ngay tại biên mạng [11].

Bộ dữ liệu CIC-YNU-IoTMal 2026 [5] cung cấp cùng lúc ba nguồn dữ liệu hành vi trên bốn kiến trúc vi xử lý, kèm mã nguồn
sandbox thu thập [32]. Điều này cho phép nghiên cứu hai yêu cầu thực tế: kết quả phát hiện phải giải thích được để
chuyên viên kiểm chứng, và hệ thống phải báo động khi mẫu còn đang chạy chứ không chờ thu xong toàn bộ dữ liệu. Vì vậy
nhóm chọn đề tài "Nghiên cứu phát hiện mã độc IoT bằng học máy kết hợp AI giải thích được".

## 2. Mục tiêu nghiên cứu

- Xây dựng quy trình tiền xử lý và đánh giá không rò rỉ dữ liệu trên CIC-YNU-IoTMal 2026, so sánh các mô hình học máy
  cho bài toán phân loại họ mã độc.
- Lựa chọn đặc trưng có hệ thống và dùng SHAP để giải thích mô hình; kiểm tra các lối tắt trong dữ liệu.
- Xây dựng hệ thống phát hiện trực tuyến: sandbox chạy mẫu trên bốn kiến trúc, luồng truyền dữ liệu và máy biên, với
  tỉ lệ báo nhầm được khống chế bằng một ngưỡng hiệu chỉnh trên dữ liệu lành tính.

## 3. Đối tượng và phạm vi nghiên cứu

- Đối tượng: mã độc IoT dạng tệp thực thi ELF trên bốn kiến trúc ARM, MIPS, MIPSEL, x86, gồm các họ Mirai, Gafgyt,
  DarkNexus, Generic; ba họ có dưới 10 mẫu (Tsunami, Agent, Rudedevil) chỉ tham gia bài toán phát hiện.
- Dữ liệu: 17.023 mẫu có đủ ba nguồn strace, sar, pcap của bộ dữ liệu CIC-YNU-IoTMal 2026.
- Phạm vi: phát hiện và phân loại họ từ đặc trưng hành vi; phần trực tuyến tập trung vào bài toán báo động Mirai / lành
  tính, đánh giá bằng phát lại dữ liệu và chạy mẫu thật trong sandbox của nhóm.

## 4. Phương pháp nghiên cứu

- Nghiên cứu tài liệu: bộ dữ liệu, các công trình đã dùng bộ dữ liệu, mô hình cây, SHAP, phát hiện trực tuyến, phương
  pháp dự đoán phù hợp (conformal prediction) và các sai lầm thường gặp khi đánh giá học máy trong an toàn thông tin.
- Thực nghiệm có kiểm soát: chia dữ liệu theo Hash một lần và dùng chung cho mọi thí nghiệm; các lựa chọn được thực hiện
  trên tập kiểm định, tập kiểm thử dùng để báo cáo kết quả cuối (ngoại lệ được ghi ở mục 2.1.10).
- Xây dựng và đo đạc hệ thống: tái lập sandbox thu thập, chạy mẫu thật, đo tỉ lệ báo nhầm, tỉ lệ phát hiện, thời gian
  phát hiện và độ trễ xử lý. Mã nguồn, cấu hình và lệnh tái lập kết quả được liệt kê ở các phụ lục.

## 5. Kết cấu của báo cáo

Ngoài phần Mở đầu, Kết luận, kiến nghị, Tài liệu tham khảo và Phụ lục, báo cáo gồm ba chương:

- Chương 1. Cơ sở lý thuyết: mã độc IoT; kiến trúc vi xử lý và lời gọi hệ thống; ba nguồn dữ liệu hành vi; bộ dữ liệu;
  mô hình học máy dạng cây; SHAP; lựa chọn đặc trưng; chỉ số và nguyên tắc đánh giá; phát hiện trực tuyến và mô hình
  theo mốc; ngưỡng báo động hiệu chỉnh trên dữ liệu lành tính.
- Chương 2. Mô hình đề xuất: phần ngoại tuyến (tiền xử lý sáu bước, chuẩn hóa tên cột lời gọi hệ thống, ghép bốn kiến
  trúc theo hợp cột, căn chỉnh ba nguồn, kiểm tra lối tắt, chia dữ liệu, huấn luyện và lựa chọn đặc trưng) và phần trực
  tuyến (mô hình theo mốc, tập hiệu chỉnh, tỉ lệ vượt và ngưỡng α, môi trường thực nghiệm, luồng dữ liệu NDJSON).
- Chương 3. Kết quả thực nghiệm: kết quả ngoại tuyến trên tập kiểm thử (so sánh mô hình, mô hình gọn, SHAP, kiến trúc
  chưa thấy) và kết quả phát hiện trực tuyến khi phát lại dữ liệu và khi chạy thật.
- Phụ lục A–L: mã nguồn và cách tái lập, sandbox, cấu hình thí nghiệm, kết quả lựa chọn đặc trưng, xử lý giá trị thiếu,
  miền giá trị, chuẩn hóa tên, họ dưới 10 mẫu, hợp cột bốn kiến trúc, phát hiện trực tuyến, kết quả trực tuyến, định dạng
  NDJSON.

<!-- KẾT LUẬN -->

Đồ án đã nghiên cứu bài toán phát hiện mã độc IoT trên bộ dữ liệu CIC-YNU-IoTMal 2026 theo hai hướng ngoại tuyến và trực
tuyến. Các kết quả chính:

- Xây dựng quy trình tiền xử lý sáu bước không rò rỉ dữ liệu, trình bày theo đúng thứ tự trong mã nguồn: bỏ 23 cột strace
  bị cắt cụt tên, chuẩn hóa tên cột lời gọi hệ thống giữa bốn kiến trúc (181 xuống 133 tên, có căn cứ cho từng biến thể),
  tổng hợp mỗi mẫu thành 2.016 đặc trưng mean / std / max, ghép bốn kiến trúc theo hợp cột với điều kiện cùng nghĩa và
  cùng miền giá trị được kiểm tra cho từng nguồn, căn chỉnh ba nguồn còn 17.023 mẫu, chia theo Hash với tỉ lệ 64/16/20
  và dùng chung một phép chia cho mọi thí nghiệm.
- Phát hiện và định lượng bốn lối tắt của bộ dữ liệu (thời điểm thu thập, dấu vân tay khởi động, dấu vết môi trường
  trong sar, độ dài bản ghi). Vì vậy kết quả ngoại tuyến của bài toán lành tính / mã độc chỉ dùng để tham khảo; các mô
  hình được so sánh trên bài toán phân loại họ.
- Trên bài toán family 5 lớp, mô hình LightGBM trên 2.016 đặc trưng đạt macro-F1 0,795 trên tập kiểm thử; mô hình gọn
  K\* = 100 (50 cây, độ sâu 4) đạt 0,840 với kích thước nhỏ hơn khoảng 5,4 lần và độ trễ thấp hơn khoảng 3 lần. Khoảng tin
  cậy 95% của hai mô hình chồng nhau và macro-F1 ba lớp lớn như nhau (0,97), nên hai mô hình được xem là tương đương về
  chất lượng. Trong thử nghiệm so sánh sáu mô hình, XGBoost đạt 0,827, cũng nằm trong khoảng tin cậy của LightGBM. SHAP
  được dùng làm một trong ba tiêu chí xếp hạng đặc trưng và để giải thích mô hình.
- Xây dựng hệ thống phát hiện trực tuyến gồm sandbox bốn kiến trúc, luồng NDJSON và máy biên với 16 mô hình theo mốc.
  Xác suất của mỗi mô hình được đổi thành tỉ lệ vượt so với tập hiệu chỉnh lành tính, nhờ đó 16 mô hình dùng chung một
  ngưỡng α chọn theo mức báo nhầm 1%. Trên tập kiểm định, tỉ lệ báo nhầm là 0,67% và tỉ lệ phát hiện Mirai là 91,3%. Khi
  chạy thật, hệ thống phát hiện 36/37 lần chạy Mirai với thời gian phát hiện trung vị 4,84 giây; độ trễ xử lý một lần
  chấm tại máy biên có trung vị 1,32 ms.

**Hạn chế.**

- Tỉ lệ báo nhầm khi chạy trong sandbox của nhóm (25%, riêng ARM 8/10) cao hơn nhiều so với trên tập kiểm định (0,67%).
  Đây là biểu hiện của lệch miền: tập hiệu chỉnh lấy từ bộ dữ liệu, còn chương trình lành tính và môi trường chạy trong
  sandbox khác bộ dữ liệu.
- Hai họ ít mẫu có recall thấp (Gafgyt 0,50; Generic 0,30); ba họ dưới 10 mẫu chưa được phân loại riêng.
- Bảng đặc trưng ngoại tuyến ghép sar theo tên cột gốc, trong đó 65/313 cột sar chung chỉ các thiết bị khác nhau giữa
  các kiến trúc; mô hình trực tuyến không dùng sar nên không chịu ảnh hưởng này.
- Kết quả trên ARM kém hơn ba kiến trúc còn lại ở cả ngoại tuyến (khi giữ lại ARM) và trực tuyến; K\* từng được sửa sau
  khi đã xem kết quả kiểm thử của một lần thực hiện trước đó.

**Hướng phát triển.**

- Thu dữ liệu lành tính trong chính môi trường triển khai để hiệu chỉnh lại α, và tìm nguyên nhân báo nhầm ở ARM.
- Bổ sung chương trình lành tính thực tế (dịch vụ chạy dài, phần mềm có sẵn trên firmware) và kiểm tra lại các lối tắt
  ở mục 2.1.7.
- Ghép cột sar theo tên thiết bị thay vì theo chỉ số, bỏ cột định danh và quy các cột dung lượng về tỉ lệ; về lâu dài,
  thống nhất cấu hình máy ảo giữa các kiến trúc khi thu dữ liệu.
- Xây dựng mô hình chịu được việc thiếu một nguồn, để dùng được cả 604 mẫu có nhãn nhưng thiếu sar.
- Mở rộng phần trực tuyến sang phân loại họ sau khi báo động, kèm khả năng trả lời "không thuộc họ nào đã biết" bằng tỉ
  lệ vượt tính trên từng họ, và đánh giá trên các họ không có trong dữ liệu huấn luyện.
- Đưa mô hình gọn xuống thiết bị biên thật như bộ định tuyến IoT, kết hợp cơ chế phản ứng như cô lập thiết bị khi có
  báo động.
