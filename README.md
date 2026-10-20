# Squad_3_IOT — Phân loại Mã độc IoT (IoT Malware Classification — CIC-YNU-IoTMal 2026)

Dự án xây dựng hệ thống phát hiện và phân loại họ mã độc IoT (*Malware Family*: Mirai, Gafgyt, DarkNexus, Tsunami...) dựa trên đặc trưng hành vi thực thi (*Behavioral Analysis*) trên 4 kiến trúc vi xử lý (*CPU Architectures*: ARM, MIPS, MIPSEL, x86). Quy trình thực hiện bao gồm: huấn luyện 4 mô hình (*Random Forest*, *XGBoost*, *LightGBM*, *LSTM*), lựa chọn mô hình tối ưu, kiểm thử khả năng phát hiện mã độc Mirai, giải thích mô hình bằng *SHAP* (*SHapley Additive exPlanations*), và đánh giá khả năng tổng quát hóa trên kiến trúc CPU chưa từng xuất hiện trong tập huấn luyện (*Cross-architecture Evaluation*).

> Để xem chi tiết câu lệnh thực thi từng bước, tham khảo tệp `src/WALKTHROUGH.md`; cài đặt môi trường và quy trình làm việc nhóm xem `CONTRIBUTING.md`. Tài liệu này trình bày **kiến trúc vận hành của hệ thống** và **kế hoạch triển khai mô hình trên máy biên giả lập (router OpenWrt trong QEMU) bằng ngôn ngữ C**.

---

## 1. Tổng quan dự án (Project Overview)

### Ví dụ bài toán

Các thiết bị IoT phổ biến như **camera an ninh hoặc bộ định tuyến (Wi-Fi router)** thường là mục tiêu của các cuộc tấn công mạng. Trong đó, dòng mã độc **Mirai** từng chiếm quyền điều khiển hàng trăm nghìn thiết bị để thiết lập mạng *botnet* thực hiện tấn công từ chối dịch vụ phân tán (*DDoS*), gây gián đoạn nhiều hệ thống lớn.

Dự án này xây dựng mô hình học máy nhằm **nhận diện mã độc thông qua hành vi thực thi động (Dynamic Behavior)** thay vì chỉ dựa vào chữ ký tĩnh (*Static Signature*). Hệ thống giám sát và phân tích 3 nhóm dấu hiệu chính khi chương trình hoạt động:

- **Mức sử dụng tài nguyên hệ thống (System Resources):** Tần suất chiếm dụng CPU hoặc truy xuất ổ đĩa (*Disk I/O*) bất thường.
- **Lưu lượng mạng (Network Traffic):** Tần suất gửi gói tin liên tục hoặc hành vi dò quét mật khẩu qua giao thức Telnet.
- **Lời gọi hệ thống (System Calls / Syscalls):** Các yêu cầu mà tiến trình gửi tới hệ điều hành (mở tệp, khởi tạo tiến trình con, truyền gói tin mạng).

Từ các dữ liệu hành vi trên, mô hình tiến hành phân loại chương trình thuộc nhóm phần mềm hợp lệ hoặc xác định chính xác họ mã độc tương ứng (**Mirai**, **Gafgyt**, **DarkNexus**...).

### Quy trình xử lý 6 bước (Pipeline Workflow)

```mermaid
flowchart LR
    subgraph G1["GIAI ĐOẠN 1 · CHUẨN BỊ DỮ LIỆU (PREPARE)"]
        direction TB
        S1["① Thu thập (Collect)<br/>Ghi nhận hành vi thực thi"]
        S2["② Tổng hợp (Summarise)<br/>Trích xuất vector đặc trưng"]
        S1 --> S2
    end
    subgraph G2["GIAI ĐOẠN 2 · HUẤN LUYỆN (TRAIN)"]
        direction TB
        S3["③ Phân chia (Split)<br/>80% Train · 20% Test"]
        S4["④ Huấn luyện (Learn)<br/>Đối sánh 4 thuật toán"]
        S3 --> S4
    end
    subgraph G3["GIAI ĐOẠN 3 · ĐÁNH GIÁ (CHECK)"]
        direction TB
        S5["⑤ Kiểm thử (Test)<br/>Chọn mô hình tốt nhất: LightGBM"]
        S6["⑥ Giải thích (Explain)<br/>Phân tích đặc trưng bằng SHAP"]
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

### Chi tiết từng bước trong quy trình

| Bước | Mô tả nghiệp vụ | Tệp mã nguồn (Source Code) |
|---|---|---|
| ① Thu thập (*Collect*) | Nhóm tác giả bộ dữ liệu thực thi từng mẫu mã độc trong môi trường cô lập an toàn (*Sandbox*) và ghi nhận 3 nhóm dữ liệu: **tài nguyên hệ thống** (CPU, ổ đĩa), **lưu lượng mạng** (gói tin gửi/nhận, địa chỉ đích), và **lời gọi hệ thống** (*System Calls* tương tác với hệ điều hành). | 3 tệp `sar`, `pcap`, `strace` tại `dataset/<chip>/` |
| ② Tổng hợp (*Summarise*) | Dữ liệu nhật ký thô (*Raw Logs*) có kích thước rất lớn, không thể đưa trực tiếp vào mô hình dạng bảng. Hệ thống tính toán các chỉ số thống kê đặc trưng (ví dụ: số gói tin trung bình mỗi giây, tỷ lệ % sử dụng CPU cực đại). Mỗi mẫu chương trình được chuẩn hóa thành **1 dòng gồm 1.147 cột đặc trưng (features)**. | `data_loader.py` |
| ③ Phân chia (*Split*) | Tách biệt hoàn toàn dữ liệu kiểm thử (*Test Set*) khỏi quá trình huấn luyện để tránh hiện tượng học vẹt (*Overfitting*) và rò rỉ dữ liệu (*Data Leakage*). Do dữ liệu mất cân bằng nghiêm trọng (họ Mirai chiếm đa số, các họ khác có số lượng mẫu ít), hệ thống áp dụng kỹ thuật **cân bằng trọng số lớp (*Class Weighting*)** hoặc sinh mẫu nhân tạo (*SMOTE*) nhằm ngăn mô hình dự đoán lệch về nhãn đa số. | `preprocess.py` |
| ④ Huấn luyện (*Learn*) | Thực nghiệm song song 3 thuật toán cây quyết định tăng cường (*Decision Tree / Gradient Boosting* — phân nhánh điều kiện theo ngưỡng đặc trưng) và 1 mạng nơ-ron hồi quy *LSTM* (*Long Short-Term Memory* — học chuỗi hành vi theo trình tự thời gian). | `train_tree_models.py`, `train_lstm.py` |
| ⑤ Kiểm thử (*Test*) | Đánh giá mô hình bằng chỉ số **F1-macro** (đảm bảo tính khách quan đối với cả các họ mã độc hiếm) thay vì chỉ dùng độ chính xác tổng thể (*Accuracy* — vốn dễ đạt trên 90% nếu luôn dự đoán là Mirai). Đối với họ Mirai, tiêu chí trọng tâm là tối ưu **Độ phủ (*Recall*)** để giảm thiểu tỷ lệ bỏ sót mã độc (*False Negative Rate*). | `select_and_test_attack.py` |
| ⑥ Giải thích (*Explain*) | Ứng dụng phương pháp *SHAP* để định lượng mức độ đóng góp của từng đặc trưng vào kết quả dự đoán. Ví dụ: mẫu mã độc được phân loại là Mirai do có **tần suất gọi hàm gửi gói tin cao** (`send`) kết hợp với **độ dài hàng đợi ổ đĩa (*Disk Queue*) tăng đột biến**. | `shap_explain.py` |

**Kiểm thử mở rộng (*Cross-architecture Evaluation*):** Mô hình được huấn luyện trên 3 kiến trúc vi xử lý và kiểm thử trên kiến trúc thứ 4 hoàn toàn tách biệt (`cross_architecture_test.py`) nhằm đánh giá khả năng tổng quát hóa (*Generalization*) khi triển khai sang phần cứng mới. Xem mục 4.2 để biết chi tiết.

---

## 2. Dữ liệu (Dataset)

### 2.1 Ba nguồn dữ liệu đặc trưng (Data Modalities)

Mỗi mẫu mã độc (định danh duy nhất qua mã băm SHA-256 `Hash`) được thực thi trong môi trường *Sandbox* và ghi nhận thành 3 nguồn dữ liệu:

| Nguồn dữ liệu | Nội dung ghi nhận | Ghi chú kỹ thuật |
|---|---|---|
| `sar.parquet` | Tài nguyên hệ thống (*System Activity Reporter*): CPU, ổ đĩa (*disk*), bộ nhớ (*memory*), ngắt hệ thống (*interrupts*)... | Nhiều bản ghi trên mỗi `Hash` theo chuỗi thời gian |
| `pcap.parquet` | Lưu lượng mạng (*Packet Capture*): cờ TCP (*TCP flags*), giao thức (Telnet...), kích thước gói tin (*packet size*) | Nhiều luồng mạng (*network flows*) trên mỗi `Hash` |
| `strace.parquet` | Lời gọi hệ thống (*System Calls*). Mỗi dòng là **một cửa sổ trượt (*sliding window*) gồm 20 syscalls đã được thống kê tần suất**. Cột `Call_<name>` biểu thị số lần gọi hàm tương ứng | Dung lượng rất lớn: khoảng 20 triệu dòng trên mỗi kiến trúc CPU |

Các cột định danh dùng chung: `Hash`, `MalwareFamily` (nhãn phân loại), `Arch` (kiến trúc CPU). Mô tả chi tiết các trường dữ liệu được cung cấp trong tệp `description.xlsx`.

**Dữ liệu đã được tích hợp sẵn trong kho lưu trữ (repository).** Người dùng chỉ cần sao chép (*clone*) dự án để thực thi mà không cần tải thêm. Nguồn dữ liệu gốc: [CIC-YNU-IoTMal 2026](https://unb.ca/cic/datasets/ynu-iot-2026.html). Cấu trúc thư mục dữ liệu:

```
dataset/arm/{sar,pcap,strace}.parquet
dataset/mips/...   dataset/mipsel/...   dataset/x86/...
description.xlsx
```

### 2.2 Phân phối nhãn (Label Distribution)

Tập dữ liệu có độ mất cân bằng lớp (*Class Imbalance*) rất lớn. Họ mã độc `Mirai` chiếm tỷ trọng áp đảo, trong khi các họ như `Agent`, `Rudedevil` và `Tsunami` chỉ có từ vài chục đến vài trăm mẫu. Các bản ghi mang nhãn `Unknown` được loại bỏ khỏi quy trình huấn luyện thông qua cấu hình `config.DROP_LABELS`.

---

## 3. Kiến trúc Pipeline kỹ thuật (Technical Pipeline)

### Bước 1. `config.py`: Quản lý cấu hình tập trung (Central Configuration)

- Các đường dẫn tệp được khởi tạo động từ biến `__file__`, đảm bảo mã nguồn thực thi ổn định từ mọi thư mục làm việc.
- `DATASET_ROOT = <root>/dataset`, `ARCHITECTURES = ["ARM", "MIPS", "MIPSEL", "x86"]`.
- Tham số huấn luyện: `TEST_SIZE = 0.2`, `RANDOM_STATE = 42`, `SEQ_MAX_LEN = 30` (dành cho mô hình LSTM).
- Tự động khởi tạo cấu trúc thư mục đầu ra `outputs/{models,results,figures}`.
- Toàn bộ đường dẫn tệp trung gian (`X_TEST_PATH`, `COMPARISON_CSV_PATH`, `FEATURE_CONTRACT_PATH`...) và danh sách mô hình `TREE_MODEL_FILES` được định nghĩa **tập trung tại một nơi duy nhất**. Các kịch bản (*scripts*) khác chỉ tham chiếu thông qua mô-đun `cfg`.

### Bước 2. `data_loader.py`: Tổng hợp dữ liệu thô thành bảng đặc trưng (Feature Aggregation)

Các mô hình cây quyết định yêu cầu đầu vào là **một vector đặc trưng có kích thước cố định trên mỗi mẫu**, trong khi dữ liệu thô chứa nhiều dòng trên mỗi mã `Hash`. Quy trình chuẩn hóa được thực hiện như sau:

1. **SAR, PCAP** (kích thước nhỏ, đọc trực tiếp vào bộ nhớ): Thực hiện gom nhóm `groupby(Hash)` và tính toán các đại lượng thống kê `mean` (trung bình), `std` (độ lệch chuẩn), `max` (giá trị cực đại) cho toàn bộ các cột số. Quy ước đặt tên cột mới: `sar_<column>_<stat>`, `pcap_<column>_<stat>`.
2. **STRACE** (kích thước rất lớn): Hàm `aggregate_strace_streaming()` đọc dữ liệu theo từng lô (*batch*) 200.000 dòng bằng thư viện `pyarrow`, tích lũy các giá trị `sum`, `sum²`, `count`, `max` theo từng `Hash`. Sau khi duyệt hết tệp, hệ thống tính toán:
   ```
   mean = sum / count
   std  = sqrt(sum² / count − mean²)
   ```
   Cách tiếp cận *streaming* này giúp xử lý toàn bộ dữ liệu mà không gây tràn bộ nhớ RAM.
3. **Kết nối 3 nguồn dữ liệu** bằng phép kết nội (`inner join`) trên khóa `Hash` → chỉ giữ lại các mẫu có đầy đủ cả 3 nguồn dữ liệu.
4. **Hợp nhất dữ liệu từ 4 kiến trúc CPU** (`concat`, kiểu `outer` trên tập cột). Ở bước này, hệ thống **chưa** xử lý giá trị khuyết (*NaN imputation*) hoặc loại bỏ các cột phương sai bằng không (*constant columns*) nhằm ngăn ngừa rò rỉ dữ liệu trước khi phân chia tập Train/Test (xem Bước 3).
5. Lưu bộ nhớ đệm (*cache*) kết quả tổng hợp tại `outputs/results/tabular_raw_ALL4ARCH.parquet`.

Kết quả đầu ra: **1.147 đặc trưng (features)** (gồm 577 đặc trưng từ SAR, phần còn lại từ PCAP và STRACE). Danh sách đầy đủ được xuất tại `outputs/results/feature_list.txt`. Lưu ý: con số này lấy từ các tệp hiện có trong `outputs/`, được sinh bởi pipeline cũ (xem mục 4); sau khi huấn luyện lại, số đặc trưng có thể thay đổi nhẹ.

### Bước 3. `preprocess.py`: Tiền xử lý và phân chia dữ liệu (Data Preprocessing & Splitting)

- `drop_rare_classes`: Loại bỏ các lớp có ít hơn 2 mã `Hash` (đảm bảo thuật toán phân tầng `stratify` không phát sinh lỗi).
- Phân chia dữ liệu theo tỷ lệ **80/20, phân tầng theo `Hash`** (`split_by_hash`), thực hiện **một lần duy nhất trước mọi bước học thống kê từ dữ liệu**. Mỗi mã `Hash` chỉ xuất hiện ở một tập duy nhất (Train hoặc Test). Danh sách `Hash` được lưu vào `outputs/results/split.json` kèm mã định danh `split_id`. Mô hình LSTM tái sử dụng chính tệp này để đảm bảo mọi mô hình đều được đánh giá trên **cùng một tập kiểm thử (Test Set)**.
- `fit_transform(train)`: Hàm **duy nhất** trích xuất tham số tiền xử lý và chỉ học trên tập Train, bao gồm: giá trị trung bình (*mean*) dùng để điền khuyết (*impute NaN/Inf*), bộ lọc loại bỏ các cột có phương sai gần bằng không (*Near-Zero Variance — NZV* < $10^{-6}$), và danh sách nhãn phân loại. Kết quả sinh ra một **bản đặc tả đặc trưng (*Feature Contract*)** lưu tại `outputs/models/feature_contract.json` (quy định thứ tự cột, giá trị điền khuyết, ánh xạ nhãn). Chương trình C trên thiết bị biên sẽ sử dụng tệp đặc tả này để tái tạo chính xác vector đặc trưng.
- `transform(df, contract)`: Áp dụng bản đặc tả (`contract`) vào tập Test hoặc dữ liệu mới. Được sử dụng thống nhất bởi cả `train_tree_models.py` và `cross_architecture_test.py`.
- `sanitize_column_names`: Chuẩn hóa tên cột bằng cách thay thế các ký tự `[ ] < >` thành `_` (đáp ứng ràng buộc cú pháp của XGBoost).
- Kiểm thử tự động (*Unit Test*): Chạy lệnh `python src/test_preprocess.py` để xác nhận tập Test không làm thay đổi `contract` và không có mã `Hash` nào trùng lặp giữa tập Train và Test.
- Hai chiến lược xử lý mất cân bằng dữ liệu (bám sát bài báo gốc):
  - **CW (*Class Weighting*):** Thiết lập trọng số lớp `class_weight="balanced"` (đối với Random Forest, LightGBM) hoặc `sample_weight` (đối với XGBoost đa lớp).
  - **SM (*SMOTE*):** Sinh mẫu tổng hợp cho các lớp thiểu số **chỉ trên tập Train**. Tham số `k_neighbors` được điều chỉnh giảm tự động theo kích thước của lớp nhỏ nhất.

### Bước 4. `train_tree_models.py`: Huấn luyện 3 mô hình cây × 2 chiến lược = 6 biến thể

Siêu tham số (*Hyperparameters*) được định nghĩa **tập trung** tại mô-đun `models.py` (`build_random_forest`, `build_xgboost`, `build_lightgbm`). Kịch bản `cross_architecture_test.py` tái sử dụng trực tiếp hàm `build_lightgbm`.

| Mô hình (Model) | Siêu tham số (Hyperparameters) |
|---|---|
| Random Forest | `n_estimators = 300`, không giới hạn độ sâu (`max_depth = None`) |
| XGBoost | `n_estimators = 300`, `learning_rate = 0.1`, `max_depth = 8` |
| LightGBM | `n_estimators = 300`, `learning_rate = 0.1`, `max_depth = 8` |

Quá trình huấn luyện lưu trữ các tệp mô hình `.joblib` (theo định danh trong `cfg.TREE_MODEL_FILES`), bộ mã hóa nhãn `label_encoder.joblib`, `feature_contract.json`, `split.json`, dữ liệu kiểm thử `X_test/y_test` định dạng Parquet, và bảng tổng hợp kết quả `tree_models_comparison.csv` (kèm cột kiểm soát `split_id`, `n_test`).

### Bước 5. `train_lstm.py`: Huấn luyện mô hình chuỗi thời gian (Time-series Model)

- Chỉ sử dụng nguồn dữ liệu **STRACE**. Với mỗi mã `Hash`, hệ thống trích xuất tối đa 30 cửa sổ trượt đầu tiên **theo thứ tự xuất hiện trong tệp**, tạo thành tensor 3 chiều có kích thước `(n_samples, 30, n_syscall)`. Lưu ý kỹ thuật: tệp gốc không có cột dấu thời gian (*timestamp*); kết quả kiểm tra trên tập MIPS cho thấy mỗi `Hash` nằm trong một khối liên tục, tuy nhiên chưa có cơ sở khẳng định tuyệt đối thứ tự dòng bên trong khối trùng khớp hoàn toàn với trình tự thời gian thực.
- Lấy tập hợp hợp (*union*) của toàn bộ các cột `Call_*` trên cả 4 kiến trúc CPU để đồng nhất số chiều đầu vào; các cột khuyết được gán giá trị `0`.
- Sử dụng chính xác phân hoạch Train/Test từ `split.json` (yêu cầu chạy `train_tree_models.py` trước). Bộ chuẩn hóa `StandardScaler` chỉ được `fit` trên các cửa sổ thuộc tập Train → Kiến trúc mạng: `Masking → BiLSTM(64) → Dropout → Dense(64) → Softmax`, huấn luyện trong 20 *epochs* kết hợp trọng số lớp (*class weights*).
- Ghi nối kết quả đánh giá vào cùng bảng `tree_models_comparison.csv` (đảm bảo cùng `split_id` với các mô hình cây quyết định).

### Bước 6. `select_and_test_attack.py`: Lựa chọn mô hình tối ưu và kiểm thử phát hiện Mirai

- Lựa chọn mô hình có chỉ số **F1-macro** cao nhất (`models.select_best_model`). Không sử dụng *Accuracy* làm tiêu chí chính do dữ liệu mất cân bằng lớp. Hệ thống tự động phát cảnh báo nếu phát hiện các dòng trong bảng kết quả có `split_id` không đồng nhất.
- Tải mô hình tốt nhất, thực thi dự đoán trên tập `X_test`, xuất ma trận nhầm lẫn gồm các chỉ số TP (*True Positive*), FN (*False Negative*), FP (*False Positive*), đồng thời tính toán **Recall** và **False Negative Rate (FNR)** riêng cho họ mã độc Mirai (trong bài toán an ninh mạng, việc bỏ sót mã độc nguy hiểm hơn so với cảnh báo giả).
- Trường hợp LSTM đạt điểm cao nhất, kịch bản không kiểm thử lại; kết quả riêng cho lớp Mirai của LSTM đã được in ở cuối quá trình chạy `train_lstm.py`.

### Bước 7. Giải thích mô hình và trực quan hóa (Model Explainability & Visualization)

- `shap_explain.py`: Sử dụng `SHAP TreeExplainer` cho **mô hình cây có hiệu năng cao nhất** (ngay cả trong trường hợp LSTM đạt F1-macro cao hơn) → Xuất biểu đồ mức độ quan trọng toàn cục (*Global Feature Importance*), biểu đồ phân phối giá trị SHAP (*Beeswarm Plot*), biểu đồ phụ thuộc (*Dependence Plot*) cho lớp Mirai, và báo cáo phân tích chi tiết tại `phan_tich_shap.md`.
- `feature_importance_analysis.py`: Đối sánh độ quan trọng đặc trưng nội tại (*Built-in Importance*) với độ quan trọng hoán vị (*Permutation Importance* đo theo F1-macro), đồng thời kiểm chứng chéo với kết quả SHAP.
- `visualize_results.py`: Sinh 4 biểu đồ đối sánh hiệu năng giữa các mô hình (`outputs/figures/01..04_*.png`). Nếu đã có `cross_architecture_mirai.csv` (Bước 8), sinh thêm biểu đồ `05_cross_arch_mirai_fnr.png`.
- `export_feature.py`: Xuất danh sách toàn bộ đặc trưng ra tệp `feature_list.txt`.

### Bước 8. `cross_architecture_test.py`: Kiểm thử chéo giữa các kiến trúc CPU (Cross-architecture Evaluation)

Huấn luyện mô hình `LightGBM-CW` trên 3 kiến trúc CPU và kiểm thử trên kiến trúc thứ 4 còn lại (lặp lại quy trình 4 lần theo phương thức *Leave-One-Architecture-Out*). Toàn bộ các tham số học từ dữ liệu (giá trị trung bình điền khuyết NaN, danh sách cột phương sai thấp NZV, bộ mã hóa nhãn `LabelEncoder`) đều chỉ được `fit` **trên tập Train**, tái sử dụng cặp hàm `fit_transform`/`transform` ở Bước 3. Kết quả được lưu tại `outputs/results/cross_architecture_overall.csv` và `cross_architecture_mirai.csv`.

---

## 4. Kết quả thực nghiệm (Experimental Results)

> **Cảnh báo:** Các tệp hiện có trong `outputs/results/` và `outputs/figures/`
> được sinh bởi **pipeline cũ**, trước khi khắc phục vấn đề #2 và #5 ở mục 5,
> và chưa được huấn luyện lại. Cụ thể:
> - Các mô hình cây điền khuyết và lọc cột trên **toàn bộ dữ liệu** (rò rỉ dữ
>   liệu mức độ nhẹ), nên điểm số có xu hướng cao hơn thực tế.
> - LSTM được đánh giá trên **tập kiểm thử khác** với các mô hình cây, nên chỉ
>   số F1 của LSTM chưa thể đối sánh trực tiếp.
> - Tệp cache cũ là `tabular_merged_ALL4ARCH.parquet`; mã nguồn hiện tại ghi
>   ra `tabular_raw_ALL4ARCH.parquet`, và chưa có tệp `split.json`.
>
> Cần thực thi lại toàn bộ pipeline (xem `src/WALKTHROUGH.md`) và cập nhật số liệu bên dưới.

### 4.1 Đối sánh mô hình (Hold-out Test 20%)

Nguồn: `outputs/results/tree_models_comparison.csv`

| Mô hình (Model) | Accuracy | F1-macro | MCC |
|---|---|---|---|
| **LightGBM_CW** | 0.9944 | **0.6969** | 0.9891 |
| XGBoost_CW | 0.9935 | 0.6824 | 0.9874 |
| LightGBM_SM | 0.9941 | 0.6787 | 0.9885 |
| XGBoost_SM | 0.9927 | 0.6670 | 0.9857 |
| RandomForest_SM | 0.9930 | 0.6415 | 0.9862 |
| RandomForest_CW | 0.9909 | 0.6393 | 0.9823 |
| LSTM_call_window_sequence | 0.8625 | 0.4866 | 0.7789 |

`LightGBM_CW` đạt F1-macro cao nhất nên được chọn làm mô hình tối ưu. Accuracy
của các mô hình cây đều rất cao, nhưng F1-macro thấp hơn đáng kể, cho thấy các
họ mã độc hiếm vẫn khó phân loại.

### 4.2 Kiểm thử chéo kiến trúc (Cross-architecture Evaluation, LightGBM_CW)

Nguồn: `outputs/results/cross_architecture_overall.csv` và `cross_architecture_mirai.csv`

| Kiến trúc kiểm thử (chưa xuất hiện khi huấn luyện) | F1-macro | Recall Mirai | FNR Mirai | FP Mirai |
|---|---|---|---|---|
| ARM | 0.2767 | 0.9908 | 0.0092 | 1923 |
| MIPS | 0.7624 | 0.9981 | 0.0019 | 9 |
| MIPSEL | 0.7614 | 0.9960 | 0.0040 | 8 |
| x86 | 0.5403 | 0.9994 | 0.0006 | 52 |

Mô hình gần như không bỏ sót Mirai trên mọi kiến trúc. Tuy nhiên, trên ARM,
F1-macro tổng thể rất thấp và có 1.923 mẫu không phải Mirai bị gán nhầm thành
Mirai, cho thấy khả năng tổng quát hóa sang ARM còn hạn chế.

---

## 5. Các vấn đề kỹ thuật đã phát hiện và khắc phục (Issues & Fixes Log)

| # | Vấn đề phát hiện (Issue) | Tác động kỹ thuật (Impact) | Biện pháp khắc phục (Fix) |
|---|---|---|---|
| 1 | Thư mục dữ liệu đặt tên chữ thường (`dataset/arm`, `mips`...), nhưng hằng số `ARCHITECTURES` khai báo chữ hoa | Chạy bình thường trên Windows (không phân biệt hoa/thường), nhưng **phát sinh lỗi không tìm thấy tệp (`FileNotFoundError`) trên môi trường Linux / thiết bị IoT** | **Đã khắc phục** (20/10/2026): Chuẩn hóa bằng `arch.lower()` trong hàm `get_arch_paths` |
| 2 | Hàm điền khuyết `fill_missing_global_mean` và bộ lọc phương sai thấp (NZV) được tính trên **toàn bộ dữ liệu** trước khi chia Train/Test; `StandardScaler` của LSTM tương tự | Gây rò rỉ dữ liệu (*Data Leakage*) mức độ nhẹ; điểm đánh giá trên tập Hold-out có xu hướng cao hơn thực tế | **Đã khắc phục** (20/10/2026): Hàm `preprocess.fit_transform` và `StandardScaler` của LSTM chỉ học tham số trên tập Train. Cần huấn luyện lại toàn bộ kết quả cũ trước khi sử dụng |
| 3 | Tài liệu hướng dẫn trong `src/` (nay là `src/WALKTHROUGH.md`) ghi sai đường dẫn `data/raw/` và lệnh `pip install -r ../requirements.txt` | Sai lệch đường dẫn khi người dùng làm theo hướng dẫn | **Đã khắc phục** (20/10/2026): Cập nhật đường dẫn đúng thành `dataset/` và `src/requirements.txt` |
| 4 | Môi trường máy trạm hiện tại dùng Python 3.14 và chưa cài đặt `pyarrow` | Không thể đọc định dạng tệp Parquet | Khuyến nghị khởi tạo môi trường ảo (`venv`) với Python 3.10–3.13, sau đó chạy `pip install -r src/requirements.txt` |
| 5 | Mô hình LSTM và nhóm mô hình cây quyết định sử dụng hai phép chia Train/Test độc lập | Các chỉ số F1 trong bảng so sánh được tính trên 2 tập kiểm thử khác nhau, không đảm bảo tính tương đương khi đối sánh | **Đã khắc phục** (20/10/2026): Dùng chung tệp phân hoạch `split.json`; bổ sung cột `split_id` và `n_test` vào bảng kết quả |
| 6 | Kịch bản `shap_explain.py` dừng thực thi nếu mô hình LSTM đạt điểm F1 cao nhất | Không sinh được báo cáo giải thích SHAP cho các tác vụ phân tích tiếp theo | **Đã khắc phục** (20/10/2026): Điều chỉnh logic để luôn giải thích mô hình cây quyết định có điểm cao nhất |

---

## 6. Kế hoạch triển khai trên máy biên giả lập bằng C (Edge Deployment Plan)

> Thiết kế chi tiết (thành phần, định dạng dữ liệu, tiêu chí "xong"): `docs/200lab/system-design/spec.md`. Cách bật máy ảo: `emu/README.md`.

### 6.1 Kiến trúc triển khai

**Vấn đề thực tế:** Hiện tại, mô hình phát hiện mã độc được huấn luyện và thực thi bằng ngôn ngữ Python trên máy tính cấu hình cao. Tuy nhiên, các thiết bị IoT thực tế (camera IP, bộ định tuyến) chỉ trang bị vi xử lý hiệu năng thấp và dung lượng RAM hạn chế (vài chục MB), **không đủ tài nguyên để chạy môi trường Python**. Theo kiến trúc 3 tầng (bản tóm tắt của Tâm), mô hình suy luận được nhúng vào **máy biên** (*Edge Gateway*): router OpenWrt đứng giữa thiết bị IoT và Internet. Thiết bị IoT chỉ đóng vai cảm biến gửi dữ liệu và nằm ngoài phạm vi đồ án; huấn luyện và SHAP chạy trên máy chủ.

**Giải pháp kiến trúc:** Tách biệt môi trường huấn luyện (*Training Environment*) trên máy trạm và môi trường suy luận (*Inference Environment*) trên máy biên:

```mermaid
flowchart LR
    subgraph PC["MÁY TRẠM (PC) · Môi trường huấn luyện"]
        direction TB
        A["① Huấn luyện mô hình<br/>trên Python"]
        B["② Chuyển đổi mô hình<br/>sang mã nguồn C (C code)"]
        A --> B
    end
    subgraph IOT["MÁY BIÊN GIẢ LẬP · Router OpenWrt trong QEMU"]
        direction TB
        C["③ Nhận dữ liệu (Receive)<br/>Cửa sổ đặc trưng từ thiết bị"]
        D["④ Suy luận (Infer)<br/>Phân loại: Bình thường hay Mirai?"]
        E["⑤ Cảnh báo (Alert)<br/>Phát tín hiệu cảnh báo an ninh"]
        C --> D --> E
    end
    PC == "Biên dịch chéo & nạp tệp thực thi C<br/>sang máy biên" ==> IOT

    classDef pc fill:#E3F2FD,stroke:#1E88E5,color:#0D47A1
    classDef iot fill:#E8F5E9,stroke:#43A047,color:#1B5E20
    classDef alarm fill:#FFEBEE,stroke:#E53935,color:#B71C1C
    class A,B pc
    class C,D iot
    class E alarm
    style PC fill:#FAFAFA,stroke:#BDBDBD
    style IOT fill:#FAFAFA,stroke:#BDBDBD
```

**Thuyết minh quy trình vận hành:**

1. **Huấn luyện trên máy trạm (PC):** Quá trình huấn luyện trên hàng triệu bản ghi đòi hỏi năng lực tính toán lớn nên được thực hiện trên máy trạm bằng Python.
2. **Chuyển đổi mô hình sang mã C (Model Transpilation):** Bản chất của mô hình cây quyết định sau huấn luyện là tập hợp các cấu trúc rẽ nhánh điều kiện (`if-else` dựa trên ngưỡng đặc trưng, ví dụ: "tần suất gói tin > 50 gói/giây?"). Các công cụ chuyển đổi tự động sẽ xuất mô hình thành mã nguồn C thuần túy, sau đó biên dịch thành tệp thực thi tĩnh (*Static Binary*) dung lượng chỉ vài trăm KB, tương thích hoàn toàn với vi xử lý cấu hình thấp.
3. **Giả lập phần cứng máy biên (Hardware Emulation):** Sử dụng trình giả lập **QEMU** chạy đúng image OpenWrt của CIC (`emu/`) để mô phỏng router ARM hoặc MIPSEL ngay trên máy tính phát triển mà không cần phần cứng vật lý.
4. **Nhận đặc trưng (Feature Input):** Trong demo, `replay_feeder.py` trên máy chủ đóng vai thiết bị IoT, phát lại các cửa sổ đặc trưng của tập test qua TCP tới máy biên. Đặc trưng `strace`/`sar` là dữ liệu thiết bị gửi lên (*host-assisted*), vì máy biên thụ động không tự thu được; đặc trưng `pcap` là phần máy biên tự quan sát được.
5. **Suy luận và cảnh báo (Inference & Alerting):** Mô-đun suy luận C nhận vector đặc trưng, thực thi phân loại họ mã độc kèm điểm độ tin cậy (*Confidence Score*) và phát cảnh báo khi phát hiện dấu hiệu tấn công.

**Lý do lựa chọn C thay vì Python trên thiết bị biên:** Môi trường thực thi Python cùng các thư viện khoa học dữ liệu tiêu tốn khoảng 100 MB dung lượng lưu trữ và bộ nhớ — vượt quá khả năng đáp ứng của phần lớn thiết bị nhúng. Trong khi đó, tệp thực thi biên dịch từ C hoạt động độc lập (*standalone*) mà không cần cài đặt thêm bất kỳ thư viện phụ thuộc (*runtime/dependencies*) nào.

### 6.2 Lựa chọn ngôn ngữ lập trình nhúng

| Ngôn ngữ | Khuyến nghị | Cơ sở kỹ thuật |
|---|---|---|
| **C** | **Khuyến nghị sử dụng** | Hỗ trợ đầy đủ bộ công cụ biên dịch chéo (*Cross-compilation Toolchains*) cho mọi kiến trúc (ARM, MIPS, MIPSEL). Tệp thực thi tĩnh (*Static Binary*) chỉ nặng vài trăm KB, không yêu cầu *runtime*. Là ngôn ngữ tiêu chuẩn trên hầu hết hệ điều hành nhúng (OpenWrt, Buildroot). |
| C++ | Có thể sử dụng | Tương tự C nhưng thuận tiện hơn khi lập trình bộ phân tích cú pháp (*parser*) và thu thập dữ liệu (*collector*). Kích thước tệp thực thi lớn hơn một chút do thư viện chuẩn. |
| C# | **Không phù hợp** | Nền tảng .NET không hỗ trợ kiến trúc MIPS/MIPSEL. Trên kiến trúc ARM, .NET yêu cầu bộ *runtime* chiếm từ 30–70 MB, không khả thi cho thiết bị IoT hạn chế tài nguyên. |

### 6.3 Lộ trình triển khai kỹ thuật

| Bước | Hạng mục công việc | Thời gian dự kiến |
|---|---|---|
| 1 | **Rút gọn không gian đặc trưng (Feature Selection):** Huấn luyện lại mô hình LightGBM chỉ với nhóm 30–50 đặc trưng quan trọng nhất theo phân tích SHAP (chủ yếu thuộc nhóm `strace_Call_*` và một số đặc trưng `pcap_*`). Việc thu thập toàn bộ 1.147 đặc trưng (đặc biệt là các chỉ số từ `sar`) trực tiếp trên thiết bị IoT là không khả thi trong thực tế. Đối sánh chỉ số F1-macro và Recall trên lớp Mirai so với mô hình đầy đủ. | 2–3 giờ |
| 2 | **Xuất mô hình sang mã C (Model Export):** Sử dụng thư viện `m2cgen` (`m2cgen.export_to_c(model)`) để sinh hàm C thuần túy `score(double *input, double *output)` không phụ thuộc thư viện ngoài. | 30 phút |
| 3 | **Xây dựng mô-đun suy luận `iot_infer.c`:** Đọc vector đặc trưng (định dạng CSV từ luồng `stdin`), gọi hàm `score()` và xuất nhãn dự đoán cùng xác suất tương ứng. Bổ sung kịch bản kiểm thử đối chiếu kết quả giữa bản C và bản Python trên 100 mẫu trích từ tập `X_test`. | 2 giờ |
| 4 | **Biên dịch chéo và kiểm thử trên trình giả lập (Cross-compile & Emulate):** Biên dịch tĩnh bằng `$CC_ARM` / `$CC_MIPSEL` (`emu/env.sh`; MIPS/MIPSEL phải dùng toolchain OpenWrt vì chip không có bộ tính số thực); chạy nhanh bằng `$RUN_ARM` / `$RUN_MIPSEL` (qemu-user), rồi chạy thật trong máy biên giả lập bằng `bash emu/run_vm.sh <ARCH> dump` (`emu/setup_summary.md` mục 3.5). Đo lường thời gian suy luận (*Inference Latency*), mức tiêu thụ RAM và kích thước tệp nhị phân (*Binary Size*). | 2–4 giờ |
| 5 | **Xây dựng bộ thu thập đặc trưng trên thiết bị (On-device Collector — hướng phát triển, ngoài phạm vi theo kiến trúc 3 tầng):** Giám sát tiến trình nghi ngờ thông qua công cụ `strace`, đếm tần suất *syscalls* theo từng cửa sổ 20 lệnh tương tự bộ dữ liệu gốc, tính toán `mean`/`std`/`max` và truyền trực tiếp vào `iot_infer`. Có thể triển khai trên bản dựng hệ điều hành OpenWrt/Buildroot chạy trong QEMU chế độ toàn hệ thống (*Full-system Emulation*). | 1–2 ngày |

### 6.4 Các giới hạn kỹ thuật cần lưu ý trong báo cáo (Limitations)

- **Độ trễ quan sát (Observation Window Latency):** Mô hình hiện tại được huấn luyện trên các đặc trưng **tổng hợp toàn bộ phiên thực thi** (`mean`/`std`/`max` trên mỗi mã `Hash`). Do đó, khi triển khai, hệ thống cần thu thập dữ liệu trong một khoảng thời gian nhất định trước khi đưa ra quyết định phân loại, chưa phải là cơ chế phát hiện tức thời (*strict real-time*) ngay tại thời điểm khởi chạy tiến trình.
- **An toàn trong môi trường trình diễn (Demo Safety):** Không thực thi mã độc thực tế trong quá trình demo. Bộ thu thập dữ liệu (*Collector*) chỉ được minh họa trên các tiến trình hệ thống vô hại hoặc phát lại (*replay*) luồng dữ liệu trích xuất từ thư mục `dataset/`.

---

## 7. Cấu trúc kho lưu trữ (Repository Structure)

```
.
├── README.md                  # Tài liệu tổng quan dự án (tệp hiện tại)
├── CONTRIBUTING.md            # Quy trình làm việc nhóm: cài đặt, nhánh, commit, PR
├── description.xlsx           # Tài liệu mô tả các trường dữ liệu gốc (có sẵn trên Git)
├── dataset/<arch>/            # Dữ liệu arm, mips, mipsel, x86: sar/pcap/strace .parquet (có sẵn trên Git)
├── src/                       # Toàn bộ mã nguồn Python của pipeline (xem chi tiết tại src/WALKTHROUGH.md)
├── emu/                       # Giả lập thiết bị: image QEMU của CIC (cic_images/, có trên Git), script cài setup_env.sh / setup_windows.ps1; xem emu/README.md
├── reports/                   # Báo cáo kỹ thuật chính thức
├── docs/                      # research_notes/, 200lab/, WORKLOG.md, JOURNAL.md
└── outputs/
    ├── models/                # Tệp mô hình đã huấn luyện (.joblib, .keras), sinh ra khi chạy code, không lưu trên Git
    ├── results/               # Bảng kết quả (.csv, .parquet), feature_list.txt, phan_tich_shap.md (có trên Git)
    └── figures/               # Biểu đồ đối sánh mô hình và biểu đồ giải thích SHAP (có trên Git)
```

## 8. Tài liệu tham khảo (References)

Dadkhah et al., *CIC-YNU-IoTMal 2026*, Information Systems 140 (2026), DOI: `10.1016/j.is.2026.102722`. Đối chiếu kết quả thực nghiệm với Bảng 8 (Table 8) trong bài báo gốc.
