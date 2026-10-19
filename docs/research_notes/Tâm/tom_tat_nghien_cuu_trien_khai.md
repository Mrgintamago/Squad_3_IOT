# Tóm Tắt Nghiên Cứu Triển Khai Phát Hiện Mã Độc IoT (IoT Malware Deployment Study)

Tài liệu này là bản dịch chi tiết sang tiếng Việt (kèm thuật ngữ chuyên ngành tiếng Anh) toàn bộ nội dung phân tích, tổng quan tài liệu nghiên cứu và định hướng thực nghiệm cho đề tài phát hiện mã độc IoT tại biên (`Edge-based IoT Malware Detection`).

## Phần 1: Đánh Giá Ban Đầu Từ Nhánh Mã Nguồn Chính (Master Branch Assessment)

### Định hướng phạm vi đề tài (Project Scoping)
Sau khi rà soát nhánh chính (`master branch`) của kho mã nguồn (`repository`), hướng đi phù hợp và an toàn nhất là định hình đề tài thành một **nghiên cứu triển khai thực tế (`deployment study`)** thay vì tuyên bố hệ thống "chạy trực tiếp trên thiết bị IoT (`runs on the IoT device / on-device detection`)". Việc cố gắng bảo vệ luận điểm phát hiện trực tiếp trên thiết bị IoT sẽ khiến bạn rất dễ gặp rủi ro khi phản biện trước hội đồng bảo vệ khóa luận (`defense committee`). Những nhận xét chi tiết từ đồng đội của bạn hoàn toàn chính xác, và chính kết quả thực nghiệm hiện tại cũng đang củng cố điều đó.

### Lý do phát hiện thời gian thực trên thiết bị (On-device Real-time Detection) không phù hợp với Pipeline hiện tại

* **Đòi hỏi toàn bộ quá trình thực thi cho mỗi dự đoán (`Full execution run per prediction`):** Tệp `data_loader.py` hiện gom nhóm dữ liệu hoạt động hệ thống (`SAR`), lời gọi hệ thống (`strace`) và gói tin mạng (`PCAP`) theo mã băm (`Hash`), sau đó tính giá trị trung bình (`mean`), độ lệch chuẩn (`std`) và giá trị lớn nhất (`max`) trên toàn bộ quá trình thực thi của mẫu mã độc trong môi trường giả lập (`full sandbox execution`). Do đó, hệ thống chỉ có thể phân loại sau khi mã độc đã chạy xong. Đây là cơ chế phát hiện ngoại tuyến (`offline detection`), không phải thời gian thực (`real-time`).
* **Quá tải tài nguyên thu thập dữ liệu đối với thiết bị (`Heavy data collection overhead`):** Công cụ `strace` chiếm tới 465 trên tổng số 1.147 đặc trưng (`features`) và hoạt động thông qua cơ chế theo dõi tiến trình (`ptrace`). Cơ chế này làm chậm đáng kể tiến trình đang bị theo dõi (`traced process`), chưa kể một số mã độc IoT (`IoT malware`) có cơ chế tự kiểm tra xem chúng có đang bị theo dõi hay không (`anti-tracing`). Việc chạy đồng thời `sar`, `strace` và bắt gói tin (`packet capture`) trên một chiếc camera hoặc bộ định tuyến (`router`) chỉ có 32–64 MB RAM là điều không thực tế.
* **Bộc lộ tính dễ tổn thương qua kiểm thử chéo kiến trúc (`Cross-architecture fragility`):** Khi huấn luyện mô hình không có kiến trúc `ARM` rồi đem kiểm thử trên `ARM`, chỉ số `macro-F1` tụt xuống chỉ còn `0.28`. Độ chuẩn xác (`precision`) đối với họ mã độc `Mirai` giảm xuống `0.58`, với `1,923` cảnh báo giả (`false positives`) so với `2,696` phát hiện đúng (`true positives`). Đây là minh chứng điển hình cho hiện tượng "môi trường thay đổi nhỏ khiến mô hình sụp đổ" (`environment shift`), đồng thời là kết quả thực nghiệm rất tốt để trình bày trước hội đồng như một động lực nghiên cứu (`research motivation`).

### Cách xác định lại phạm vi nghiên cứu theo kiến trúc 3 tầng (Three-tier Architecture)

Sử dụng kiến trúc 3 tầng và phân định rõ tầng nào bạn trực tiếp triển khai trong đồ án:

| Tầng kiến trúc (Tier) | Vai trò (Role) | Phạm vi trong đồ án (In your project) |
| :--- | :--- | :--- |
| **Thiết bị IoT (`IoT device`)** | Chỉ đóng vai trò cảm biến (`Sensor only`): thu thập dữ liệu đo lường nhẹ (`light telemetry`) và lưu lượng mạng (`network traffic`) | Nằm ngoài phạm vi (`Out of scope` — đề xuất làm hướng phát triển tương lai / `future work`) |
| **Thiết bị biên (`Edge gateway` — Raspberry Pi hoặc Router)** | Trích xuất đặc trưng (`Feature extraction`) và suy luận (`inference`) bằng mô hình rút gọn (`compact model`) | **Nằm trong phạm vi: có đo lường thực nghiệm (`In scope: measured`)** |
| **Máy chủ hoặc Đám mây (`Server or cloud`)** | Huấn luyện (`Training`), giải thích mô hình bằng `SHAP` (`SHAP explanations`), huấn luyện lại (`retraining`) | Nằm trong phạm vi (những phần bạn đã thực hiện sẵn) |

Tiếp theo, cụ thể hóa khái niệm "thời gian thực" (`real-time`) thành 3 yếu tố có thể đo lường trực tiếp:

1. **Thời gian phát hiện (`Time-to-detection`):** Mỗi dòng dữ liệu `strace` vốn đã là một cửa sổ gồm 20 lời gọi hệ thống (`20-call window`). Hãy tính toán lại các đặc trưng chỉ từ $N$ cửa sổ đầu tiên (hoặc $T$ giây đầu tiên) và vẽ biểu đồ tương quan giữa `F1`, độ phủ (`recall`) của `Mirai` theo $N$. Một kết luận như *"Mirai đạt recall ≥ 0.95 sau X cửa sổ quan sát"* là một kết quả thời gian thực rất thuyết phục và có thể trích xuất ngay từ dữ liệu sẵn có.
2. **Mô hình rút gọn (`Compact model`):** Giữ lại 20–50 đặc trưng quan trọng nhất theo `SHAP` (`top 20–50 SHAP features`), huấn luyện lại (`retrain`) và báo cáo chỉ số `F1` tương ứng với dung lượng mô hình (`model size`), mức tiêu thụ `RAM` và độ trễ trên mỗi mẫu (`latency per sample`). Đồng thời, hãy thử nghiệm một mô hình chỉ dùng dữ liệu mạng (`PCAP-only model`). Đây là phương án khả thi nhất để triển khai vì `gateway` có thể quan sát lưu lượng mạng mà không cần can thiệp vào thiết bị IoT, đồng thời tái sử dụng trực tiếp công sức làm `SHAP` của bạn thay vì để nó tách biệt thành một chương rời rạc.
3. **Độ trễ trên phần cứng biên (`Latency on edge hardware`):** Chạy `LightGBM` trên bo mạch `Raspberry Pi` (sử dụng kiến trúc `ARM`, khớp với một trong các kiến trúc trong tập dữ liệu của bạn; nếu không có phần cứng thật thì dùng `QEMU`). Báo cáo số mili-giây cho mỗi lần suy luận (`milliseconds per inference`) và mức bộ nhớ đỉnh (`peak memory`). Khi đó, tuyên bố "gần thời gian thực" (`near-real-time`) sẽ dựa trên các con số thực chứng.

Đối với đề cương báo cáo, nên điều chỉnh mục tiêu cuối từ *"Xây dựng mô hình… đáp ứng thời gian thực"* thành:

> *"Đánh giá khả năng phát hiện gần thời gian thực: thời gian phát hiện sớm theo số cửa sổ quan sát, độ trễ suy luận và kích thước mô hình rút gọn trên thiết bị biên (gateway)."*

### Quy trình xử lý sau khi phát hiện thành công (Post-detection Response Pipeline)

Đây là bước giúp phần Trí tuệ nhân tạo có thể giải thích (`Explainable AI - XAI`) phát huy giá trị thực tiễn thông qua một luồng phản ứng (`response pipeline`):

1. **Cảnh báo kèm lời giải thích (`Alert with an explanation`):** Đầu ra của hệ thống là họ mã độc được dự đoán (`predicted family`) cộng với các lý do cục bộ từ `SHAP` (`local SHAP reasons`). Ví dụ, một cảnh báo `Mirai` có thể chỉ rõ giá trị cao bất thường ở `strace_Call_send_mean`, `wait4` và đặc trưng lưu lượng `Telnet`. Nhờ đó, chuyên viên phân tích (`analyst`) có thể kiểm tra cảnh báo trong vài giây thay vì phải tin tưởng mù quáng vào một "hộp đen" (`black box`).
2. **Phản ứng phân cấp theo độ tin cậy (`Responses scaled to confidence`):**
   * **Độ tin cậy thấp hoặc trung bình (`Low or medium confidence`):** Ghi nhận cảnh báo (`log the alert`) và đẩy về bảng điều khiển (`dashboard`) hoặc hệ thống quản lý sự kiện bảo mật (`SIEM`).
   * **Độ tin cậy cao (`High confidence`):** Thiết bị `gateway` tự động cách ly thiết bị nhiễm (`quarantine`), chẳng hạn chuyển thiết bị sang một mạng `VLAN` cô lập (`isolated VLAN`), hoặc chặn kết nối `Telnet` chiều đi trên cổng `23/2323` và giới hạn tốc độ (`rate-limit`) lưu lượng quét mạng (`scanning traffic`).
   * **Cơ sở biện luận từ số liệu dương tính giả (`False-positive justification`):** Với `precision` trên kiến trúc `ARM` ở mức `0.58`, việc chặn tự động vô điều kiện sẽ làm ngắt kết nối cả các thiết bị bình thường (`healthy devices`), do đó hành động tự động bắt buộc phải yêu cầu ngưỡng độ tin cậy cao.
3. **Kịch bản ứng phó riêng cho từng họ mã độc (`A response playbook for each family`):** Vì mô hình của bạn là phân loại đa lớp (`multi-class`), họ mã độc được dự đoán sẽ quyết định kịch bản xử lý (`playbook`). Ví dụ với `Mirai`: mã độc này cư trú trên bộ nhớ tạm (`in-memory`), nên khởi động lại (`reboot`) sẽ xóa được nó; nhưng thiết bị sẽ bị tái nhiễm (`reinfect`) chỉ trong vài phút nếu không đổi thông tin đăng nhập mặc định (`default credentials`) và đóng cổng `Telnet`. Vì vậy, quy trình khắc phục chuẩn là: khởi động lại (`reboot`) $\rightarrow$ đổi mật khẩu (`change credentials`) $\rightarrow$ cập nhật phần mềm hệ thống (`update firmware`).
4. **Vòng lặp phản hồi (`A feedback loop`):** Các mẫu phân loại sai đã được xác nhận (`confirmed misclassifications`) sẽ được đưa ngược vào quá trình huấn luyện lại (`retraining`). Đây là nơi ý kiến của đồng đội bạn về việc *"nghiên cứu quy luật của các mẫu bị phân loại sai"* (`study the patterns of misclassified samples`) ghép nối một cách tự nhiên nhất.

### Thiết kế bản thử nghiệm (Demo) và lưu ý về chỉ số báo cáo

* **Bản Demo khả thi (`A demo you can actually build`):** Phát lại các cửa sổ kiểm thử (`test windows`) dưới dạng luồng dữ liệu (`stream`) đi vào một dịch vụ nhỏ trên `gateway`. Dịch vụ này cập nhật các đặc trưng trượt (`rolling features`), chạy `LightGBM`, hiển thị dự đoán kèm các đặc trưng `SHAP` hàng đầu, và kích hoạt lệnh cách ly giả lập (chẳng hạn in quy tắc tường lửa `iptables` lên màn hình). Mô hình này trình diễn trọn vẹn chuỗi **Phát hiện (`detect`) $\rightarrow$ Giải thích (`explain`) $\rightarrow$ Phản ứng (`respond`)** mà không cần phần cứng IoT thật.
* **Lưu ý về chỉ số đánh giá (`Evaluation metrics framing`):** Độ chính xác tổng thể (`accuracy`) đạt `0.99` nhưng `macro-F1` chỉ khoảng `0.70`, cho thấy một số họ mã độc quy mô nhỏ (`small families`) đang có kết quả kém. Hội đồng chắc chắn sẽ đặt câu hỏi về điểm này. Tệp `README` của bạn đã nêu rõ việc dùng `F1-macro` và `MCC` (`Matthews Correlation Coefficient`) làm chỉ số chính — hãy giữ nguyên cách tiếp cận đó trong báo cáo.

## Phần 2: Tổng Quan Tài Liệu & Hiệu Chỉnh Phương Pháp Luận Chuyên Sâu (In-depth Literature Review & Methodological Corrections)

Các nghiên cứu học thuật hiện hành ủng hộ mạnh mẽ hướng nghiên cứu triển khai tại biên (`edge-deployment study`), nhưng **một số nhận định trong bản đánh giá ở Phần 1 cần được hiệu chỉnh lại**. Hướng đi khóa luận vững chắc nhất là đo lường xem chất lượng phát hiện thay đổi như thế nào khi giới hạn mô hình ở các đặc trưng có thể quan sát được từ `gateway` (`observable gateway features`), rút ngắn chu kỳ quan sát (`shorter observation periods`) và áp dụng giới hạn tài nguyên thực tế (`realistic resource limits`).

*(Lưu ý: Phân tích dưới đây coi số lượng đặc trưng và kết quả đánh giá bạn cung cấp là ngữ cảnh đầu vào, chưa kiểm tra trực tiếp kho mã nguồn của bạn).*

### Đối chiếu các hệ thống nghiên cứu liên quan mật thiết (Related Systems)

| Công trình nghiên cứu (Research) | Nội dung đã chứng minh (What it establishes) | Mối liên hệ với khóa luận của bạn (How it relates to your thesis) |
| :--- | :--- | :--- |
| **Kitsune — NDSS 2018** | Phát hiện bất thường mạng trực tuyến (`online network anomaly detection`) sử dụng thống kê tăng dần (`incremental statistics`) và tổ hợp bộ tự mã hóa (`ensemble of autoencoders`), có thực nghiệm trên Raspberry Pi. | Tiền lệ vững chắc cho việc trích xuất đặc trưng theo luồng (`streaming feature extraction`) và đo lường tài nguyên. Hệ thống này phát hiện bất thường (`anomalies`) chứ không định danh họ tệp thực thi (`executable families`). |
| **N-BaIoT — 2018** | Phát hiện hành vi thiết bị IoT bị xâm nhập (`compromised IoT behavior`) bằng `autoencoders` hướng thiết bị và thống kê mạng trên nhiều khung thời gian quan sát (`observation scales`). | Củng cố việc xây dựng mô hình cơ sở chỉ dùng gói tin (`PCAP-only baseline`) và đánh giá độ trễ phát hiện (`detection delay`) tách biệt với độ chính xác phân loại (`classification accuracy`). |
| **EDIMA — 2019; mở rộng 2022** | Phát hiện hành vi quét mạng của bot (`bot scanning`) và hoạt động điều khiển (`command-and-control / C&C`) tại `gateway`. | Tài liệu tham chiếu gần nhất về mặt ý tưởng phát hiện sớm trước khi cuộc tấn công tiếp theo nổ ra. Tuy nhiên, bản thảo được kiểm tra mô tả rõ đây là bộ phát hiện ngoại tuyến (`offline detector`) dùng các phiên bắt gói tin (`capture sessions`). |
| **IoT-KEEPER — IEEE TNSM 2020** | Kết hợp phân loại lưu lượng tại `gateway` với việc hạn chế quyền truy cập mạng của thiết bị đáng ngờ (`network access restrictions`). | Tiền lệ trực tiếp cho mô hình trình diễn "phát hiện và cô lập" (`detect-and-contain demonstration`). Đánh giá của bài báo bao gồm cả mức tiêu thụ tài nguyên của bộ điều khiển (`controller`). |
| **Realguard — Sensors 2022** | Triển khai phát hiện xâm nhập mạng (`network intrusion detection`) trên Raspberry Pi, đạt tốc độ xử lý khoảng `10,600` gói tin/giây (`packets per second`). | Tài liệu tham khảo triển khai hữu ích, bao gồm trích xuất đặc trưng và trình quản lý hành động (`action manager`). Nhãn phân loại là các lớp tấn công mạng (`network attack classes`), khác với nhãn họ mã độc (`malware-family labels`). |
| **ENIMANAL — Computers & Security 2023** | Sử dụng biểu diễn ngữ nghĩa lời gọi hệ thống (`semantic system-call representations`) và đồ thị (`graphs`) để phân tích mã độc đa kiến trúc (`cross-architecture malware analysis`). | Rất liên quan khi thảo luận liệu các đặc trưng của bạn nắm bắt được hành vi chung có tính khả chuyển (`portable behavior`) hay chỉ là các quy luật phụ thuộc kiến trúc phần cứng (`architecture-specific patterns`). |

**Lưu ý khi trích dẫn và đối sánh:**
Các bài báo trên là cơ sở định hình thiết kế thực nghiệm, nhưng điểm số bề nổi (`headline scores`) của chúng không thể so sánh trực tiếp với nhau vì khác biệt về tập dữ liệu (`datasets`), nhãn (`labels`), chu kỳ quan sát (`observation periods`), phần cứng (`hardware`) và đơn vị đánh giá (`evaluation units`).
Một ví dụ rất đáng chú ý là **EDIMA**: bản thảo của nhóm tác giả báo cáo mất **415.6 giây** để phát hiện lưu lượng độc hại, thêm **342.4 giây** nữa để xác định con `bot` đầu tiên chịu trách nhiệm, và tiêu thụ trung bình **96.2 MB RAM** trên Raspberry Pi 3B+. Con số này minh họa rõ tại sao cần phải phân biệt rạch ròi giữa **phát hiện sớm trong vòng đời tấn công (`early in an attack lifecycle`)** và **tính toán nhanh (`fast computation`)**.

### Các công trình mới năm 2026 tác động trực tiếp đến phương pháp đánh giá

* **Bản thảo tháng 8/2026 kiểm toán tập dữ liệu `CIC-YNU-IoTMal2026` (`August 2026 preprint audit`):** Kiểm tra vấn đề rò rỉ mã băm (`hash leakage`), chấm điểm theo cửa sổ so với theo tệp thực thi (`window-versus-binary scoring`), xử lý nhãn (`label handling`) và tách biệt kiến trúc kiểm thử (`architecture holdouts`). Công trình này cực kỳ sát với chủ đề của bạn. Dù bài toán phát hiện nhị phân (`binary-detection task`) của họ khác với bài toán phân loại họ mã độc (`family classification`) của bạn, hãy xem đây là tài liệu liên quan thiết yếu (`essential related work`) khi định nghĩa tính mới (`defining novelty`).
* **Nghiên cứu được chấp nhận tại `IEEE CCNC 2026`:** So sánh `LightGBM`, `Random Forest`, `Logistic Regression` và `MLP` trong điều kiện khan hiếm dữ liệu (`data scarcity`) và trôi dạt dữ liệu theo thời gian (`temporal drift`) trên tập dữ liệu `IoT-23`. Nghiên cứu này củng cố việc đánh giá tính bền vững (`robustness`) vượt ra ngoài một phép chia ngẫu nhiên đơn lẻ (`single random split`).

### 6 điểm hiệu chỉnh quan trọng đối với lời khuyên ban đầu ở Phần 1

1. **Phát hiện trực tiếp trên thiết bị (`On-device detection`) vẫn khả thi nếu dùng thiết kế khác:** Một nghiên cứu trên bộ điều nhiệt dùng vi điều khiển `ESP32` đã chứng minh khả năng phát hiện bằng mô hình cây nhúng (`embedded tree-based detection`). Điều này không có nghĩa là luồng xử lý đa phương thức (`multimodal pipeline`) hiện tại của bạn chạy được trên thiết bị, nhưng nó bác bỏ nhận định tuyệt đối rằng "không thể phát hiện trên thiết bị".
2. **Đưa quá trình suy luận sang `gateway` không làm cho các đặc trưng hệ thống (`host features`) tự động xuất hiện:** Một `gateway` thụ động (`passive gateway`) không thể thu thập dữ liệu `strace` hay `SAR` của một thiết bị khác nếu không cài đặt công cụ đo đạc trên thiết bị đầu cuối (`endpoint instrumentation`). Do đó, ứng viên triển khai thực tế của bạn phải là mô hình **chỉ dùng dữ liệu mạng (`PCAP-only`)**, hoặc phải được mô tả rõ ràng là **có sự hỗ trợ từ thiết bị chủ (`host-assisted`)**.
3. **Trình giả lập `QEMU` không thể dùng để khẳng định hiệu năng của `Raspberry Pi`:** Tài liệu chính thức của `QEMU` nêu rõ cơ chế đếm lệnh (`instruction counting`) của nó không phải là giả lập chính xác theo chu kỳ xung nhịp (`not cycle-accurate emulation`). Chỉ nên dùng `QEMU` để kiểm thử tính tương thích (`compatibility testing`) và phải gắn nhãn rõ các số đo thời gian đó là **số đo trên trình giả lập (`emulator measurements`)**.
4. **Dương tính giả (`False positives`) của `Mirai` không nhất thiết là các thiết bị lành tính (`healthy devices`):** Số liệu bạn cung cấp cho thấy `precision` đạt $2696 / (2696 + 1923) \approx 0.584$. Trong phân loại đa lớp (`multiclass classification`), 1,923 trường hợp dương tính giả đó có thể bao gồm **các họ mã độc khác bị phân loại nhầm thành `Mirai`**. Bạn cần kiểm tra hàng dữ liệu lành tính (`benign row`) trong ma trận nhầm lẫn (`confusion matrix`) để định lượng chính xác số thiết bị bình thường bị gắn cờ nhầm.
5. **Lấy $N$ dòng đầu tiên không tự động trở thành một thực nghiệm phát hiện sớm (`early-detection experiment`):** Bạn bắt buộc phải xác lập đúng thứ tự thời gian (`chronological order`), bước nhảy cửa sổ (`window stride`), tính sẵn có của đặc trưng (`feature availability`) và sự đồng bộ giữa các nguồn dữ liệu (`alignment across modalities`). Ngoài ra, việc tổng hợp dữ liệu toàn phiên (`full-run aggregation`) chỉ đòi hỏi kết thúc chu kỳ quan sát (`end of the observation period`) chứ không nhất thiết phải đợi mã độc tự kết thúc hoàn toàn (`natural termination`).
6. **`SHAP` giải thích sự phụ thuộc của mô hình (`model reliance`), không chứng minh nguyên nhân lây nhiễm (`infection causality`):** Đóng góp điểm `SHAP` cao từ đặc trưng `wait4` hay một đặc trưng mạng không chứng minh hành vi thực sự của `Mirai` và cũng không tự động quyết định cách khắc phục (`remediation`). Chính tài liệu hướng dẫn mới nhất của `SHAP` cũng phân biệt rõ giữa **quy gán mức độ đóng góp (`attribution`)** và **quan hệ nhân quả (`causation`)**.

### Nguồn gốc tập dữ liệu (Dataset Provenance) và sự lệch pha khi triển khai (Deployment Mismatch)

* **Nguồn gốc tập dữ liệu `CIC-YNU-IoTMal`:** Tập dữ liệu này khớp chặt chẽ với mô tả `SAR/STRACE/PCAP` của bạn. Tài liệu chính thức từ Đại học New Brunswick (`UNB`) mô tả quá trình thu thập dữ liệu qua `QEMU/OpenWrt` trên 4 kiến trúc phần cứng và nêu rõ **các chương trình lành tính (`benign programs`) được tạo ra bằng mô hình ngôn ngữ lớn (`LLMs`)**. Nếu đây là tập dữ liệu của bạn, việc kiểm thử bổ sung trên các tác vụ thiết bị lành tính thông thường (`ordinary benign device workloads`) sẽ rất có giá trị: bản thân tập dữ liệu chuẩn (`benchmark`) không thể xác lập tỷ lệ báo động giả (`false-alarm rate`) cho camera hoặc router thực tế.
* **Sự lệch pha trong gom nhóm đặc trưng (`Feature grouping mismatch`):** Môi trường `sandbox` biết rõ mã băm (`Hash`) của tệp thực thi; trong khi một `gateway` thụ động ngoài thực tế thường chỉ quan sát được địa chỉ thiết bị (`devices`) và các luồng mạng (`flows`). Cơ chế gom nhóm đặc trưng trực tiếp (`live feature grouping`) của bạn không thể phụ thuộc vào việc biết trước mã `Hash` của tệp nhị phân mã độc.

### Câu hỏi nghiên cứu đề xuất (Proposed Research Question) và Hệ thống thực nghiệm

> **Câu hỏi nghiên cứu:** *"Chất lượng phát hiện của bộ phân loại mã độc IoT đa phương thức sẽ giữ lại được bao nhiêu khi bị giới hạn ở các đặc trưng quan sát được tại gateway (`gateway-observable features`), khung thời gian quan sát ngắn (`short observation horizons`) và mô hình rút gọn (`compact model`) trong điều kiện dịch chuyển kiến trúc phần cứng (`architecture shift`)?"*

Câu hỏi trên tạo ra một bộ 5 thực nghiệm vừa sức và có tính bảo vệ cao trước hội đồng (`manageable, defensible experiment set`):

| Thực nghiệm (Experiment) | Nội dung đối sánh (Comparison) | Các chỉ số cần báo cáo (What you should report) |
| :--- | :--- | :--- |
| **Tính sẵn có của dữ liệu đo lường (`Telemetry availability`)** | Chỉ dùng `PCAP` (`PCAP-only`) so với `SAR`, `STRACE` và kết hợp đa nguồn (`fusion`) | `Macro-F1`, `MCC`, độ phủ từng họ (`per-family recall`), yêu cầu thu thập dữ liệu (`collection requirements`) |
| **Phát hiện sớm (`Early detection`)** | Tính toán lại đặc trưng từ các đoạn tiền tố nhân quả dài dần (`progressively longer causal prefixes`) | `Recall` theo từng mốc quan sát (`horizon`), cảnh báo giả (`false alerts`), tỷ lệ không phát hiện được (`undetected fraction`) |
| **Thu gọn mô hình (`Model reduction`)** | Toàn bộ đặc trưng (`full features`) so với tập con chọn lọc (`selected subsets`) và cây quyết định nhỏ hơn (`smaller trees`) | Chất lượng dự đoán (`quality`), dung lượng mô hình (`model bytes`), tổng `RAM`, độ trễ phân vị `p50/p95/p99` (`latency`) |
| **Khả năng tổng quát hóa (`Generalization`)** | Lần lượt giữ lại từng kiến trúc để kiểm thử độc lập (`hold out each architecture in turn`) | Đánh giá riêng biệt giữa phát hiện nhị phân (`binary detection`) và phân loại họ mã độc (`family classification`) |
| **Phản ứng vận hành (`Operational response`)** | Chỉ cảnh báo (`alert-only`) so với mô phỏng giới hạn mạng có cổng kiểm soát (`simulated gated restriction`) | Số lần hạn chế nhầm (`false restrictions`), sự cố bỏ lọt (`missed incidents`), độ trễ phản ứng (`response delay`) |

### Các nguyên tắc kiểm soát thực nghiệm và đánh giá toàn trình

* **Kiểm soát rò rỉ dữ liệu (`Data leakage controls` — theo chuẩn `TESSERACT` và `Dos and Don'ts of Machine Learning in Computer Security`):** Đối với phát hiện sớm, chỉ dùng đơn vị "giây" nếu nhãn thời gian (`timestamps`) đáng tin cậy còn giữ lại sau bước tiền xử lý; nếu không, hãy báo cáo theo ngân sách cửa sổ có thứ tự (`ordered-window budgets`). Giữ tất cả các đoạn tiền tố (`prefixes`) và các phương thức dữ liệu (`modalities`) của cùng một tệp thực thi nằm trong cùng một tập chia (`split`), đồng thời thực hiện chọn lọc đặc trưng (`feature selection`) và tinh chỉnh ngưỡng (`threshold tuning`) hoàn toàn bên trong tập huấn luyện/kiểm định (`training/validation partitions`).
* **Đo lường toàn trình từ quan sát đến cảnh báo (`Complete path measurement`):** Phép đo suy luận vài mili-giây (`millisecond inference benchmark`) chưa bao gồm thời gian thu thập bằng chứng (`evidence collection`), trích xuất (`extraction`), xếp hàng đợi (`queueing`) và xử lý chính sách (`policy processing`). Nếu `SHAP` làm trễ cảnh báo, hãy tính cả chi phí đó; nếu `SHAP` chạy bất đồng bộ (`asynchronously`), hãy báo cáo riêng độ trễ giải thích (`explanation delay`).
* **Đánh giá tính hữu ích của khả năng giải thích (`Explainability usefulness`):** `TreeExplainer` cung cấp nền tảng giải thích cho tổ hợp cây (`tree ensembles`), trong khi `DeepAID` liên quan mật thiết đến các giải thích hướng bảo mật và phản hồi của chuyên viên phân tích. Đóng góp của bạn có thể tập trung kiểm tra **độ ổn định của lời giải thích (`explanation stability`)** qua các kiến trúc và khung thời gian quan sát khác nhau, bao gồm cả các trường hợp báo động giả (`false alarms`) và dự đoán sai họ mã độc (`wrong-family predictions`).
* **Thiết kế trình diễn (`Demonstration design`):** Sử dụng kỹ thuật phát lại vết dữ liệu kiểm thử tách biệt (`held-out trace replay`), đặc trưng tăng dần (`incremental features`), bộ phân loại `PCAP-only`, lời giải thích `SHAP`, và mô phỏng cô lập có cơ chế khôi phục (`simulated containment with rollback`). Chọn ngưỡng hành động (`action thresholds`) dựa trên tập dữ liệu `validation` và đo lường tỷ lệ chặn nhầm (`false-restriction rate`) — chỉ dựa vào độ tự tin cao của mô hình (`high model confidence`) là chưa đủ.
* **Đóng góp cốt lõi mạnh nhất (`Strongest contribution`):** Cung cấp bằng chứng thực nghiệm chỉ rõ **khi nào bộ phát hiện bắt đầu phát huy tác dụng, nó thực sự cần loại dữ liệu đo lường (`telemetry`) nào, chi phí triển khai là bao nhiêu, và nó thất bại ở đâu**. Điều này mang lại cho hội đồng bảo vệ nhiều giá trị để đánh giá hơn rất nhiều so với việc chỉ trình bày thêm một bộ phân loại có độ chính xác cao hay một giao diện bảng điều khiển (`dashboard`).

## Phần 3: Giải Thích Ngắn Gọn, Dễ Hiểu Khi Trình Bày (Simplified Explanation)

Dự án của bạn hoàn toàn có giá trị thực tiễn mà không cần phải nhồi nhét toàn bộ hệ thống chạy trực tiếp trên một chiếc camera hay router. Các nghiên cứu hiện có đều ủng hộ việc đặt bộ phát hiện trên một **thiết bị biên (`gateway`)** nằm gần đó — tức một máy tính nhỏ giám sát lưu lượng mạng đi qua từ nhiều thiết bị IoT.

Bạn có thể tóm tắt ngắn gọn đề tài của mình như sau:

> *"Chúng tôi nghiên cứu xem có thể phát hiện mã độc IoT nhanh đến mức nào, cần tối thiểu bao nhiêu thông tin, và liệu bộ phát hiện có thể chạy trên một thiết bị gateway nhỏ gọn hay không. Chúng tôi cũng giải thích các dự đoán của mô hình và trình diễn quy trình xử lý tự động sau khi phát ra cảnh báo."*

### Các nghiên cứu đi trước đã xây dựng từng mảnh ghép của ý tưởng này
* **Kitsune và N-BaIoT:** Phát hiện hoạt động đáng ngờ bằng cách quan sát lưu lượng mạng (`network traffic`).
* **EDIMA:** Tìm kiếm dấu hiệu của `bot` trước khi nó phát động một cuộc tấn công lớn hơn.
* **IoT-KEEPER:** Phát hiện các thiết bị đáng ngờ và giới hạn quyền truy cập mạng của chúng.
* **Realguard:** Chạy bộ phát hiện trực tiếp trên bo mạch `Raspberry Pi`.

Vì vậy, công trình của bạn cần chỉ ra **điều gì hoạt động hiệu quả trong điều kiện cụ thể của bạn, chi phí tài nguyên là bao nhiêu, và giới hạn thất bại của nó nằm ở đâu**.

### Lựa chọn quan trọng nhất: Bộ phát hiện sử dụng thông tin nào?

| Loại thông tin (Information) | Gateway có thể tự thu thập mà không cần cài phần mềm lên thiết bị IoT không? |
| :--- | :--- |
| **Lưu lượng mạng (`Network traffic — PCAP`)** | **Có**, nếu lưu lượng mạng đó đi qua `gateway` |
| **Lời gọi hệ thống (`System calls — strace`)** | **Không** |
| **Hoạt động CPU và bộ nhớ (`CPU and memory activity — SAR`)** | **Không** |

Việc chuyển mô hình sang `gateway` không giúp `gateway` nhìn thấy hoạt động bên trong thiết bị IoT. Đó là lý do bạn nên so sánh trực tiếp hai phiên bản:
* **Mô hình đầy đủ (`Full model`):** Sử dụng cả `PCAP`, `strace` và `SAR`.
* **Mô hình tại Gateway (`Gateway model`):** Chỉ sử dụng lưu lượng mạng (`PCAP-only`).

Phép so sánh này trả lời trực tiếp câu hỏi: **Chúng ta mất đi bao nhiêu độ chính xác khi chỉ sử dụng loại thông tin dễ thu thập hơn trong thực tế?**

### 4 Thực nghiệm chính cần thực hiện (Four Main Experiments)

1. **Hệ thống có thể phát hiện mã độc sớm đến mức nào (`How early can it detect malware`)?**
   Chỉ cung cấp cho mô hình phần đầu của mỗi bản ghi, sau đó tăng dần lượng dữ liệu và kiểm tra xem khả năng phát hiện cải thiện ra sao. Bạn phải xác nhận các bản ghi được sắp xếp đúng thứ tự thời gian (`time order`). Nếu thiếu nhãn thời gian (`timestamps`), hãy báo cáo theo số lượng cửa sổ (`number of windows`) thay vì số giây.
2. **Mô hình có thể thu gọn hơn được không (`Can the model be made smaller`)?**
   Thử nghiệm với ít đặc trưng hơn và kích thước mô hình nhỏ hơn. Đo lường độ chính xác (`accuracy`), mức sử dụng bộ nhớ (`memory use`) và tốc độ (`speed`). Lưu ý rằng ít đặc trưng hơn không tự động đồng nghĩa với việc mô hình chạy nhanh hơn.
3. **Mô hình có hoạt động được trong môi trường phần cứng khác không (`Does it work in a different environment`)?**
   Huấn luyện mô hình khi bỏ qua một kiến trúc phần cứng (ví dụ: không có `ARM`), sau đó đem kiểm thử trên chính kiến trúc đó. Sự sụt giảm lớn về hiệu năng cho thấy mô hình cần được cải thiện thêm trước khi đưa vào sử dụng trong môi trường đó.
4. **Toàn bộ hệ thống có chạy đủ nhanh không (`Can the complete system run fast enough`)?**
   Đo lường toàn bộ quy trình từ thu thập lưu lượng, tính toán đặc trưng, đưa ra dự đoán cho đến khi tạo cảnh báo — chứ không chỉ đo riêng bước dự đoán. Hãy sử dụng một bo mạch `Raspberry Pi` thật nếu muốn công bố hiệu năng trên Raspberry Pi, vì `QEMU` không thể đưa ra kết quả đo thời gian tương đương.

### 2 điểm đính chính cốt lõi cần nhớ
* **"Dự đoán nhầm thành Mirai" (`Wrongly predicted as Mirai`) không phải lúc nào cũng có nghĩa là "một thiết bị bình thường bị gắn cờ nhầm":** Đó hoàn toàn có thể là một họ mã độc khác bị phân loại nhầm sang `Mirai`. Hãy tách riêng hai loại lỗi này khi kiểm tra.
* **`SHAP` chỉ cho biết những đặc trưng nào đã ảnh hưởng đến dự đoán (`influenced the prediction`):** Nó không chứng minh rằng dự đoán đó là đúng.

Đối với phần trình diễn (`demo`), hãy phát lại lưu lượng mạng đã ghi (`replay recorded traffic`), hiển thị dự đoán kèm lời giải thích `SHAP`, và mô phỏng thao tác cô lập thiết bị. Hãy đưa vào cả một trường hợp dự đoán chuẩn xác lẫn một trường hợp mô hình mắc lỗi để bạn có thể giải thích cách hệ thống xử lý an toàn trong cả hai tình huống.

> **Thông điệp cốt lõi cho khóa luận:** Một kết quả khóa luận mạnh mẽ là một câu trả lời trung thực, có đo lường rõ ràng về việc **hệ thống của bạn phát hiện mã độc sớm đến mức nào, tần suất mắc lỗi ra sao, và cần bao nhiêu năng lực tính toán.**

## Phụ Lục: Bảng Tra Cứu Thuật Ngữ Chuyên Ngành (Terminology Glossary)

| Thuật ngữ tiếng Anh (English Term) | Dịch nghĩa tiếng Việt & Giải thích ngữ cảnh |
| :--- | :--- |
| **Deployment study** | Nghiên cứu triển khai thực tế (đánh giá tính khả thi, tài nguyên và độ trễ khi đưa mô hình vào môi trường vận hành). |
| **On-device detection vs. Edge gateway detection** | Phát hiện trực tiếp trên thiết bị IoT (camera, router) so với phát hiện tại thiết bị biên trung gian (`gateway`). |
| **Multimodal pipeline / Fusion** | Luồng xử lý đa phương thức / Kết hợp nhiều nguồn dữ liệu khác nhau (`PCAP` + `strace` + `SAR`). |
| **Telemetry (SAR, strace, PCAP)** | Dữ liệu đo lường/giám sát thu thập từ hệ thống: `SAR` (tài nguyên CPU/RAM), `strace` (lời gọi hệ thống), `PCAP` (gói tin mạng). |
| **Host-assisted vs. Passive gateway** | Thiết bị biên có cài tác tử hỗ trợ trên thiết bị IoT so với thiết bị biên chỉ quan sát lưu lượng mạng thụ động. |
| **Cross-architecture generalization / Architecture shift** | Khả năng tổng quát hóa chéo kiến trúc / Sự dịch chuyển kiến trúc vi xử lý (ví dụ: huấn luyện trên MIPS/x86 nhưng chạy trên ARM). |
| **Observation horizon / Causal prefix** | Khung thời gian quan sát / Đoạn dữ liệu tiền tố tính từ lúc bắt đầu theo đúng trật tự thời gian nhân quả. |
| **Macro-F1 & MCC (Matthews Correlation Coefficient)** | Hai chỉ số đánh giá mô hình phân loại trên tập dữ liệu mất cân bằng lớp (`imbalanced dataset`), phản ánh chính xác hơn `Accuracy`. |
| **SHAP (SHapley Additive exPlanations) & TreeExplainer** | Phương pháp giải thích mô hình học máy dựa trên lý thuyết trò chơi và thuật toán chuyên biệt cho các mô hình dạng cây (`LightGBM`, `Random Forest`). |
| **Attribution vs. Causation** | Quy gán mức độ đóng góp của đặc trưng vào dự đoán (của mô hình) so với quan hệ nhân quả thực tế (của mã độc). |
| **Detect-and-contain / Simulated gated restriction** | Phát hiện kết hợp cô lập / Mô phỏng cơ chế chặn hoặc giới hạn mạng có điều kiện kiểm soát. |
