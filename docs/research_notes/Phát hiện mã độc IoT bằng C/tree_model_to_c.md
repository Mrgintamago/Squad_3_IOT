# Chuyển mô hình tổ hợp cây (LightGBM / XGBoost / sklearn RF) sang C để suy luận không cần thư viện, và đo độ trễ

Bối cảnh: LightGBM nhiều lớp (LGBMClassifier, 300 cây/vòng x ~7 lớp = ~2100 cây, max_depth 8, 1147 đặc trưng), trước hết chạy trên Windows + MinGW gcc, sau đó biên dịch chéo cho ARM/MIPS. Ngày tìm hiểu: 2026-10-11.

## Q1. m2cgen: hỗ trợ LightGBM nhiều lớp, LightGBM 4.x, vấn đề với mô hình lớn, API và chữ ký hàm C

### Ý chính
m2cgen hỗ trợ LightGBM nhiều lớp và sinh ra C, với chữ ký `void score(double * input, double * output)` và một hàm `softmax` viết sẵn trong file. Nhưng bản phát hành cuối là 0.10.0 (tháng 4/2022), CI chỉ thử tới LightGBM 3.3.x, và mô hình tổ hợp có thể gặp lỗi `RecursionError` của Python. Với mô hình ~2100 cây thì dùng được nhưng rủi ro và không còn được bảo trì.

### Dẫn chứng
- Bản mới nhất trên PyPI là m2cgen 0.10.0, ngày 26/4/2022. — [PyPI m2cgen](https://pypi.org/project/m2cgen/)
- Các ngôn ngữ hỗ trợ có C. Nhiều lớp chạy được với mô hình cây, random forest và boosting, và với mô hình cây thì đầu ra là vector xác suất của các lớp. Hỗ trợ các booster gbdt, dart, goss và rf của LightGBM. XGBoost hỗ trợ gbtree và gblinear. — [README m2cgen](https://github.com/BayesWitnesses/m2cgen)
- README dẫn phiên bản thư viện được hỗ trợ tới `requirements-test.txt`, tức các bản CI có thử, và nói các bản khác "có thể chạy nhưng chưa thử". — [README m2cgen](https://github.com/BayesWitnesses/m2cgen)
- Dependabot chỉ nâng phụ thuộc test LightGBM tới 3.3.5 (PR #569, 1/2023). Không có dấu hiệu LightGBM 4.x từng được thử. — [m2cgen issues tìm "lightgbm"](https://github.com/BayesWitnesses/m2cgen/issues?q=lightgbm)
- Các issue LightGBM còn mở: #594 (PR, 2/2025) "Add support for LightGBM's non-wrapped Booster", nghĩa là `lgb.Booster` thô chưa được hỗ trợ và phải truyền lớp bọc sklearn (LGBMClassifier); #385 "Improve support for missing values in LightGBM" (mở từ 4/2021); #524 "Accuracies totally different" (đang mở, 6/2022); #530 lỗi xuất categorical_feature (đã đóng). — [m2cgen issues](https://github.com/BayesWitnesses/m2cgen/issues?q=lightgbm)
- FAQ: lỗi `RecursionError` với mô hình tổ hợp sửa được bằng cách giảm số cây hoặc tăng `sys.setrecursionlimit`. m2cgen chỉ nhận đầu vào float64 (`double`). — [README m2cgen](https://github.com/BayesWitnesses/m2cgen)
- Trong ví dụ C sinh ra cho phân loại LightGBM, dòng include duy nhất là `#include <string.h>`, nhưng mã lại gọi `exp()` (nên phải thêm `<math.h>` / `-lm`). File có `void softmax(double *x, int size, double *result)` (trừ giá trị lớn nhất trước, ổn định số học) và `void score(double * input, double * output)`. Cuối hàm là `softmax((double[]){var1 + var2, var3 + var4, var5 + var6}, 3, var0); memcpy(output, var0, 3 * sizeof(double));`, tức cộng tổng các cây theo từng lớp rồi softmax, dùng compound literal của C99. — [ví dụ lightgbm.c do m2cgen sinh ra](https://raw.githubusercontent.com/BayesWitnesses/m2cgen/master/generated_code_examples/c/classification/lightgbm.c)
- Cách dùng trong Python: `m2c.export_to_<ngôn ngữ>(estimator)` trả về một chuỗi (README minh họa bằng `export_to_java`). — [README m2cgen](https://github.com/BayesWitnesses/m2cgen)

### Suy luận
- Cách dùng cho dự án: `code = m2cgen.export_to_c(clf)` với LGBMClassifier đã fit, nạp bằng joblib, rồi ghi chuỗi ra `model.c`. Đầu ra là 7 xác suất lớp (double) sau softmax.
- Mã sinh ra hoàn toàn là if/else viết thẳng, không có bảng dữ liệu. Với khoảng 2100 cây sâu 8 (mỗi cây tới ~255 nút trong), file nguồn sẽ cỡ hàng chục MB và có một hàm cực lớn. Thời gian biên dịch của GCC tăng nhanh hơn tuyến tính theo kích thước hàm (hành vi chung của GCC, xem nhóm báo lỗi kiểu GCC bug 66682). Biên dịch `-O2` sẽ lâu. Thử `-O1` trước, hoặc tách file.
- m2cgen 0.10.0 đọc mô hình qua JSON từ `booster.dump_model()`. Chưa kiểm chứng các trường JSON của LightGBM 4.x có làm nó hỏng không, nên phải thử: so `clf.predict_proba` với kết quả C trên từ 1000 dòng trở lên.

### Còn thiếu
- Chưa tìm thấy số liệu công bố về kích thước mã hay thời gian biên dịch của m2cgen cho mô hình hàng nghìn cây.
- Chưa có báo cáo xác nhận nào (tốt hay xấu) về việc m2cgen 0.10.0 chạy với LightGBM 4.x.

## Q2. Treelite + TL2cgen: tình trạng, xuất LightGBM/XGBoost/sklearn sang C, nhiều lớp

### Ý chính
Từ Treelite 4.0, chức năng sinh mã C nằm ở một gói riêng là TL2cgen. Treelite giờ chỉ nạp và lưu mô hình. Quy trình: nạp bằng `treelite.frontend.load_lightgbm_model("model.txt")` (hoặc `treelite.sklearn.import_model` / `from_xgboost`), rồi `tl2cgen.generate_c_code` / `export_lib` / `export_srcpkg`. Đây là lựa chọn được bảo trì tốt nhất, hỗ trợ toolchain gcc/clang/msvc và gói mã nguồn mang đi được.

### Dẫn chứng
- "Từ phiên bản 4.0, Treelite không còn hỗ trợ biên dịch mô hình cây thành mã C." Chức năng này chuyển sang TL2cgen, gói dùng Treelite làm thư viện mô hình và nhận mọi mô hình mà Treelite hỗ trợ. — [tài liệu TL2cgen](https://tl2cgen.readthedocs.io/en/latest/)
- API: `tl2cgen.generate_c_code(model, dirpath="./src")`; `tl2cgen.export_lib(model, toolchain="gcc", libpath="./predictor.so")`; `tl2cgen.export_srcpkg(model, toolchain="cmake", pkgpath="./archive.zip", libname="predictor")`; `tl2cgen.Predictor("./predictor.so").predict(tl2cgen.DMatrix(X))`. — [tài liệu TL2cgen](https://tl2cgen.readthedocs.io/en/latest/)
- `toolchain` nhận `gcc`, `clang` hoặc `msvc`. `params={"parallel_comp": 32}` tách hàm dự đoán thành N file nguồn để biên dịch song song. Đuôi thư viện là `.dll`, `.dylib` hoặc `.so` tùy hệ điều hành. Ví dụ trong hướng dẫn là mô hình XGBoost 3 lớp `multi:softprob`. — [hướng dẫn đầu tiên của TL2cgen](https://tl2cgen.readthedocs.io/en/latest/tutorials/first.html)
- Nạp mô hình: `treelite.frontend.load_lightgbm_model("lightgbm_model.txt")` cho LightGBM. `treelite.sklearn.import_model(clf)` hỗ trợ RandomForest, ExtraTrees, GradientBoosting, HistGradientBoosting và IsolationForest. XGBoost dùng `from_xgboost(bst)`, `load_xgboost_model("x.json")` hoặc `load_xgboost_model_legacy_binary`. — [hướng dẫn nạp mô hình Treelite](https://treelite.readthedocs.io/en/latest/tutorials/import.html)
- Triển khai sang máy khác: `export_srcpkg` tạo một file zip gồm `Makefile`, `<tên>.c`, `<tên>.h` và `recipe.json`. Máy đích cần trình biên dịch C99 và GNU Make hoặc NMake. Với trình biên dịch khác gcc/clang/MSVC thì tự viết Makefile. Liên kết bằng `gcc -o myprog myprog.c mymodel.so -I. -std=c99 -lm`. — [hướng dẫn triển khai TL2cgen](https://tl2cgen.readthedocs.io/en/latest/tutorials/deploy.html)
- Giao diện C trong hướng dẫn triển khai: `float predict(union Entry* data, int pred_margin);`, `size_t get_num_feature(void);`, `union Entry { int missing; float fvalue; };`. Đặt `missing = -1` để đánh dấu đặc trưng bị thiếu. — [hướng dẫn triển khai TL2cgen](https://tl2cgen.readthedocs.io/en/latest/tutorials/deploy.html)

### Suy luận
- Chữ ký trong hướng dẫn có vẻ là bản cũ hoặc rút gọn (trả về một số float). Với nhiều lớp, hàm `predict` sinh ra nhiều khả năng ghi vào một mảng đầu ra. Hãy kiểm tra file header sinh ra sau khi xuất.
- Mô hình LightGBM dạng sklearn cần `clf.booster_.save_model("model.txt")` trước thì Treelite mới nạp được.
- Biên dịch chéo cho ARM/MIPS: dùng `generate_c_code` hoặc `export_srcpkg`, rồi biên dịch mã C99 thuần bằng gcc chéo (ví dụ `arm-linux-gnueabihf-gcc`, `mipsel-linux-gnu-gcc`). Thiết bị không cần Python. `parallel_comp` cũng giúp rút ngắn thời gian biên dịch với mô hình ~2100 cây.
- `union Entry` dùng `float fvalue` trong giao diện đã ghi. Nếu ngưỡng được so ở float32 trong khi LightGBM dùng ngưỡng double, các dòng có giá trị đặc trưng nằm trong sai số làm tròn float quanh một ngưỡng có thể rẽ nhánh khác. Xem Q8.

### Còn thiếu
- Các trang tài liệu không ghi số phiên bản hiện tại của TL2cgen hay Treelite, chữ ký `predict` chính xác cho nhiều lớp, hay kiểu ngưỡng/lá của mô hình nạp từ LightGBM (float32 hay float64).
- Chưa tìm thấy benchmark độ trễ Treelite/TL2cgen trên ARM.

## Q3. lleaves (trình biên dịch LLVM cho LightGBM)

### Ý chính
lleaves biên dịch mô hình văn bản của LightGBM bằng LLVM. Nó tuyên bố dự đoán nhanh hơn LightGBM ≥10 lần và nhanh nhất trong benchmark của chính nó so với ONNX Runtime và Treelite. Hỗ trợ nhiều lớp (softmax an toàn từ bản 1.2.2) và chế độ float32, và từ 1.3.0 cho chọn CPU đích. Nhưng nó chỉ chạy trên Linux/macOS, gói Python lưu đệm file đối tượng ELF/Mach-O gốc, và không có tài liệu về biên dịch chéo theo target triple, nên không hợp với Windows/MinGW và MIPS.

### Dẫn chứng
- Tuyên bố: dự đoán nhanh hơn "≥10 lần". Ví dụ taxi NYC: 12,77 s (LightGBM) so với 0,90 s (lleaves). — [README lleaves](https://github.com/siboehm/lleaves)
- Độ trễ theo batch trên dữ liệu taxi NYC (LightGBM / ONNX Runtime / Treelite / lleaves): batch 1: 52,31 / 11,00 / 28,03 / 9,61 µs; batch 10: 84,46 / 36,74 / 40,81 / 14,06 µs; batch 100: 441,15 / 190,87 / 94,14 / 31,88 µs. MTPL2 với 10 nghìn dòng: 95,14 / 38,83 / 38,15 / 5,90 ms. Phần cứng: Intel i7-4770, lấy giá trị nhỏ nhất qua 20.000 lần chạy. — [README lleaves](https://github.com/siboehm/lleaves)
- Cài đặt "chỉ Linux và MacOS". `compile(cache=path)` lưu "một file ELF (Linux) / Mach-O (macOS)". Có thể liên kết file này từ C (xem `benchmarks/c_bench/`), nhưng "chữ ký hàm có thể thay đổi giữa các phiên bản lớn". — [README lleaves](https://github.com/siboehm/lleaves)
- Tùy chọn của `compile()`: `cache`, `fblocksize` (mặc định 34; khi dự đoán từng dòng thì đặt bằng `num_trees()`), `finline`, `fcodemodel` ("small" có thể segfault với rừng rất lớn), `target_cpu` / `target_cpu_features` (mặc định theo máy chủ), `raw_score`, `use_fp64`, `froot_func_name` (điểm vào mặc định là `forest_root`). Không có tùy chọn target triple trong tài liệu. `num_model_per_iteration()` trả về số lớp với mô hình nhiều lớp. — [tài liệu lleaves](https://lleaves.readthedocs.io/en/latest/)
- Ghi chú phát hành: 1.3.0 thêm chọn CPU/tính năng đích; 1.2.2 thêm softmax an toàn cho nhiều lớp; 1.2.1 thêm chế độ float32; 1.1.0 hỗ trợ random forest; 1.0.0 cho giao diện C ghi đè mảng kết quả; 0.2.7 sửa xử lý NaN trước `fptosi` và dự đoán categorical có NaN trên ARM. — [các bản phát hành lleaves](https://github.com/siboehm/lleaves/releases)
- Mục tiêu thiết kế: "hành vi đúng duy nhất là lleaves cư xử y hệt LightGBM". — [tài liệu phát triển lleaves](https://lleaves.readthedocs.io/en/latest/development.html)

### Suy luận
- lleaves là mốc tham chiếu tốt cho độ trễ phía Python (chạy dưới WSL/Linux), không phải đường triển khai cho MinGW hay MIPS. Về lý thuyết có thể xuất LLVM IR cho target khác, nhưng đó không phải quy trình được hỗ trợ và có tài liệu.
- Benchmark cho thấy độ trễ khi dự đoán một dòng chủ yếu là chi phí gọi hàm của LightGBM (52 µs). Mã đã biên dịch chỉ còn ~10 µs cho một dòng trên CPU máy bàn.

### Còn thiếu
- Trang phát hành không ghi năm. Ngày của bản 1.3.0 (có lẽ từ 12/2024 trở đi) chưa xác nhận.
- Chưa tìm thấy bài blog gốc của tác giả lleaves, và không có benchmark ARM.

## Q4. emlearn (vi điều khiển)

### Ý chính
emlearn nhắm tới vi điều khiển (MCU) và hỗ trợ cây của scikit-learn (DecisionTree, RandomForest, ExtraTrees), không hỗ trợ LightGBM hay XGBoost. Nó cho suy luận dạng viết thẳng (if/else, không phụ thuộc header) hoặc dạng nạp được (cấu trúc dữ liệu `EmlTrees`), mặc định đặc trưng kiểu int16, và có lá lượng tử hóa. Hợp làm mô hình RF dự phòng trên thiết bị rất nhỏ.

### Dẫn chứng
- Hỗ trợ cây gồm RandomForest, ExtraTrees và DecisionTree của sklearn. Không nhắc tới LightGBM và XGBoost. — [README emlearn](https://github.com/emlearn/emlearn); [tài liệu cây của emlearn](https://emlearn.readthedocs.io/en/latest/tree_based_models.html)
- API: `cmodel = emlearn.convert(estimator, method='inline')`; `cmodel.save(file='sonar.h', name='sonar')`. Trong C: `sonar_predict(values, length)` hoặc `eml_trees_predict(&sonar, ...)`. — [README emlearn](https://github.com/emlearn/emlearn)
- Tuyên bố về dung lượng: "từ 2kB FLASH", khoảng 50 byte RAM. Không có số liệu cho từng mô hình. — [README emlearn](https://github.com/emlearn/emlearn)
- Đặc trưng mặc định là `int16_t`, với "hiệu năng gần như y hệt" float32. Dữ liệu phải được co giãn về khoảng của int16. Chế độ viết thẳng cũng hỗ trợ float, int32 và int8 qua `dtype`. Lá dùng bỏ phiếu cứng (`leaf_bits=0`) hoặc bỏ phiếu mềm (`leaf_bits` 3–8), và các lá giống nhau được gộp. `include_proba=False` giảm kích thước mã. — [tài liệu cây của emlearn](https://emlearn.readthedocs.io/en/latest/tree_based_models.html)

### Suy luận
- Với 1147 đặc trưng, co giãn về int16 cần min/max của từng đặc trưng, và phải tái tạo đúng trên thiết bị. RF bằng emlearn sẽ là một mô hình cơ sở thứ hai, nhẹ hơn, không phải bản chuyển đổi của mô hình LightGBM.

### Còn thiếu
- Các trang đã đọc không có số phiên bản hay số liệu cụ thể về kích thước/độ trễ cho một mô hình nào.

## Q5. `convert_model` có sẵn trong LightGBM (task=convert_model, convert_model_language=cpp)

### Ý chính
Chỉ dùng được qua CLI (không có trong gói Python), và mã C++ sinh ra không đứng độc lập được. Nó định nghĩa `LightGBM::GBDT::PredictRaw` v.v. và include các header nội bộ của LightGBM, nên phải biên dịch chung với chính LightGBM. Không hợp cho C không phụ thuộc thư viện trên thiết bị IoT.

### Dẫn chứng
- `task`, `convert_model_language` và `convert_model`: "chỉ dùng được trong bản CLI". — [Tham số LightGBM](https://lightgbm.readthedocs.io/en/latest/Parameters.html)
- Mã sinh ra include `"gbdt.h"`, `<LightGBM/utils/common.h>`, `<LightGBM/objective_function.h>`, `<LightGBM/metric.h>` và `<LightGBM/prediction_early_stop.h>`. Nó mở `namespace LightGBM {` và định nghĩa `void GBDT::PredictRaw(const double* features, double *output, const PredictionEarlyStopInstance* early_stop) const`, `GBDT::Predict` và `GBDT::PredictLeafIndex`, bọc trong `USE_HARD_CODE`. — [LightGBM src/boosting/gbdt_model_text.cpp](https://raw.githubusercontent.com/microsoft/LightGBM/master/src/boosting/gbdt_model_text.cpp)
- Tên file đầu ra mặc định là `gbdt_prediction.cpp` (thấy trong cấu hình công cụ Galaxy). — [changeset Galaxy toolshed](https://toolshed.g2.bx.psu.edu/repos/bgruening/sklearn_nn_classifier/rev/aa83e7e3c398)
- Phương án bên thứ ba: `lgbm-to-code` (PyPI, các bản năm 2024) chuyển sang câu lệnh điều kiện Python, C++ hoặc JavaScript. — [lgbm-to-code PyPI](https://pypi.org/project/lgbm-to-code)

### Suy luận
- Có thể tự bóc phần thân `if/else` của từng cây (sinh bởi `Tree::ToIfElse`), nhưng thực chất là tự viết bộ sinh mã. Cách ở Q6 gọn hơn.

### Còn thiếu
- Chưa kiểm tra riêng các hàm theo từng cây có biên dịch được bằng C thuần không.

## Q6. Tự viết bộ tính bằng C từ mô hình văn bản của LightGBM (`model_to_string` / `save_model`)

### Ý chính
Làm được và hoàn toàn không phụ thuộc thư viện. Đọc (ngoại tuyến, bằng Python) các mảng của từng cây trong mô hình văn bản (`split_feature`, `threshold`, `decision_type`, `left_child`, `right_child`, `leaf_value`) thành mảng C tĩnh, rồi tính bằng vòng lặp. Phải tái tạo chính xác ngữ nghĩa `NumericalDecision` của LightGBM.

### Dẫn chứng
- Các bit của `decision_type`: bit 0 = categorical (`kCategoricalMask 1`), bit 1 = mặc định rẽ trái (`kDefaultLeftMask 2`), bit 2–3 = kiểu giá trị thiếu (`(decision_type >> 2) & 3`). — [LightGBM include/LightGBM/tree.h](https://raw.githubusercontent.com/microsoft/LightGBM/master/include/LightGBM/tree.h)
- `NumericalDecision`: nếu `isnan(fval)` và kiểu giá trị thiếu không phải NaN thì `fval = 0`. Nếu (kiểu thiếu là Zero và |fval| ≤ kZeroThreshold) hoặc (kiểu thiếu là NaN và isnan(fval)) thì đi theo hướng mặc định (trái nếu bit mặc định rẽ trái được bật). Ngược lại thì rẽ trái nếu `fval <= threshold`. Ngưỡng lưu dưới dạng `std::vector<double>`. — [LightGBM tree.h](https://raw.githubusercontent.com/microsoft/LightGBM/master/include/LightGBM/tree.h)

### Suy luận
- Dùng mảng dữ liệu (thay vì if/else viết thẳng) giữ thời gian biên dịch gần như bằng 0 và kích thước file đoán trước được. Mỗi nút trong cần 2B chỉ số đặc trưng + 8B ngưỡng double + 1B kiểu + 2x2B nút con (int16 đủ cho ≤255 nút). Tức khoảng 15 B/nút, nên ~2100 cây x ~255 nút ≈ 8 MB trong trường hợp xấu nhất. Dùng ngưỡng và lá kiểu float thì nhỏ hơn, đổi lại có rủi ro lệch kết quả như Q8. Kích thước thật nhỏ hơn: max_depth 8 không có nghĩa cây đầy đủ, và `num_leaves` giới hạn số lá (mặc định 31).
- Bố cục nhiều lớp: các cây xen kẽ theo lớp (cây i thuộc lớp i % num_class). Cộng theo từng lớp, rồi softmax. Phần đầu của mô hình văn bản cho `num_class` và `num_tree_per_iteration`.
- Quy ước chỉ số nút con trong mô hình văn bản LightGBM: nút con âm = lá `~child` (phép NOT từng bit). Kiểm tra lại với tree.h trước khi dựa vào.

### Còn thiếu
- Chưa đọc đặc tả chính thức của định dạng mô hình văn bản. Cách mã hóa lá và thứ tự cây ở trên lấy từ hiểu biết chung về tree.h, cần kiểm chứng bằng cách so với dự đoán của Python.

## Q7. Benchmark đã công bố: độ trễ (Python so với C đã biên dịch), kích thước file, ARM

### Ý chính
Số liệu theo từng dòng cụ thể duy nhất tôi tìm được là benchmark x86 trên máy bàn của lleaves: LightGBM Python ~52 µs/dòng so với mã đã biên dịch ~10–28 µs/dòng, khoảng cách càng lớn khi batch lớn hơn. Không tìm thấy benchmark độ trễ hay kích thước file trên ARM/MIPS cho Treelite, TL2cgen hay m2cgen. Dự án phải tự đo.

### Dẫn chứng
- Bảng taxi NYC và MTPL2 của lleaves (xem Q3), đo trên i7-4770, lấy giá trị nhỏ nhất qua 20 nghìn lần chạy. — [README lleaves](https://github.com/siboehm/lleaves)
- emlearn: "từ 2kB FLASH", ~50 B RAM (tuyên bố chung). — [README emlearn](https://github.com/emlearn/emlearn)
- Đo trên Windows: dùng `QueryPerformanceCounter`/`QueryPerformanceFrequency` để có độ phân giải ≤1 µs. Nhân số tick với 1.000.000 trước khi chia cho tần số. Mỗi lần gọi QPC tốn hàng chục tới hàng trăm chu kỳ trên hệ thống dùng TSC, hoặc ~0,8–1,0 µs với bộ đếm của nền tảng. Độ chính xác = max(độ phân giải, thời gian truy cập). — [Microsoft Learn: Acquiring high-resolution time stamps](https://learn.microsoft.com/en-us/windows/win32/sysinfo/acquiring-high-resolution-time-stamps)
- Trên các bo mạch cỡ Raspberry Pi, giảm xung do nhiệt và dao động lớn có thể làm sai lệch benchmark. — [Diễn đàn Apache TVM](https://discuss.tvm.apache.org/t/unable-to-reproduce-benchmark-results-on-raspberry-pi-3b/672)

### Suy luận
- Quy trình đo khuyến nghị:
  1. Dùng cùng N dòng test (ví dụ 10 nghìn) cho mọi phương án.
  2. Chạy vài vòng khởi động trước.
  3. Đo thời gian từng dòng (QPC trên Windows, `clock_gettime(CLOCK_MONOTONIC)` trên Linux/ARM), hoặc đo một vòng lặp R lần mỗi dòng khi thời gian một dòng gần bằng độ phân giải của bộ đếm.
  4. Báo cáo trung vị, p95, p99 và trung bình µs/dòng.
  5. Đo riêng thông lượng theo batch (dòng/giây).
  6. Mốc Python: `clf.predict_proba(X[i:i+1])` từng dòng với `time.perf_counter_ns`, cộng `predict_proba(X)` theo batch.
  7. Báo cáo kích thước file (`size` / kích thước `.text` + `.rodata`), thời gian biên dịch, và RSS đỉnh của tiến trình.
  8. Tránh để trình biên dịch xóa mã "vô dụng" bằng cách cộng dồn đầu ra vào một biến volatile.
- Dự kiến chi phí mỗi dòng của Python lớn (hàng chục µs) so với C đã biên dịch (~µs). Trình bày mức tăng tốc theo độ trễ một dòng, vì phát hiện trên IoT diễn ra theo từng luồng hoặc từng mẫu.

### Còn thiếu
- Không có benchmark Treelite/TL2cgen/m2cgen công bố trên ARM hay MIPS, và không có so sánh kích thước file giữa các công cụ.
- Phiên này chưa tìm được số liệu trong bài gốc của Treelite.

## Q8. Bẫy: float so với double, lệch số học, NaN/giá trị thiếu, softmax nhiều lớp

### Ý chính
Phần lớn chỗ lệch giữa C và Python đến từ bốn nguyên nhân: ngưỡng hoặc đầu vào float32 so với ngưỡng double của LightGBM; không tái tạo logic hướng mặc định cho NaN/số 0 coi là thiếu; thứ tự cây hoặc cách cộng tổng khi nhiều lớp; và tràn số trong softmax. Kiểm chứng bằng tỷ lệ trùng argmax và max |Δxác suất| trên toàn bộ tập test.

### Dẫn chứng
- Ngưỡng của LightGBM là `double`. Phép so là `fval <= threshold`. NaN được đổi thành 0 trừ khi kiểu giá trị thiếu là NaN, và giá trị thiếu kiểu Zero/NaN đi theo hướng mặc định. — [LightGBM tree.h](https://raw.githubusercontent.com/microsoft/LightGBM/master/include/LightGBM/tree.h)
- LightGBM mặc định xử lý giá trị thiếu (`use_missing=true`) và coi NaN là thiếu. Với `zero_as_missing=true`, cả số 0 và NaN đều bị coi là thiếu. — [LightGBM Advanced Topics](https://lightgbm.readthedocs.io/en/latest/Advanced-Topics.html)
- Giao diện C của TL2cgen dùng `float fvalue`, với `missing = -1` để đánh dấu giá trị thiếu. — [Triển khai TL2cgen](https://tl2cgen.readthedocs.io/en/latest/tutorials/deploy.html)
- m2cgen chỉ nhận đầu vào float64 và còn một issue mở, "Improve support for missing values in LightGBM" (#385). — [README m2cgen](https://github.com/BayesWitnesses/m2cgen); [m2cgen issues](https://github.com/BayesWitnesses/m2cgen/issues?q=lightgbm)
- lleaves có chế độ `use_fp64` và float32, thêm "softmax an toàn cho nhiều lớp" ở 1.2.2, và sửa lỗi hành vi không xác định với NaN cùng lỗi NaN categorical trên ARM ở 0.2.7. — [tài liệu lleaves](https://lleaves.readthedocs.io/en/latest/); [các bản phát hành lleaves](https://github.com/siboehm/lleaves/releases)
- Softmax của m2cgen trừ giá trị lớn nhất trước khi `exp` (ổn định số học). — [ví dụ lightgbm.c của m2cgen](https://raw.githubusercontent.com/BayesWitnesses/m2cgen/master/generated_code_examples/c/classification/lightgbm.c)

### Suy luận
- Trên PC, giữ ngưỡng double và cộng dồn bằng double. Trên MCU hoặc MIPS không có FPU, có thể cân nhắc float32, nhưng phải đo tỷ lệ trùng argmax.
- Nếu phần trích đặc trưng bằng C sinh ra NaN hoặc Inf (ví dụ chia cho 0 khi tính tỷ lệ), mô hình C phải tái tạo luật NaN của LightGBM, và bộ trích đặc trưng C phải xử lý NaN/Inf giống Python. Inf so sánh với `<=` bình thường.
- `predict_proba` của Python áp softmax lên tổng thô của từng lớp. Nếu chỉ cần nhãn lớp thì argmax trên tổng thô là đủ, có thể bỏ softmax (bớt được `exp`, không cần `libm`).
- MinGW: liên kết với `-lm`. File sinh ra dạng viết thẳng rất lớn có thể cần `-O1` hoặc tách nhỏ để bộ nhớ khi biên dịch ở mức chấp nhận được.

### Còn thiếu
- Không có nguồn nào định lượng ngưỡng float32 làm đổi dự đoán thường xuyên tới mức nào với mô hình LightGBM thật.
