# Review kiến trúc code: Squad_3_IOT (lần 2)

Thước đo: khóa 200Lab [Nền tảng về Design Patterns, Layered Architecture, Hexagonal và Clean Architecture](https://200lab.io/courses/nen-tang-ve-design-patterns-layered-architecture-hexagonal-va-clean-architecture) · 2026-10-20
Phạm vi: `src/*.py` (13 file, 2.045 dòng) @ `7894f72` · "review và thiết kế lại repo để đáp ứng `docs/req.png` (T1–T7) và xuất mô hình để chạy trên thiết bị biên"

**Cập nhật 2026-10-20 (sau review lần 2):** đề tài không dùng C/C++/C# theo yêu cầu GVHD. Thay đổi sắp tới (c) đổi
thành "xuất mô hình chỉ pcap sang Python thuần (m2cgen) và kiểm tra khớp với LightGBM"; các chỗ nhắc C bên dưới sửa theo.
Phần đánh giá code giữ nguyên như lúc review tại `7894f72`. Sau review này repo đã có `src/preprocess.py` và
`src/test_preprocess.py`; chưa review lại hai file đó.

**Thay đổi so với lần 1 (2026-10-19):**
- Sửa mã commit trong dòng Phạm vi (lần 1 ghi `b1af54e`, commit này không có trong repo).
- Thêm vấn đề #2: bảng so sánh mô hình trộn các tập test khác nhau.
- Thêm vấn đề #4: cấu hình LightGBM viết ở 2 nơi.
- Gộp vấn đề #2 và #3 cũ thành một.
- Thêm mục "Thiết kế lại" và thứ tự refactor.

## Kết luận

Hai chỗ phải sửa trước khi viết thêm code cho cửa sổ hoặc cho thiết bị biên:

1. **Tiền xử lý đang viết ở 3 nơi, và 3 bản đã làm khác nhau** (vấn đề #1). Chương trình trên thiết bị biên sẽ không có nguồn nào để biết thứ tự cột và giá trị điền chỗ trống.
2. **Bảng so sánh mô hình (yêu cầu T3) đặt LSTM cạnh các mô hình cây dù hai bên được chấm trên hai tập test khác nhau** (vấn đề #2). Số F1 trong bảng chưa so được với nhau.

Cách sửa cho cả hai: một module `prepare.py` chia dữ liệu theo Hash **một lần** và fit tiền xử lý **chỉ trên tập train**. Mọi script train đều gọi module này. Các phần còn lại (file dài, script vẽ biểu đồ) chưa cần đụng tới.

**Lưu ý về bằng chứng:** repo chỉ có 1 commit, nên không đo được áp lực thay đổi từ lịch sử. Vì vậy dùng **các thay đổi sắp tới** làm thước đo. Danh sách lấy từ `reports/Báo cáo tổng hợp - Kiến trúc phát hiện mã độc IoT.md`, mục 10:
- (a) chọn đặc trưng top-K (T2)
- (b) mô hình chấm theo cửa sổ cho Mirai (T7)
- (c) xuất mô hình chỉ pcap sang Python thuần và kiểm tra khớp với LightGBM (T7)
- (d) SHAP cho từng cảnh báo (T4)

## Các vấn đề tìm thấy

| # | Mức độ | Vấn đề | Bằng chứng | Thay đổi sắp tới sẽ tốn thêm gì | Bài học | Bước nhỏ nhất |
|---|---|---|---|---|---|---|
| 1 | **critical** | Tiền xử lý viết 3 lần, 3 bản đã khác nhau | `data_loader.py:load_tabular_dataset` (dòng 275, 278) điền NaN bằng trung bình và lọc phương sai **trên toàn bộ dữ liệu trước khi chia**, nên tập test lọt vào lúc fit. `preprocess.py:prepare_features_labels` (dòng 59) lại `fillna(0)`. `cross_architecture_test.py:build_train_test_by_architecture` (dòng 84–93) fit **chỉ trên train**, là cách đúng. `train_lstm.py:sequences_to_arrays` (dòng 157) fit `StandardScaler` trên mọi mẫu, **trước** `train_test_split` ở dòng 222 | (a) và (b) sẽ thành bản thứ 4 và thứ 5. (c) là bản thứ 6, viết bằng C nên không đối chiếu bằng mắt được, lệch thì không có lỗi nào báo ra. Chỉ số T1 và T6 đang lẫn rò rỉ | [Code smell và áp lực thay đổi](https://learn.200lab.io/courses/nen-tang-ve-design-patterns-layered-architecture-hexagonal-va-clean-architecture/lessons/dpa-01) (200Lab): Duplicated Code đáng xử lý khi các bản chép đã phải sửa và một bản đã bị sót. Ở đây bản trong `cross_architecture_test.py` đã sửa đúng, hai bản kia chưa | Extract Function: `fit_transform(train_df) -> (X, contract)` và `transform(df, contract)` trong `prepare.py`. `contract` gồm thứ tự cột, giá trị điền, cột giữ lại, danh sách nhãn |
| 2 | **high** | Bảng so sánh T3 chấm các mô hình trên các tập test khác nhau | Mô hình cây: một dòng là một Hash **có đủ SAR, PCAP và STRACE** (`data_loader.py:load_tabular_dataset_single_arch`, inner join ở dòng 219–222), chia bằng `preprocess.py:train_test_split_stratified`. LSTM: một dòng là một Hash **chỉ cần có STRACE**, loại lớp hiếm theo cách riêng (`train_lstm.py:sequences_to_arrays`), tự chia ở dòng 222. Cả hai ghi chung vào `tree_models_comparison.csv` (`train_lstm.py:256–270`), sau đó `select_and_test_attack.py:select_best_model` lấy F1-macro cao nhất | Bảng so sánh cho T3 không công bằng. (b) thêm một mô hình theo cửa sổ, sẽ là tập test thứ 3. Hội đồng hỏi "các mô hình có cùng tập test không?" thì hiện chưa trả lời được | own (bài [Coupling và cohesion](https://learn.200lab.io/courses/nen-tang-ve-design-patterns-layered-architecture-hexagonal-va-clean-architecture/lessons/dpa-03) bàn về chuyện này nhưng bạn chưa có khóa để mở) | `prepare.split_by_hash()` ghi `outputs/results/split.json` (danh sách Hash của train/val/test). Mọi script train đọc file này. Bảng so sánh thêm cột `n_test` và `split_id` |
| 3 | **high** | Các script nối với nhau qua tên file viết tay, không qua `import` | Đường dẫn `X_test_tabular.parquet` viết lại ở 4 file: `select_and_test_attack.py:53`, `shap_explain.py:280`, `feature_importance_analysis.py:107`, `export_feature.py:46`. Tên file mô hình khai báo 2 lần: `train_tree_models.py:84–130` và `select_and_test_attack.py:TREE_MODEL_FILES`, kèm comment "phải khớp CHÍNH XÁC". `tree_models_comparison.csv` do 2 script ghi và 4 script đọc | (a), (b) sinh thêm X_test và mô hình mới. Sửa sót một file thì script vẫn chạy bình thường nhưng đọc dữ liệu cũ | [Dependency: A dùng B thì khi B đổi, file nào phải sửa theo](https://learn.200lab.io/courses/nen-tang-ve-design-patterns-layered-architecture-hexagonal-va-clean-architecture/lessons/dpa-02) (200Lab): phụ thuộc bắc cầu làm một thay đổi lan sang cả file không import trực tiếp. Ở đây các file phụ thuộc nhau qua một file dữ liệu, không qua dòng `import` nào | Đưa các đường dẫn và `MODEL_FILES` vào `config.py`, mỗi thứ khai báo đúng 1 chỗ. `train_tree_models.py` lưu mô hình theo đúng dict này |
| 4 | medium | Cấu hình LightGBM viết ở 2 nơi | `train_tree_models.py:build_lightgbm` và `cross_architecture_test.py:run_cross_architecture_test` (dòng 134–138) cùng viết tay `n_estimators=300, max_depth=8, …` | (c) cần **một** bộ siêu tham số để báo cáo kích thước mô hình xuất ra. Đổi bên này quên bên kia thì kết quả cross-arch và kết quả chính ứng với hai mô hình khác nhau | dpa-01 (200Lab) | Đưa `build_*` vào `models.py`. `cross_architecture_test.py` import `build_lightgbm` |
| 5 | medium | Các script phân tích import từ một script khác, không từ module dùng chung | `shap_explain.py:30` và `feature_importance_analysis.py:18` import `TREE_MODEL_FILES`, `select_best_model` từ `select_and_test_attack` | (d) thêm `explain_alert.py`, sẽ thành script thứ 3 dựa vào phần kiểm thử Mirai. Sửa phần kiểm thử Mirai có thể làm hỏng luôn SHAP | dpa-03 (chưa mở được, nhận định là own) | Làm cùng #3 và #4: `select_best_model` chuyển vào `models.py` |

**Lỗi gặp trong lúc review, không thuộc phần cấu trúc (own):**
- `config.py:41` khai báo `ARCHITECTURES = ["ARM","MIPS","MIPSEL","x86"]`, nhưng thư mục thật là `dataset/arm`, `mips`, `mipsel`, `x86` (chữ thường). Trên Linux/WSL sẽ không tìm thấy file. Sửa bằng `arch.lower()` trong `get_arch_paths`.
- `train_lstm.py:build_call_sequences_streaming` lấy 30 cửa sổ **đầu tiên theo thứ tự đọc file**, tức là đang giả định file parquet đã sắp theo thời gian. Giả định này chưa được kiểm chứng. Cần kiểm chứng trước khi tính TTD cho T7 (dùng `inspect_columns.py --strace` để tìm cột thời gian hoặc thứ tự).
- `shap_explain.py` (dòng 272–275): nếu LSTM thắng F1 thì script dừng, không sinh SHAP nào, nên T4 và T5 sẽ thiếu. Nên giải thích **mô hình cây tốt nhất**, không phải mô hình tốt nhất nói chung.
- Docstring đã cũ: `train_tree_models.py:47` ghi "5 lớp" (dữ liệu có 7 họ); `export_feature.py:10` hướng dẫn chạy `export_feature_list.py` nhưng file tên là `export_feature.py`.

## Chưa cần sửa

- `shap_explain.py` (293 dòng) và `visualize_results.py` (189 dòng) dài, nhưng chỉ dùng để vẽ hình, không thay đổi sắp tới nào đụng vào. Xem lại khi phải vẽ thêm biểu đồ cho mô hình theo cửa sổ.
- `data_loader.py:aggregate_strace_streaming` phức tạp (tự tính mean/std/max theo batch), nhưng đúng và không thay đổi sắp tới nào sửa nó. Mô hình theo cửa sổ (b) dùng dòng strace thô, không đi qua hàm này.
- `preprocess.py:apply_smote` có nhiều nhánh xử lý lớp hiếm, nhưng chỉ có một lý do để đổi (cách cân bằng lớp). Giữ nguyên.
- `inspect_columns.py`, `export_feature.py`: công cụ chạy một lần, không cần gộp.
- **Không thêm** interface, lớp trừu tượng, chia tầng hay hexagonal. Repo do một người viết, chỉ có một loại việc (pipeline ML), nên chia file theo chức năng là đủ. Dấu hiệu để xem lại: có lối vào thứ hai cùng gọi một thao tác, ví dụ bảng điều khiển và `replay_feeder` cùng cần `transform`.

## Những điều phải luôn đúng

| Điều phải luôn đúng | Test kiểm tra hiện có |
|---|---|
| Dữ liệu test không được dùng khi fit (điền NaN, loại cột hằng số, scaler, chọn đặc trưng) | **chưa có** |
| Không Hash nào nằm ở cả train lẫn test | **chưa có** |
| Mọi mô hình trong bảng so sánh được chấm trên cùng một danh sách Hash test | **chưa có** |
| Mô hình xuất sang Python thuần và LightGBM cho cùng nhãn trên cùng một dòng (sai lệch xác suất ≤ 1e-6) | **chưa có**, cần viết trước khi chạy trên thiết bị biên |

## Thiết kế lại (đề xuất, chưa làm)

Cấu trúc đích giữ phẳng, chia theo chức năng. Chỉ thêm file khi có một yêu cầu T1–T7 cần đến nó.

```
src/
  config.py              + SPLIT_PATH, X_TEST_PATH, COMPARISON_CSV, MODEL_FILES, CONTRACT_PATH
  data_loader.py         chỉ đọc và gộp theo Hash; bỏ fill/NZV ra khỏi đây
  prepare.py   (mới)     split_by_hash · fit_transform · transform · ghi contract.json   ← T1
  models.py    (mới)     build_rf / build_xgb / build_lgbm · select_best_model           ← T3
  evaluate.py            giữ nguyên, thêm in kết quả theo từng lớp vào CSV              ← T6
  train_tree_models.py   gọi prepare + models
  train_lstm.py          đọc split.json, fit scaler trên train
  cross_architecture_test.py  gọi prepare.fit_transform với train = 3 kiến trúc
  select_features.py (mới)    top-K trên train                                         ← T2
  train_window.py   (mới)     Mirai so với lành tính, chấm theo cửa sổ                 ← T7
  export_model.py   (mới)     m2cgen → Python thuần + so khớp với LightGBM            ← T7
  shap_explain.py        giải thích mô hình cây tốt nhất                              ← T4, T5
  explain_alert.py  (mới)     SHAP cho từng cảnh báo                                  ← T4
tests/
  test_no_leak.py · test_same_split.py · test_parity.py
```

```mermaid
flowchart LR
  DL["data_loader.py<br/>đọc, gộp theo Hash"] --> PR["prepare.py<br/>split · fit_transform · transform"]
  PR --> SP[("split.json")]
  PR --> CT[("contract.json")]
  SP --> TT["train_tree_models.py"]
  SP --> TL["train_lstm.py"]
  SP --> TW["train_window.py"]
  PR --> TT
  PR --> TW
  MO["models.py<br/>build_* · select_best_model"] --> TT
  MO --> CA["cross_architecture_test.py"]
  PR --> CA
  TT --> CMP[("comparison.csv<br/>có split_id, n_test")]
  TL --> CMP
  CMP --> MO
  TW --> EX["export_model.py"]
  CT --> EX
  classDef file fill:#f3e8ff,stroke:#6b21a8,color:#0f172a
  class SP,CT,CMP file
```

**Thứ tự làm** (mỗi bước chỉ làm một loại thay đổi):

| Bước | Loại | Việc | Xong khi |
|---|---|---|---|
| 0 | Kiểm tra | Viết `test_no_leak.py` và `test_same_split.py` để ghi lại hành vi **hiện tại**. Hai test này sẽ **đỏ**, và đó là bằng chứng cho vấn đề #1 và #2 | Test chạy được, ghi lại số dòng bị rò rỉ |
| 1 | Cấu trúc | Đưa đường dẫn và `MODEL_FILES` vào `config.py`; `build_*` và `select_best_model` vào `models.py` (#3, #4, #5). Hành vi không đổi | Output của `train_tree_models.py` trước và sau giống hệt |
| 2 | Hành vi | `prepare.py`: chia theo Hash một lần, fit chỉ trên train (#1, #2). Số liệu **sẽ thay đổi**: báo cáo F1/MCC trước và sau | `test_no_leak.py`, `test_same_split.py` xanh |
| 3 | Hành vi | `train_lstm.py` đọc `split.json` và fit scaler trên train | Bảng so sánh có cùng `split_id` cho mọi mô hình |
| 4 | Mới | `select_features.py`, `train_window.py`, `export_model.py` + `test_parity.py` | Đủ T2 và T7 theo spec |

**Cố ý không làm ở đây:** chuyển sang class hay kiến trúc nhiều tầng; gộp `inspect_columns.py` hay `export_feature.py`; tách nhỏ `shap_explain.py`. Lý do và dấu hiệu để làm lại xem mục "Chưa cần sửa".

## Chưa đọc

- `visualize_results.py`: mới đọc tên hàm và các lệnh đọc file, chưa đọc thân hàm.
- `shap_explain.py`: đọc dòng 1–80 và các dòng gọi/đọc file, chưa đọc kỹ phần vẽ (dòng 100–260).
- `outputs/`, notebook: không có trong repo.
- Các bài 200Lab cần mua khóa mới đọc được (dpa-03, dpa-25): chỉ nêu tên bài, không tóm tắt nội dung. Khóa giá 149.000đ tại [trang khóa học](https://200lab.io/courses/nen-tang-ve-design-patterns-layered-architecture-hexagonal-va-clean-architecture); bài mở đầu dpa-00 miễn phí.

## Thuật ngữ phần này

| Thuật ngữ | Nghĩa | Ví dụ đời thường |
|---|---|---|
| **Tiền xử lý** | Làm sạch dữ liệu trước khi đưa vào mô hình: điền chỗ trống, bỏ cột vô dụng, chuẩn hóa | Sơ chế rau trước khi nấu |
| **Rò rỉ dữ liệu (leakage)** | Thông tin của tập test lọt vào lúc học, làm điểm cao giả | Xem trước đề thi |
| **Contract đặc trưng** | File ghi thứ tự cột, giá trị điền, nhãn để máy chủ và thiết bị biên cùng đọc | Công thức nấu chung cho hai bếp |
| **split.json** | Danh sách Hash thuộc train/val/test, mọi mô hình dùng chung | Mọi thí sinh thi cùng một đề |
| **Coupling** | Sửa một file thì phải sửa thêm bao nhiêu file khác | Rút một sợi dây kéo theo bao nhiêu sợi |
| **Phụ thuộc ngầm qua file** | File B đọc dữ liệu do A ghi ra mà không có dòng `import` nào nối hai file | Nhắn nhau qua tờ giấy dán tủ lạnh |
| **Extract Function** | Tách một đoạn code thành hàm có tên, gọi ở chỗ cũ, hành vi không đổi | Gom việc lặp lại thành một quy trình |
| **Characterization test** | Test ghi lại hành vi hiện tại, kể cả chỗ sai, trước khi refactor | Chụp ảnh hiện trường trước khi dọn |
