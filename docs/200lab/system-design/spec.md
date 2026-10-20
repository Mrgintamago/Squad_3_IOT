# Spec: phát hiện mã độc IoT (Mirai) bằng học máy kết hợp XAI, demo thời gian thực bằng C trên máy biên OpenWrt giả lập

Theo skill 200Lab `system-design` v3 · cập nhật 2026-10-20 · Trạng thái: **mới thiết kế xong, chưa build, chưa kiểm chứng**.
Yêu cầu chuẩn: `docs/req.png`. Kiến trúc và tư liệu: [Báo cáo tổng hợp - Kiến trúc phát hiện mã độc IoT.md](../../../reports/Báo%20cáo%20tổng%20hợp%20-%20Kiến%20trúc%20phát%20hiện%20mã%20độc%20IoT.md).

Mỗi dòng trong spec có ghi nguồn: `200Lab` (lấy từ bài học đã đọc), `req` (yêu cầu đề tài), `Tâm` (bản tóm tắt nghiên cứu triển khai), `own` (do tôi đề xuất hoặc giả định), `external` (tài liệu ngoài).

**Thay đổi lần 3 (2026-10-20, thống nhất với kiến trúc 3 tầng của Tâm):**
- Máy ảo OpenWrt QEMU đóng vai **máy biên (gateway, router)**, không phải thiết bị IoT. Thiết bị IoT chỉ là cảm biến và nằm ngoài phạm vi (Tâm). Xem mục "Phạm vi triển khai" bên dưới.
- Đặc trưng `strace`/`sar` là dữ liệu **thiết bị gửi lên** (host-assisted): máy biên thụ động không tự thu được. `replay_feeder.py` đóng vai thiết bị gửi dữ liệu.
- Thêm mô hình chỉ dùng `pcap` (mở rộng), vì đây là phần máy biên tự quan sát được.
- `emu/run_malta.cmd` đã bỏ, thay bằng `emu/setup_env.sh` (image gốc của CIC, 4 kiến trúc) và `emu/run_vm.sh`.
- Bỏ kiểm tra "Mạng cô lập": demo chỉ phát lại đặc trưng từ parquet, không chạy mã độc, nên máy ảo dùng mạng giống CIC (`tap0` + NAT). Chỉ phải ngắt mạng khi có người chạy mẫu thật (`emu/README.md`).
- Firewall OpenWrt chặn cổng 9000 (đã thử trên image ARM và MIPSEL): mở riêng cổng này, xem mục 7.

**Thay đổi lần 2 (2026-10-20, sau review code lần 2):** thêm `split.json` và `models.py` theo [REVIEW.md](../code-architecture/REVIEW.md) mục "Thiết kế lại"; thêm điều kiện mọi mô hình chấm trên cùng tập test.

**Thay đổi so với bản 2026-10-19:**
- Thêm phần huấn luyện và đánh giá ngoại tuyến để có đủ T1–T6 của req.
- Kết quả quay về feeder.
- Sửa chỗ nói về endianness (image đang dùng là MIPSEL).
- Mạng cô lập đã cấu hình trong `emu/run_malta.cmd` (file này đã bỏ ở lần 3).
- Thêm bước phản ứng ở dạng mở rộng.

---

## 1. Chọn ngôn ngữ: C, C++ hay C#?

Req không yêu cầu ngôn ngữ cụ thể. C là lựa chọn của nhóm để đo được độ trễ trên chip của router, tức máy biên (`own`).

| | **C** | C++ | C# |
|---|---|---|---|
| Chạy được trên OpenWrt MIPSEL/ARM | Có, toolchain OpenWrt hỗ trợ sẵn | Có, nhưng phải kéo theo `libstdcpp6` (khoảng 461 KB trên OpenWrt 22.03, `external`: [OpenWrt](https://openwrt.org/packages/pkgdata/libstdcpp6)) | **Không chạy trên MIPSEL**: RID của .NET chỉ có `linux-mips64` (`external`: [RID graph](https://github.com/dotnet/runtime/blob/main/src/libraries/Microsoft.NETCore.Platforms/src/PortableRuntimeIdentifierGraph.json)). ARM thì có `linux-musl-arm` |
| TL2cgen sinh mã | **Ra mã C** | Gọi được mã C | Phải gọi qua P/Invoke |
| Dùng vào việc gì | **`detectord` chạy trong máy biên** | Không cần | Chỉ hợp làm bảng điều khiển, mà Python đã làm rồi |

**Quyết định (`own`):** chỉ dùng C trên máy biên. Mọi phần còn lại (huấn luyện, SHAP, feeder) dùng Python trên máy chủ.

---

## 2. Yêu cầu

### Phạm vi triển khai (kiến trúc 3 tầng, theo Tâm)

Req chỉ yêu cầu "phát hiện mã độc (ít nhất 1 loại) đáp ứng thời gian thực", không quy định chạy ở đâu (`req`). Theo Tâm, không nhận là "chạy trực tiếp trên thiết bị IoT" vì dễ bị phản biện: `strace` dùng `ptrace` làm chậm tiến trình, mã độc có thể chống theo dõi, và thiết bị chỉ có 32–64 MB RAM.

| Tầng | Vai trò | Trong đồ án | Thành phần |
|---|---|---|---|
| Thiết bị IoT | Cảm biến: gửi dữ liệu đo nhẹ, sinh lưu lượng mạng | **Ngoài phạm vi** (hướng phát triển). Trong demo, `replay_feeder.py` đóng vai này | `replay_feeder.py` |
| **Máy biên (router OpenWrt)** | Nhận cửa sổ đặc trưng, suy luận bằng mô hình rút gọn, cảnh báo | **Trong phạm vi, có đo đạc** | `detectord` trong QEMU ARM (MIPSEL là mở rộng) |
| Máy chủ | Huấn luyện, SHAP, phản ứng | Trong phạm vi | Python trên laptop |

Hệ quả (`Tâm`):
- Máy biên thụ động chỉ tự thấy được lưu lượng mạng. Mô hình dùng `strace`/`sar` phải ghi rõ là **có thiết bị hỗ trợ** (host-assisted). Mô hình chỉ dùng `pcap` là phương án triển khai thực tế nhất, làm ở dạng mở rộng.
- QEMU không mô phỏng đúng chu kỳ xung nhịp: thời gian đo trong QEMU chỉ dùng để so sánh tương đối, không đại diện cho router hay Raspberry Pi thật.

### Chức năng (theo req)

| # | Yêu cầu | Thành phần | Nguồn |
|---|---|---|---|
| T1 | Lựa chọn và tiền xử lý bộ dữ liệu | `prepare.py`: chia theo Hash **một lần** (ghi `split.json`), fit chỉ trên train, ghi `contract.json` | req |
| T2 | Lựa chọn đặc trưng | `select_features.py`: top-K, chỉ trên train | req |
| T3 | So sánh các mô hình | `models.py` (một nơi cho `build_*`, `select_best_model`); `train_tree_models.py`, `train_lstm.py`, `train_window.py` đều đọc `split.json` | req |
| T4 | SHAP/LIME giải thích kết quả phát hiện | `explain_alert.py`: SHAP **chỉ cho cửa sổ bị báo động**; LIME để đối chứng | req, 200Lab không có bài, `own` |
| T5 | Phân tích mức ảnh hưởng của đặc trưng | `shap_explain.py`: SHAP toàn cục theo kiến trúc | req |
| T6 | Đánh giá Accuracy, Precision, Recall, F1 | `evaluate.py`: theo từng lớp, thêm macro-F1, MCC | req, Tâm |
| T7 | Phát hiện ít nhất 1 loại mã độc theo thời gian thực | **Mirai**. `detectord` nhận cửa sổ qua TCP, chấm bằng mô hình C, trả nhãn, xác suất, thời gian xử lý. Báo động khi có k trong m cửa sổ khả nghi **của cùng một mẫu** | req |
| Mở rộng | Mô hình chỉ dùng `pcap` | Huấn luyện lại chỉ với đặc trưng `pcap_*`, so F1 với mô hình đầy đủ. Đây là phần máy biên tự quan sát được, không cần thiết bị hỗ trợ | Tâm (ngoài req) |
| Mở rộng | Phản ứng sau cảnh báo | Độ tin cậy cao → in ra luật `iptables` chặn 23/2323, không chặn thật | Tâm (ngoài req) |

### Phi chức năng (con số đầy đủ đo ở Bước 0)

| Yêu cầu | Ngưỡng đạt | Nguồn |
|---|---|---|
| C khớp Python | 100% nhãn trùng, sai lệch xác suất ≤ 1e-5 | own |
| Độ trễ chấm 1 cửa sổ trong QEMU (thời gian xử lý, không tính chờ) | p99 nhỏ hơn khoảng cách giữa 2 cửa sổ lúc thu dữ liệu thật | own |
| Tốc độ xử lý | ≥ 2 lần tốc độ cửa sổ đến | own, theo `scale-tiers` của skill |
| Báo cáo độ trễ | p50, p95, p99. **Không dùng số trung bình** | 200Lab, bài sd1-23 |
| Mirai recall, TTD | Tính **riêng trên các mẫu Mirai**. TTD báo cáo trung vị và p90, theo số cửa sổ (và số giây nếu còn timestamp) | 200Lab, bài sd1-23 (chọn mẫu số); Tâm |
| Báo động giả | FPR theo mẫu lành tính ≤ 1%, ngưỡng (k, m, τ) chọn trên validation | own, theo realtime_syscall_detection |
| Mô hình rút gọn | Báo cáo số đặc trưng, KB file nhị phân, RSS đỉnh, kèm F1 tương ứng | Tâm |
| Ghi nhãn số đo | Mọi thời gian đo trong QEMU ghi là "số đo trên giả lập", chỉ so sánh tương đối | Tâm, điểm hiệu chỉnh 3 |

**Bước 0: đo tải trước khi chốt con số.**
- Tốc độ cửa sổ đến = (số dòng strace của 1 mẫu ÷ 20) ÷ số giây mẫu đó chạy. Đo trên 10 mẫu Mirai, lấy giá trị lớn nhất.
- Ước tính (`own`, chưa đo): mô hình nhị phân Mirai khoảng 100 cây sâu 8 tầng, tức khoảng 800 phép so sánh mỗi cửa sổ. Trong QEMU vẫn dưới 1 ms. **Một tiến trình đơn luồng là đủ.**

> **Bài học áp dụng:** bài [Đọc p99, throughput, error rate và saturation](https://learn.200lab.io/courses/thiet-ke-he-thong-uoc-luong-tai-load-balancer-cache-queue-replication-va-partitioning/lessons/sd1-23) chỉ ra rằng số trung bình che mất nhóm chậm nhất, và tỉ lệ lỗi phụ thuộc vào việc chia cho mẫu số nào. Repo đang gặp đúng chuyện đó: **accuracy 0,994 nhưng F1-macro chỉ 0,697**. Vì vậy T6 phải báo cáo theo từng lớp, riêng cho Mirai.

---

## 3. Các thành phần (giữ ít nhất có thể)

```mermaid
flowchart LR
  subgraph TRAIN["Máy chủ · ngoại tuyến (Python): T1–T6"]
    direction TB
    P["prepare.py<br/>T1, split.json + fit_transform"]
    S["select_features.py<br/>T2"]
    T["models.py + train_*.py<br/>T3, cùng split.json"]
    V["evaluate.py + shap_explain.py<br/>T5, T6"]
    E["export_c.py<br/>TL2cgen"]
    P --> S --> T --> V --> E
  end
  subgraph ART["Kết quả huấn luyện (có hash)"]
    direction TB
    C1["contract.json"]
    C2["model.c / model.h"]
  end
  subgraph VM["Máy biên giả lập · OpenWrt QEMU ARM"]
    D["detectord (C)<br/>đơn luồng, T7"]
  end
  subgraph HOST["Máy chủ · demo (Python)"]
    direction TB
    F["replay_feeder.py<br/>đóng vai thiết bị IoT"]
    X["explain_alert.py<br/>T4 SHAP"]
    R["phản ứng giả lập<br/>(mở rộng)"]
  end
  P --> C1
  E --> C2
  C1 --> D
  C2 --> D
  C1 --> F
  F -->|"khung nhị phân qua TCP :9000"| D
  D -->|"nhãn, prob, service_us"| F
  F --> X
  X -.-> R
  classDef host fill:#dcfce7,stroke:#166534,color:#0f172a
  classDef dev fill:#dbeafe,stroke:#1e40af,color:#0f172a
  classDef data fill:#f3e8ff,stroke:#6b21a8,color:#0f172a
  classDef act fill:#fee2e2,stroke:#991b1b,color:#0f172a
  class P,S,T,V,E,F,X host
  class D dev
  class C1,C2 data
  class R act
  style TRAIN fill:#FAFAFA,stroke:#BDBDBD
  style ART fill:#FAFAFA,stroke:#BDBDBD
  style VM fill:#FAFAFA,stroke:#BDBDBD
  style HOST fill:#FAFAFA,stroke:#BDBDBD
```

| Thành phần | Lý do cần có |
|---|---|
| `prepare.py` | Sửa vấn đề #1 trong [REVIEW.md](../code-architecture/REVIEW.md): gom tiền xử lý về một nơi, ghi `contract.json` (T1) |
| `select_features.py` | T2. Đồng thời làm mô hình C nhỏ hơn |
| `split.json` | Danh sách Hash train/val/test dùng chung. Sửa vấn đề #2 trong REVIEW.md: hiện LSTM và mô hình cây chấm trên hai tập test khác nhau |
| `models.py` | Một nơi cho cấu hình mô hình và chọn mô hình tốt nhất (vấn đề #4, #5). Cần để báo cáo đúng kích thước mô hình C |
| `train_*.py`, `evaluate.py`, `shap_explain.py` | T3, T5, T6. Phần lớn đã có trong repo |
| `contract.json` | **Nguồn duy nhất** cho thứ tự cột, giá trị điền, danh sách nhãn, hash mô hình. Python và C cùng đọc |
| `detectord` | T7 chạy trên máy biên giả lập (router OpenWrt trong QEMU) |
| `replay_feeder.py` | Đóng vai thiết bị IoT gửi dữ liệu lên máy biên, thay cho việc chạy mã độc thật. Gửi cửa sổ **đúng thứ tự thời gian** |
| `explain_alert.py` | T4. Chạy trên máy chủ vì SHAP cần Python |
| Phản ứng giả lập | Mở rộng (Tâm). Chỉ in ra lệnh, không đổi luật mạng thật |

**Không thêm:** hàng đợi, cơ sở dữ liệu, nhiều luồng, nhiều tiến trình. Lý do: tải nhỏ hơn 1 ms mỗi cửa sổ (Bước 0). Chỉ thêm khi đo thấy thời gian chờ chiếm phần lớn độ trễ.

---

## 4. Định dạng dữ liệu gửi qua TCP

Mỗi khung gồm header cố định 24 byte, theo sau là `n × float32`. **Mọi số đều little-endian.** Image hiện có (`malta-le` MIPSEL) và ARM đều là little-endian nên không cần chuyển byte. Chỉ khi thêm image MIPS big-endian (`malta-be`) thì `detectord` mới phải tự chuyển byte.

| Trường | Kiểu | Ghi chú |
|---|---|---|
| `magic` | u32 | `0x4D495241` |
| `version` | u16 | Tăng khi đổi định dạng |
| `n_features` | u16 | **Phải bằng** `contract.n_features`, nếu khác thì đóng kết nối |
| `sample_id` | u64 | Số thứ tự của Hash (chỉ có trong sandbox; gateway thật không biết Hash, theo Tâm) |
| `window_idx` | u32 | Tăng dần theo thời gian |
| `contract_crc` | u32 | Khác contract của mô hình đang chạy thì từ chối khung |

Kết quả trả về gồm: `sample_id`, `window_idx`, `label` (u16), `prob` (f32), `alert` (u8, kết quả luật k trong m), `service_us` (u32, từ lúc đọc xong khung đến lúc chấm xong, đo bằng `CLOCK_MONOTONIC`).

---

## 5. Các tình huống lỗi

| Tình huống | Cách xử lý | Nguồn |
|---|---|---|
| Feeder gửi nhanh hơn tốc độ `detectord` xử lý (phát lại ×N) | `detectord` đọc từng khung, không có hàng đợi trong RAM. Bộ đệm TCP đầy sẽ tự chặn feeder, nên hàng chờ có giới hạn | 200Lab, bài sd3-02 |
| Độ trễ tăng mà không rõ do chờ hay do tính | `service_us` đo trong máy biên (máy ảo), tổng thời gian đo ở feeder. Chờ = tổng − xử lý. **Không trừ trực tiếp đồng hồ máy chủ với đồng hồ máy ảo** | 200Lab, bài sd3-02 + own |
| Khung sai (độ dài lạ, `n_features` sai, CRC sai) | Ghi log, đóng kết nối, không crash | own |
| Mô hình C và contract lệch phiên bản | Kiểm tra `contract_crc` lúc khởi động và với từng khung | own |
| `detectord` crash | procd tự khởi động lại (`respawn`). Feeder kết nối lại, gửi tiếp từ `window_idx` cuối cùng đã nhận kết quả | own |
| SHAP chậm | SHAP chạy sau khi đã có kết quả, không chặn đường chấm điểm. Báo cáo riêng độ trễ giải thích | Tâm |

> **Bài học áp dụng:** bài [Vì sao p99 tăng vọt khi service chạy gần hết capacity](https://learn.200lab.io/courses/thiet-ke-he-thong-chiu-tai-cao-rate-limiting-load-shedding-va-circuit-breaker/lessons/sd3-02) có một trace: request mất 800 ms nhưng 760 ms là xếp hàng, chỉ 40 ms là tính. Khi phát lại ×10 trong QEMU, phải biết độ trễ đến từ **chờ** hay **tính**, nếu không sẽ kết luận sai rằng "C chậm".

---

## 6. Quy mô hệ thống

**Mức: PoC.** Dấu hiệu: demo trước hội đồng, dữ liệu dùng xong có thể bỏ, không có người dùng thật, không có dữ liệu cá nhân.

| Mức PoC bắt buộc có | Cách làm ở đây |
|---|---|
| Một gói chạy được | 1 file `detectord` biên dịch tĩnh cho mỗi kiến trúc chip |
| Tiêu chí "xong" rõ ràng | Mục 8 |
| Cách đưa về trạng thái ban đầu | Ổ đĩa gốc `emu/vm/<ARCH>/image/root.ext4` để chỉ đọc; `bash emu/run_vm.sh <ARCH> prepare` tạo bản sao sạch trong `emu/run/<ARCH>/`, `bash emu/run_vm.sh <ARCH> tap` (hoặc `dump`) khởi động (hướng dẫn trong `emu/setup_summary.md`, sinh bởi `emu/setup_env.sh`) |

Những chỗ đơn giản hóa có chủ đích (`own`):
- Không xác thực kết nối TCP. **Điều kiện để bỏ:** khi `detectord` mở cổng ra mạng không cô lập.
- Đồng hồ QEMU chậm hơn máy thật, nên chỉ so sánh tương đối (giữa các lần chạy, hoặc ARM với MIPSEL nếu làm phần mở rộng). **Điều kiện để bỏ:** khi có router hoặc Raspberry Pi thật.

---

## 7. Bảo mật

| Mảng | Quyết định | Nguồn |
|---|---|---|
| Xác thực và phân quyền | Không có. Máy ảo nối với laptop qua `tap0` (`192.168.40.0/24`, NAT ra Internet giống CIC, xem `docs/research_notes/Phát hiện mã độc IoT bằng C/iot_emulation_kiem_chung.md` mục 2.6); từ ngoài laptop không gọi vào được máy ảo, nên cổng `detectord` chỉ laptop truy cập | own |
| Firewall máy biên | Firewall OpenWrt chặn cổng 9000 từ ngoài vào (đã thử trên image ARM và MIPSEL). Chỉ mở riêng cổng 9000, không tắt cả firewall (lệnh trong `emu/setup_summary.md` mục 3.5) | own |
| Bí mật | Không có bí mật nào | own |
| Bảo vệ dữ liệu | Máy demo không chứa file mã độc nào, chỉ có parquet đặc trưng | own |
| Lạm dụng và đầu vào xấu | `detectord` là điểm nhận dữ liệu từ bên ngoài: kiểm tra độ dài khung, `n_features` và CRC trước khi đọc mảng, không `memcpy` khi độ dài chưa được kiểm tra | own |
| Chuỗi cung ứng | Ghim phiên bản `tl2cgen`, `lightgbm`, SDK OpenWrt trong `requirements.txt` và `build_cross.sh`. Ghi SHA256 của `model.c` vào `contract.json` | own |

---

## 8. Kế hoạch kiểm tra (định nghĩa "xong")

| Yêu cầu | Lệnh kiểm tra | Đạt khi |
|---|---|---|
| T1 · Không rò rỉ | `pytest tests/test_no_leak.py` | Giá trị điền và lọc đặc trưng chỉ tính từ train; không Hash nào ở cả train lẫn test |
| T2 · Chọn đặc trưng | `python src/select_features.py --k 20,50,100,200,all` | Có bảng F1 theo K, việc chọn chỉ dùng train |
| T3 · So sánh mô hình | `pytest tests/test_same_split.py`, `python src/evaluate.py --compare` | Mọi dòng trong bảng có cùng `split_id` và `n_test`; có bảng RF/XGBoost/LightGBM/LSTM |
| T4, T5 · Giải thích | `python src/shap_explain.py`, `python src/explain_alert.py` | Có SHAP toàn cục theo kiến trúc, SHAP cho từng cảnh báo, LIME cho ít nhất 3 ca nhầm |
| T6 · Chỉ số | `python src/evaluate.py` | Acc/P/R/F1 theo từng lớp, macro-F1, MCC, ma trận nhầm lẫn |
| T7 · C khớp Python | `make parity` (x86, sau đó trong QEMU ARM; MIPSEL nếu làm phần mở rộng) | 100% nhãn trùng, Δ ≤ 1e-5 |
| T7 · Độ trễ | `replay_feeder.py --speed 1,10` | p99 `service_us` thấp hơn ngưỡng ở Bước 0, có p50/p95/p99 |
| T7 · Mirai | Báo cáo theo lớp | Mirai recall, TTD trung vị/p90 (số cửa sổ và số giây), Mirai ngủ báo cáo riêng |
| Khung sai không làm crash | `python emu/fuzz_frames.py` gửi 1.000 khung ngẫu nhiên | `detectord` vẫn chạy, log ghi đủ 1.000 lần từ chối |

---

## Thuật ngữ phần này

| Thuật ngữ | Nghĩa | Ví dụ đời thường |
|---|---|---|
| **PoC** | Bản chạy thử để chứng minh ý tưởng làm được | Mô hình nhà trưng bày |
| **Đơn luồng** | Chương trình làm từng việc một | Một quầy thu ngân |
| **Bộ đệm TCP tự chặn** | Bên nhận chưa đọc thì bên gửi phải chờ | Băng chuyền đầy thì dừng |
| **Little-endian / big-endian** | Hai cách xếp thứ tự byte. x86, ARM, MIPSEL dùng little-endian; MIPS (malta-be) dùng big-endian | Viết ngày 20/10 hay 10/20 |
| **CRC** | Mã kiểm tra ngắn để biết hai bên dùng cùng phiên bản dữ liệu | Số seri khớp hóa đơn |
| **Thời gian xử lý / thời gian chờ** | Thời gian thật sự tính / thời gian xếp hàng | Cắt tóc / ngồi đợi |
| **Biên dịch tĩnh** | Gói hết thư viện vào một file chạy | Hộp cơm có sẵn đũa |
| **Fuzz** | Gửi dữ liệu rác để thử xem có crash không | Thử khóa bằng chìa sai |

---
200Lab cung cấp kiến thức và hướng dẫn; việc áp dụng vào dự án cụ thể do bạn tự quyết định và chịu trách nhiệm.
