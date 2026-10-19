# Spec: bộ phát hiện Mirai bằng C chạy trên OpenWrt giả lập

Theo skill 200Lab `system-design` v3 · 2026-10-19 · Trạng thái: **mới thiết kế xong, chưa build, chưa kiểm chứng**.
Kiến trúc đã chọn: kiến trúc 3 (phát lại dữ liệu) trong [Sơ đồ kiến trúc.md](../../../reports/Sơ%20đồ%20kiến%20trúc.md).

Mỗi dòng trong spec có ghi nguồn: `200Lab` (lấy từ bài học đã đọc), `own` (do tôi đề xuất hoặc giả định), `external` (tài liệu ngoài).

---

## 1. Chọn ngôn ngữ: C, C++ hay C#?

| | **C** | C++ | C# |
|---|---|---|---|
| Chạy được trên OpenWrt MIPS/ARM | Có, toolchain OpenWrt hỗ trợ sẵn | Có, nhưng phải kéo theo `libstdc++` (khoảng 1–2 MB, `own`) | **Không**. .NET không có bản cho MIPS (`own`, đối chiếu lại danh sách RID trong tài liệu .NET) |
| TL2cgen sinh mã | **Ra mã C** | Gọi được mã C | Phải gọi qua P/Invoke |
| Số dòng tự viết | ~200 dòng (`own`) | Tương đương | Không áp dụng |
| Dùng vào việc gì | **Chương trình chạy trong thiết bị (`detectord`)** | Không cần | Chỉ hợp để làm bảng điều khiển trên máy chủ, nhưng việc này Python đã làm rồi |

**Quyết định (`own`):** chỉ dùng **C** cho phần chạy trên thiết bị. Không thêm C++ hay C#, vì không có số liệu nào cho thấy cần đến chúng.
**Khi nào nên đổi:** nếu thầy bắt buộc dùng C#, thì viết bảng điều khiển trên máy chủ bằng C# (ASP.NET), còn phần trên thiết bị vẫn giữ C.

---

## 2. Yêu cầu

### Chức năng

1. `detectord` nhận từng cửa sổ đặc trưng qua TCP, chấm điểm bằng mô hình C, rồi trả về nhãn, xác suất và thời gian xử lý.
2. Báo động khi có k cửa sổ khả nghi trong m cửa sổ gần nhất của **cùng một mẫu** (cùng Hash).
3. Máy chủ tính SHAP **chỉ cho cửa sổ bị báo động**.

### Phi chức năng (con số đầy đủ cần đo ở Bước 0)

| Yêu cầu | Ngưỡng đạt | Nguồn |
|---|---|---|
| C khớp Python | 100% nhãn trùng nhau, sai lệch xác suất ≤ 1e-5 | own |
| Độ trễ chấm 1 cửa sổ trong QEMU (thời gian xử lý, không tính thời gian chờ) | p99 nhỏ hơn khoảng cách giữa 2 cửa sổ liên tiếp lúc thu dữ liệu thật | own |
| Tốc độ xử lý | ≥ 2 lần tốc độ cửa sổ đến (chừa dư theo khuyến nghị 2x) | own, theo `scale-tiers` của skill |
| Báo cáo độ trễ | p50, p95, p99. **Không dùng số trung bình** | 200Lab, bài sd1-23 |
| Mirai recall và thời gian đến khi phát hiện (TTD) | Tính **riêng trên các cửa sổ Mirai**, không tính chung trên toàn bộ cửa sổ | 200Lab, bài sd1-23 (chọn mẫu số) |

**Bước 0: đo tải trước khi chốt con số.**
- Tốc độ cửa sổ đến = (số dòng strace của 1 mẫu ÷ 20) ÷ số giây mẫu đó chạy. Đo trên 10 mẫu Mirai, lấy giá trị lớn nhất.
- Ước tính của tôi (`own`, chưa đo): LightGBM với khoảng 100 cây, mỗi cây sâu khoảng 8 tầng, tức khoảng 800 phép so sánh cho 1 cửa sổ. Trên x86 mất vài micro giây, trong QEMU chậm hơn khoảng 10 lần nhưng vẫn dưới 1 ms. Tải rất nhỏ, nên **một tiến trình đơn luồng là đủ**.

> **Bài học áp dụng:** bài [Đọc p99, throughput, error rate và saturation](https://learn.200lab.io/courses/thiet-ke-he-thong-uoc-luong-tai-load-balancer-cache-queue-replication-va-partitioning/lessons/sd1-23) chỉ ra rằng số trung bình che mất nhóm chậm nhất, và tỉ lệ lỗi phụ thuộc vào việc chia cho mẫu số nào. Repo này đang gặp đúng chuyện đó: **accuracy 0,994 trông rất tốt, nhưng F1-macro chỉ 0,697**. Accuracy cao vì chia trên toàn bộ mẫu, trong đó lớp đông mẫu chiếm phần lớn, nên lớp hiếm làm sai nhiều cũng không thấy. Vì vậy báo cáo phải có số liệu theo từng lớp, riêng cho Mirai.

---

## 3. Các thành phần (giữ ít nhất có thể)

```mermaid
flowchart LR
  subgraph TRAIN["Máy chủ · huấn luyện (Python)"]
    direction TB
    P["prepare.py<br/>fit_transform 1 nơi"]
    T["train_window.py<br/>LightGBM"]
    E["export_c.py<br/>TL2cgen"]
    P --> T --> E
  end
  subgraph ART["Kết quả huấn luyện (có hash)"]
    direction TB
    C1["contract.json"]
    C2["model.c / model.h"]
  end
  subgraph VM["OpenWrt QEMU ARM / MIPS"]
    D["detectord (C)<br/>đơn luồng"]
  end
  subgraph HOST["Máy chủ · demo (Python)"]
    direction TB
    F["replay_feeder.py"]
    X["explain_alert.py<br/>SHAP"]
  end
  P --> C1
  E --> C2
  C1 --> D
  C2 --> D
  C1 --> F
  F -->|"khung nhị phân qua TCP"| D
  D -->|"kết quả"| F
  F --> X
  classDef host fill:#dcfce7,stroke:#166534,color:#0f172a
  classDef dev fill:#dbeafe,stroke:#1e40af,color:#0f172a
  classDef data fill:#f3e8ff,stroke:#6b21a8,color:#0f172a
  class P,T,E,F,X host
  class D dev
  class C1,C2 data
  style TRAIN fill:#FAFAFA,stroke:#BDBDBD
  style ART fill:#FAFAFA,stroke:#BDBDBD
  style VM fill:#FAFAFA,stroke:#BDBDBD
  style HOST fill:#FAFAFA,stroke:#BDBDBD
```

| Thành phần | Lý do cần có |
|---|---|
| `prepare.py` | Sửa vấn đề #1 trong [REVIEW.md](../code-architecture/REVIEW.md): gom tiền xử lý về một nơi, rồi ghi ra `contract.json` |
| `contract.json` | **Nguồn duy nhất** cho thứ tự cột, giá trị điền chỗ trống, danh sách nhãn và hash của mô hình. Cả Python lẫn C đều đọc file này |
| `detectord` | Yêu cầu của đề: C chạy trên thiết bị IoT giả lập |
| `replay_feeder.py` | Thay cho việc chạy mã độc thật |
| `explain_alert.py` | Yêu cầu SHAP. Chạy trên máy chủ vì SHAP cần Python |

**Không thêm:** hàng đợi (queue), cơ sở dữ liệu, nhiều luồng, nhiều tiến trình. Lý do: tải nhỏ hơn 1 ms mỗi cửa sổ (ước tính ở Bước 0). Chỉ thêm khi đo thấy thời gian chờ chiếm phần lớn độ trễ.

---

## 4. Định dạng dữ liệu gửi qua TCP

Mỗi khung gồm header cố định 24 byte, theo sau là `n × float32`. **Mọi số đều little-endian**, vì MIPS là big-endian nên `detectord` phải tự chuyển byte.

| Trường | Kiểu | Ghi chú |
|---|---|---|
| `magic` | u32 | `0x4D495241` |
| `version` | u16 | Tăng khi đổi định dạng |
| `n_features` | u16 | **Phải bằng** `contract.n_features`, nếu khác thì đóng kết nối |
| `sample_id` | u64 | Số thứ tự của Hash |
| `window_idx` | u32 | |
| `contract_crc` | u32 | Nếu khác contract của mô hình đang chạy thì từ chối khung |

Kết quả trả về gồm: `sample_id`, `window_idx`, `label` (u16), `prob` (f32), `service_us` (u32, là thời gian từ khi đọc xong khung đến khi chấm xong, đo bằng `CLOCK_MONOTONIC`).

---

## 5. Các tình huống lỗi

| Tình huống | Cách xử lý | Nguồn |
|---|---|---|
| Feeder gửi nhanh hơn tốc độ `detectord` xử lý (phát lại ×N) | `detectord` đọc từng khung một và không có hàng đợi trong RAM. Bộ đệm TCP sẽ đầy và tự chặn feeder lại, nên hàng chờ có giới hạn | 200Lab, bài sd3-02 |
| Độ trễ tăng mà không rõ do chờ hay do tính chậm | Đo tách riêng: `service_us` đo trong thiết bị, còn tổng thời gian (từ lúc gửi đến lúc nhận kết quả) đo ở feeder. Chờ = tổng − xử lý. **Không trừ trực tiếp đồng hồ của máy chủ với đồng hồ của máy ảo**, vì hai đồng hồ lệch nhau | 200Lab, bài sd3-02 + own |
| Khung sai (độ dài lạ, `n_features` sai, CRC sai) | Ghi log, đóng kết nối, không bị crash | own |
| Mô hình C và contract lệch phiên bản | `detectord` kiểm tra `contract_crc` khi khởi động và với từng khung | own |
| `detectord` bị crash | procd tự khởi động lại (`respawn`). Feeder kết nối lại rồi gửi tiếp từ `window_idx` cuối cùng đã nhận kết quả | own |

> **Bài học áp dụng:** bài [Vì sao p99 tăng vọt khi service chạy gần hết capacity](https://learn.200lab.io/courses/thiet-ke-he-thong-chiu-tai-cao-rate-limiting-load-shedding-va-circuit-breaker/lessons/sd3-02) có một ví dụ trace: request mất 800 ms nhưng 760 ms là xếp hàng chờ, chỉ 40 ms là tính. Hàng chờ không giới hạn làm p99 tăng mãi. Áp vào đây: khi chạy phát lại ×10 trong QEMU, phải biết độ trễ đến từ **chờ** hay từ **tính**, nếu không sẽ kết luận sai rằng "C chậm".

---

## 6. Quy mô hệ thống

**Mức: PoC.** Dấu hiệu: chỉ là bản demo trước hội đồng, dữ liệu dùng xong có thể bỏ, không có người dùng thật và không có dữ liệu cá nhân.

| Mức PoC bắt buộc có | Cách làm ở đây |
|---|---|
| Một gói chạy được | 1 file `detectord` biên dịch tĩnh cho mỗi kiến trúc chip |
| Có tiêu chí "xong" ghi rõ ràng | Mục 8 |
| Có cách đưa về trạng thái ban đầu | Snapshot của QEMU, chạy lại `run_openwrt.sh` |

Những chỗ đơn giản hóa có chủ đích (`own`):
- Không xác thực kết nối TCP. **Điều kiện để bỏ cách này:** khi `detectord` mở cổng ra mạng không cô lập.
- Đồng hồ trong QEMU chậm hơn máy thật, nên chỉ so sánh tương đối (C so với Python, ARM so với MIPS). **Điều kiện để bỏ:** khi có thiết bị thật.

---

## 7. Bảo mật

| Mảng | Quyết định | Nguồn |
|---|---|---|
| Xác thực và phân quyền | Không có. Bù lại, mạng host-only với `-netdev user,restrict=on` nên máy ảo không ra được Internet | own |
| Bí mật (mật khẩu, khóa) | Không có bí mật nào | own |
| Bảo vệ dữ liệu | Máy demo không chứa file mã độc nào, chỉ có parquet đặc trưng | own |
| Lạm dụng và đầu vào xấu | `detectord` là điểm nhận dữ liệu từ bên ngoài: kiểm tra độ dài khung, `n_features` và CRC trước khi đọc mảng, không dùng `memcpy` khi độ dài chưa được kiểm tra | own |
| Chuỗi cung ứng (thư viện, công cụ) | Ghim phiên bản `tl2cgen`, `lightgbm`, SDK của OpenWrt trong `requirements.txt` và `build_cross.sh`. Ghi SHA256 của `model.c` vào `contract.json` | own |

---

## 8. Kế hoạch kiểm tra (định nghĩa "xong")

| Yêu cầu | Lệnh kiểm tra | Đạt khi |
|---|---|---|
| Không rò rỉ dữ liệu | `pytest tests/test_no_leak.py` | Giá trị điền chỗ trống chỉ tính từ tập train, và không Hash nào nằm ở cả train lẫn test |
| C khớp Python | `make parity` (chạy x86, sau đó chạy trong QEMU ARM và MIPS) | 100% nhãn trùng, sai lệch xác suất ≤ 1e-5 |
| Khung sai không làm crash | `python emu/fuzz_frames.py` gửi 1.000 khung ngẫu nhiên | `detectord` vẫn chạy, log ghi đủ 1.000 lần từ chối |
| Độ trễ | `replay_feeder.py --speed 1,10` | p99 `service_us` thấp hơn ngưỡng ở Bước 0, có báo cáo p50/p95/p99 |
| Mirai | Báo cáo theo từng lớp | Có Mirai recall và TTD (đo bằng số cửa sổ và số giây) |

---

## Thuật ngữ phần này

| Thuật ngữ | Nghĩa | Ví dụ đời thường |
|---|---|---|
| **PoC** | Bản chạy thử để chứng minh ý tưởng làm được, chưa dùng thật | Mô hình nhà trưng bày |
| **Đơn luồng** | Chương trình làm từng việc một, lần lượt | Một quầy thu ngân |
| **Bộ đệm TCP tự chặn** | Bên nhận chưa đọc thì bên gửi phải đứng chờ, không gửi tràn được | Băng chuyền đầy thì dừng lại |
| **Little-endian / big-endian** | Hai cách xếp thứ tự byte của một con số. x86 và ARM dùng little-endian, MIPS dùng big-endian | Viết ngày theo kiểu 19/10 hay 10/19 |
| **CRC** | Mã kiểm tra ngắn để biết hai bên có đang dùng cùng một phiên bản dữ liệu không | Số seri khớp với hóa đơn |
| **Thời gian xử lý / thời gian chờ** | Thời gian thật sự tính toán / thời gian xếp hàng trước khi đến lượt | Thời gian cắt tóc / thời gian ngồi đợi |
| **Biên dịch tĩnh** | Gói hết thư viện vào trong một file chạy, không cần cài thêm gì | Hộp cơm có sẵn đũa |
| **Fuzz** | Gửi dữ liệu rác ngẫu nhiên để thử xem chương trình có bị crash không | Thử khóa bằng chìa sai |

---
200Lab cung cấp kiến thức và hướng dẫn; việc áp dụng vào dự án cụ thể do bạn tự quyết định và chịu trách nhiệm.
