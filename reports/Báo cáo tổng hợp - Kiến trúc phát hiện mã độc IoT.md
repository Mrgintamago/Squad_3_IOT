# Báo cáo tổng hợp: kiến trúc và kế hoạch triển khai phát hiện mã độc IoT - Draft

Đề tài: **Nghiên cứu phát hiện mã độc IoT bằng học máy kết hợp AI giải thích được.** · Cập nhật 2026-10-20

File này gộp và thay thế ba báo cáo cũ: `Sơ đồ kiến trúc.md`, `Kiến trúc hệ thống phát hiện mã độc IoT.md` và `Phát hiện mã độc IoT bằng C.md`.

**Thứ tự ưu tiên của các nguồn:**

| Mức | Nguồn | Vai trò |
|---|---|---|
| 1 · Chuẩn | `docs/req.png` | Yêu cầu của đề tài. Khi nguồn khác mâu thuẫn với req thì theo req |
| 2 · Tham khảo kỹ | `docs/research_notes/Tâm/tom_tat_nghien_cuu_trien_khai.md` | Định hướng phạm vi, cách định nghĩa "thời gian thực", bộ thực nghiệm |
| 3 · Tìm hiểu thêm | `docs/research_notes/*`, `docs/200lab/*` | Dẫn chứng tài liệu, chi tiết kỹ thuật (C, QEMU), spec theo skill 200Lab |

**Trả lời ngắn:**
- Đồ án làm hai phần. **Phần A** chạy ngoại tuyến trên máy chủ và đáp ứng T1 đến T6 của req: tiền xử lý, chọn đặc trưng, so sánh nhiều mô hình, SHAP, đánh giá bằng Acc/P/R/F1. **Phần B** là bản demo thời gian thực cho **Mirai** và đáp ứng T7. Hai mô hình được xuất sang C, chạy trong OpenWrt giả lập, nhận dữ liệu test phát lại: **B1 có hỗ trợ từ thiết bị** (host-assisted, dùng strace + sar + pcap) và **B2 chỉ PCAP** (thứ gateway thụ động thật sự nhìn thấy). SHAP giải thích từng cảnh báo.
- Theo hướng của Tâm, "thời gian thực" được chứng minh bằng ba số đo: **thời gian đến khi phát hiện (TTD)**, **độ trễ mỗi lần chấm**, **kích thước mô hình rút gọn**.
- C và QEMU là cách nhóm chọn để đo, req không yêu cầu hai thứ này.

---

## 1. Yêu cầu (req là chuẩn)

### 1a. Phần triển khai (cột phải của req) và chỗ đáp ứng

| # | Yêu cầu trong req | Đáp ứng ở đâu | Bằng chứng nộp kèm |
|---|---|---|---|
| T1 | Lựa chọn và tiền xử lý bộ dữ liệu IoT | Phần A, node T1. Chọn CIC-YNU-IoTMal 2026. Chia theo Hash, fit tiền xử lý chỉ trên tập train | `prepare.py` → `contract.json`, test không rò rỉ |
| T2 | Phân tích và lựa chọn đặc trưng phù hợp | Phần A, node T2. Lọc, chọn top-K theo SHAP/độ quan trọng, chỉ trên tập train | Bảng F1 theo K (K = 20, 50, 100, 200, toàn bộ) |
| T3 | So sánh kết quả giữa các mô hình | Phần A, node T3. So RF, XGBoost, LightGBM, LSTM (repo đã có `train_tree_models.py`, `train_lstm.py`) | Bảng so sánh các mô hình |
| T4 | Sử dụng SHAP/LIME để giải thích kết quả phát hiện | SHAP cho từng cảnh báo trong phần B. LIME dùng để đối chứng trên vài mẫu bị nhầm | Ảnh giải thích từng cảnh báo, so sánh SHAP và LIME |
| T5 | Phân tích mức độ ảnh hưởng của các đặc trưng | Phần A, node T5. SHAP toàn cục, so top-20 giữa các kiến trúc | Biểu đồ tổng hợp SHAP theo kiến trúc |
| T6 | Đánh giá bằng Accuracy, Precision, Recall, F1-score | Phần A, node T6. Đủ 4 chỉ số theo từng lớp, thêm macro-F1 và MCC. Tách báo nhầm Mirai thành "lành tính bị báo" và "họ khác bị nhầm sang Mirai". Giữ lại từng kiến trúc để test (E4) | Bảng chỉ số, ma trận nhầm lẫn, bảng E4 |
| T7 | Xây dựng mô hình phát hiện mã độc (ít nhất 1 loại) đáp ứng thời gian thực | Phần B. **Loại mã độc: Mirai** (Mirai so với lành tính). Hai biến thể B1 host-assisted và B2 chỉ PCAP. Đo TTD, độ trễ p50/p95/p99, kích thước mô hình | Đường recall Mirai theo số cửa sổ cho B1 và B2, bảng độ trễ |

### 1b. Phần nghiên cứu (cột trái của req) và chương tương ứng

Các mục này nằm trong phần viết báo cáo, không có trên sơ đồ. Tư liệu cho từng mục ở mục 6.

| # | Yêu cầu | Mục tư liệu |
|---|---|---|
| R1 | Tổng quan về IoT và các nguy cơ mã độc | 6a |
| R2 | Phân tích đặc trưng dữ liệu cho bài toán | 6b, 6d |
| R3 | Khảo sát các bộ dữ liệu mã độc IoT công khai | 6b |
| R4 | Nghiên cứu các mô hình học máy/học sâu | 6c |
| R5 | Khảo sát phương pháp lựa chọn và trích xuất đặc trưng | 6d |
| R6 | Nghiên cứu AI giải thích được | 6e |
| R7 | Khảo sát các chỉ số Accuracy, Precision, Recall, F1 | 6f |

### 1c. Ngoài req: lựa chọn của nhóm, không phải yêu cầu

| Lựa chọn | Lý do chọn | Lưu ý khi trình bày |
|---|---|---|
| Xuất mô hình sang **C** (không chọn C++ hay C#, xem 7d) | Chạy được trên chip ARM/MIPS, đo được độ trễ trên thiết bị yếu | Không nói "đề yêu cầu C" |
| Thiết bị giả lập **OpenWrt QEMU** | Cùng môi trường đã sinh ra bộ dữ liệu, không cần phần cứng thật | Số đo thời gian ghi là "số đo trên giả lập" |
| Phản ứng sau cảnh báo (chặn giả lập có khôi phục, kịch bản theo họ, vòng lặp huấn luyện lại) | Tâm đề xuất để XAI có giá trị thực tế | Phần mở rộng, không bắt buộc. Chi tiết ở 5b |

---

## 2. Định hướng phạm vi (theo Tâm)

**Định vị đề tài:** đây là một **nghiên cứu triển khai** (deployment study), không tuyên bố "chạy trực tiếp trên camera/router". Lý do:
- Mô hình hiện tại gộp mean/std/max trên **toàn bộ** phiên quan sát của một mẫu, nên chỉ kết luận được khi phiên quan sát kết thúc (không cần đợi mã độc tự thoát, nhưng vẫn là ngoại tuyến).
- strace chiếm 465/1.147 đặc trưng và chạy qua ptrace, làm chương trình chậm đi rất nhiều. Một số mã độc IoT còn **tự kiểm tra có bị trace không** (anti-tracing) rồi đổi hành vi. Chạy strace, sar và bắt gói cùng lúc trên một thiết bị 32–64 MB RAM là không thực tế.
- Kiểm thử chéo kiến trúc: khi bỏ ARM khỏi tập train, macro-F1 trên ARM còn 0,28, precision Mirai còn 0,58. Đây là động lực nghiên cứu tốt, nên E4 nằm trong phần **phải làm**.

**Mỗi cản trở được xử lý ở đâu:**

| Cản trở (Tâm) | Cách xử lý trong đồ án | Nơi |
|---|---|---|
| Gộp cả phiên → ngoại tuyến | Train lại mô hình chấm theo cửa sổ, luật k trong m, đo TTD | E1, bước 3 |
| strace nặng, anti-tracing | Không thu strace trên thiết bị. B1 ghi rõ là host-assisted; B2 chỉ PCAP không cần cài gì lên thiết bị. Anti-tracing ghi là giới hạn của B1 | Mục 3, E3 |
| Gateway không thấy strace/SAR | Hai biến thể B1/B2, báo cáo cả hai. Không gọi B1 là "gateway thụ động" | Mục 3, bước 5 |
| Chéo kiến trúc sụp đổ | E4 giữ lại từng kiến trúc, tách nhị phân và đa lớp | E4, bước 2b |
| Precision Mirai 0,584 chưa rõ nghĩa | Tách báo nhầm: lành tính bị báo / họ khác nhầm sang Mirai | T6, bước 1 |
| QEMU không đúng xung nhịp | Ghi "số đo trên giả lập", chỉ so sánh tương đối | Mục 4, 7b |
| N dòng đầu chưa phải phát hiện sớm | Kiểm tra thứ tự thời gian, bước nhảy cửa sổ, đồng bộ giữa nguồn trước khi chạy E1 | E1, bước 3 |
| Đo mỗi bước suy luận là chưa đủ | Báo cáo độ trễ toàn đường đo được, và ghi rõ phần chưa đo được (thu thập) | Mục 4 |
| Mẫu lành tính sinh bằng LLM | Không suy ra FPR cho thiết bị thật; thêm thử trên tác vụ lành tính thông thường nếu kịp | Mục 5a |
| SHAP ≠ nguyên nhân | Chỉ nói "mô hình dựa vào", kèm đo độ ổn định giải thích | 6e |
| Sandbox biết Hash, gateway thì không | Ghi là điều kiện sandbox; B2 nhóm theo luồng mạng của thiết bị | Mục 2 |

**Ba tầng kiến trúc:**

| Tầng | Vai trò | Trong đồ án |
|---|---|---|
| Thiết bị IoT | Cảm biến: thu số liệu nhẹ và lưu lượng mạng | Ngoài phạm vi (hướng phát triển) |
| Gateway/edge | Trích đặc trưng và chấm điểm bằng mô hình rút gọn | **Trong phạm vi, có đo**. Vai này do máy ảo OpenWrt đảm nhận |
| Máy chủ | Huấn luyện, SHAP, huấn luyện lại | Trong phạm vi (phần đã làm) |

**Sáu điểm hiệu chỉnh cần nhớ:**
1. Phát hiện ngay trên thiết bị vẫn khả thi với thiết kế khác (ví dụ mô hình cây nhúng trên ESP32). Chỉ không nên khẳng định tuyệt đối là "không thể".
2. Đưa mô hình lên gateway không làm gateway thấy được strace/SAR. Bản demo phải được mô tả rõ là **có hỗ trợ từ thiết bị** (host-assisted), hoặc phải dùng mô hình chỉ PCAP.
3. QEMU không mô phỏng chính xác theo xung nhịp. Chỉ dùng để kiểm tra tính tương thích và so sánh tương đối, phải ghi là "số đo trên giả lập".
4. Precision Mirai trên ARM là 2696/(2696+1923) ≈ 0,584. Nhưng 1.923 lần báo nhầm đó có thể là **mẫu thuộc họ mã độc khác**, chưa chắc là thiết bị lành tính. Phải xem dòng "lành tính" trong ma trận nhầm lẫn.
5. Lấy N dòng đầu chưa đủ để gọi là thí nghiệm phát hiện sớm. Phải giữ đúng thứ tự thời gian, bước nhảy cửa sổ, và đồng bộ giữa các nguồn dữ liệu.
6. SHAP cho biết mô hình **dựa vào** đặc trưng nào, không chứng minh **nguyên nhân** lây nhiễm, và cũng không chứng minh dự đoán đúng.

**Lệch giữa sandbox và thực tế:** sandbox biết Hash của file đang chạy, còn gateway thật chỉ thấy thiết bị và luồng mạng. Vì vậy luật k trong m của B1 nhóm cửa sổ theo `sample_id` và phải ghi rõ đây là điều kiện của sandbox. B2 nhóm theo địa chỉ thiết bị (mỗi mẫu chạy trên một máy ảo riêng nên địa chỉ nguồn tương đương một thiết bị).

**Câu chữ trong đề cương (cần GVHD duyệt, không tự đổi):** Tâm đề xuất đổi T7 thành *"Đánh giá khả năng phát hiện gần thời gian thực: thời gian phát hiện sớm theo số cửa sổ quan sát, độ trễ suy luận và kích thước mô hình rút gọn trên thiết bị biên."* Nếu GVHD giữ nguyên chữ "thời gian thực" thì vẫn chứng minh bằng ba số đo ở mục 4.

---

## 3. Sơ đồ kiến trúc chính

**Màu:** 🟪 tím = dữ liệu · 🟩 xanh lá = máy chủ (Python) · 🟦 xanh dương = thiết bị ảo (C) · 🟥 đỏ = phản ứng (mở rộng). Nét đứt = phần mở rộng hoặc phản hồi.

> Xem sơ đồ trong VS Code: bấm `Ctrl+Shift+V` (cần extension *Markdown Preview Mermaid Support*). GitHub hiển thị sẵn.

```mermaid
flowchart TB
  subgraph A["A · Máy chủ, ngoại tuyến (Python): T1–T6"]
    direction LR
    DS["CIC-YNU-IoTMal 2026<br/>strace · sar · pcap"]
    PRE["T1 Tiền xử lý<br/>chia theo Hash<br/>fit chỉ trên train"]
    FS["T2 Chọn đặc trưng<br/>top-K, chỉ trên train"]
    TR["T3 Train và so sánh<br/>RF · XGBoost · LightGBM · LSTM<br/>E3: PCAP / SAR / STRACE / kết hợp"]
    EV["T6 Đánh giá theo lớp<br/>Acc · P · R · F1 · MCC<br/>E4: giữ lại từng kiến trúc"]
    GS["T5 SHAP toàn cục<br/>mức ảnh hưởng đặc trưng"]
    EX["Xuất 2 mô hình Mirai<br/>TL2cgen → C"]
    DS --> PRE --> FS --> TR --> EV
    TR --> GS
    GS -.->|"top-K"| FS
    EV -->|"tốt nhất mỗi biến thể"| EX
  end
  subgraph ART["Kết quả huấn luyện (có hash)"]
    direction LR
    C1["contract.json<br/>thứ tự cột, giá trị điền, nhãn"]
    C2["model_b1.c · model_b2.c"]
  end
  subgraph B["B · Demo thời gian thực cho Mirai: T7, T4"]
    direction LR
    F["replay_feeder<br/>cửa sổ test giữ thứ tự<br/>tốc độ ×1 / ×10"]
    subgraph VM["OpenWrt QEMU ARM / MIPSEL, đóng vai gateway"]
      direction TB
      RCV["Nhận khung<br/>kiểm tra độ dài, CRC"]
      M1["B1 host-assisted<br/>strace + sar + pcap<br/>(giả định có tác tử trên thiết bị)"]
      M2["B2 chỉ PCAP<br/>(gateway thụ động thấy được)"]
      D["Quyết định k trong m<br/>→ TTD"]
      RCV --> M1 --> D
      RCV --> M2 --> D
    end
    X["T4 SHAP cho<br/>cửa sổ bị báo"]
    UI["Bảng điều khiển<br/>cảnh báo + top SHAP<br/>p50/p95/p99 · TTD"]
    R["Phản ứng giả lập<br/>in luật iptables + lệnh gỡ<br/>kịch bản theo họ (mở rộng)"]
    F -->|"TCP :9000"| RCV
    D -->|"nhãn, prob, service_us"| F
    F --> X --> UI
    UI -.->|"vượt ngưỡng chọn trên validation"| R
  end
  PRE --> C1
  EX --> C2
  C1 --> F
  C1 --> RCV
  C2 --> M1
  C2 --> M2
  UI -.->|"ca sai đã xác nhận → train lại"| TR
  classDef data fill:#f3e8ff,stroke:#6b21a8,color:#0f172a
  classDef host fill:#dcfce7,stroke:#166534,color:#0f172a
  classDef dev fill:#dbeafe,stroke:#1e40af,color:#0f172a
  classDef act fill:#fee2e2,stroke:#991b1b,color:#0f172a
  class DS,C1,C2 data
  class PRE,FS,TR,EV,GS,EX,F,X,UI host
  class RCV,M1,M2,D dev
  class R act
  style A fill:#FAFAFA,stroke:#BDBDBD
  style ART fill:#FAFAFA,stroke:#BDBDBD
  style B fill:#FAFAFA,stroke:#BDBDBD
  style VM fill:#EFF6FF,stroke:#93C5FD
```

**Nói dễ hiểu:**
1. **Phần A (học và chấm điểm trên máy chủ):** làm sạch dữ liệu, chọn các đặc trưng quan trọng, cho nhiều mô hình học rồi so sánh. So thêm từng nguồn dữ liệu (E3) và thử bỏ hẳn một loại chip khi train (E4). Dùng SHAP xem đặc trưng nào ảnh hưởng nhiều. Hai mô hình Mirai tốt nhất (B1, B2) được dịch sang C.
2. **Phần B (demo):** `replay_feeder` gửi lần lượt từng cửa sổ của các mẫu mà mô hình chưa từng thấy vào máy ảo OpenWrt, theo đúng thứ tự thời gian. Chương trình C `detectord` chấm điểm bằng B1 và B2, rồi báo động khi có k cửa sổ khả nghi trong m cửa sổ gần nhất.
   - **B1** cần số liệu syscall/CPU từ chính thiết bị, nên phải nói là "có tác tử trên thiết bị", không phải gateway thụ động.
   - **B2** chỉ cần lưu lượng mạng, là thứ gateway thật nhìn thấy được. Khoảng cách F1 giữa B1 và B2 chính là cái giá của việc không cài gì lên thiết bị.
3. Kết quả quay về máy chủ. SHAP giải thích vì sao cảnh báo. Bảng điều khiển hiện cảnh báo, độ trễ và TTD.
4. *(Mở rộng)* Khi vượt ngưỡng chọn trên validation, hệ thống chỉ **in ra** luật chặn cổng 23/2323 kèm lệnh gỡ, không chặn thật. Ca sai đã xác nhận được đưa lại vào huấn luyện.

**Những điểm đã sửa so với sơ đồ cũ:**

| Sửa | Lý do |
|---|---|
| Thêm toàn bộ phần A | Sơ đồ cũ thiếu T1, T2, T3, T5, T6 của req |
| Đổi "ARM / MIPS" thành "ARM / MIPSEL" | Image đang có trong `emu/` là `malta-le`, tức MIPSEL |
| Kết quả trả về feeder, mang `service_us` thay cho `t_pred` | Spec 200Lab: không trừ đồng hồ máy chủ với đồng hồ máy ảo. Thời gian chờ = tổng thời gian đo ở feeder trừ `service_us` |
| Ghi rõ OpenWrt "đóng vai gateway" | Theo ba tầng của Tâm: gateway là tầng trong phạm vi |
| Ghi "giữ thứ tự" ở dữ liệu test | TTD chỉ có nghĩa khi cửa sổ đúng thứ tự thời gian (Tâm, điểm 5) |
| Thêm node phản ứng, nét đứt | Tâm đề xuất. Không thuộc req nên đánh dấu là mở rộng |
| Bỏ "mạng cô lập" | Demo chỉ phát lại đặc trưng, không chạy mã độc, nên máy ảo dùng mạng giống CIC (`tap0` + NAT, `emu/setup_env.sh`). `run_malta.cmd` với `restrict=on` đã bỏ. Firewall OpenWrt chặn cổng 9000, phải mở riêng (`emu/setup_summary.md` mục 3.5) |
| Tách mô hình thành B1 host-assisted và B2 chỉ PCAP | Tâm, điểm 2: gateway thụ động không thấy strace/SAR |
| Thêm E3, E4 vào node T3, T6 | Tâm xếp hai thực nghiệm này vào nhóm chính |
| Phản ứng có lệnh gỡ, ngưỡng chọn trên validation | Tâm: độ tin cậy cao chưa đủ, phải đo tỉ lệ chặn nhầm và có khôi phục |
| Thêm vòng phản hồi về T3 | Tâm: ca sai đã xác nhận đưa vào huấn luyện lại |

| ✅ Được | ❌ Chưa được |
|---|---|
| Có đủ T1–T7 của req trên một sơ đồ | Thiết bị không tự thu syscall, dữ liệu đã được trích sẵn. B1 không đo được chi phí strace và không chống được anti-tracing |
| B2 trả lời được câu "gateway thật làm được gì" | B2 nhiều khả năng yếu hơn rõ (AAU: F1 0,46 chỉ dùng mạng) |
| Máy demo không chứa file mã độc nào | Hội đồng có thể hỏi "có thật là thời gian thực?". Trả lời bằng 3 số đo ở mục 4 và biến thể A2 ở mục 7 |
| Kết quả C so khớp được với Python | QEMU chậm khoảng 10 lần máy thật, chỉ so sánh tương đối |
| SHAP chỉ chạy cho cửa sổ bị báo, không làm chậm việc chấm | SHAP cho biết mô hình dựa vào gì, không chứng minh nguyên nhân |

> **Rủi ro lớn nhất:** để có thời gian thực, phải train lại một mô hình **chấm theo từng cửa sổ**. F1 có thể thấp hơn mức 0,697 của mô hình gộp cả mẫu hiện tại. Nếu vậy, báo cáo thẳng đường F1 theo thời gian quan sát.

---

## 4. "Thời gian thực" đo bằng gì

Ba khái niệm hay bị trộn: (a) **độ trễ phát hiện**, tức phải quan sát bao lâu mới kết luận đúng; (b) **độ trễ suy luận**, tức chấm một mẫu mất bao lâu; (c) **thông lượng và tài nguyên**. Ví dụ Kitsune cần khoảng 1 giây để cuộc tấn công tích lũy, cộng thêm 0,54 giây suy luận ([DeviceRadar, arXiv 2404.12738](https://arxiv.org/abs/2404.12738)).

| Số đo | Định nghĩa | Ngưỡng đạt | Nguồn |
|---|---|---|---|
| **TTD** | Số cửa sổ (và số giây nếu có timestamp) từ cửa sổ Mirai đầu tiên đến cảnh báo đầu tiên được luật k trong m chấp nhận | Báo cáo trung vị và p90. Phát hiện trước khi Mirai quét Telnet | Tâm; realtime_syscall_detection |
| **Độ trễ chấm** | `service_us` đo bằng `CLOCK_MONOTONIC` trong máy ảo, batch = 1 | p99 nhỏ hơn khoảng cách giữa 2 cửa sổ lúc thu dữ liệu. Báo cáo p50/p95/p99, **không dùng trung bình** | spec 200Lab (bài sd1-23) |
| **Thông lượng** | Số cửa sổ/giây xử lý được | ≥ 2 lần tốc độ cửa sổ đến | spec 200Lab |
| **Mô hình rút gọn** | Số đặc trưng, KB file nhị phân, RAM đỉnh (RSS) | Báo cáo F1 tương ứng với từng kích thước | Tâm |
| **Khớp C và Python** | Tỉ lệ trùng nhãn, \|Δxác suất\| lớn nhất | 100% trùng nhãn, Δ ≤ 1e-5 | spec 200Lab |
| **Độ trễ toàn đường** | Từ lúc feeder gửi cửa sổ đến lúc bảng điều khiển có cảnh báo + SHAP: mạng, xếp hàng, chấm, luật k trong m, SHAP (báo cáo riêng vì chạy bất đồng bộ) | Báo cáo từng chặng p50/p95/p99 | Tâm |

**Phần chưa đo được, phải ghi thẳng:** chi phí **thu** dữ liệu (strace/sar trên thiết bị, bắt gói và trích đặc trưng PCAP trên gateway), vì demo phát lại đặc trưng đã trích sẵn. Trích dẫn số liệu tài liệu cho chặng này (strace chậm 102–442 lần, eBPF 2,4 lần, mục 7c). Biến thể A2 là cách đo được một phần.

**Luật quyết định:** báo động khi có k cảnh báo trong m cửa sổ, hoặc khi trung bình trượt của p vượt τ. Chọn (k, m, τ) trên tập validation sao cho FPR theo mẫu lành tính ≤ 1%. N-BaIoT cũng chỉ báo động khi đa số cửa sổ liên tiếp bất thường, vì chấm từng gói riêng lẻ gây 5–7% báo động giả ([arXiv:1805.03409](https://arxiv.org/abs/1805.03409)). Rhode và cs. thấy trung bình trượt 2 cửa sổ tăng TNR 10–20 điểm, chỉ mất khoảng 3 điểm TPR ([arXiv 1902.02598](https://arxiv.org/pdf/1902.02598)).

**Vì sao chọn Mirai:** recall Mirai > 0,99 trên cả 4 kiến trúc trong kết quả cross-architecture của repo. Mirai quét TCP SYN vào cổng 23/2323, khoảng 90% vào cổng 23 ([arXiv 1901.04805](https://arxiv.org/abs/1901.04805)), nên số lời gọi `socket`/`connect` trong vài cửa sổ đầu là tín hiệu mạnh. **Giới hạn:** Mirai "ngủ" không quét nên không bị phát hiện sớm. Một preprint trên chính bộ dữ liệu này báo 87,1% mẫu Mirai ngủ bị bỏ sót ([Research Square](https://www.researchsquare.com/article/rs-10427932) **[preprint]**). Phải báo cáo nhóm này riêng.

**Mô hình không phải nút thắt.** Rừng cây biên dịch sang C chấm một cửa sổ mất cỡ micro-giây (lleaves trên i7: Python 52,3 µs, Treelite 28,0 µs cho 1 dòng, [lleaves](https://github.com/siboehm/lleaves)). Nút thắt thật là cần bao nhiêu cửa sổ mới kết luận được, và chi phí thu syscall khi triển khai thật.

---

## 5. Bộ thực nghiệm (theo Tâm, gắn với req)

**Câu hỏi nghiên cứu (Tâm):** *Bộ phân loại mã độc IoT đa nguồn giữ lại được bao nhiêu chất lượng khi bị giới hạn ở đặc trưng quan sát được tại gateway, khung quan sát ngắn và mô hình rút gọn, trong điều kiện đổi kiến trúc chip?*

| # | Thực nghiệm | So sánh | Báo cáo | Req |
|---|---|---|---|---|
| E1 | Phát hiện sớm | Đặc trưng tính trên N cửa sổ đầu, N ∈ {1, 2, 3, 5, 10, 20, 50, 100}, cho cả B1 và B2. **Trước khi chạy:** xác nhận thứ tự thời gian trong từng Hash, bước nhảy cửa sổ (chồng lấn hay không), và cách ghép cửa sổ strace/sar/pcap cùng thời điểm | Recall Mirai và FPR lành tính theo N. TTD trung vị/p90. Tỉ lệ không phát hiện được | **T7** |
| E2 | Rút gọn mô hình | Toàn bộ đặc trưng so với top-K theo SHAP; cây ít hơn, nông hơn | F1, số KB, RAM, độ trễ p50/p95/p99. Ít đặc trưng không tự động nhanh hơn, phải đo | **T2, T7** |
| E3 | Nguồn dữ liệu | Chỉ PCAP (= B2), chỉ SAR, chỉ STRACE, kết hợp (= B1) | Macro-F1, MCC, recall từng họ, cái gì cần cài lên thiết bị | **T2, T3** |
| E4 | Tổng quát hóa | Lần lượt giữ lại từng kiến trúc để test | Tách riêng nhị phân (Mirai/lành tính) và đa lớp. Tách báo nhầm Mirai: lành tính bị báo / họ khác bị nhầm | **T6** |
| E5 | Phản ứng *(mở rộng)* | Chỉ cảnh báo so với chặn giả lập có ngưỡng | Số lần chặn nhầm, số lần bỏ lọt, độ trễ phản ứng | ngoài req |

E1–E4 là **phải làm**. E5 làm nếu còn thời gian.

**Lưu ý E3:** luận văn AAU trên chính bộ dữ liệu này đạt F1-macro **0,9766 khi kết hợp, nhưng chỉ 0,4636 khi chỉ dùng dữ liệu mạng** ([AAU](https://projekter.aau.dk/ai-based-intrusion-detection-for-iot-networks-a88278a3.html) **[chưa bình duyệt]**). Như vậy phương án gateway thụ động chỉ PCAP nhiều khả năng sẽ yếu hơn rõ rệt. Đây chính là con số E3 cần đo lại.

**Nguyên tắc kiểm soát (Tâm; TESSERACT; Arp và cs. [arXiv 2010.09470](https://arxiv.org/abs/2010.09470)):**
- Mọi cửa sổ, tiền tố và nguồn dữ liệu của cùng một Hash nằm trong cùng một tập chia (`GroupKFold(groups=Hash)`).
- Chọn đặc trưng và chỉnh ngưỡng chỉ trên train/validation.
- Chỉ báo cáo TTD theo giây khi timestamp còn sau tiền xử lý. Nếu không, báo cáo theo số cửa sổ. Kiểm tra bằng `src/inspect_columns.py`.
- Đo toàn đường đi: thu dữ liệu, trích đặc trưng, xếp hàng, chấm điểm. Nếu SHAP chạy bất đồng bộ thì báo cáo riêng độ trễ giải thích.
- Bản demo trước hội đồng có **một ca đoán đúng và một ca đoán sai**, để cho thấy hệ thống xử lý an toàn trong cả hai trường hợp.

### 5a. Giới hạn của dữ liệu lành tính

Mẫu lành tính của CIC-YNU sinh bằng LLM, nên FPR đo được **không** phải FPR của camera/router thật. Trong báo cáo chỉ nói "FPR trên mẫu lành tính của bộ dữ liệu". Nếu kịp: chạy vài tác vụ lành tính thông thường trong chính máy ảo OpenWrt (`opkg update`, `uhttpd` phục vụ trang, `ping`, `wget` file lớn), thu PCAP rồi cho B2 chấm để đếm số báo nhầm.

### 5b. Phản ứng sau phát hiện (E5, mở rộng)

| Thành phần | Cách làm trong demo |
|---|---|
| Ngưỡng hành động | Chọn trên validation theo tỉ lệ chặn nhầm, không dựa vào riêng độ tin cậy của mô hình |
| Phản ứng theo nấc | Thấp: chỉ ghi log. Trung bình: cảnh báo kèm SHAP. Cao: **in** luật `iptables` chặn 23/2323 |
| Khôi phục (rollback) | Mỗi luật in ra kèm lệnh gỡ tương ứng. Đo thời gian từ chặn nhầm đến gỡ |
| Kịch bản theo họ | Mirai nằm trong RAM: khởi động lại → đổi mật khẩu mặc định → đóng Telnet → cập nhật firmware. Chỉ khởi động lại thì bị nhiễm lại sau vài phút |
| Vòng lặp phản hồi | Ca sai đã xác nhận ghi vào `feedback.csv`, đưa vào lần huấn luyện lại. Đây là chỗ nối với việc "nghiên cứu quy luật mẫu bị phân loại sai" |

---

## 6. Tư liệu lý thuyết cho từng chương (R1–R7)

### 6a. Tổng quan IoT và mã độc (R1)

- Mã độc của bộ dữ liệu lấy từ honeypot **IoTPOT** (ĐH Quốc gia Yokohama). Tấn công Telnet vào IoT tăng vọt từ 2014 ([USENIX WOOT'15](https://www.usenix.org/conference/woot15/workshop-program/presentation/pa)): 900.000 cuộc tấn công từ 150.000 thiết bị trong 4–7/2015 ([YNU](https://www.ripo.ynu.ac.jp/topics/YNUResearch/YNUResearchen001_20161130.pdf)).
- Mirai thử 10 cặp tài khoản/mật khẩu lấy ngẫu nhiên từ danh sách 62 cặp. Botnet đạt khoảng 65.000 thiết bị trong 20 giờ đầu, đỉnh khoảng 600.000. **Brazil, Colombia, Việt Nam chiếm 41,5% số thiết bị nhiễm** ([Antonakakis và cs. 2017](https://www.usenix.org/system/files/conference/usenixsecurity17/sec17-antonakakis.pdf)). Mã nguồn bị công bố ngày 30/9/2016.
- Họ khác: DarkNexus biên dịch cho 12 kiến trúc ([Bitdefender](https://www.bitdefender.com/files/News/CaseStudies/study/319/Bitdefender-PR-Whitepaper-DarkNexus-creat4349-en-EN-interactive.pdf)); Tsunami/Kaiten điều khiển qua IRC ([AhnLab](https://asec.ahnlab.com/en/54647/)).
- Số liệu gần đây (telemetry của hãng, phải ghi rõ khi trích): Mirai chiếm khoảng 40% giao dịch mã độc IoT bị chặn ([Zscaler 11/2025](https://ir.zscaler.com/node/15351)); botnet Aisuru gây DDoS 29,7 Tbps ([Cloudflare Q3/2025](https://blog.cloudflare.com/ddos-threat-report-2025-q3/)).

### 6b. Bộ dữ liệu (R2, R3)

| Bộ dữ liệu | Năm | Loại dữ liệu | Nguồn |
|---|---|---|---|
| N-BaIoT | 2018 | Mạng, 9 thiết bị, Mirai/BASHLITE | [UCI](https://archive.ics.uci.edu/dataset/442/detection+of+iot+botnet+attacks+n+baiot) |
| Bot-IoT | 2019 | Mạng (mô phỏng), >72 triệu bản ghi | [UNSW](https://research.unsw.edu.au/projects/bot-iot-dataset) |
| IoT-23 | 2020 | Mạng, 23 lần bắt gói | [Stratosphere](https://www.stratosphereips.org/datasets-iot23) |
| TON_IoT | 2019–21 | Kết hợp: telemetry, mạng, log hệ điều hành | [UNSW](https://research.unsw.edu.au/projects/toniot-datasets) |
| MedBIoT | 2020 | Mạng, 83 thiết bị | [NAU](https://experts.nau.edu/en/publications/medbiot-generation-of-an-iot-botnet-dataset-in-a-medium-sized-iot/) |
| CICIoT2023 | 2023 | Mạng, 105 thiết bị, 33 kiểu tấn công | [MDPI](https://www.mdpi.com/1424-8220/23/13/5941) |
| **CIC-YNU-IoTMal** | 2026 | **Host (strace, sar) + mạng (pcap), 4 kiến trúc** | [UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html) |

**CIC-YNU-IoTMal 2026** ([UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html)):
- Mỗi mẫu chạy trong máy ảo QEMU/OpenWrt (ARM, MIPS, MIPSEL, x86). tshark bắt gói, strace ghi syscall kèm thời gian, sar ghi CPU/RAM/I/O mỗi giây.
- Khoảng 10.000 mẫu từ IoTPOT, mẫu lành tính **sinh bằng LLM**. Vì vậy bộ dữ liệu không xác lập được tỉ lệ báo động giả cho camera/router thật (Tâm).
- Các họ: Mirai, Bashlite/Gafgyt, DarkNexus, Rudedevil, Agent, Generic, Tsunami.
- PCAP 40 đặc trưng; SAR/STRACE 392–461 đặc trưng tùy kiến trúc. Số dòng STRACE: ARM 645.518, MIPS 430.540, MIPSEL 516.679, x86 529.212.
- Trang có chỗ mâu thuẫn: nói "8 loại" nhưng kể 7; nói có PCAP trong khi FAQ nói không phát hành PCAP thô. Bảng kết quả gốc (Table 8) không truy cập được.
- Sandbox thu dữ liệu: [UNBCIC/CIC-YNU-IoTMal-Sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox).

**Rò rỉ khi chia:** chia ngẫu nhiên theo dòng làm mọi cửa sổ test có cùng Hash với train, 3,04% là bản trùng y hệt; chia theo file thì 15,8% file tấn công bị bỏ sót ([Research Square](https://www.researchsquare.com/article/rs-10427932) **[preprint]**). Repo đã gộp theo Hash trước khi chia nên tránh được lỗi này. Preprint 8/2026 kiểm tra rò rỉ Hash, chấm theo cửa sổ so với theo file, tách kiến trúc là **tài liệu liên quan thiết yếu** khi nói về tính mới (Tâm).

### 6c. Mô hình (R4)

- Trích các công trình gốc: Random Forest ([Breiman 2001](https://www.stat.berkeley.edu/~breiman/randomforest2001.pdf)), XGBoost ([arXiv 1603.02754](https://arxiv.org/abs/1603.02754)), LightGBM với GOSS/EFB ([NeurIPS 2017](https://papers.nips.cc/paper/2017/hash/6449f44a102fde848669bdd9eb6b76fa-Abstract.html)), LSTM ([DOI 10.1162/neco.1997.9.8.1735](https://doi.org/10.1162/neco.1997.9.8.1735)).
- Trên dữ liệu dạng bảng, cây tăng cường thường ngang hoặc tốt hơn học sâu với chi phí thấp hơn nhiều ([Grinsztajn và cs. 2022](https://arxiv.org/abs/2207.08815); [Shwartz-Ziv & Armon](https://arxiv.org/abs/2106.03253)). Kết quả của repo (LightGBM tốt hơn LSTM) khớp với điều này. LSTM chỉ có lợi khi nhận các cửa sổ liên tiếp đúng thứ tự.
- Chi phí trên ARM: LightGBM 27 ms, RF 70 ms, CNN 300 ms mỗi lần dự đoán trên Raspberry Pi 3 B+; LightGBM chỉ cần 74,93 KB flash ([arXiv:2512.02272](https://arxiv.org/abs/2512.02272) **[preprint]**).
- IEEE CCNC 2026 so sánh LightGBM, RF, LR, MLP khi dữ liệu khan hiếm và trôi theo thời gian trên IoT-23. Bài này củng cố việc đánh giá độ bền, không chỉ dựa vào một lần chia ngẫu nhiên (Tâm).

### 6d. Đặc trưng và chọn đặc trưng (R2, R5)

- **Tĩnh** (opcode, CFG): rẻ nhưng vướng đa kiến trúc và mã bị nén/làm rối. **Động** (syscall, tài nguyên, mạng): không phụ thuộc tập lệnh nhưng bỏ sót mẫu "ngủ" ([arXiv 2509.03442](https://arxiv.org/abs/2509.03442)). Có cách tĩnh trích syscall từ ELF ARM đạt F1 96,86% ([Electronics 2024](https://doi.org/10.3390/electronics13152906)).
- Ba họ phương pháp chọn đặc trưng ([Guyon & Elisseeff 2003](https://www.jmlr.org/papers/v3/guyon03a.html)): **lọc** (phương sai, MI, χ², ANOVA-F), **bao** (RFE), **nhúng** (độ quan trọng từ cây, L1). scikit-learn có sẵn `VarianceThreshold`, `SelectKBest`, `RFECV`, `SelectFromModel` ([sklearn](https://scikit-learn.org/stable/modules/feature_selection.html)).
- Độ quan trọng theo impurity bị lệch về đặc trưng có nhiều giá trị, nên kiểm tra lại bằng permutation importance ([sklearn](https://scikit-learn.org/stable/modules/permutation_importance.html)).
- Repo hiện chỉ lọc theo phương sai gần 0. Giảm từ 1.147 xuống top 20–200 đặc trưng sẽ thu nhỏ mã C và tăng tốc chấm **[ước lượng]**.
- Mở rộng rẻ cho mô hình cây: thêm bigram trong cửa sổ, hoặc ghép k cửa sổ trước đó, để có thông tin thứ tự mà không cần RNN.

### 6e. AI giải thích được (R6)

- SHAP dựa trên giá trị Shapley, là nghiệm duy nhất thỏa ba tính chất local accuracy, missingness, consistency ([Lundberg & Lee 2017](https://arxiv.org/abs/1705.07874)). TreeSHAP tính chính xác cho cây trong thời gian đa thức ([arXiv 1905.04610](https://arxiv.org/abs/1905.04610)). LIME khớp một mô hình tuyến tính quanh từng mẫu ([arXiv 1602.04938](https://arxiv.org/abs/1602.04938)).
- **Lý do chọn SHAP làm chính, LIME làm đối chứng:** TreeSHAP chính xác và rẻ với mô hình cây. LIME phụ thuộc vào lấy mẫu ngẫu nhiên nên lời giải thích có thể thay đổi giữa các lần chạy.
- **Chi phí:** TreeSHAP trên 5.000 mẫu mất 700,8 s với RF nhưng 1,47 s với XGBoost ([arXiv:2608.10349](https://arxiv.org/abs/2608.10349) **[preprint]**). LightGBM cùng họ với XGBoost. Các hệ thống đã triển khai chỉ giải thích **cảnh báo**, không giải thích mọi mẫu. Cách rẻ là `booster.predict(..., pred_contrib=True)` trên máy chủ.
- **Đóng góp có thể làm:** độ ổn định của lời giải thích giữa các kiến trúc và các khung quan sát, kể cả với ca báo nhầm và đoán sai họ (Tâm). So top-20 SHAP giữa ARM và MIPS để tìm tương quan giả, một trong 10 cạm bẫy của Arp và cs. ([arXiv 2010.09470](https://arxiv.org/abs/2010.09470)). Chưa tìm thấy bài mở nào áp dụng SHAP cho strace/sar của mã độc IoT.
- Ví dụ cảnh báo kèm giải thích (Tâm): cảnh báo Mirai chỉ ra `strace_Call_send_mean`, `wait4` và đặc trưng lưu lượng Telnet cao bất thường, giúp người phân tích kiểm tra trong vài giây.

### 6f. Chỉ số đánh giá (R7)

- Accuracy gây hiểu lầm khi dữ liệu mất cân bằng. Repo đang có accuracy 0,994 nhưng F1-macro chỉ 0,697: lớp đông mẫu che mất lớp hiếm làm sai. Vì vậy báo cáo **theo từng lớp**, riêng cho Mirai (spec 200Lab, bài sd1-23).
- MCC chỉ cao khi mô hình làm tốt cả bốn ô của ma trận nhầm lẫn ([Chicco & Jurman 2020](https://bmcgenomics.biomedcentral.com/articles/10.1186/s12864-019-6413-7)). Với dữ liệu mất cân bằng, đường PR có ích hơn ROC ([Saito & Rehmsmeier 2015](https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0118432)).
- Không so trực tiếp điểm số của các bài báo khác, vì khác nhau về dữ liệu, nhãn, thời gian quan sát, phần cứng và đơn vị đánh giá. Ví dụ EDIMA mất 415,6 s để phát hiện lưu lượng độc, cộng 342,4 s để xác định bot đầu tiên, dùng 96,2 MB RAM trên Pi 3B+ (Tâm). "Phát hiện sớm trong vòng đời tấn công" khác với "tính nhanh".

---

## 7. Chi tiết kỹ thuật (tìm hiểu thêm)

### 7a. Xuất mô hình sang C

| Công cụ | LightGBM nhiều lớp? | Tình trạng | Dùng? |
|---|---|---|---|
| **Treelite + TL2cgen** | Có, nạp từ file text, xuất C99 | Đang duy trì ([TL2cgen](https://tl2cgen.readthedocs.io/en/latest/)) | **Chọn** |
| m2cgen | Có | Bản cuối 0.10.0 (4/2022), CI chỉ thử tới LightGBM 3.3.5 | Dự phòng |
| lleaves | Có | Nhanh nhất nhưng chỉ chạy trên Linux/macOS | Chỉ làm mốc so sánh |
| emlearn | Không (chỉ RF/DT của sklearn) | Dành cho vi điều khiển | Mô hình RF dự phòng siêu nhỏ |
| `convert_model` của LightGBM | Có | Mã C++ cần header nội bộ | Không dùng |

- **Quy trình:** `booster_.save_model("model.txt")` → `treelite.frontend.load_lightgbm_model` → `tl2cgen.export_srcpkg(..., toolchain="gcc", parallel_comp=…)` → `gcc -std=c99 -O2 -static ... -lm` ([deploy](https://tl2cgen.readthedocs.io/en/latest/tutorials/deploy.html)).
- **Bẫy sai số:** LightGBM so `giá trị <= ngưỡng` với ngưỡng kiểu double, còn NaN đi theo nhánh mặc định ([tree.h](https://raw.githubusercontent.com/microsoft/LightGBM/master/include/LightGBM/tree.h)). TL2cgen dùng `float` và đánh dấu giá trị thiếu bằng `missing = -1`. Giá trị nằm sát ngưỡng có thể đi sai nhánh, nên bắt buộc chạy kiểm tra khớp trên toàn tập test.
- Nếu chỉ cần nhãn thì lấy argmax trên tổng thô, bỏ softmax, khỏi cần `exp`.
- Mô hình hiện tại có khoảng 2.100 cây (300 vòng × 7 lớp). Mô hình nhị phân Mirai kèm top-K đặc trưng sẽ nhỏ hơn nhiều.

### 7b. Giả lập thiết bị

| Chế độ | Dùng để | Hạn chế |
|---|---|---|
| QEMU user-mode (`qemu-arm-static`, `qemu-mipsel-static`) | Chứng minh nhanh "chạy đúng trên ARM/MIPS" | Không chạy được strace |
| **QEMU full-system + OpenWrt** | Thiết bị giả lập thật, cùng môi trường đã sinh dữ liệu | Cài lâu hơn. OpenWrt dùng musl nên phải liên kết tĩnh |
| Docker `--platform` | ARM chạy ngay | Không có MIPS 32-bit |
| Firmadyne / FirmAE | Giả lập firmware router thật | Quá nặng, chỉ trích làm tổng quan |

- **Hiện trạng repo:** `emu/cic_images/` chứa image QEMU đúng của CIC cho 4 kiến trúc; `emu/setup_env.sh` (Linux/WSL2) và `emu/setup_windows.ps1` cài môi trường, mạng `tap0` + NAT giống CIC. Chi tiết: `emu/README.md`. (`emu/run_malta.cmd` với OpenWrt 25.12.6 đã bỏ.)
- ARM: target `armsr` (đổi tên từ OpenWrt 23) ([OpenWrt QEMU](https://openwrt.org/docs/guide-user/virtualization/qemu)).
- Biên dịch chéo phải làm trong WSL, vì MinGW chỉ sinh file .exe. Ubuntu 24.04 có sẵn `gcc-arm-linux-gnueabihf`, `gcc-mipsel-linux-gnu` **[chưa kiểm chứng]**.
- QEMU TCG chậm khoảng 10 lần so với chạy thật ([Linaro](https://www.linaro.org/blog/qemu-a-tale-of-performance-analysis/)). QEMU kiểm chứng được thứ tự byte, kích thước file, RAM khi giới hạn `-m 64`. Muốn số đo thiết bị thật thì cần một Raspberry Pi hoặc router MIPS cũ.

### 7c. Biến thể A2 (trả lời câu "có thật là thời gian thực?")

Phát lại **dòng log strace/sar gốc** kèm timestamp, để một bộ trích đặc trưng viết bằng C trên thiết bị tự dựng cửa sổ. Cách này cần chứng minh đặc trưng tạo ra giống hệt parquet. Chưa rõ CIC có phát hành log gốc không, vì repo chỉ có parquet đã xử lý. Bộ thu thập trực tiếp: strace làm chậm 102–442 lần trong bài thử cực đoan, eBPF chỉ 2,4 lần ([Brendan Gregg](https://www.brendangregg.com/blog/2014-05-11/strace-wow-much-syscall.html); [syscount.bt](https://dyn.manpages.debian.org/testing/bpftrace/syscount.bt.8.en.html)). Nhưng JIT eBPF cho MIPS32 đã bị gỡ khỏi Linux 5.5 ([OpenWrt](https://lists.infradead.org/pipermail/lede-commits/2020-July/007346.html)).

### 7d. Chọn ngôn ngữ cho phần cải tiến: C, C++ hay C#

Req không yêu cầu ngôn ngữ nào. Câu hỏi ở đây là: phần chạy trên thiết bị (`detectord`) và phần trên máy chủ nên viết bằng gì.

| Tiêu chí | **C** | C++ | C# (.NET) |
|---|---|---|---|
| Chạy trên OpenWrt **MIPSEL** (image đang dùng) | Có. Toolchain chéo của OpenWrt/Ubuntu hỗ trợ sẵn | Có | **Không.** Danh sách RID của .NET chỉ có `linux-mips64`, không có MIPS 32-bit (`mips`/`mipsel`) ([PortableRuntimeIdentifierGraph.json](https://github.com/dotnet/runtime/blob/main/src/libraries/Microsoft.NETCore.Platforms/src/PortableRuntimeIdentifierGraph.json)) |
| Chạy trên OpenWrt **ARM** (`armsr`) | Có | Có | Có RID `linux-musl-arm`. Native AOT hỗ trợ Linux Arm từ .NET 9 ([Native AOT](https://learn.microsoft.com/en-us/dotnet/core/deploying/native-aot/)) **[chưa thử trên OpenWrt]** |
| Thư viện chạy kèm | libc (musl) có sẵn | Thêm `libstdcpp6`: khoảng **461 KB** trên OpenWrt 22.03 ([OpenWrt](https://openwrt.org/packages/pkgdata/libstdcpp6)); `libcxx` nhỏ hơn, khoảng 183 KB trên mt7621 ([commit libcxx](https://git.freifunk-franken.de/mirror/openwrt/commit/856ea2bad3b3)) **[chỉ tóm tắt, trang lỗi 503 khi mở]** | Phải gói runtime vào file chạy (self-contained hoặc Native AOT), file lớn hơn C nhiều **[chưa đo]** |
| Mô hình xuất ra | TL2cgen sinh **mã C99** trực tiếp ([TL2cgen](https://tl2cgen.readthedocs.io/en/latest/)) | Gọi được mã C qua `extern "C"` | Phải gọi mã C qua P/Invoke, hoặc tự viết lại cây bằng C# |
| Hạn chế khác | Tự quản lý bộ nhớ, phải kiểm tra độ dài khung cẩn thận | `convert_model` của LightGBM sinh C++ nhưng cần header nội bộ, không đứng độc lập ([tree_model_to_c](../docs/research_notes/Phát%20hiện%20mã%20độc%20IoT%20bằng%20C/tree_model_to_c.md)) | Native AOT: không nạp động, không sinh mã lúc chạy, bắt buộc trimming ([Native AOT](https://learn.microsoft.com/en-us/dotnet/core/deploying/native-aot/)) |
| Công trình liên quan đã dùng | IoTSHIELD: RF → C bằng m2cgen, chạy trên router | Kitsune: bản C++ đạt 5.400 gói/s trên một lõi Pi 3B ([arXiv:1802.09089](https://arxiv.org/abs/1802.09089)) | Không tìm thấy công trình phát hiện mã độc IoT nào chạy C# trên thiết bị |

**Kết luận:**
1. **Trên thiết bị: chỉ dùng C.** Lý do: chạy được trên cả ARM lẫn MIPSEL, TL2cgen sinh thẳng ra C, không phải chép thêm thư viện. Cả `detectord` khoảng 200 dòng tự viết, nên C++ không mang lại lợi ích nào đáng kể.
2. **C++ chỉ đáng cân nhắc khi làm biến thể A2** (bộ trích đặc trưng từ log thô cần chuỗi, bảng băm, hàng đợi). Khi đó dùng `libcxx` hoặc liên kết tĩnh để file nhỏ, và báo cáo dung lượng tăng thêm.
3. **C# không chạy được trên thiết bị đang dùng** (MIPSEL). Nếu GVHD bắt buộc có C# thì chỉ dùng cho **bảng điều khiển trên máy chủ** (ASP.NET), nhận kết quả từ `replay_feeder`. Phần trên thiết bị vẫn giữ C.
4. **"Cải tiến" đo bằng số:** so cùng một mô hình chạy bằng Python (`predict_proba`, 1 dòng) với bản C, trên cùng tập test. Báo cáo độ trễ p50/p95/p99, kích thước file, RAM. Mốc tham chiếu: lleaves trên i7 đo được Python 52,3 µs, Treelite 28,0 µs cho 1 dòng ([lleaves](https://github.com/siboehm/lleaves)).

---

## 8. Các kiến trúc khác đã cân nhắc

### 8a. Công trình liên quan

| Công trình | Đặt ở đâu | Dữ liệu | Con số chính |
|---|---|---|---|
| HADES-IoT (AsiaCCS 2019) | Module nhân C trên thiết bị, danh sách trắng `execve` | execve | 5,5% bộ nhớ, chặn Mirai ngay khi khởi chạy ([arXiv:1905.01027](https://arxiv.org/abs/1905.01027)) |
| UZH (RPi4, 2022) | Toàn bộ trên thiết bị, RF Python | perf | 0,043 s/vector, mô hình 89,55 MB ([arXiv:2210.07719](https://arxiv.org/abs/2210.07719)) |
| Kitsune (NDSS 2018) | Router, C++ | gói tin | 5.400 gói/s trên một lõi Pi 3B ([arXiv:1802.09089](https://arxiv.org/abs/1802.09089)) |
| N-BaIoT (2018) | Cổng mirror, autoencoder | pcap | TPR 100%, phát hiện 174 ms ([arXiv:1805.03409](https://arxiv.org/abs/1805.03409)) |
| DÏoT (ICDCS 2019) | Gateway, GRU + học liên kết | gói tin | 257 ms, 0 báo động giả/tuần ([arXiv:1804.07474](https://arxiv.org/abs/1804.07474)) |
| IoT-KEEPER (TNSM 2020) | Gateway, phân loại và hạn chế mạng | luồng mạng | Tiền lệ cho "phát hiện và cô lập" (Tâm) |
| Realguard (Sensors 2022) | Raspberry Pi | luồng mạng | Khoảng 10.600 gói/s (Tâm) |
| IoTSHIELD (SBSeg 2026) | Router, RF → C (m2cgen) + libpcap | luồng mạng | Dưới 1 µs, 578k gói/s ([PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)) |
| Mudgerikar (TMIS 2020) | Tác tử trên thiết bị + mô hình ở edge | syscall + tiến trình | Số liệu sau tường phí |
| AAU 2026 | Gateway, RF kết hợp + phản ứng theo nấc | pcap + sar | F1 0,98 so với 0,46 |

### 8b. Kiến trúc 1: toàn bộ trên thiết bị (6–8 tuần, rủi ro cao)

```mermaid
flowchart LR
  subgraph DEV["Thiết bị OpenWrt QEMU"]
    W["Tiến trình"] --> COL["Thu thập<br/>strace / proc"] --> FE["Trích đặc trưng<br/>C"] --> M["LightGBM C"] --> D["k trong m"] --> R["kill / chặn IP"]
  end
  D -->|"JSON cảnh báo"| S["SHAP + bảng điều khiển<br/>máy chủ"]
  classDef dev fill:#dbeafe,stroke:#1e40af,color:#0f172a
  classDef host fill:#dcfce7,stroke:#166534,color:#0f172a
  classDef act fill:#fee2e2,stroke:#991b1b,color:#0f172a
  class W,COL,FE,M,D dev
  class R act
  class S host
```

- **Ưu điểm:** đúng tinh thần "chạy trên thiết bị", phản ứng tại chỗ.
- **Nhược điểm:** strace làm chậm hàng trăm lần; eBPF chưa chắc chạy trên MIPS; đặc trưng thu mới phải khớp với bộ dữ liệu; Mirai có thể diệt luôn bộ phát hiện ([arXiv:2104.09041](https://arxiv.org/abs/2104.09041)); muốn thu thập trực tiếp thì phải chạy mã độc thật.

### 8c. Kiến trúc 2: thiết bị thu thập, gateway chạy hai mô hình (6–9 tuần, rủi ro cao)

```mermaid
flowchart LR
  AG["Tác tử C trên thiết bị<br/>đếm syscall + proc"] -->|"vector đặc trưng"| HM["Mô hình host C"]
  NET["Lưu lượng mạng"] -.-> CAP["libpcap"] --> NM["Mô hình mạng C"]
  HM --> FU["Kết hợp muộn<br/>max / trọng số"]
  NM --> FU
  FU --> S["SHAP + bảng điều khiển"]
  classDef dev fill:#dbeafe,stroke:#1e40af,color:#0f172a
  classDef edge fill:#fef3c7,stroke:#92400e,color:#0f172a
  classDef host fill:#dcfce7,stroke:#166534,color:#0f172a
  class AG dev
  class HM,CAP,NM,FU edge
  class S host
```

- **Ưu điểm:** nhìn được cả host lẫn mạng, giống các hệ thống thật.
- **Nhược điểm:** cần pcap gốc (trang bộ dữ liệu nói mâu thuẫn về việc có phát hành); nhiều thành phần nhất; mô hình không chạy trên thiết bị.

### 8d. So sánh

| Tiêu chí | 1 · Toàn bộ trên thiết bị | 2 · Thiết bị + gateway + mạng | **Chính · Phát lại vào C** |
|---|---|---|---|
| Thời gian [ước lượng] | 6–8 tuần | 6–9 tuần | **3–4 tuần** cho phần B (phần A làm song song) |
| Đủ T1–T7 của req | Phải thêm phần A | Phải thêm phần A | **Có** |
| Không chạy mã độc thật | Khó | Được, nếu có pcap gốc | **Được hoàn toàn** |
| Rủi ro chính | Thu thập chậm, đặc trưng lệch | Thiếu pcap gốc | Bị hỏi "có thật là thời gian thực?" |

---

## 9. Lỗi trong repo cần sửa trước khi báo cáo số liệu

Chi tiết xem [docs/200lab/code-architecture/REVIEW.md](../docs/200lab/code-architecture/REVIEW.md).

| # | Vấn đề | Vị trí | Ảnh hưởng tới req | Cách sửa |
|---|---|---|---|---|
| 1 | Tiền xử lý viết 3 lần, 3 bản khác nhau. Điền NaN bằng trung bình trên toàn bộ dữ liệu trước khi chia; lọc phương sai trên toàn bộ dữ liệu | `data_loader.py`, `preprocess.py`, `cross_architecture_test.py` | **T1, T6**: số liệu bị rò rỉ | Viết 1 hàm `fit_transform(train)` / `transform(df, contract)`, ghi ra `contract.json` |
| 2 | LSTM và mô hình cây chấm trên **hai tập test khác nhau** nhưng ghi chung một bảng so sánh; scaler của LSTM fit trước khi chia | `train_lstm.py`, `data_loader.py` (inner join 3 nguồn), `select_and_test_attack.py:select_best_model` | **T3**: bảng so sánh không công bằng | Chia theo Hash một lần, ghi `split.json`, mọi script train đọc chung |
| 3 | `ARCHITECTURES` viết hoa, thư mục viết thường | `config.py:41` | Hỏng trên Linux/WSL | `arch.lower()` trong `get_arch_paths` |
| 4 | Đường dẫn X_test và tên file mô hình viết tay ở nhiều file | `select_and_test_attack.py`, `shap_explain.py`, … | Thêm mô hình theo cửa sổ dễ đọc nhầm dữ liệu cũ | Đưa vào `config.py` |
| 5 | Python 3.14 thiếu pyarrow | môi trường | Không đọc được parquet | venv Python 3.13 |

---

## 10. Kế hoạch theo req

Thời gian là **[ước lượng]** cho một người làm toàn thời gian.

**Phải làm (đáp ứng req):**

| Bước | Việc | Req | File | Thời gian |
|---|---|---|---|---|
| 1 | Sửa lỗi 1–5 ở mục 9, chạy lại, báo cáo Acc/P/R/F1 theo lớp + macro-F1 + MCC trước và sau. Tách báo nhầm Mirai (lành tính / họ khác) từ ma trận nhầm lẫn | T1, T6 | `src/prepare.py`, `src/config.py` | 1,5 ngày |
| 2 | Chọn đặc trưng top-K, so sánh RF/XGBoost/LightGBM/LSTM, SHAP toàn cục theo kiến trúc, LIME cho vài ca nhầm | T2, T3, T4, T5 | `src/select_features.py`, `src/shap_explain.py` | 3 ngày |
| 2b | E3 (chỉ PCAP / SAR / STRACE / kết hợp) và E4 (giữ lại từng kiến trúc), dùng chung `split.json` | T2, T3, T6 | `src/modality_ablation.py`, `src/cross_architecture_test.py` | 2 ngày |
| 3 | Kiểm tra thứ tự, bước nhảy, đồng bộ cửa sổ. Mô hình Mirai/lành tính chấm theo cửa sổ cho B1 và B2, đường recall theo N, TTD, tách Mirai ngủ | T7 (E1, E2) | `src/train_window.py`, `src/early_detection.py` | 5 ngày |
| 4 | Xuất B1, B2 sang C, `detectord`, kiểm tra khớp C và Python | T7 | `src/export_c.py`, `c/detectord.c`, `c/Makefile` | 4 ngày |
| 5 | Biên dịch chéo, chạy trong OpenWrt, phát lại, đo độ trễ toàn đường p50/p95/p99, RSS; SHAP cho từng cảnh báo, bảng điều khiển | T7, T4 | `emu/build_cross.sh`, `emu/replay_feeder.py`, `src/explain_alert.py` | 5–6 ngày |

**Làm thêm nếu còn thời gian:** E5 (phản ứng giả lập, mục 5b), tác vụ lành tính thông thường (mục 5a), biến thể A2.

**Đóng góp mới có thể nêu** (kèm câu "trong phạm vi đã tra cứu"):
1. Bộ phát hiện ML chạy trong OpenWrt, có đo độ trễ, so sánh trực tiếp bản host-assisted (đếm syscall) với bản chỉ PCAP mà gateway thụ động làm được.
2. Bảng độ trễ LightGBM xuất sang C trên ARM/MIPSEL giả lập (chưa có benchmark công khai).
3. Đường recall Mirai theo số cửa sổ quan sát trên CIC-YNU-IoTMal.
4. Độ ổn định của SHAP giữa các kiến trúc.

> **Thông điệp cho hội đồng (Tâm):** một kết quả mạnh là câu trả lời trung thực, có đo lường, về việc hệ thống **phát hiện mã độc sớm đến mức nào, sai bao nhiêu, và cần bao nhiêu tài nguyên tính toán**. Như vậy có giá trị hơn một F1 cao mà không triển khai được.

---

## Thuật ngữ

| Thuật ngữ | Nghĩa là gì | Ví dụ đời thường |
|---|---|---|
| **IoT** | Thiết bị nhỏ có kết nối mạng: camera, router, ổ cắm thông minh | Camera an ninh trong nhà |
| **Mirai** | Mã độc IoT chiếm hàng loạt camera/router để tấn công DDoS | Đội quân "zombie" gồm toàn camera |
| **Mô hình (model)** | Chương trình đã học từ dữ liệu, nhận số liệu và trả lời "độc / không độc" | Học sinh đã ôn xong đi thi |
| **LightGBM, RF, XGBoost** | Các mô hình gồm nhiều cây quyết định nhỏ | Hội đồng nhiều giám khảo cùng chấm |
| **LSTM** | Mạng nơ-ron đọc dữ liệu theo thứ tự thời gian | Đọc truyện theo từng trang |
| **Tập train / test / validation** | Dữ liệu để dạy / để thi / để chỉnh ngưỡng | Đề ôn / đề thi thật / đề thi thử |
| **Hash, chia theo Hash** | "Dấu vân tay" của một file. Mẫu đã có trong train thì không xuất hiện trong test | Đề thi không trùng đề ôn |
| **Rò rỉ dữ liệu** | Thông tin của tập test lọt vào lúc học, làm điểm cao giả | Xem trước đề thi |
| **Đặc trưng (feature)** | Một con số mô tả hành vi, ví dụ "gọi `connect` 15 lần" | Một cột điểm |
| **Syscall, strace** | Lần chương trình nhờ hệ điều hành làm việc / công cụ ghi lại mọi syscall | Nhân viên gọi lễ tân / camera quay mọi cuộc gọi |
| **sar, pcap** | Số liệu CPU/RAM mỗi giây / file ghi gói tin mạng | Đồng hồ điện / ghi âm cuộc gọi |
| **Cửa sổ (window)** | Một đoạn ngắn hoạt động, ví dụ 20 syscall liên tiếp | Chấm từng trang thay vì đợi nộp cả bài |
| **Accuracy, Precision, Recall, F1** | Tỉ lệ đúng chung / báo đúng trong số đã báo / bắt được trong số thật sự độc / cân bằng P và R | Bắt đúng người, không bắt nhầm |
| **Macro-F1, MCC** | F1 trung bình đều các lớp / chỉ số chỉ cao khi làm tốt mọi ô ma trận nhầm lẫn | Điểm trung bình các môn, không để môn giỏi che môn kém |
| **SHAP, LIME** | Cách giải thích đặc trưng nào đẩy điểm lên bao nhiêu | Giám khảo ghi lý do trừ điểm |
| **TTD** | Thời gian từ lúc mã độc bắt đầu đến cảnh báo đầu tiên | Trộm vào nhà bao lâu thì chuông kêu |
| **Độ trễ, p50/p95/p99** | Thời gian chấm một cửa sổ / 50%, 95%, 99% số lần nhanh hơn con số này | "99% khách chờ dưới 2 phút" |
| **k trong m** | Chỉ báo động khi có k cửa sổ khả nghi trong m cửa sổ gần nhất | 3 lần khả nghi trong 5 lần mới gọi công an |
| **Phát lại (replay)** | Gửi lại dữ liệu đã ghi vào thiết bị như thể đang xảy ra | Phát lại đoạn ghi hình |
| **QEMU, OpenWrt** | Phần mềm tạo máy ảo giả được chip IoT / hệ điều hành cho router | BlueStacks cho router / "Windows" của router |
| **ARM, MIPS, MIPSEL** | Các loại chip trong thiết bị IoT. MIPSEL là MIPS xếp byte kiểu little-endian | Chip điện thoại khác chip laptop |
| **Gateway / edge** | Máy trung gian giữa các thiết bị và Internet | Router wifi trong nhà |
| **TL2cgen** | Công cụ dịch mô hình cây từ Python sang C | Dịch sách sang tiếng Việt |
| **detectord, replay_feeder** | Chương trình C canh gác trong thiết bị / chương trình Python phát lại dữ liệu | Bảo vệ trực cổng / đầu phát video |
| **contract.json** | File ghi thứ tự cột, giá trị điền chỗ trống, danh sách nhãn để Python và C đọc chung | Công thức nấu ăn chung cho hai bếp |

---
200Lab cung cấp kiến thức và hướng dẫn; việc áp dụng vào dự án cụ thể do bạn tự quyết định và chịu trách nhiệm.
