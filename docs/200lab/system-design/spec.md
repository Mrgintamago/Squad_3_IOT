# Spec: phát hiện mã độc IoT (Mirai) bằng học máy kết hợp XAI, demo thời gian thực trên thiết bị biên OpenWrt giả lập - Draft

Intent: `intent.md` (approved 2026-10-20)

2026-10-20 · Trạng thái: **đã duyệt 2026-10-20**, chưa build, chưa kiểm chứng.

> **Cập nhật 2026-10-23:** máy biên chính là **Ubuntu** (cùng VM chạy sandbox), nhận cả 3 nguồn sống: xem
> `emu/sandbox/README.md` (mục 2, 7.1) và `docs/research_notes/Tâm/kien_truc_pipeline_thoi_gian_thuc.md` (nhánh `dev`).
> Phần dưới đây về `detector.py` trên OpenWrt ARM, chỉ pcap (R7–R9, R11, R16–R17) là thiết kế cũ của ngày 20/10.
Yêu cầu chuẩn: `docs/req.png`. Định hướng: `docs/research_notes/Tâm/tom_tat_nghien_cuu_trien_khai.md`.
Đề tài không dùng C/C++/C# theo yêu cầu GVHD.

Mỗi dòng ghi nguồn: `req` (yêu cầu đề tài), `Tâm` (bản tóm tắt nghiên cứu triển khai), `200Lab` (bài học đã đọc, có link
ở mục Sources), `own` (nhóm tự đề xuất hoặc giả định), `external` (tài liệu ngoài), `đo` (đã đo trong repo này).

## Requirements

### Chức năng

| # | Yêu cầu | Kiểm bằng | Nguồn |
|---|---|---|---|
| R1 | Tiền xử lý: chia dữ liệu theo Hash **một lần** (ghi `split.json`), fit giá trị điền và lọc cột chỉ trên train, ghi `feature_contract.json` | Không Hash nào nằm ở cả train lẫn test; tham số tiền xử lý chỉ tính từ train | req T1 |
| R2 | Chọn đặc trưng top-K chỉ trên train, có bảng F1 theo K | Bảng F1 với K = 20, 50, 100, 200, tất cả | req T2 |
| R3 | So sánh RF, XGBoost, LightGBM, LSTM trên cùng một tập test | Mọi dòng của bảng so sánh có cùng `split_id` và `n_test` | req T3 |
| R4 | SHAP giải thích **từng cảnh báo** (chạy trên máy chủ, không chặn cảnh báo); LIME đối chứng cho ít nhất 3 ca nhầm | Mỗi cảnh báo có top đặc trưng SHAP; độ trễ giải thích báo cáo riêng | req T4, Tâm |
| R5 | SHAP toàn cục theo từng kiến trúc chip | Có biểu đồ cho ARM, MIPS, MIPSEL, x86 | req T5 |
| R6 | Accuracy, Precision, Recall, F1 theo từng lớp, thêm macro-F1, MCC, ma trận nhầm lẫn | Bảng chỉ số và ma trận nhầm lẫn | req T6, Tâm |
| R7 | Phát hiện **Mirai** theo thời gian thực trên thiết bị biên: `detector.py` chạy trong máy ảo OpenWrt ARM bằng Python của OpenWrt, chỉ thư viện chuẩn; mô hình **chỉ dùng đặc trưng pcap** (lưu lượng mạng, thứ thiết bị biên thụ động tự thấy được mà không cài gì lên thiết bị IoT); nhận cửa sổ qua TCP, trả nhãn, xác suất, thời gian xử lý; báo động khi có k trong m cửa sổ khả nghi **của cùng một mẫu** | Demo phát lại test set, có log cảnh báo | req T7, Tâm |
| R8 | So sánh mô hình chỉ pcap (R7) với mô hình đầy đủ (strace + sar + pcap, đã train ở R3) **ở mức mẫu (Hash)** để biết mất bao nhiêu độ chính xác khi chỉ dùng thông tin dễ thu thập. `strace.parquet` không có cột thời gian nên không ghép được các nguồn theo cửa sổ; TTD chỉ báo cáo cho mô hình chỉ pcap. So sánh ngoại tuyến trên máy chủ; chạy mô hình đầy đủ trên thiết bị biên (có thiết bị hỗ trợ) là mở rộng | Bảng F1, Mirai recall của hai mô hình ở mức mẫu | Tâm (ngoài req) |
| R9 | Mô hình xuất sang Python thuần cho kết quả khớp LightGBM | 100% nhãn trùng, chênh xác suất ≤ 1e-6 trên tập test, chạy trong máy ảo | own |
| R10 | Mở rộng: phản ứng sau cảnh báo. Độ tin cậy cao → **in ra** luật `iptables` chặn cổng 23/2323, không chặn thật | Log có luật in ra | Tâm (ngoài req) |

### Phi chức năng

Con số đầy đủ chốt ở Bước 0 (mục Design). Mọi thời gian đo trong QEMU ghi là **"số đo trên giả lập"**, chỉ so sánh
tương đối (Tâm).

| # | Yêu cầu | Ngưỡng đạt | Nguồn |
|---|---|---|---|
| R11 | Thời gian xử lý 1 cửa sổ trên thiết bị biên (`service_us`, không tính thời gian chờ) | p99 nhỏ hơn khoảng cách giữa 2 cửa sổ lúc thu dữ liệu thật (Bước 0) | own |
| R12 | Tốc độ xử lý | Tải lúc phát lại ×1 không quá 60–70% capacity đo được của `detector.py` | 200Lab sd3-02 (headroom do nhóm chọn) |
| R13 | Báo cáo độ trễ | p50, p95, p99; tách thời gian chờ khỏi thời gian xử lý; **không dùng số trung bình** | 200Lab sd1-23, sd3-02 |
| R14 | Mirai recall và thời gian đến khi phát hiện (TTD) | Tính **riêng trên các mẫu Mirai**; TTD báo cáo trung vị và p90 theo số cửa sổ (và số giây nếu còn timestamp) | Tâm, 200Lab sd1-23 (chọn đúng mẫu số) |
| R15 | Báo động giả | FPR trên các mẫu lành tính ≤ 1%; ngưỡng (k, m, τ) chọn trên validation | own |
| R16 | Mô hình rút gọn | Báo cáo số đặc trưng, KB file mô hình, thời gian nạp mô hình, RAM đỉnh trong máy ảo (lấy qua khung chào, ghi ở máy chủ), kèm F1 tương ứng | Tâm, đo |
| R17 | Khung dữ liệu sai không làm `detector.py` dừng | 1.000 khung sai: sau đó vẫn kết nối được và `rejected_total` trong khung chào tăng đúng 1.000 | own |

## Design

### Bước 0: đo tải trước khi chốt con số

- **Tốc độ cửa sổ đến** = (số dòng strace của 1 mẫu ÷ 20) ÷ số giây mẫu đó chạy. Đo trên 10 mẫu Mirai, lấy giá trị
  lớn nhất. Chưa đo (`own`).
- **Thời gian xử lý đã đo** (`đo`, số đo trên giả lập, mô hình thử 100 cây, 50 đặc trưng): ARM p50 0,9–1,1 ms, p99
  2,3–3,7 ms; MIPSEL p50 0,3–0,9 ms, p99 2,3–2,9 ms; RAM đỉnh 6–20 MB; nạp mô hình trên MIPSEL khoảng 7 giây.
- **Capacity một tiến trình đơn luồng** ≈ 1 ÷ thời gian xử lý ≈ 1.000 cửa sổ/giây ở p50 1 ms (`own`, phải đo lại với
  mô hình thật). Bảng load test trong bài sd3-02 cho thấy p99 giữ gần mức bình thường tới khoảng 80% utilization và
  tăng nhanh từ 90%; team trong bài chừa headroom ở 60–70% capacity. Nhóm chọn cùng mức đó (R12). Nếu tốc độ cửa sổ đến chỉ vài chục mỗi giây thì **một tiến trình đơn luồng là đủ**,
  không cần hàng đợi hay nhiều luồng.

### Các thành phần (giữ ít nhất có thể)

```mermaid
flowchart LR
  subgraph TRAIN["Máy chủ · ngoại tuyến (Python): T1–T6"]
    direction TB
    P["preprocess.py (đã có)<br/>R1, split.json + feature_contract.json"]
    S["select_features.py<br/>R2"]
    T["models.py + train_*.py<br/>R3"]
    V["evaluate.py + shap_explain.py<br/>R5, R6"]
    E["export_model.py<br/>m2cgen → Python thuần"]
    P --> S --> T --> V --> E
  end
  subgraph ART["Kết quả huấn luyện (có hash)"]
    direction TB
    C1["edge_contract.json<br/>(mô hình chỉ pcap)"]
    C2["model.py<br/>(mô hình chỉ pcap)"]
  end
  subgraph VM["Thiết bị biên giả lập · OpenWrt ARM trên QEMU"]
    D["detector.py (Python OpenWrt)<br/>đơn luồng, R7"]
  end
  subgraph HOST["Máy chủ · demo (Python)"]
    direction TB
    F["replay_feeder.py<br/>phát lại lưu lượng mạng"]
    X["explain_alert.py<br/>R4 SHAP"]
    R["phản ứng giả lập<br/>R10 (mở rộng)"]
  end
  E --> C1
  E --> C2
  C1 --> D
  C2 --> D
  C1 --> F
  F -->|"khung nhị phân qua TCP :9000"| D
  D -->|"nhãn, prob, alert, service_us"| F
  F --> X
  X -.-> R
```

| Thành phần | Chạy ở đâu | Lý do cần có |
|---|---|---|
| `preprocess.py` (đã có) | Máy chủ | R1: `split_by_hash`, `fit_transform`, `transform` đã gom về một nơi theo vấn đề #1 trong `docs/200lab/code-architecture/REVIEW.md`; còn phải ghi contract ra file |
| `split.json` | Máy chủ | Danh sách Hash train/val/test dùng chung. Sửa vấn đề #2 trong REVIEW.md: LSTM và mô hình cây chấm trên hai tập test khác nhau |
| `select_features.py` | Máy chủ | R2. Đồng thời làm mô hình trên thiết bị biên nhỏ hơn (R16) |
| `models.py`, `train_*.py`, `evaluate.py`, `shap_explain.py` | Máy chủ | R3, R5, R6. Phần lớn đã có trong `src/` |
| `feature_contract.json` (đã có) | Máy chủ | Contract của mô hình đầy đủ (R1, R3): thứ tự cột, giá trị điền, danh sách nhãn |
| `edge_contract.json` | Máy chủ ghi, thiết bị biên và feeder đọc | **Nguồn duy nhất** cho mô hình chỉ pcap: thứ tự cột, giá trị điền, nhãn, (k, m, τ), SHA-256 của `model.py` |
| `export_model.py` | Máy chủ | Xuất LightGBM sang Python thuần bằng `m2cgen.export_to_python`, chỉ cần `import math`; kiểm R9 trên máy chủ trước |
| `detector.py` + `model.py` | Thiết bị biên (máy ảo ARM) | R7: mô hình chỉ pcap. Python của OpenWrt chỉ có thư viện chuẩn (ARM: Python 3.6), nên code phải chạy được trên 3.6 |
| `replay_feeder.py` | Máy chủ | Đóng vai lưu lượng mạng đi qua thiết bị biên: phát lại cửa sổ đặc trưng pcap của tập test, thay cho việc chạy mã độc thật. Gửi cửa sổ **đúng thứ tự thời gian** |
| `explain_alert.py` | Máy chủ | R4. SHAP cần numpy/shap, không có trên OpenWrt; chạy sau khi có cảnh báo, không chặn đường chấm điểm |
| `emu/` (`setup_env.sh`, `run_vm.sh`) | Máy chủ | Dựng thiết bị biên: image OpenWrt gốc của CIC, gói Python OpenWrt ghim SHA-256 (đã có, commit `581ed78`) |

**Không thêm:** hàng đợi, cơ sở dữ liệu, nhiều luồng, nhiều tiến trình. Lý do: thời gian xử lý khoảng 1 ms mỗi cửa sổ
(Bước 0). Chỉ thêm khi đo thấy thời gian chờ chiếm phần lớn độ trễ.

### Dữ liệu gửi qua TCP

Mỗi khung gồm header cố định 24 byte (`struct` của Python, định dạng `<IHHQII`, little-endian), theo sau là
`n × float32` little-endian. Python đọc theo thứ tự byte ghi trong định dạng, nên chạy đúng cả trên MIPS big-endian.

| Trường | Kiểu | Ghi chú |
|---|---|---|
| `magic` | u32 | `0x4D495241` |
| `version` | u16 | Tăng khi đổi định dạng |
| `n_features` | u16 | **Phải bằng** `edge_contract.n_features` của mô hình đang dùng, nếu khác thì đóng kết nối |
| `sample_id` | u64 | Số thứ tự của Hash (chỉ có trong sandbox; gateway thật không biết Hash, theo Tâm) |
| `window_idx` | u32 | Tăng dần theo thời gian |
| `contract_crc` | u32 | Khác contract của mô hình đang chạy thì từ chối khung |

Kết quả trả về: `sample_id`, `window_idx`, `label` (u16), `prob` (f32), `alert` (u8, kết quả luật k trong m),
`service_us` (u32, từ lúc đọc xong khung đến lúc chấm xong, đo bằng `time.monotonic()` trong máy ảo).

Khi kết nối, `detector.py` gửi trước một khung chào gồm `contract_crc`, tên mô hình, `load_ms` (thời gian nạp
mô hình), `rss_peak_kb` (`VmHWM` trong `/proc/self/status`, đọc lúc gửi) và `rejected_total` (số khung đã từ chối
từ lúc khởi động). `detector.py` chỉ mở cổng sau khi đã nạp xong mô hình, nên feeder chưa nhận khung chào thì chưa
gửi dữ liệu.

### Log và số đo: đều ghi ở máy chủ

Mọi số dùng để tính (R7, R11–R17) đi về máy chủ qua TCP, trong kết quả từng cửa sổ hoặc khung chào. Không phải lấy
file ra khỏi máy ảo, nên Linux và Windows làm giống nhau. Trên Windows, feeder chạy trong Ubuntu của WSL2 như các
lệnh khác trong `emu/`; file nằm trong repo ở WSL, mở từ Windows qua `\\wsl.localhost\Ubuntu-24.04\home\<user>\Squad_3_IOT`.

File ghi theo nếp của `outputs/results/` (CSV bằng pandas, `index=False`, dấu chấm thập phân):

| File | Ghi bởi | Nội dung | Dùng để tính |
|---|---|---|---|
| `outputs/results/demo/<run_id>/windows.csv` | `replay_feeder.py` | Mỗi cửa sổ một dòng: `sample_id, hash, family, arch, window_idx, label, prob, alert, service_us, rtt_us, wait_us, retries` (`wait_us = rtt_us − service_us`) | R11–R13 (p50/p95/p99), R14 (Mirai recall, TTD), R15 (FPR), T6 trên demo; `explain_alert.py` đọc các dòng `alert = 1` (R4, R10) |
| `outputs/results/demo/<run_id>/run_meta.json` | `replay_feeder.py` | `run_id`, nền tảng (`linux` hoặc `wsl2`), kiến trúc máy ảo, tốc độ phát lại, tên mô hình, SHA-256 `model.py`, `contract_crc`, (k, m, τ), commit git, khung chào lúc đầu và lúc cuối (feeder kết nối lại một lần khi xong để lấy RAM đỉnh) | R16; biết số đo thuộc máy và lần chạy nào |
| `outputs/results/demo_summary.csv` | `replay_feeder.py --report` | Mỗi lần chạy một dòng: `run_id`, nền tảng, tốc độ, p50/p95/p99 của `service_us` và `wait_us`, Mirai recall, TTD trung vị và p90, FPR, `load_ms`, `rss_peak_kb` | Bảng đưa vào báo cáo, giống `tree_models_comparison.csv` |

`run_id` = `<YYYYmmdd-HHMMSS>_<ARCH>_x<tốc độ>`. Nhãn thật (`family`) chỉ có ở phía feeder; thiết bị biên không biết
nhãn. Số đo trên WSL2 và trên Linux không gộp chung một dòng so sánh (QEMU trong WSL2 chạy chậm hơn).

`detector.py` chỉ in sự kiện ra console của máy ảo, mỗi sự kiện một dòng JSON (`start`, `connect`, `reject` kèm lý
do, `alert`, `state_lost`), để người xem lúc demo và để gỡ lỗi. Không ghi file trong máy ảo, không dùng để tính. Việc
in nằm ngoài đoạn đo `service_us`. Python của OpenWrt không có module `logging`, nên dùng `json` + `print`.

### Các tình huống lỗi

| Tình huống | Cách xử lý | Nguồn |
|---|---|---|
| Feeder gửi nhanh hơn tốc độ xử lý (phát lại ×N) | `detector.py` đọc từng khung, không có hàng đợi trong RAM. Bộ đệm TCP đầy sẽ tự chặn feeder, nên hàng chờ có giới hạn | 200Lab sd3-02 |
| Độ trễ tăng mà không rõ do chờ hay do xử lý | `service_us` đo trong máy ảo, tổng thời gian đo ở feeder. Thời gian chờ = tổng − xử lý. **Không trừ trực tiếp đồng hồ máy chủ với đồng hồ máy ảo** | 200Lab sd3-02, own |
| Feeder hết thời gian chờ một kết quả | Hết thời gian chờ không cho biết khung đã được chấm hay chưa. Feeder gửi lại đúng khung đó; `detector.py` giữ trạng thái k trong m theo cặp (`sample_id`, `window_idx`) và bỏ qua khung trùng, nên gửi lại không đếm một cửa sổ hai lần | 200Lab sd2-00, own |
| Khung sai (độ dài lạ, `n_features` sai, CRC sai) | Tăng `rejected_total`, in sự kiện `reject` ra console, đóng kết nối, không dừng tiến trình | own |
| Mô hình và contract lệch phiên bản | Kiểm `contract_crc` lúc khởi động và với từng khung | own |
| `detector.py` dừng | Khởi động lại bằng tay (hoặc init script của OpenWrt, mở rộng). Feeder kết nối lại, gửi tiếp từ `window_idx` cuối cùng đã nhận kết quả. Trạng thái k trong m của mẫu đang dở bị mất và đếm lại từ đầu; feeder ghi lần kết nối lại vào `run_meta.json` | own |
| Nạp mô hình chậm (lần nạp đầu trên MIPSEL khoảng 7 giây với mô hình thử) | Cổng chỉ mở sau khi nạp xong; thời gian nạp báo cáo riêng (R16) | đo |
| Firewall OpenWrt chặn cổng 9000 | Mở riêng cổng 9000 trong máy ảo, không tắt cả firewall (lệnh trong `emu/edge_openwrt/setup_summary.md` mục 3.3) | đo |
| SHAP chậm | Chạy sau khi đã có cảnh báo, không chặn đường chấm điểm; báo cáo riêng độ trễ giải thích | Tâm |

> **Bài học áp dụng:** bài "Vì sao p99 tăng vọt khi service chạy gần hết capacity" có một trace: request mất 800 ms
> nhưng 760 ms là chờ trong hàng, chỉ 40 ms là xử lý. Khi phát lại ×10 trong QEMU, phải biết độ trễ đến từ **chờ** hay
> **xử lý**, nếu không sẽ kết luận sai rằng thiết bị biên chậm. Bài "Đọc p99, throughput, error rate và saturation
> trên dashboard" cho thấy số trung bình che mất nhóm chậm nhất và tỉ lệ lỗi phụ thuộc mẫu số. Repo đang gặp đúng
> chuyện đó: LightGBM_CW có accuracy 0,994 nhưng F1-macro chỉ 0,697 (`outputs/results/tree_models_comparison.csv`), nên
> R6 và R14 báo cáo theo từng lớp, riêng cho Mirai.

## Scale tier

Tier: **PoC** — signals: demo trước hội đồng, dữ liệu công khai dùng xong có thể bỏ, không có người dùng thật, không có
tiền hay dữ liệu cá nhân.

| Mức PoC bắt buộc có | Cách làm ở đây |
|---|---|
| Một gói chạy được | `run_vm.sh ARM prepare-edge` dựng thiết bị biên; `detector.py` + `model.py` + `edge_contract.json` chép vào bằng `run_vm.sh ARM push`, máy ảo tự chạy `detector.py` khi bật |
| Tiêu chí "xong" rõ ràng | Mục Done-check |
| Cách đưa về trạng thái ban đầu | Ổ đĩa gốc `emu/edge_openwrt/vm/<ARCH>/image/root.ext4` chỉ đọc; `bash emu/edge_openwrt/run_vm.sh <ARCH> prepare-edge` tạo bản sao mới |

Shortcuts:
- Một tiến trình `detector.py` đơn luồng → exit criterion: khi đo thấy thời gian chờ chiếm phần lớn độ trễ ở tải phát
  lại ×1, hoặc khi có nhiều thiết bị IoT gửi cùng lúc.
- Không xác thực kết nối TCP, SSH vào máy ảo bằng root không mật khẩu → exit criterion: khi cổng 9000 hoặc 2222 mở ra
  ngoài laptop (hiện chỉ laptop vào được qua `127.0.0.1` hoặc `tap0`).
- `detector.py` tự chạy qua `/etc/rc.local`, không tự khởi động lại khi dừng → exit criterion: khi demo cần chạy không người trông (init script procd có respawn).
- Thời gian đo trên QEMU, chỉ so sánh tương đối → exit criterion: khi có router hoặc Raspberry Pi thật.
- Không sao lưu → exit criterion: không áp dụng; dữ liệu là dataset công khai, kết quả tái tạo được từ code.

Mức tiếp theo (chưa làm, ghi lại): nhiều thiết bị IoT gửi cùng lúc thì cần nhóm cửa sổ theo địa chỉ thiết bị thay vì
`sample_id`, giới hạn số kết nối đồng thời và đo saturation của `detector.py`.

## Security

| Area | Decision | Status |
|---|---|---|
| Authentication và authorization | Không có. Cổng 9000 (detector) và 2222 (SSH vào máy ảo, root không mật khẩu, dùng để chép code) chỉ laptop vào được: QEMU chuyển cổng trên `127.0.0.1`, hoặc mạng `tap0` chỉ nối laptop. Exit: trước khi mở cổng ra mạng khác | ok (PoC) |
| Secrets | Không có bí mật nào | ok |
| Data protection | Không có dữ liệu cá nhân; dataset công khai; máy demo không chứa file mã độc, chỉ có parquet đặc trưng | ok |
| Abuse and rate limits | `detector.py` là điểm nhận dữ liệu từ bên ngoài: kiểm độ dài khung, `n_features` và CRC trước khi đọc mảng; giới hạn kích thước khung theo `n_features`; một kết nối mỗi lúc | ok |
| Supply chain | Ghim phiên bản `lightgbm`, `m2cgen`, `shap` trong `requirements.txt`; image CIC và gói Python OpenWrt đã ghim SHA-256 trong `emu/edge_openwrt/setup_env.sh`; ghi SHA-256 của `model.py` vào `edge_contract.json` | ok |

## Risks and open decisions

- **Trích xuất đặc trưng chưa chạy trên thiết bị biên.** Tâm đặt "trích xuất đặc trưng và suy luận" ở tầng biên; demo
  này nhận cửa sổ đặc trưng đã tính sẵn từ parquet, nên chỉ đo phần suy luận. Ghi rõ là giới hạn.
- **Mô hình thật lớn hơn mô hình thử.** File Python sinh ra lớn theo số cây và độ sâu; mô hình thử 415 KB mất khoảng
  7 giây cho lần nạp đầu trên MIPSEL. Đo lại R16 với mô hình thật; nếu quá chậm thì giảm số cây hoặc số đặc trưng (R2).
- **Python 3.6 trên ARM.** Code chạy trên thiết bị biên không dùng tính năng mới hơn 3.6 (dataclasses, toán tử `:=`).
- **Xuất mô hình sâu cần tăng giới hạn đệ quy** khi chạy `m2cgen` trên máy chủ (`sys.setrecursionlimit`).
- **Sandbox biết Hash, gateway thật thì không** (Tâm): luật k trong m nhóm theo `sample_id` là điều kiện của sandbox.
- **Đổi kiến trúc chip làm mô hình yếu đi** (macro-F1 0,28 khi để riêng ARM ra kiểm thử, Tâm): báo cáo như giới hạn.
- **Mô hình chỉ pcap có thể yếu hơn rõ** (luận văn AAU trên cùng dataset: F1-macro 0,46 khi chỉ dùng dữ liệu mạng,
  bài toán nhiều lớp, `external`, chưa bình duyệt). Train mô hình chỉ pcap cho Mirai so với lành tính và đo F1, Mirai
  recall **trước khi** build demo; nếu quá thấp thì dừng lại để chọn lại mô hình.
- **QEMU không đo đúng thời gian thật** (Tâm): mọi số đo ghi "số đo trên giả lập".
- **Console máy ảo chỉ lưu khi bật bằng `up`.** `run_vm.sh <ARCH> up` ghi console (cả sự kiện `detector.py` in ra)
  vào `emu/edge_openwrt/run/<ARCH>/console.log` trên máy chủ, bị ghi đè ở lần `up` sau. Bật bằng `qemu` thì console chỉ hiện trên
  terminal. Số đo không phụ thuộc console vì đã ở máy chủ.
- **RAM đỉnh chỉ tính cho tiến trình cuối.** `VmHWM` tính từ lúc tiến trình khởi động; `detector.py` dừng rồi chạy lại
  thì mức đỉnh trước đó mất. Lần chạy có kết nối lại (ghi trong `run_meta.json`) không dùng cho R16.
- **Thiết bị biên tự báo `service_us`.** Chấp nhận được trong sandbox; trên thiết bị thật cần đo đối chiếu.
- MIPSEL, MIPS, x86 là mở rộng; MIPS và x86 chưa chạy thử Python.

## Done-check

Trạng thái hiện tại: **design done** (spec đã duyệt 2026-10-20); chưa có yêu cầu nào được build hay kiểm chứng.

| Yêu cầu | Lệnh kiểm tra | Đạt khi |
|---|---|---|
| R1 | `cd src && python test_preprocess.py` | Giá trị điền và lọc đặc trưng chỉ tính từ train; không Hash nào ở cả train lẫn test |
| R2 | `python src/select_features.py --k 20,50,100,200,all` | Có bảng F1 theo K, việc chọn chỉ dùng train |
| R3 | `select_best_model` không cảnh báo lệch `split_id`; `python src/evaluate.py --compare` | Mọi dòng có cùng `split_id` và `n_test`; có bảng RF/XGBoost/LightGBM/LSTM |
| R4, R5 | `python src/shap_explain.py`, `python src/explain_alert.py` | Có SHAP toàn cục theo kiến trúc, SHAP cho từng cảnh báo, LIME cho ít nhất 3 ca nhầm |
| R6 | `python src/evaluate.py` | Acc/P/R/F1 theo từng lớp, macro-F1, MCC, ma trận nhầm lẫn |
| R7 | `python src/replay_feeder.py` với `detector.py` (mô hình chỉ pcap) trong máy ảo ARM | `windows.csv` có các dòng `alert = 1`; Mirai recall và TTD |
| R8 | `python src/evaluate.py --compare-pcap-full` | Bảng F1, Mirai recall ở mức mẫu (Hash) của mô hình chỉ pcap và mô hình đầy đủ |
| R9 | `python src/export_model.py --check` trên máy chủ, rồi `python3 check_parity.py` trong máy ảo ARM | 100% nhãn trùng, chênh xác suất ≤ 1e-6 |
| R11, R12, R13 | `python src/replay_feeder.py --speed 1,10` | p50/p95/p99 của `service_us` và thời gian chờ; p99 dưới ngưỡng Bước 0; tải ×1 dưới 60–70% capacity |
| R14, R15 | `python src/replay_feeder.py --report` (đọc `windows.csv`) | Mirai recall, TTD trung vị và p90; FPR mẫu lành tính ≤ 1% |
| R16 | `run_meta.json` (khung chào lúc đầu và lúc cuối) | Có bảng số đặc trưng, KB, thời gian nạp, RAM đỉnh, F1 |
| R17 | `python emu/edge_openwrt/fuzz_frames.py --count 1000` | Kết nối hợp lệ sau đó vẫn nhận khung chào, `rejected_total` tăng đúng 1.000 |
| R10 | `python src/explain_alert.py --log <windows.csv> --respond` | In luật `iptables` cho cảnh báo độ tin cậy cao, không áp dụng thật |

## Sources

| Item | Label | Link |
|---|---|---|
| Yêu cầu đề tài T1–T7 | req | `docs/req.png` |
| Kiến trúc 3 tầng, mô hình chỉ pcap, định nghĩa "thời gian thực", phản ứng sau cảnh báo | Tâm | `docs/research_notes/Tâm/tom_tat_nghien_cuu_trien_khai.md` |
| Đọc p99, throughput, error rate và saturation trên dashboard | 200Lab | [sd1-23](https://learn.200lab.io/courses/thiet-ke-he-thong-uoc-luong-tai-load-balancer-cache-queue-replication-va-partitioning/lessons/sd1-23) |
| Vì sao p99 tăng vọt khi service chạy gần hết capacity | 200Lab | [sd3-02](https://learn.200lab.io/courses/thiet-ke-he-thong-chiu-tai-cao-rate-limiting-load-shedding-va-circuit-breaker/lessons/sd3-02) |
| Sau timeout hay crash, lệnh đã gửi sang service bên ngoài chạy hay chưa? | 200Lab | [sd2-00](https://learn.200lab.io/courses/xu-ly-timeout-retry-va-crash-idempotency-outbox-lease-va-reconciliation/lessons/sd2-00) |
| Số đo Python trên máy ảo ARM và MIPSEL | đo | `docs/200lab/system-design/intent.md`, mục bằng chứng |
| Thiết bị biên giả lập, gói Python OpenWrt | own | `emu/edge_openwrt/README.md` |
| m2cgen (xuất mô hình sang Python thuần) | external | [github.com/BayesWitnesses/m2cgen](https://github.com/BayesWitnesses/m2cgen) |

## Thuật ngữ phần này

| Thuật ngữ | Nghĩa | Ví dụ đời thường |
|---|---|---|
| **Thiết bị biên (gateway)** | Máy đứng giữa thiết bị IoT và Internet, ở đây là router OpenWrt trong máy ảo | Bảo vệ ở cổng tòa nhà |
| **Host-assisted** | Thiết bị IoT tự gửi dữ liệu đo (strace, sar) lên thiết bị biên | Cư dân tự khai báo với bảo vệ |
| **PoC** | Bản chạy thử để chứng minh ý tưởng làm được | Mô hình nhà trưng bày |
| **Đơn luồng** | Chương trình làm từng việc một | Một quầy thu ngân |
| **Bộ đệm TCP tự chặn** | Bên nhận chưa đọc thì bên gửi phải chờ | Băng chuyền đầy thì dừng |
| **CRC** | Mã kiểm tra ngắn để biết hai bên dùng cùng phiên bản dữ liệu | Số seri khớp hóa đơn |
| **Thời gian xử lý / thời gian chờ** | Thời gian thật sự tính / thời gian xếp hàng | Cắt tóc / ngồi đợi |
| **Fuzz** | Gửi dữ liệu rác để thử xem có dừng không | Thử khóa bằng chìa sai |
