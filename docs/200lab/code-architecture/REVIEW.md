# Review kiến trúc code: Squad_3_IOC

Thước đo: khóa 200Lab [Nền tảng về Design Patterns, Layered Architecture, Hexagonal và Clean Architecture](https://200lab.io/courses/nen-tang-ve-design-patterns-layered-architecture-hexagonal-va-clean-architecture), kết hợp skill 200Lab `code-architecture-review` v2 · 2026-10-19
Phạm vi: `src/*.py` (13 file, 2.045 dòng) @ `b1af54e`. Câu hỏi của bạn: "cải thiện repo theo hướng C/C++/C#, chạy trên thiết bị IoT giả lập".

## Kết luận

Muốn đưa mô hình sang C thì trước hết phải sửa một chỗ: **các bước tiền xử lý đang được viết ở 3 nơi, và 3 bản đã làm khác nhau**. Ngoài ra, không có file nào lưu lại thứ tự cột và giá trị dùng để điền chỗ trống. Chương trình C phải tạo ra đúng vector đặc trưng mà mô hình đã học, nhưng hiện chưa có nguồn nào để nó lấy thông tin đó. Nếu làm tiếp mà chưa sửa, C và Python sẽ cho ra kết quả khác nhau mà không có lỗi nào báo ra.

Các phần còn lại (file dài, vẽ biểu đồ) chưa cần đụng tới.

**Lưu ý về bằng chứng:** repo mới có 1 commit, nên không có lịch sử sửa đổi để biết chỗ nào hay phải sửa. Tôi dùng **thay đổi sắp tới** làm thước đo: (a) thêm mô hình chấm theo cửa sổ, (b) xuất mô hình sang C.

## Các vấn đề tìm thấy

| # | Mức độ | Vấn đề | Bằng chứng | Thay đổi sắp tới sẽ tốn thêm việc gì | Bài học | Bước nhỏ nhất |
|---|---|---|---|---|---|---|
| 1 | **critical** | Tiền xử lý viết 3 lần và 3 bản đã khác nhau | `data_loader.py:load_tabular_dataset` điền NaN bằng trung bình tính trên **toàn bộ dữ liệu, trước khi chia** (rò rỉ dữ liệu test), sau đó `preprocess.py:prepare_features_labels` lại `fillna(0)`. `cross_architecture_test.py:build_train_test_by_architecture` tính trung bình **chỉ trên tập train** (cách đúng). `train_lstm.py:sequences_to_arrays` fit `StandardScaler` **trước** `train_test_split` | Mô hình theo cửa sổ sẽ thành bản thứ 4. Chương trình C sẽ thành bản thứ 5, mà lại viết bằng ngôn ngữ khác nên không so được bằng mắt | own (bài [Service Layer và use case](https://learn.200lab.io/courses/nen-tang-ve-design-patterns-layered-architecture-hexagonal-va-clean-architecture/lessons/dpa-25) bàn đúng chuyện này nhưng bạn chưa mở được bài) | Viết 1 hàm `fit_transform(train) -> (X, contract)` / `transform(df, contract)` dùng chung cho mọi nơi. `contract` gồm thứ tự cột, giá trị điền chỗ trống và danh sách nhãn |
| 2 | **high** | Các bước nối với nhau qua tên file viết tay, không qua `import`, nên khi đổi thì không có lỗi nào báo ra | Đường dẫn `f"{cfg.RESULTS_DIR}/X_test_tabular.parquet"` được viết lại ở 4 file: `select_and_test_attack.py:53`, `shap_explain.py:280`, `feature_importance_analysis.py:107`, `export_feature.py:46` | Khi có X_test theo cửa sổ thì phải sửa 4 file, sót một file vẫn chạy bình thường nhưng đọc nhầm dữ liệu cũ | [Dependency: A dùng B thì khi B đổi, file nào phải sửa theo](https://learn.200lab.io/courses/nen-tang-ve-design-patterns-layered-architecture-hexagonal-va-clean-architecture/lessons/dpa-02) (200Lab) | Đưa các đường dẫn vào `config.py` (ví dụ `cfg.X_TEST_PATH`), mỗi đường dẫn khai báo đúng 1 chỗ |
| 3 | **high** | Tên file mô hình khai báo 2 lần, chính code còn có comment nhắc phải khớp | `select_and_test_attack.py:TREE_MODEL_FILES` có comment "phải khớp CHÍNH XÁC với tên file train_tree_models.py đã lưu" | Thêm mô hình theo cửa sổ hoặc file C xuất ra thì phải nhớ sửa cả 2 chỗ | dpa-02 (200Lab) | Đưa `TREE_MODEL_FILES` vào `config.py`. `train_tree_models.py` lưu file theo đúng dict này |
| 4 | medium | Các script phân tích import từ một script khác chứ không từ module dùng chung | `shap_explain.py:30` và `feature_importance_analysis.py:18` import `TREE_MODEL_FILES` và `select_best_model` từ `select_and_test_attack` | Sửa phần kiểm thử Mirai có thể làm hỏng luôn SHAP | [Coupling và cohesion](https://learn.200lab.io/courses/nen-tang-ve-design-patterns-layered-architecture-hexagonal-va-clean-architecture/lessons/dpa-03) (chưa mở được bài, nhận định là của tôi) | Chuyển cùng lúc với vấn đề #3: hai thứ này vào `config.py` hoặc `evaluate.py` |

Lỗi gặp trên đường review, không thuộc phần cấu trúc (own):
- `config.py:41` khai báo `ARCHITECTURES = ["ARM","MIPS","MIPSEL","x86"]`, nhưng thư mục thật là `dataset/arm`, `mips`, `mipsel`, `x86` (chữ thường). Chạy trên Linux hoặc trong WSL sẽ không tìm thấy file. Sửa bằng `.lower()` trong `get_arch_paths`.

## Chưa cần sửa

- `shap_explain.py` (293 dòng) và `visualize_results.py` (189 dòng) dài, nhưng chỉ dùng để vẽ hình và không có thay đổi sắp tới nào đụng vào. Khi nào phải thêm biểu đồ cho mô hình theo cửa sổ thì xem lại.
- `inspect_columns.py` và `export_feature.py` là công cụ chạy một lần. Không cần gộp.
- Chưa cần thêm interface, lớp trừu tượng hay chia tầng. Repo do một người viết, chỉ có một loại việc là pipeline ML, nên chia thư mục theo chức năng là đủ (bảng "Fit to the codebase" của skill).

## Những điều phải luôn đúng

| Điều phải luôn đúng | Test kiểm tra hiện có |
|---|---|
| Dữ liệu test không được dùng khi fit (điền NaN, loại cột hằng số, scaler) | **chưa có** |
| C và Python cho cùng nhãn trên cùng một hàng (sai số xác suất ≤ 1e-5) | **chưa có**, cần viết trước khi xuất mô hình sang C |
| Không có mẫu nào cùng Hash nằm ở cả tập train lẫn tập test | **chưa có** |

## Chưa đọc

- `outputs/`, `README.md`, notebook (nếu có): không thuộc phạm vi cấu trúc code.
- Các bài 200Lab cần mua khóa mới đọc được (dpa-03, dpa-25, dpa-04): chỉ nêu tên bài, không tóm tắt nội dung.

## Thuật ngữ phần này

| Thuật ngữ | Nghĩa | Ví dụ đời thường |
|---|---|---|
| **Tiền xử lý** | Các bước làm sạch dữ liệu trước khi đưa vào mô hình: điền chỗ trống, bỏ cột vô dụng, chuẩn hóa | Sơ chế rau trước khi nấu |
| **Rò rỉ dữ liệu (leakage)** | Thông tin của tập test lọt vào lúc học, làm điểm cao giả | Xem trước đề thi |
| **Contract đặc trưng** | File ghi thứ tự cột, giá trị điền chỗ trống và danh sách nhãn, để Python và C cùng đọc | Công thức nấu ăn chung cho hai bếp |
| **Coupling** | Sửa một file thì phải sửa thêm bao nhiêu file khác | Rút một sợi dây thì kéo theo bao nhiêu sợi khác |
| **Phụ thuộc ngầm qua file** | File B đọc file dữ liệu do A ghi ra, mà không có dòng `import` nào nối hai file | Hai người nhắn nhau qua tờ giấy dán tủ lạnh |

---
200Lab cung cấp kiến thức và hướng dẫn; việc áp dụng vào dự án cụ thể do bạn tự quyết định và chịu trách nhiệm.
