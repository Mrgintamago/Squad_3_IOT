# Squad_3_IOT — Phân loại Mã độc IoT (IoT Malware Classification — CIC-YNU-IoTMal 2026)

Dự án xây dựng hệ thống phát hiện và phân loại họ mã độc IoT (*Malware Family*: Mirai, Gafgyt, DarkNexus, Tsunami...) dựa trên đặc trưng hành vi thực thi (*Behavioral Analysis*) trên 4 kiến trúc vi xử lý (*CPU Architectures*: ARM, MIPS, MIPSEL, x86). Quy trình thực hiện bao gồm: huấn luyện 4 mô hình (*Random Forest*, *XGBoost*, *LightGBM*, *LSTM*), lựa chọn mô hình tối ưu, kiểm thử khả năng phát hiện mã độc Mirai, giải thích mô hình bằng *SHAP* (*SHapley Additive exPlanations*), và đánh giá khả năng tổng quát hóa trên kiến trúc CPU chưa từng xuất hiện trong tập huấn luyện (*Cross-architecture Evaluation*).

> Để xem chi tiết câu lệnh thực thi từng bước, tham khảo tệp `src/WALKTHROUGH.md`; cài đặt môi trường và quy trình làm việc nhóm xem `CONTRIBUTING.md`. Tài liệu này trình bày **kiến trúc vận hành của hệ thống** và **kế hoạch triển khai mô hình trên thiết bị biên giả lập (router OpenWrt trong QEMU) bằng Python**.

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
- `fit_transform(train)`: Hàm **duy nhất** trích xuất tham số tiền xử lý và chỉ học trên tập Train, bao gồm: giá trị trung bình (*mean*) dùng để điền khuyết (*impute NaN/Inf*), bộ lọc loại bỏ các cột có phương sai gần bằng không (*Near-Zero Variance — NZV* < $10^{-6}$), và danh sách nhãn phân loại. Kết quả sinh ra một **bản đặc tả đặc trưng (*Feature Contract*)** lưu tại `outputs/models/feature_contract.json` (quy định thứ tự cột, giá trị điền khuyết, ánh xạ nhãn). Mã Python trên thiết bị biên dùng bản đặc tả theo cùng cách (mô hình chỉ pcap ghi ở `edge_contract.json`, xem `docs/200lab/system-design/plan.md`) để tái tạo chính xác vector đặc trưng.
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

## 6. Kế hoạch triển khai trên thiết bị biên giả lập (Edge Deployment Plan)

> Thiết kế chi tiết (thành phần, định dạng dữ liệu, tiêu chí "xong"): `docs/200lab/system-design/spec.md`. Cài đặt và vận hành máy ảo: `emu/edge_openwrt/README.md`.

### 6.1 Kiến trúc triển khai

**Vấn đề thực tế:** Hiện tại, mô hình phát hiện mã độc được huấn luyện và thực thi bằng Python trên máy tính cấu hình cao, với các thư viện khoa học dữ liệu (numpy, scikit-learn, LightGBM) chiếm khoảng 100 MB. Các thiết bị IoT thực tế (camera IP, bộ định tuyến) chỉ có vi xử lý hiệu năng thấp và RAM hạn chế (vài chục MB). Theo kiến trúc 3 tầng (bản tóm tắt của Tâm), mô hình suy luận được đặt tại **thiết bị biên** (*Edge Gateway*): router OpenWrt đứng giữa thiết bị IoT và Internet. Thiết bị IoT chỉ đóng vai cảm biến gửi dữ liệu và nằm ngoài phạm vi đồ án; huấn luyện và SHAP chạy trên máy chủ.

**Giải pháp kiến trúc:** Tách biệt môi trường huấn luyện (*Training Environment*) trên máy trạm và môi trường suy luận (*Inference Environment*) trên thiết bị biên được ảo hóa:

```mermaid
flowchart LR
    subgraph PC["MÁY TRẠM (PC) · Môi trường huấn luyện"]
        direction TB
        A["① Huấn luyện mô hình<br/>trên Python"]
        B["② Xuất mô hình<br/>sang Python thuần"]
        A --> B
    end
    subgraph IOT["THIẾT BỊ BIÊN GIẢ LẬP · Router OpenWrt trong QEMU"]
        direction TB
        C["③ Nhận dữ liệu (Receive)<br/>Cửa sổ đặc trưng từ thiết bị"]
        D["④ Suy luận (Infer)<br/>Phân loại: Bình thường hay Mirai?"]
        E["⑤ Cảnh báo (Alert)<br/>Phát tín hiệu cảnh báo an ninh"]
        C --> D --> E
    end
    PC == "Chép mô hình và detector.py<br/>vào thiết bị biên" ==> IOT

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
2. **Xuất mô hình sang Python thuần (Model Export):** Mô hình cây quyết định sau huấn luyện là tập hợp các cấu trúc rẽ nhánh điều kiện (`if-else` dựa trên ngưỡng đặc trưng). Công cụ `m2cgen` xuất mô hình thành mã Python chỉ dùng thư viện chuẩn (`import math`), không cần numpy hay LightGBM.
3. **Giả lập phần cứng thiết bị biên (Hardware Emulation):** Sử dụng **QEMU** chạy đúng image OpenWrt của CIC (`emu/`) để mô phỏng router ARM ngay trên máy tính phát triển (MIPSEL, MIPS, x86 là mở rộng để so sánh nhiều chip). Mô hình chạy bằng Python của OpenWrt (gói `python3-light`, khoảng 3–5 MB).
4. **Nhận đặc trưng (Feature Input):** Trong demo, `replay_feeder.py` trên máy chủ đóng vai thiết bị IoT, phát lại các cửa sổ đặc trưng của tập test qua TCP tới thiết bị biên. Đặc trưng `strace`/`sar` là dữ liệu thiết bị gửi lên (*host-assisted*), vì thiết bị biên thụ động không tự thu được; đặc trưng `pcap` là phần thiết bị biên tự quan sát được.
5. **Suy luận và cảnh báo (Inference & Alerting):** `detector.py` trên thiết bị biên nhận vector đặc trưng, phân loại kèm điểm độ tin cậy (*Confidence Score*) và phát cảnh báo khi phát hiện dấu hiệu tấn công.

### 6.2 Lựa chọn ngôn ngữ trên thiết bị biên

Theo yêu cầu GVHD, đề tài chỉ dùng Python, không sử dụng C/C++/C#. Trên thiết bị biên, mô hình chạy bằng **Python của OpenWrt** (ARM: Python 3.6; MIPS, MIPSEL, x86: Python 3.11). Môi trường này chỉ có thư viện chuẩn, nên mô hình phải được xuất sang mã Python thuần trước khi đưa vào máy ảo. Kết quả chạy thử với mô hình LightGBM 100 cây, 50 đặc trưng trên máy ảo ARM và MIPSEL: dự đoán khớp với LightGBM trên máy trạm (sai lệch dưới 1e-16), khoảng 1 ms mỗi cửa sổ (đo trong QEMU), dưới 20 MB RAM.

### 6.3 Lộ trình triển khai kỹ thuật

| Bước | Hạng mục công việc | Thời gian dự kiến |
|---|---|---|
| 1 | **Rút gọn không gian đặc trưng (Feature Selection):** Huấn luyện lại mô hình LightGBM chỉ với nhóm 30–50 đặc trưng quan trọng nhất theo phân tích SHAP (chủ yếu thuộc nhóm `strace_Call_*` và một số đặc trưng `pcap_*`). Việc thu thập toàn bộ 1.147 đặc trưng (đặc biệt là các chỉ số từ `sar`) trực tiếp trên thiết bị IoT là không khả thi trong thực tế. Đối sánh chỉ số F1-macro và Recall trên lớp Mirai so với mô hình đầy đủ. | 2–3 giờ |
| 2 | **Xuất mô hình sang Python thuần (Model Export):** `m2cgen.export_to_python(model)` sinh hàm `score(input)` chỉ dùng thư viện chuẩn. Bổ sung kịch bản đối chiếu kết quả giữa mô hình xuất ra và LightGBM trên 100 mẫu trích từ tập `X_test`. | 30 phút |
| 3 | **Xây dựng `detector.py` và `replay_feeder.py`:** `detector.py` nhận cửa sổ đặc trưng qua TCP cổng 9000, gọi `score()` và trả nhãn, xác suất, thời gian xử lý; `replay_feeder.py` phát lại cửa sổ từ `dataset/*.parquet` theo đúng thứ tự thời gian. | 2–3 giờ |
| 4 | **Chạy trên thiết bị biên giả lập (Emulate):** `bash emu/edge_openwrt/run_vm.sh <ARCH> prepare-edge` dựng thiết bị biên, `up` bật máy ảo, `push` chép code vào, `restart` chạy lại `detector.py` (`emu/edge_openwrt/setup_summary.md` mục 3). Đo thời gian suy luận (*Inference Latency*) p50/p95/p99 và mức tiêu thụ RAM. | 2–4 giờ |
| 5 | **Xây dựng bộ thu thập đặc trưng trên thiết bị (On-device Collector — hướng phát triển, ngoài phạm vi theo kiến trúc 3 tầng):** Giám sát tiến trình nghi ngờ thông qua công cụ `strace`, đếm tần suất *syscalls* theo từng cửa sổ 20 lệnh tương tự bộ dữ liệu gốc, tính toán `mean`/`std`/`max` và truyền vào `detector.py`. | 1–2 ngày |

### 6.4 Các giới hạn kỹ thuật cần lưu ý trong báo cáo (Limitations)

- **Độ trễ quan sát (Observation Window Latency):** Mô hình hiện tại được huấn luyện trên các đặc trưng **tổng hợp toàn bộ phiên thực thi** (`mean`/`std`/`max` trên mỗi mã `Hash`). Do đó, khi triển khai, hệ thống cần thu thập dữ liệu trong một khoảng thời gian nhất định trước khi đưa ra quyết định phân loại, chưa phải là cơ chế phát hiện tức thời (*strict real-time*) ngay tại thời điểm khởi chạy tiến trình.
- **Thời gian đo trên trình giả lập (Emulator Timing):** QEMU giả lập chip bằng phần mềm, nên thời gian đo trong máy ảo chỉ dùng để so sánh tương đối, không đại diện cho thiết bị thật.
- **An toàn trong môi trường trình diễn (Demo Safety):** Không thực thi mã độc thực tế trong quá trình demo. Dữ liệu đưa vào thiết bị biên là luồng phát lại (*replay*) trích xuất từ thư mục `dataset/`.

---

## 7. Cấu trúc kho lưu trữ (Repository Structure)

```
.
├── README.md                  # Tài liệu tổng quan dự án (tệp hiện tại)
├── CONTRIBUTING.md            # Quy trình làm việc nhóm: cài đặt, nhánh, commit, PR
├── description.xlsx           # Tài liệu mô tả các trường dữ liệu gốc (có sẵn trên Git)
├── dataset/<arch>/            # Dữ liệu arm, mips, mipsel, x86: sar/pcap/strace .parquet (có sẵn trên Git)
├── src/                       # Toàn bộ mã nguồn Python của pipeline (xem chi tiết tại src/WALKTHROUGH.md)
├── emu/                       # Giả lập: image QEMU của CIC (cic_images/, có trên Git); sandbox/ (4 máy IoT + máy biên giống sandbox CIC); edge_openwrt/ (thiết bị biên OpenWrt cho demo: setup_env.sh, run_vm.sh); xem emu/README.md
├── reports/                   # Báo cáo kỹ thuật chính thức
├── docs/                      # research_notes/, 200lab/, WORKLOG.md, JOURNAL.md, dataset_guide.md, survey_datasets.md, feature_analysis_review_2026-11-22.md
└── outputs/
    ├── models/                # Tệp mô hình đã huấn luyện (.joblib, .keras), sinh ra khi chạy code, không lưu trên Git
    ├── results/               # Bảng kết quả (.csv, .parquet), feature_list.txt, phan_tich_shap.md (có trên Git)
    └── figures/               # Biểu đồ đối sánh mô hình và biểu đồ giải thích SHAP (có trên Git)
```

## 8. Phân tích đặc trưng, SHAP và bộ đặc trưng (phần việc của Thuyên, nhánh `feature/analysis`)

Phần này tóm tắt những gì đã làm về đặc trưng, giải thích SHAP và chọn bộ đặc trưng, và **những gì Tâm (realtime, máy biên) và Quang (sandbox) cần làm tiếp**. **Kết quả chính của pipeline không đổi**: mặc định vẫn chia theo Hash (`split_id` 12c71c5d) và dùng bộ đặc trưng đầy đủ; mọi bước mới là bước tùy chọn, không chạy khi gọi `run_offline.py` không có `--steps`. Báo cáo đồ án (`reports/BCDK_A02.docx`) là nơi trình bày đầy đủ; mục này chỉ để bàn giao.

### 8.1 Việc cần làm tiếp (đọc phần này trước)

**Thứ tự làm việc.** Việc thu dữ liệu sandbox (Quang) không phụ thuộc bộ đặc trưng; nên thu đủ ba nguồn strace, sar, pcap dạng thô. Huấn luyện bundle cuối và đánh giá trên sandbox (Tâm) phụ thuộc bộ đặc trưng. Vì CIC có lối tắt và C, D, F không phân biệt được trên CIC, sandbox là nơi chọn giữa C và F: (1) Quang chạy cả hai trên sandbox, (2) Tâm chấm, (3) chọn bộ báo nhầm lành tính thấp hơn, khóa lại (D23), (4) Tâm huấn luyện bundle cuối. Vì sandbox dùng để chọn nên **chia các lượt chạy sandbox theo Hash thành hai nửa**: một nửa để chọn bộ, một nửa chưa dùng để báo cáo kết quả cuối.

**Chưa có bộ đặc trưng nào được khóa.** Repo đang có ba bộ, và bundle thời gian thực của Tâm (`bo100_nosar`, DECISIONS D19) là một thiết kế thứ tư. Việc đầu tiên là nhóm chốt một bộ nền và ghi thành quyết định mới trong `docs/DECISIONS.md`.

| Ai | Việc | Ghi chú |
|----|------|---------|
| Cả nhóm | Review và chốt quyết định **D22** trong `docs/DECISIONS.md` (bộ nền F hay C, mục 8.2) | D22 là đề xuất của Thuyên, chưa được duyệt: F làm bộ nền, C làm ứng viên gọn, phép thử trên sandbox quyết định (ghi kết quả thành D23) |
| Quang | Chạy C và F trên lượt lành tính và mã độc của sandbox theo quy trình `exp_shortcut` (Tâm và Quang), báo tỉ lệ báo động nhầm lành tính | Mốc hiện tại của bundle cũ: 90,2% (main), 72,8% (bỏ SAR), 59,9% (bỏ SAR và 119 lời gọi đầu). Chưa có số cho C hay F |
| Quang | Kiểm tra luồng strace sống có sinh được các cột `strace` dùng chung của F với tên lời gọi đã chuẩn hóa như bộ dữ liệu | Luồng sống có nhiều dòng strace hơn tệp pha 2 của CIC (đã ghi ở báo cáo mục 4.8.1) |
| Tâm | Huấn luyện lại bundle trên bộ đã chốt, dùng `feature_contract` cho đường ngoại tuyến và thời gian thực | Mô hình gọn đã đo trên F: 50 cây, sâu 8 (mục 8.3) |
| Tâm | So C với `bo100_nosar` (strace bỏ 119 lời gọi đầu + pcap) | Chưa ai so hai thiết kế này; C tính trên toàn bản ghi và không chấm được bản ghi rất ngắn |
| Tâm | Nếu dùng F: thêm biến thể F bỏ 100 lời gọi đầu để thử | F vẫn chứa chỉ báo khởi động và liên kết động, chưa đo |
| Tâm và Quang | Không đưa các cột SAR môi trường (đĩa, cổng nối tiếp, hệ thống tệp, bảng trang, `file_nr`) vào bundle | Định nghĩa của nhóm: `data.SAR_BATCH_GROUPS`, `data.SAR_STATE_GROUPS` |
| Thuyên | Điền hàng phân công trong báo cáo, thêm LIME hoặc nêu lý do bỏ, lưu CSV cho phân tích nhóm 71 Hash, ghi bộ đặc trưng đã chốt vào README mục này | Mục 4 của README vẫn là số của pipeline cũ, cần cập nhật |

### 8.2 Ba bộ đặc trưng và trạng thái

| Bộ | Nội dung | Số cột | Danh sách cột ở đâu | Vai trò |
|----|----------|--------|--------------------|---------|
| **F** | strace dùng chung bốn kiến trúc (92 lời gọi × mean/std/max), không SAR, không PCAP, không chọn cột | 276 | `outputs/results/offline/final_features/final_features_F.json` (khóa `features`; thêm `syscalls` là 92 tên lời gọi) | Đề xuất làm bộ nền (D22) |
| **C** | K\* gốc bỏ SAR: 40 cột strace + 22 cột pcap | 62 | `outputs/results/offline/final_features/final_features.json` (khóa `features`) | Được quy tắc chọn; ứng viên gọn |
| **A** | K\* gốc (K\* = 100), có 38 cột SAR trong tập 100 | 100 | `outputs/results/offline/select/selected_features.json` | Mặc định hiện tại, các thí nghiệm khác vẫn đọc; **sụp đổ khi giữ lại ARM** |

| Bộ | Split chính 5 lớp | 4 lớp | 3 lớp lớn | LOAO ARM | MIPS | MIPSEL | x86 | Lành tính báo nhầm khi giữ lại một kiến trúc |
|----|------|------|------|------|------|------|------|------|
| A | 0,824 | 0,897 | 0,975 | 0,276 | 0,748 | 0,754 | 0,573 | 89% ở ARM |
| C | 0,783 | 0,885 | 0,970 | 0,536 | 0,747 | 0,742 | 0,679 | 0% |
| F | 0,769 | 0,926 | 0,970 | 0,491 | 0,755 | 0,770 | 0,728 | 0% |

Nguồn: `final_features/comparison.csv`. Vì sao đề xuất F làm nền dù quy tắc chọn C:

- Quy tắc đặt ra (`exp_chooseset.py`) chọn C trong cả 18 tổ hợp (3 thước đo × có hoặc không cho F dự thi × ngưỡng 0,05, 0,10, không loại). Nhưng các bộ ứng viên dựng sau khi đã thấy ARM sụp đổ, nên quy tắc không thật sự "đặt trước".
- F trượt cổng split chính 5 lớp 0,005 (0,769 so với 0,824, ngưỡng 0,05). Mức chênh này nhỏ hơn nhiễu (một Hash của lớp hiếm làm lệch khoảng 0,02 macro-F1; khoảng tin cậy hai bộ gần như trùng), và F không bị loại ở thước 4 lớp hay 3 lớp lớn.
- Khoảng tin cậy theo cụm `strace_sig` không phân biệt được C, D, F ở LOAO ARM. F không có bước chọn cột nên không lạc quan do chọn đặc trưng, và tránh việc điền 0 cho lời gọi vắng ở một kiến trúc.
- Cái giá của F: MCC split chính 0,966 so với khoảng 0,986 của các bộ khác (nhiều lỗi hơn ở Benign và Mirai); chỉ có strace nên cần thu từ thiết bị; chọn F sau khi đã thấy kết quả LOAO; vẫn chứa chỉ báo khởi động, chưa kiểm chứng trên sandbox.
- C tốt hơn F ở ARM (0,536 so với 0,491), kém ở x86 (0,679 so với 0,728); LOAO trung bình 0,676 so với 0,686, chênh rất nhỏ.

Cách tạo `final_features_F.json`: lấy giao của `meta["strace_sem"]` trên bốn kiến trúc trong `outputs/cache/feature_meta.json` (92 tên lời gọi), mỗi tên thêm ba hậu tố `_mean`, `_std`, `_max` với tiền tố `strace_sem_`; đây đúng là định nghĩa của `data.feature_columns(df.columns, "strace:common")`. Đã đối chiếu: đủ 276 cột (khớp `n_features` của bộ F trong `comparison.csv` và `strace_dung_chung` trong `extra_sets_info.json`), và 38/40 cột strace của bộ C nằm trong F (khớp `C_strace_trong_dung_chung` = 38). Lưu ý: tệp xếp cột theo tên lời gọi, không theo thứ tự cột trong bảng `features_full.parquet`; khi dựng vector đầu vào cần chọn cột theo tên, không theo vị trí. Tệp này sinh từ metadata, chưa được nạp lại vào bảng đặc trưng để so từng cột với `data.feature_columns` (pandas bị chặn trên máy Windows).

### 8.3 Kết quả đã kiểm

- **Kết quả cao trên chia ngẫu nhiên chưa chứng minh năng lực phát hiện.** Giữ lại ARM (LOAO), mô hình ba nguồn đạt macro-F1 0,298 và 99,2% Hash lành tính bị báo nhầm là mã độc (LightGBM mặc định).
- **Nhóm 39 cột SAR về đĩa là nguyên nhân chính ở ARM (trên dữ liệu CIC).** `sar_disk_0_avgqu_sz_mean` tách lành tính khỏi Mirai ở MIPS, MIPSEL, x86 (AUC 0,995-1,000) và gần như bằng 0 ở ARM (AUC 0,48). Chỉ bỏ nhóm đĩa đưa LOAO ARM từ 0,298 lên 0,543, không lành tính nào báo nhầm. Trên sandbox mới tách được SAR nói chung, chưa tách riêng nhóm đĩa.
- **Điền 0 cho lời gọi vắng ở một kiến trúc làm hỏng LOAO.** Bộ 399 cột strace (điền 0) đạt 0,296 ở ARM; bộ 276 cột chỉ gồm lời gọi có ở cả bốn kiến trúc đạt 0,491, không báo nhầm lành tính nào.
- **Mô hình gọn trên F** (cấu hình chọn trên tập kiểm định): 50 cây, sâu 8, 876 KB, độ trễ p50 1,3 ms (p99 2,1 ms), macro-F1 0,774 [0,704; 0,817], MCC 0,966, ECE của Mirai 0,021. Mô hình đầy đủ 1.558 cột (300 cây, sâu 8): 2.142 KB, p50 4,0 ms, 0,795, MCC 0,987, ECE 0,006. Nguồn: `compactf/test_2x2.csv`.
- **K\* = 100 là một khoảng bão hòa, không phải điểm tối ưu**; danh sách chọn được không ổn định (Jaccard 0,68 khi chia fold theo nhóm bản ghi trùng).
- **SHAP.** Các đặc trưng đứng đầu phần lớn là chỉ báo có/không (liên kết động, lưu lượng Telnet), chủ yếu phục vụ họ khác Mirai; không diễn giải là hành vi quét cổng. Xếp hạng toàn bộ ổn định (Spearman 0,90) nhưng top-20 không (Jaccard 0,33 giữa các bản bootstrap). Chi phí: 7,0 ms mỗi mẫu (p95 11,6 ms) so với 5,0 ms dự đoán, đo trên 50 mẫu bằng Python trên máy trạm.
- **Khoảng tin cậy theo cụm `strace_sig`** thay cho bootstrap theo Hash, vì 69% Hash ARM có bản ghi strace giống hệt (với bộ A, khoảng ở ARM là [0,17; 0,51] thay vì [0,25; 0,30]).

### 8.4 Giới hạn cần giữ khi viết và khi bảo vệ

- Bộ nền chưa được kiểm chứng trên sandbox; kết quả trên sandbox của bundle cũ là âm (báo động nhầm 90,2% lượt lành tính).
- Tập kiểm thử đã dùng nhiều lần; việc chọn bộ F, ngưỡng KS 0,8 và nhóm cột SAR bỏ đi đều được quyết định sau khi thấy kết quả LOAO, nên các con số LOAO của chúng không phải ước lượng tổng quát hóa sạch.
- Bộ dữ liệu có lối tắt (ngày thu lành tính 01/2026 so với mã độc 2025, liên kết động so với tĩnh, độ dài bản ghi), nên bài toán Mirai/Benign chỉ là cận trên; macro-F1 5 lớp bị chi phối bởi Gafgyt (12 mẫu kiểm thử) và Generic (10 mẫu).
- Giả thuyết "liên kết động so với liên kết tĩnh" chưa được kiểm chứng (chưa phân tích tệp ELF).
- Một số số liệu trong báo cáo chỉ có trong nhật ký rà soát, chưa có CSV: phân tích nhóm 71 Hash (2.716 Hash, 0/49 so với 49/49, 0,789 so với 0,778).

### 8.5 Bước và mô-đun

Các bước chạy bằng `python src/run_offline.py --steps <tên>` (16 bước tùy chọn, `OPTIONAL_STEPS` trong `run_offline.py`); mỗi bước là `src/offline/exp_<tên>.py`, kết quả ghi vào `outputs/results/offline/<thư mục>/`.

| Nhóm việc | Bước | Thư mục kết quả |
|-----------|------|-----------------|
| Chọn đặc trưng, độ nhạy | `select`, `select_sens` | `select/`, `select_sens/` |
| Kiểm tra lối tắt và tính hợp lệ | `validity`, `validity2`, `validity3`, `validity4`, `ordfeat`, `normlen`, `temporal` | `validity*/`, `ordfeat/`, `normlen/`, `temporal/` |
| Giữ lại kiến trúc, cột đĩa, khắc phục | `loaosets`, `loaosets2`, `diskproxy`, `remedy`, `archinv`, `archinv_eval` | các thư mục cùng tên |
| Chọn bộ khuyến nghị | `chooseset` | `final_features/` (`comparison.csv`, `rule_robustness.csv`, `final_features.json`) |
| SHAP | `explain`, `shapstab` | `explain/`, `shapstab/` |

Mô-đun chạy riêng (từ thư mục `src`): `python -m offline.exp_extrasets` (bộ F, G1, G2), `python -m offline.exp_bvsd`, `python -m offline.exp_noenvk`, `python -m offline.exp_compactf` (mô hình gọn trên bộ F; khoảng 1 phút). Hình cho báo cáo: `python src/offline/fig_thesis.py` (15 hình vào `outputs/figures/thesis/`).

```bash
python src/run_offline.py --steps select explain
python src/run_offline.py --steps validity validity2 validity3 validity4 ordfeat temporal select_sens normlen shapstab
python src/run_offline.py --steps loaosets loaosets2 diskproxy remedy archinv archinv_eval chooseset
cd src && python -m offline.exp_extrasets && python -m offline.exp_bvsd && python -m offline.exp_noenvk && python -m offline.exp_compactf
python src/offline/fig_thesis.py
```

Mỗi bước mất từ vài phút đến khoảng 12 phút (`select_sens`). Trên Windows, pandas bị chặn DLL; chạy trong WSL (xem `docs/worklog/thuyen.md`).

### 8.6 Chế độ chạy và thay đổi trong lõi

| Biến môi trường | Tác dụng | Thư mục kết quả |
|-----------------|----------|-----------------|
| `IOT_OFFLINE_SPLIT=grouped` | Chia theo nhóm bản ghi strace giống hệt | `offline_grouped/` |
| `IOT_OFFLINE_FEATURES=noenv` | Bỏ 129 cột SAR đo trạng thái máy ảo | `offline_noenv/` |
| `IOT_OFFLINE_FEATURES=archinv` | Bỏ cột lệch phân phối giữa các kiến trúc (KS không nhãn; chạy `archinv` trước) | `offline_archinv/` |

Thay đổi trong mã lõi, không đổi kết quả chính: `zoo.py` đặt `deterministic=True, force_row_wise=True` cho LightGBM; `metrics.py` vector hóa `bootstrap_ci`; `splits.py` thêm `make_group_split`; `config.py` và `data.py` thêm các chế độ trên; `exp_explain.py` ghi thêm `explain/shap_direction.csv`. Kiểm thử: `python -m pytest src/offline/test_offline.py src/realtime -q` (38 test đạt).

### 8.7 Không đưa lên git và tài liệu liên quan

- Bản sao `split_offline.json` của các chế độ phụ (`outputs/results/offline_*/`) và hình của chúng: sinh lại bằng `run_offline.py`.
- `src/debug_model_input.py`: script gỡ lỗi cục bộ, không thuộc pipeline. Bảng đặc trưng trung gian `outputs/cache/` (đã trong `.gitignore`).
- `docs/feature_analysis_review_2026-11-22.md`: nhật ký kiểm chứng (các vòng phản biện, số liệu).
- `docs/dataset_guide.md`: từ dữ liệu thô đến vector đặc trưng. `docs/survey_datasets.md`: khảo sát bộ dữ liệu IoT công khai (một số ô `(*)` chưa đối chiếu bài gốc).

## 9. Tài liệu tham khảo (References)

Dadkhah et al., *CIC-YNU-IoTMal 2026*, Information Systems 140 (2026), DOI: `10.1016/j.is.2026.102722`. Đối chiếu kết quả thực nghiệm với Bảng 8 (Table 8) trong bài báo gốc.
