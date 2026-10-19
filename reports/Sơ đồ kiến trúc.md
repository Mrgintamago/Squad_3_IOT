# Sơ đồ kiến trúc phát hiện Mirai trên thiết bị IoT giả lập

Cả ba kiến trúc đều dùng LightGBM xuất sang C, chạy trong máy ảo OpenWrt (QEMU ARM/MIPS). SHAP luôn chạy trên máy chủ. Không chạy mã độc thật. **Kiến trúc 3 được khuyến nghị làm trước.**

**Màu trong sơ đồ:** 🟦 xanh dương = chạy trên thiết bị ảo (C) · 🟩 xanh lá = chạy trên máy chủ (Python) · 🟨 cam = gateway · 🟪 tím = dữ liệu · 🟥 đỏ = hành động phản ứng.

> Xem sơ đồ: mở file trong VS Code, bấm `Ctrl+Shift+V` (cần extension *Markdown Preview Mermaid Support*). GitHub hiển thị sẵn.

**Thuật ngữ phần này**

| Thuật ngữ | Nghĩa là gì | Ví dụ đời thường |
|---|---|---|
| **IoT** | Thiết bị nhỏ có kết nối mạng: camera, router, ổ cắm thông minh | Camera an ninh trong nhà |
| **Mã độc** | Chương trình xấu chui vào thiết bị để phá hoặc chiếm quyền | Virus máy tính |
| **Mirai** | Loại mã độc IoT nổi tiếng. Chiếm hàng loạt camera/router để tấn công website khác | Một đội quân "zombie" gồm toàn camera |
| **Mô hình (model)** | Chương trình đã học từ dữ liệu, nhận số liệu rồi trả lời "độc / không độc" | Học sinh đã ôn xong đi thi |
| **LightGBM** | Loại mô hình gồm nhiều cây quyết định nhỏ, nhanh và chính xác | Hội đồng nhiều giám khảo cùng chấm |
| **C** | Ngôn ngữ lập trình chạy rất nhanh, tốn ít RAM, hợp thiết bị yếu | Xe máy đi hẻm nhanh hơn ô tô |
| **Máy ảo / thiết bị ảo** | Một "máy tính giả" chạy bên trong máy tính thật | Giả lập Android trên PC |
| **QEMU** | Phần mềm tạo máy ảo, giả được cả chip của thiết bị IoT | Như BlueStacks nhưng cho router |
| **OpenWrt** | Hệ điều hành dành cho router, chạy Linux | "Windows" của router |
| **ARM / MIPS** | Hai loại chip phổ biến trong thiết bị IoT (laptop dùng chip x86) | Chip điện thoại khác chip laptop |
| **Máy chủ (host)** | Máy tính thật của mình, nơi chạy Python | Laptop của bạn |
| **SHAP** | Cách giải thích *vì sao* mô hình báo động: số liệu nào đẩy điểm lên bao nhiêu | Giám khảo ghi lý do trừ điểm |

---

## Kiến trúc 3 · Phát lại dữ liệu vào bộ phát hiện C trên OpenWrt (khuyến nghị)

**3–4 tuần · rủi ro thấp**

```mermaid
flowchart LR
  subgraph IN["① Máy chủ: phát lại dữ liệu"]
    direction TB
    PQ["Dữ liệu test<br/>chia theo Hash"]
    RF["replay_feeder<br/>Python"]
    PQ --> RF
  end
  subgraph DEV["② Thiết bị ảo OpenWrt QEMU ARM / MIPS"]
    direction TB
    RCV["Nhận cửa sổ<br/>t_recv"]
    M["LightGBM C<br/>TL2cgen"]
    D["Quyết định<br/>k trong m"]
    LOG["Log độ trễ<br/>CPU, RAM"]
    RCV --> M --> D
    M --> LOG
  end
  subgraph OUT["③ Máy chủ: giải thích"]
    direction TB
    S["SHAP cho<br/>cửa sổ bị báo"]
    UI["Bảng điều khiển<br/>+ độ trễ"]
    S --> UI
  end
  RF -->|"TCP, không Internet"| RCV
  D -->|"kết quả + t_pred"| S
  classDef host fill:#dcfce7,stroke:#166534,color:#0f172a
  classDef dev fill:#dbeafe,stroke:#1e40af,color:#0f172a
  classDef data fill:#f3e8ff,stroke:#6b21a8,color:#0f172a
  class PQ data
  class RF,S,UI host
  class RCV,M,D,LOG dev
  style IN fill:#FAFAFA,stroke:#BDBDBD
  style DEV fill:#FAFAFA,stroke:#BDBDBD
  style OUT fill:#FAFAFA,stroke:#BDBDBD
```

**Nói dễ hiểu:**

1. Máy chủ lấy dữ liệu của những mẫu mà mô hình chưa từng thấy lúc học.
2. `replay_feeder` gửi từng "cửa sổ" dữ liệu vào thiết bị ảo, như thể thiết bị đang tự ghi lại hoạt động.
3. Chương trình C `detectord` trong thiết bị chấm điểm. Đủ k cửa sổ khả nghi trong m cửa sổ gần nhất thì báo động.
4. Máy chủ dùng SHAP giải thích lý do báo động và hiện độ trễ đo được (p50/p95/p99).

| ✅ Được | ❌ Chưa được |
|---|---|
| Đủ 4 yêu cầu: thời gian thực, SHAP, IoT giả lập, C | Thiết bị không tự thu syscall, dữ liệu đã trích sẵn |
| Máy demo không chứa file mã độc nào | Hội đồng có thể hỏi "có thật là thời gian thực?" |
| Kết quả C so khớp được với Python | QEMU chậm khoảng 10 lần máy thật, chỉ so sánh tương đối |

**Thuật ngữ phần này**

| Thuật ngữ | Nghĩa là gì | Ví dụ đời thường |
|---|---|---|
| **Huấn luyện (train)** | Cho mô hình học từ dữ liệu có sẵn đáp án | Ôn bài |
| **Tập train / tập test** | Dữ liệu để dạy / dữ liệu để kiểm tra mà máy chưa từng thấy | Đề ôn / đề thi thật |
| **Hash** | "Dấu vân tay" duy nhất của một file mã độc | Số CCCD |
| **Chia theo Hash** | Mẫu đã nằm trong tập train thì không xuất hiện trong tập test | Đề thi không trùng đề ôn |
| **Đặc trưng (feature)** | Một con số mô tả hành vi, ví dụ "gọi `connect` 15 lần" | Một cột điểm trong bảng điểm |
| **Syscall** | Mỗi lần chương trình nhờ hệ điều hành làm việc gì đó (mở file, gửi mạng…) | Nhân viên gọi lễ tân xin đồ |
| **Cửa sổ (window)** | Một đoạn ngắn hoạt động, ví dụ 20 syscall liên tiếp. Máy chấm từng đoạn thay vì đợi chạy xong | Chấm từng trang thay vì đợi nộp cả bài |
| **Thời gian thực** | Phát hiện ngay lúc mã độc đang chạy, không đợi chạy xong mới xét | Bắt trộm lúc đang trèo tường, không phải xem camera hôm sau |
| **Phát lại (replay)** | Gửi lại dữ liệu đã ghi sẵn vào thiết bị theo đúng nhịp, như thể đang xảy ra | Phát lại đoạn ghi hình |
| **replay_feeder** | Chương trình Python của đồ án làm việc phát lại | Đầu phát video |
| **detectord** | Chương trình C của đồ án chạy trong thiết bị, làm nhiệm vụ canh gác | Bảo vệ trực cổng |
| **TL2cgen** | Công cụ chuyển mô hình LightGBM từ Python sang mã C | Dịch sách từ tiếng Anh sang tiếng Việt |
| **TCP** | Cách hai máy gửi dữ liệu cho nhau qua mạng, không bị mất gói | Gửi thư bảo đảm |
| **k trong m** | Chỉ báo động khi có k cửa sổ khả nghi trong m cửa sổ gần nhất, để tránh báo nhầm | 3 lần khả nghi trong 5 lần mới gọi công an |
| **Độ trễ (latency)** | Thời gian từ lúc nhận dữ liệu (`t_recv`) đến lúc chấm xong (`t_pred`) | Thời gian chờ ở quầy |
| **p50 / p95 / p99** | 50% / 95% / 99% số lần chấm nhanh hơn con số này | "99% khách chờ dưới 2 phút" |
| **TTD** | Thời gian đến khi phát hiện: từ lúc mã độc bắt đầu đến cảnh báo đầu tiên | Trộm vào nhà bao lâu thì chuông kêu |
| **CPU / RAM** | Sức xử lý / bộ nhớ của máy | Sức người / chỗ để đồ |
| **Log** | File ghi lại những gì đã xảy ra kèm thời gian | Sổ trực ca |
| **parquet** | Định dạng file lưu bảng dữ liệu, gọn hơn CSV | File Excel nén |

---

## Kiến trúc 1 · Toàn bộ trên thiết bị

**6–8 tuần · rủi ro cao**

```mermaid
flowchart LR
  subgraph DEV["Thiết bị OpenWrt QEMU"]
    W["Tiến trình<br/>đang chạy"]
    COL["Bộ thu thập<br/>strace / proc"]
    FE["Trích đặc trưng<br/>cửa sổ (C)"]
    M["Mô hình<br/>LightGBM C"]
    D["Quyết định<br/>k trong m"]
    R["Phản ứng<br/>kill / chặn IP"]
  end
  subgraph HOST["Máy chủ"]
    A["Nhận<br/>cảnh báo"]
    S["SHAP<br/>Python"]
    UI["Bảng điều khiển"]
  end
  W --> COL --> FE --> M --> D --> R
  D -->|"JSON cảnh báo"| A --> S --> UI
  classDef dev fill:#dbeafe,stroke:#1e40af,color:#0f172a
  classDef host fill:#dcfce7,stroke:#166534,color:#0f172a
  classDef act fill:#fee2e2,stroke:#991b1b,color:#0f172a
  class W,COL,FE,M,D dev
  class R act
  class A,S,UI host
  style DEV fill:#FAFAFA,stroke:#BDBDBD
  style HOST fill:#FAFAFA,stroke:#BDBDBD
```

**Nói dễ hiểu:** thiết bị tự theo dõi các chương trình đang chạy, tự chấm điểm, thấy khả nghi thì tự diệt tiến trình đó (trừ dịch vụ hệ thống như procd, dropbear). Máy chủ chỉ nhận cảnh báo và giải thích.

| ✅ Được | ❌ Chưa được |
|---|---|
| Đúng tinh thần "chạy trên thiết bị IoT" | strace làm chương trình chậm tới hàng trăm lần |
| Phát hiện và phản ứng tại chỗ, không cần mạng | eBPF chưa chắc chạy trên MIPS |
| | Mirai có thể diệt luôn bộ phát hiện |
| | Thu thập trực tiếp cần tiến trình độc hại thật |

**Thuật ngữ phần này**

| Thuật ngữ | Nghĩa là gì | Ví dụ đời thường |
|---|---|---|
| **Tiến trình** | Một chương trình đang chạy trong máy | Một nhân viên đang làm việc |
| **strace** | Công cụ ghi lại mọi syscall của một chương trình | Camera quay mọi lần nhân viên gọi lễ tân |
| **/proc** | Nơi Linux công bố số liệu CPU, RAM, mạng của máy | Đồng hồ điện, đồng hồ nước |
| **Trích đặc trưng** | Biến dữ liệu thô (danh sách syscall) thành các con số cho mô hình chấm | Tổng hợp bài làm thành bảng điểm |
| **PID / kill** | Số hiệu của một tiến trình / lệnh tắt tiến trình đó | Số báo danh / đuổi khỏi phòng thi |
| **Chặn IP** | Không cho thiết bị liên lạc với một địa chỉ mạng | Chặn số điện thoại |
| **procd, dropbear** | Chương trình hệ thống của OpenWrt, không được diệt nhầm | Điện, nước của tòa nhà |
| **JSON** | Định dạng văn bản để gửi dữ liệu có cấu trúc giữa các máy | Phiếu điền sẵn các ô |
| **eBPF** | Cách mới để theo dõi syscall ngay trong nhân Linux, nhanh hơn strace nhưng chưa chắc chạy trên MIPS | Camera gắn sẵn trong tường |

---

## Kiến trúc 2 · Thiết bị thu thập, gateway suy luận, thêm dữ liệu mạng

**6–9 tuần · rủi ro cao**

```mermaid
flowchart LR
  subgraph DEV["Thiết bị OpenWrt QEMU"]
    AG["Tác tử C<br/>đếm syscall + proc"]
  end
  subgraph EDGE["Gateway / edge"]
    RX["Nhận vector<br/>đặc trưng"]
    HM["Mô hình host<br/>LightGBM C"]
    CAP["Bắt gói<br/>libpcap"]
    NM["Mô hình mạng<br/>luồng C"]
    FU["Kết hợp muộn<br/>max / trọng số"]
  end
  subgraph HOST["Máy chủ"]
    S["SHAP<br/>từng mô hình"]
    UI["Bảng điều khiển"]
  end
  AG -->|"0,5–1,5 KB/cửa sổ"| RX --> HM --> FU
  DEV -.->|"lưu lượng mạng"| CAP --> NM --> FU
  FU --> S --> UI
  classDef dev fill:#dbeafe,stroke:#1e40af,color:#0f172a
  classDef edge fill:#fef3c7,stroke:#92400e,color:#0f172a
  classDef host fill:#dcfce7,stroke:#166534,color:#0f172a
  class AG dev
  class RX,HM,CAP,NM,FU edge
  class S,UI host
  style DEV fill:#FAFAFA,stroke:#BDBDBD
  style EDGE fill:#FAFAFA,stroke:#BDBDBD
  style HOST fill:#FAFAFA,stroke:#BDBDBD
```

**Nói dễ hiểu:** thiết bị chỉ đếm và gửi số liệu đi. Gateway chạy hai mô hình: một mô hình nhìn hoạt động bên trong máy, một mô hình nhìn lưu lượng mạng, rồi gộp điểm của hai mô hình lại.

| ✅ Được | ❌ Chưa được |
|---|---|
| Nhìn cả host lẫn mạng (luận văn AAU: F1 0,98 khi kết hợp) | Cần file pcap gốc, trang dataset nói mâu thuẫn về việc có công bố |
| Giống cách các hệ thống thật làm (Kitsune, IoTSHIELD) | Nhiều thành phần nhất, gateway hỏng là mất phát hiện |
| | Mô hình không chạy trên thiết bị |

**Thuật ngữ phần này**

| Thuật ngữ | Nghĩa là gì | Ví dụ đời thường |
|---|---|---|
| **Tác tử (agent)** | Chương trình nhỏ chạy trên thiết bị chỉ để thu số liệu gửi đi | Người đi ghi số đồng hồ điện |
| **Gateway / edge** | Máy trung gian đứng giữa các thiết bị và Internet | Cục router wifi trong nhà |
| **Vector đặc trưng** | Danh sách nhiều đặc trưng gộp thành một dòng | Cả bảng điểm của một học sinh |
| **Mô hình host / mô hình mạng** | Mô hình nhìn hoạt động bên trong máy / mô hình nhìn gói tin ra vào | Giám khảo chấm bài viết / giám khảo chấm vấn đáp |
| **pcap / libpcap** | File ghi lại gói tin mạng / thư viện C để bắt gói tin | Ghi âm mọi cuộc gọi ra vào |
| **Kết hợp muộn** | Mỗi mô hình chấm riêng rồi mới gộp điểm, ví dụ lấy điểm cao nhất | Hai giám khảo chấm độc lập rồi lấy điểm cao hơn |
| **Dataset** | Bộ dữ liệu có sẵn để dạy máy. Ở đây là CIC-YNU-IoTMal 2026 | Bộ đề ôn thi có đáp án |
| **F1** | Điểm từ 0 đến 1, cân bằng giữa "bắt đúng" và "không bắt nhầm". Càng gần 1 càng tốt | Điểm thi thang 1 |
| **Kitsune, IoTSHIELD, luận văn AAU** | Các công trình nghiên cứu trước đã làm hệ thống tương tự | Bài mẫu của khóa trước |

---

## So sánh nhanh

| Tiêu chí | 1 · Toàn bộ trên thiết bị | 2 · Thiết bị + edge + mạng | **3 · Phát lại vào C** |
|---|---|---|---|
| Thời gian (ước lượng) | 6–8 tuần | 6–9 tuần | **3–4 tuần** |
| Thời gian thực | Thu thập trực tiếp | Cộng thêm độ trễ mạng | **Đo trên dữ liệu phát lại** |
| Mô hình C chạy ở | Thiết bị | Gateway | **Thiết bị** |
| Không chạy mã độc thật | Khó | Được, nếu có pcap gốc | **Được hoàn toàn** |
| Rủi ro chính | Thu thập chậm, đặc trưng lệch, eBPF/MIPS | Thiếu pcap gốc | **Bị hỏi về "thời gian thực"** |

> **Cảnh báo chung:** muốn chạy thời gian thực phải train mô hình mới chấm theo từng cửa sổ. F1 có thể thấp hơn mức 0,697 của mô hình hiện tại.
>
> Chi tiết và nguồn tham khảo: [Kiến trúc hệ thống phát hiện mã độc IoT.md](Kiến%20trúc%20hệ%20thống%20phát%20hiện%20mã%20độc%20IoT.md)
