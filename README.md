# Squad_3_IOT — Phân loại mã độc IoT (CIC-YNU-IoTMal 2026)

Phát hiện và phân loại họ mã độc IoT (Mirai, Gafgyt, DarkNexus, Tsunami...)
từ hành vi của mẫu khi chạy trên 4 kiến trúc CPU (ARM, MIPS, MIPSEL, x86).
Huấn luyện 4 mô hình (Random Forest, XGBoost, LightGBM, LSTM), chọn mô hình
tốt nhất, test riêng với Mirai, giải thích bằng SHAP, và kiểm thử tổng quát
hóa chéo kiến trúc.

> Hướng dẫn chạy từng lệnh: `src/README.md`. File này giải thích **cách hệ
> thống hoạt động** và **lộ trình đưa mô hình lên thiết bị IoT giả lập bằng C/C++**.

---

## 1. Đồ án này làm gì? (đọc phần này là đủ hiểu)

### Ví von dễ hiểu

Hãy tưởng tượng một **camera an ninh, cục router wifi** ở nhà bạn. Đó là thiết
bị IoT. Hacker hay cài **mã độc** vào chúng (nổi tiếng nhất là **Mirai**, từng
biến hàng trăm nghìn camera thành "đội quân" đánh sập các trang web lớn).

Đồ án này dạy máy tính **nhận ra mã độc qua cách nó cư xử**, giống như bảo vệ
nhận ra kẻ trộm qua hành vi lén lút chứ không cần nhìn mặt:

- Nó có **ngốn CPU, ổ đĩa** bất thường không?
- Nó có **gửi dữ liệu ra mạng** liên tục, dò mật khẩu qua Telnet không?
- Nó **ra lệnh gì cho hệ điều hành** (mở file, tạo tiến trình, gửi gói tin)?

Từ đó máy đoán: đây là phần mềm **bình thường**, hay mã độc họ **Mirai**,
**Gafgyt**, **DarkNexus**...

### Sơ đồ 6 bước

```mermaid
flowchart LR
    subgraph G1["GIAI ĐOẠN 1 · CHUẨN BỊ"]
        direction TB
        S1["① Thu thập<br/>ghi hành vi phần mềm"]
        S2["② Tóm tắt<br/>mỗi phần mềm = 1 hồ sơ"]
        S1 --> S2
    end
    subgraph G2["GIAI ĐOẠN 2 · DẠY MÁY"]
        direction TB
        S3["③ Chia đề<br/>80% học · 20% thi"]
        S4["④ Học<br/>4 thuật toán thi đua"]
        S3 --> S4
    end
    subgraph G3["GIAI ĐOẠN 3 · KIỂM TRA"]
        direction TB
        S5["⑤ Thi<br/>chọn giỏi nhất: LightGBM"]
        S6["⑥ Giải thích<br/>vì sao nó là Mirai?"]
        S5 --> S6
    end
    G1 ==> G2 ==> G3

    classDef prep fill:#E3F2FD,stroke:#1E88E5,color:#0D47A1
    classDef learn fill:#FFF3E0,stroke:#FB8C00,color:#E65100
    classDef test fill:#E8F5E9,stroke:#43A047,color:#1B5E20
    class S1,S2 prep
    class S3,S4 learn
    class S5,S6 test
    style G1 fill:#FAFAFA,stroke:#BDBDBD
    style G2 fill:#FAFAFA,stroke:#BDBDBD
    style G3 fill:#FAFAFA,stroke:#BDBDBD
```

### Diễn giải từng bước

| Bước | Nói kiểu đời thường | Thực tế trong code |
|---|---|---|
| ① Thu thập | Nhóm tác giả dataset đã làm sẵn: thả phần mềm vào "phòng cách ly" (sandbox), ghi camera 3 góc: **sức khỏe máy** (CPU, ổ đĩa), **mạng** (gửi gì, đi đâu), **lệnh hệ thống** (phần mềm xin hệ điều hành làm gì). | 3 file `sar`, `pcap`, `strace` trong `dataset/<chip>/` |
| ② Tóm tắt | Nhật ký quá dài, máy không đọc được. Ta tóm lại thành bảng điểm: ví dụ "trung bình mỗi giây gửi bao nhiêu gói tin", "lúc cao nhất dùng bao nhiêu % CPU". Mỗi phần mềm còn đúng **1 dòng, 1147 cột**. | `data_loader.py` |
| ③ Chia đề | Không cho máy xem trước đề thi, nếu không nó học thuộc lòng chứ không hiểu. Vì Mirai quá nhiều còn họ khác rất ít, ta **tăng trọng số** cho họ hiếm để máy không lười đoán bừa "Mirai" cho mọi thứ. | `preprocess.py` |
| ④ Học | 3 thuật toán "cây quyết định" (hỏi hàng loạt câu có/không như trò 20 câu hỏi) + 1 mạng nơ-ron LSTM (đọc chuỗi hành vi theo thứ tự thời gian). | `train_tree_models.py`, `train_lstm.py` |
| ⑤ Thi | Chấm bằng **F1** (công bằng với cả họ hiếm) chứ không chỉ % đúng, vì đoán "Mirai" bừa cũng đã đúng 90%. Với Mirai, quan trọng nhất là **không để lọt**. | `select_and_test_attack.py` |
| ⑥ Giải thích | Dùng SHAP để chỉ ra dấu hiệu quyết định. Ví dụ Mirai bị lộ vì **gửi gói tin dồn dập** (`send`) và **làm ổ đĩa xếp hàng** bất thường. | `shap_explain.py` |

**Thêm 1 bài thi khó:** cho máy học trên 3 loại chip, rồi thi trên loại chip thứ
4 chưa từng thấy (`cross_architecture_test.py`). Giống học sinh học ở trường
này, thi ở trường khác. Kết quả ở mục 4.2.

---

## 2. Dữ liệu

### 2.1 Ba nguồn quan sát (modality)

Mỗi mẫu mã độc (định danh bằng `Hash` SHA-256) được chạy trong sandbox, ghi lại 3 nguồn:

| Nguồn | Ghi lại gì | Đặc điểm |
|---|---|---|
| `sar.parquet` | Tài nguyên hệ thống: CPU, disk, memory, interrupts... | Nhiều dòng/Hash, theo thời gian |
| `pcap.parquet` | Lưu lượng mạng: cờ TCP, giao thức (Telnet...), kích thước gói | Nhiều luồng/Hash |
| `strace.parquet` | System call. Mỗi dòng là **cửa sổ trượt 20 syscall đã đếm sẵn**, cột `Call_<tên>` = số lần gọi | Rất lớn: ~20 triệu dòng/kiến trúc |

Cột chung: `Hash`, `MalwareFamily` (nhãn), `Arch`. Mô tả cột chính thức: `description.xlsx`.

**Dữ liệu đã có sẵn trong repo**, clone về là chạy được, không cần tải. Nguồn gốc:
CIC-YNU-IoTMal 2026 (<https://unb.ca/cic/datasets/ynu-iot-2026.html>). Vị trí:

```
dataset/arm/{sar,pcap,strace}.parquet
dataset/mips/...   dataset/mipsel/...   dataset/x86/...
description.xlsx
```

### 2.2 Phân bố nhãn

Mất cân bằng nặng: Mirai
chiếm đa số, `Agent`, `Rudedevil`, `Tsunami` chỉ vài chục đến vài trăm dòng.
Nhãn `Unknown` bị loại (`config.DROP_LABELS`).

---

## 3. Pipeline hoạt động thế nào

### Bước 1. `config.py`: cấu hình trung tâm

- Đường dẫn tính từ `__file__`, chạy từ thư mục nào cũng đúng.
- `DATASET_ROOT = <root>/dataset`, `ARCHITECTURES = ["ARM","MIPS","MIPSEL","x86"]`.
- `TEST_SIZE=0.2`, `RANDOM_STATE=42`, `SEQ_MAX_LEN=30` (LSTM).
- Tự tạo `outputs/{models,results,figures}`.
- Mọi đường dẫn file trung gian (`X_TEST_PATH`, `COMPARISON_CSV_PATH`, `FEATURE_CONTRACT_PATH`...) và `TREE_MODEL_FILES` khai báo **đúng 1 chỗ** ở đây; các script khác chỉ đọc từ `cfg`.

### Bước 2. `data_loader.py`: biến dữ liệu thô thành bảng 1 dòng/mẫu

Mô hình cây cần **1 vector cố định cho mỗi mẫu**, trong khi dữ liệu thô có nhiều dòng/Hash. Cách làm:

1. **SAR, PCAP** (nhỏ, đọc thẳng): `groupby(Hash)` → `mean`, `std`, `max` cho mọi cột số. Tên cột mới: `sar_<cột>_<stat>`, `pcap_<cột>_<stat>`.
2. **STRACE** (lớn): `aggregate_strace_streaming()` đọc từng batch 200k dòng bằng pyarrow, cộng dồn `sum`, `sum²`, `count`, `max` theo Hash, cuối cùng tính:
   ```
   mean = sum / count
   std  = sqrt(sum² / count − mean²)
   ```
   Không bao giờ giữ toàn bộ file trong RAM.
3. **Ghép 3 nguồn** bằng `inner join` theo `Hash` → chỉ giữ mẫu có đủ cả 3 nguồn.
4. **Gộp 4 kiến trúc** (`concat`, outer theo cột). **Chưa** điền NaN/lọc cột hằng số ở bước này (làm sau khi chia train/test, xem bước 3).
5. Kết quả cache tại `outputs/results/tabular_raw_ALL4ARCH.parquet`.

Kết quả: **1147 đặc trưng** (SAR 577, phần còn lại PCAP + STRACE). Danh sách đầy đủ: `outputs/results/feature_list.txt`.

### Bước 3. `preprocess.py`: chuẩn bị train/test

- `drop_rare_classes`: bỏ lớp < 2 mẫu (nếu không, `stratify` sẽ crash).
- Chia **80/20 stratified theo Hash** (`split_by_hash`) **một lần**, **trước** mọi bước học từ dữ liệu. Cùng 1 Hash luôn nằm trọn 1 phía. Danh sách Hash lưu `outputs/results/split.json` kèm `split_id`; LSTM đọc lại file này để mọi mô hình chấm **cùng tập test**.
- `fit_transform(train)`: nơi **duy nhất** học tiền xử lý, chỉ trên train: mean điền NaN/Inf, bỏ cột phương sai < 1e-6, danh sách nhãn. Kết quả là **contract**, lưu `outputs/models/feature_contract.json` (thứ tự cột, giá trị điền, nhãn) để chương trình C sau này tạo đúng vector đặc trưng.
- `transform(df, contract)`: áp contract cho test/dữ liệu mới. Dùng chung cho `train_tree_models.py` và `cross_architecture_test.py`.
- `sanitize_column_names`: đổi `[ ] < >` thành `_` (XGBoost không chấp nhận).
- Kiểm tra: `python src/test_preprocess.py` (test không làm đổi contract; không Hash nào ở cả train lẫn test).
- Hai chiến lược chống mất cân bằng (giống bài báo gốc):
  - **CW** (class weighting): `class_weight="balanced"` (RF, LGBM) hoặc `sample_weight` (XGBoost đa lớp).
  - **SM** (SMOTE): sinh mẫu tổng hợp **chỉ trên tập train**, `k_neighbors` tự giảm theo lớp nhỏ nhất.

### Bước 4. `train_tree_models.py`: 3 mô hình cây × 2 chiến lược = 6 biến thể

Siêu tham số khai báo **1 chỗ** trong `models.py` (`build_random_forest/xgboost/lightgbm`); `cross_architecture_test.py` dùng lại `build_lightgbm`.

| Mô hình | Siêu tham số |
|---|---|
| RandomForest | 300 cây, không giới hạn độ sâu |
| XGBoost | 300 cây, lr 0.1, depth 8 |
| LightGBM | 300 cây, lr 0.1, depth 8 |

Lưu model `.joblib` (tên file theo `cfg.TREE_MODEL_FILES`), `label_encoder.joblib`, `feature_contract.json`, `split.json`, `X_test/y_test` dạng parquet, bảng `tree_models_comparison.csv` (có cột `split_id`, `n_test`).

### Bước 5. `train_lstm.py`: mô hình chuỗi thời gian

- Chỉ dùng **STRACE**. Mỗi Hash lấy tối đa 30 cửa sổ đầu tiên **theo thứ tự trong file** → tensor `(n_mẫu, 30, n_syscall)`. File không có cột thời gian; đã kiểm (MIPS) mỗi Hash nằm liền 1 khối, nhưng chưa chứng minh thứ tự trong khối là thứ tự thời gian.
- Hợp (union) cột `Call_*` qua 4 kiến trúc để cùng số chiều; thiếu = 0.
- Dùng đúng train/test trong `split.json` (chạy `train_tree_models.py` trước), `StandardScaler` chỉ fit trên cửa sổ của train → `Masking → BiLSTM(64) → Dropout → Dense(64) → Softmax`, 20 epoch, class weight.
- Nối kết quả vào cùng `tree_models_comparison.csv` (cùng `split_id` với mô hình cây).

### Bước 6. `select_and_test_attack.py`: chọn mô hình + test Mirai

- Chọn dòng có **F1-macro** cao nhất (`models.select_best_model`, không dùng Accuracy vì dữ liệu lệch). Cảnh báo nếu các dòng khác `split_id`.
- Load model, chạy trên `X_test`, in TP/FN/FP, **Recall** và **False Negative Rate** của Mirai (bỏ sót Mirai nguy hiểm hơn báo nhầm).

### Bước 7. Giải thích mô hình

- `shap_explain.py`: SHAP TreeExplainer cho **mô hình cây tốt nhất** (kể cả khi LSTM có F1 cao hơn) → importance toàn cục, beeswarm/top features/dependence cho Mirai, tóm tắt `phan_tich_shap.md`.
- `feature_importance_analysis.py`: so sánh importance có sẵn với permutation importance (đo bằng F1-macro), kiểm chứng chéo với SHAP.
- `visualize_results.py`: 4 biểu đồ so sánh mô hình (`outputs/figures/01..04_*.png`).
- `export_feature.py`: xuất `feature_list.txt`.

### Bước 8. `cross_architecture_test.py`: tổng quát hóa chéo kiến trúc

Train LightGBM-CW trên 3 kiến trúc, test trên kiến trúc thứ 4 (lặp 4 lần). Mọi
thứ "học từ dữ liệu" (mean điền NaN, cột NZV, LabelEncoder) đều fit **chỉ trên
train** qua cùng `fit_transform`/`transform` ở bước 3.

---

## 4. Kết quả

Chưa có. Chạy pipeline (xem `src/README.md`) để sinh model, bảng so sánh và
biểu đồ vào `outputs/`, rồi ghi số liệu vào đây.

---

## 5. Vấn đề phát hiện khi rà soát repo

| # | Vấn đề | Ảnh hưởng | Cách sửa |
|---|---|---|---|
| 1 | Thư mục dữ liệu là `dataset/arm`, `mips`... (chữ thường) nhưng `ARCHITECTURES` viết hoa | Windows chạy được, **Linux/thiết bị IoT sẽ báo không tìm thấy file** | **Đã sửa** (2026-10-20): `arch.lower()` trong `get_arch_paths` |
| 2 | `fill_missing_global_mean` và lọc NZV tính trên **toàn bộ** dữ liệu trước khi chia train/test; `StandardScaler` của LSTM cũng vậy | Rò rỉ dữ liệu nhẹ, số liệu hold-out hơi lạc quan | **Đã sửa** (2026-10-20): `preprocess.fit_transform` chỉ fit trên train; LSTM fit scaler trên train. Số liệu cũ (nếu có) cần train lại mới dùng được |
| 3 | `src/README.md` nói `data/raw/` và `pip install -r ../requirements.txt` | Hướng dẫn sai đường dẫn | **Đã sửa** (2026-10-20): dữ liệu ở `dataset/`, requirements ở `src/requirements.txt` |
| 4 | Python máy hiện tại là 3.14, chưa có `pyarrow` | Không đọc được parquet | Dùng Python 3.10–3.13 trong venv, `pip install -r src/requirements.txt` |
| 5 | LSTM và mô hình cây chia train/test riêng, chấm trên 2 tập test khác nhau | F1 trong bảng so sánh không so được với nhau | **Đã sửa** (2026-10-20): `split.json` dùng chung, bảng có `split_id`, `n_test` |
| 6 | `shap_explain.py` dừng nếu LSTM thắng F1 | Không có SHAP cho T4/T5 | **Đã sửa** (2026-10-20): luôn giải thích mô hình cây tốt nhất |

---

## 6. Lộ trình: chạy trên thiết bị IoT giả lập bằng C/C++

### 6.1 Ý tưởng

**Vấn đề:** hiện tại "bộ não" phát hiện mã độc chạy bằng Python trên máy tính
mạnh. Nhưng camera, router chỉ có chip yếu, RAM vài chục MB, **không chạy nổi
Python**. Muốn bảo vệ thiết bị thì bộ não phải nằm **ngay trên thiết bị**.

**Cách làm:** chia làm 2 nơi, giống trường học và hiện trường:

```mermaid
flowchart LR
    subgraph PC["MÁY TÍNH · nơi dạy"]
        direction TB
        A["① Dạy máy<br/>bằng Python"]
        B["② Dịch bộ não<br/>sang ngôn ngữ C"]
        A --> B
    end
    subgraph IOT["THIẾT BỊ IoT ẢO · nơi canh gác"]
        direction TB
        C["③ Theo dõi<br/>hành vi chương trình"]
        D["④ Phán xử<br/>bình thường hay Mirai?"]
        E["⑤ Báo động"]
        C --> D --> E
    end
    PC == "chép chương trình C<br/>sang thiết bị" ==> IOT

    classDef pc fill:#E3F2FD,stroke:#1E88E5,color:#0D47A1
    classDef iot fill:#E8F5E9,stroke:#43A047,color:#1B5E20
    classDef alarm fill:#FFEBEE,stroke:#E53935,color:#B71C1C
    class A,B pc
    class C,D iot
    class E alarm
    style PC fill:#FAFAFA,stroke:#BDBDBD
    style IOT fill:#FAFAFA,stroke:#BDBDBD
```

**Diễn giải:**

1. **Dạy ở máy tính:** việc học tốn sức (hàng triệu dòng dữ liệu) nên làm trên PC bằng Python như hiện tại.
2. **Dịch sang C:** kết quả học thực chất là vài nghìn câu hỏi có/không ("gửi gói tin > 50 lần/giây?"). Có công cụ tự chuyển chúng thành code C. File C này biên dịch ra một chương trình nhỏ vài trăm KB, chạy được trên chip yếu.
3. **Thiết bị giả lập:** không cần mua camera thật. Phần mềm **QEMU** giả làm một con chip ARM hoặc MIPS (đúng loại chip trong camera/router) ngay trên laptop của bạn.
4. **Người gác cổng:** chương trình C theo dõi hành vi các tiến trình trên thiết bị ảo, tóm tắt thành con số giống bước ② ở mục 1.
5. **Phán xử và báo động:** bộ não C nhận các con số đó, trả lời đây là phần mềm gì, kèm độ tự tin.

**Tại sao không chạy luôn Python trên thiết bị?** Python cần cài thêm ~100 MB
thư viện, máy tính bỏ túi như router không có chỗ. Chương trình C thì tự chạy,
không cần cài gì.

### 6.2 Chọn ngôn ngữ

| Ngôn ngữ | Nên dùng? | Lý do |
|---|---|---|
| **C** | **Khuyến nghị** | Toolchain có cho mọi kiến trúc (ARM, MIPS, MIPSEL), binary tĩnh vài trăm KB, không cần runtime. Thiết bị IoT thật (router, camera) gần như đều dùng C. |
| C++ | Được | Tương tự C, tiện hơn khi viết parser/collector, binary lớn hơn chút. |
| C# | **Không** | .NET không hỗ trợ MIPS/MIPSEL; ARM thì cần runtime ~30–70 MB, không hợp thiết bị nhúng. |

### 6.3 Các bước

| Bước | Việc làm | Thời gian ước tính |
|---|---|---|
| 1 | **Giảm đặc trưng**: train lại LightGBM chỉ với top 30–50 đặc trưng từ SHAP (chủ yếu `strace_Call_*`, vài `pcap_*`). 1147 đặc trưng từ `sar` là không khả thi để tự thu trên thiết bị. So sánh F1/Mirai recall với mô hình đầy đủ. | 2–3 giờ |
| 2 | **Xuất model sang C**: `m2cgen.export_to_c(model)` sinh hàm `score(double *input, double *output)` thuần C, không phụ thuộc thư viện. | 30 phút |
| 3 | **Viết `ioc_infer.c`**: đọc vector đặc trưng (CSV từ stdin), gọi `score()`, in nhãn + xác suất. Kèm 1 test so khớp kết quả C với Python trên 100 mẫu `X_test`. | 2 giờ |
| 4 | **Biên dịch chéo + chạy giả lập**: `arm-linux-gnueabihf-gcc -static`, `mips-linux-gnu-gcc -static`; chạy bằng `qemu-arm-static` / `qemu-mips-static` (WSL hoặc Docker `--platform linux/arm/v7`). Đo thời gian suy luận, RAM, kích thước binary. | 2–4 giờ |
| 5 | **Collector trên thiết bị** (tùy chọn, phần khó nhất): chạy tiến trình nghi ngờ dưới `strace`, đếm syscall theo cửa sổ 20 như dataset, tính mean/std/max rồi đưa vào `ioc_infer`. Có thể dùng image OpenWrt/Buildroot trong QEMU full-system. | 1–2 ngày |

### 6.4 Hạn chế cần nêu trong báo cáo

- Mô hình hiện tại học trên đặc trưng **tổng hợp cả lần chạy** (mean/std/max theo Hash), nên trên thiết bị phải quan sát xong một khoảng thời gian rồi mới phân loại, chưa phải thời gian thực.
- Mã độc thật **không được chạy** trong demo; collector chỉ demo trên tiến trình lành tính hoặc phát lại dữ liệu từ `dataset/`.

---

## 7. Cấu trúc repo

```
.
├── README.md                  # file này
├── description.xlsx           # mô tả cột chính thức của dataset (tự tải, không có trong git)
├── dataset/<arch>/            # arm, mips, mipsel, x86: sar/pcap/strace .parquet (tự tải)
├── src/                       # toàn bộ code Python, xem src/README.md
├── emu/                       # giả lập thiết bị: image QEMU của CIC (cic_images/), run_malta.cmd, xem emu/README.md
├── reports/, research_notes/  # báo cáo nghiên cứu
└── outputs/                   # sinh ra khi chạy, không có trong git
    ├── models/                # .joblib, .keras
    ├── results/               # .csv, .parquet, feature_list.txt, phan_tich_shap.md
    └── figures/               # biểu đồ so sánh + SHAP
```

## 8. Tham khảo

Dadkhah et al., *CIC-YNU-IoTMal 2026*, Information Systems 140 (2026),
DOI: 10.1016/j.is.2026.102722. So sánh với Table 8 của bài báo.
