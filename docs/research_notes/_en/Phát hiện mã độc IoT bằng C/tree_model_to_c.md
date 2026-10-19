# Converting tree-ensemble models (LightGBM / XGBoost / sklearn RF) to C for dependency-free inference, and measuring latency

Context: LightGBM multiclass (LGBMClassifier, 300 trees/iteration x ~7 classes = ~2100 trees, max_depth 8, 1147 features), Windows + MinGW gcc first, later ARM/MIPS cross-compile. Research date: 2026-10-11.

## Q1. m2cgen: LightGBM multiclass support, LightGBM 4.x, large-model issues, API and C signature

### Takeaway
m2cgen supports LightGBM multiclass and emits C, with the signature `void score(double * input, double * output)` and an inline `softmax`. But the last release is 0.10.0 (April 2022), CI was only tested up to LightGBM 3.3.x, and ensembles can hit Python `RecursionError`. For a ~2100-tree model it is usable but risky and unmaintained.

### Cited Findings
- The latest PyPI release is m2cgen 0.10.0, dated 26 April 2022. — [PyPI m2cgen](https://pypi.org/project/m2cgen/)
- The supported languages include C. Multiclass works for tree, random-forest and boosting models, and the output is a vector of class probabilities for tree-based models. LightGBM boosters gbdt, dart, goss and rf are supported. XGBoost supports gbtree and gblinear. — [m2cgen README](https://github.com/BayesWitnesses/m2cgen)
- The README links supported library versions to `requirements-test.txt`, which is what CI tests, and says other versions "may work but are untested". — [m2cgen README](https://github.com/BayesWitnesses/m2cgen)
- Dependabot bumped the LightGBM test dependency no further than 3.3.5 (PR #569, Jan 2023). There is no evidence of LightGBM 4.x being tested. — [m2cgen issues search "lightgbm"](https://github.com/BayesWitnesses/m2cgen/issues?q=lightgbm)
- Open LightGBM-related issues: #594 (PR, Feb 2025) "Add support for LightGBM's non-wrapped Booster", which means a raw `lgb.Booster` is not supported and you must pass the sklearn wrapper (LGBMClassifier); #385 "Improve support for missing values in LightGBM" (open since Apr 2021); #524 "Accuracies totally different" (open, Jun 2022); #530 categorical_feature export failure (closed). — [m2cgen issues](https://github.com/BayesWitnesses/m2cgen/issues?q=lightgbm)
- FAQ: a `RecursionError` with ensemble models can be fixed by reducing the number of estimators or by raising `sys.setrecursionlimit`. m2cgen works only with float64 (`double`) input. — [m2cgen README](https://github.com/BayesWitnesses/m2cgen)
- In the generated C example for LightGBM classification, the only include is `#include <string.h>`, but the code calls `exp()` (so you must add `<math.h>` / `-lm`). It contains `void softmax(double *x, int size, double *result)` (max-subtracted, numerically stable) and `void score(double * input, double * output)`. It ends with `softmax((double[]){var1 + var2, var3 + var4, var5 + var6}, 3, var0); memcpy(output, var0, 3 * sizeof(double));`, i.e. per-class tree sums followed by softmax, using C99 compound literals. — [m2cgen generated example lightgbm.c](https://raw.githubusercontent.com/BayesWitnesses/m2cgen/master/generated_code_examples/c/classification/lightgbm.c)
- Python usage pattern: `m2c.export_to_<lang>(estimator)` returns a string (the README shows `export_to_java`). — [m2cgen README](https://github.com/BayesWitnesses/m2cgen)

### Inferences
- Usage for this project: `code = m2cgen.export_to_c(clf)` with the fitted LGBMClassifier loaded via joblib, then write the string to `model.c`. The output is 7 class probabilities (double) after softmax.
- The code is fully inline if/else with no data tables. For about 2100 trees of depth 8 (up to ~255 internal nodes each), expect a source file of tens of MB and one very large function. GCC compile time grows superlinearly with function size (general GCC behaviour, see the GCC bug 66682 class of reports). Expect long `-O2` compile times. Try `-O1` first, or split the file.
- m2cgen 0.10.0 parses the model via `booster.dump_model()` JSON. Whether LightGBM 4.x JSON fields break it is unverified, so test it: compare `clf.predict_proba` against the C output on 1000+ rows.

### Gaps
- I found no published numbers on m2cgen code size or compile time for models with thousands of trees.
- I found no confirmed report (positive or negative) of m2cgen 0.10.0 working with LightGBM 4.x.

## Q2. Treelite + TL2cgen: status, exporting LightGBM/XGBoost/sklearn to C, multiclass

### Takeaway
Since Treelite 4.0, C code generation lives in a separate package, TL2cgen. Treelite now only loads and stores models. The workflow is: load with `treelite.frontend.load_lightgbm_model("model.txt")` (or `treelite.sklearn.import_model` / `from_xgboost`), then `tl2cgen.generate_c_code` / `export_lib` / `export_srcpkg`. This is the best-maintained option, and it supports the gcc/clang/msvc toolchains and portable source packages.

### Cited Findings
- "Starting from 4.0 version, Treelite no longer supports compiling tree models into C code." That functionality moved to TL2cgen, which uses Treelite as its model library and accepts any model Treelite supports. — [TL2cgen docs](https://tl2cgen.readthedocs.io/en/latest/)
- API: `tl2cgen.generate_c_code(model, dirpath="./src")`; `tl2cgen.export_lib(model, toolchain="gcc", libpath="./predictor.so")`; `tl2cgen.export_srcpkg(model, toolchain="cmake", pkgpath="./archive.zip", libname="predictor")`; `tl2cgen.Predictor("./predictor.so").predict(tl2cgen.DMatrix(X))`. — [TL2cgen docs](https://tl2cgen.readthedocs.io/en/latest/)
- `toolchain` accepts `gcc`, `clang` or `msvc`. `params={"parallel_comp": 32}` splits the prediction function into N source files that compile in parallel. The library extension is `.dll`, `.dylib` or `.so` depending on the OS. The tutorial example is a 3-class XGBoost `multi:softprob` model. — [TL2cgen first tutorial](https://tl2cgen.readthedocs.io/en/latest/tutorials/first.html)
- Model import: `treelite.frontend.load_lightgbm_model("lightgbm_model.txt")` for LightGBM. `treelite.sklearn.import_model(clf)` covers RandomForest, ExtraTrees, GradientBoosting, HistGradientBoosting and IsolationForest. XGBoost uses `from_xgboost(bst)`, `load_xgboost_model("x.json")` or `load_xgboost_model_legacy_binary`. — [Treelite import tutorial](https://treelite.readthedocs.io/en/latest/tutorials/import.html)
- Deploying to another machine: `export_srcpkg` produces a zip containing a `Makefile`, `<name>.c`, `<name>.h` and `recipe.json`. The target needs a C99 compiler and GNU Make or NMake. For compilers other than gcc/clang/MSVC you write your own Makefile. Link with `gcc -o myprog myprog.c mymodel.so -I. -std=c99 -lm`. — [TL2cgen deploy tutorial](https://tl2cgen.readthedocs.io/en/latest/tutorials/deploy.html)
- C interface shown in the deploy tutorial: `float predict(union Entry* data, int pred_margin);`, `size_t get_num_feature(void);`, `union Entry { int missing; float fvalue; };`. Set `missing = -1` to mark a feature missing. — [TL2cgen deploy tutorial](https://tl2cgen.readthedocs.io/en/latest/tutorials/deploy.html)

### Inferences
- The tutorial's signature appears to be an older or simplified one (it returns a single float). For multiclass the generated `predict` probably writes into an output array. Check the generated header after export.
- A LightGBM sklearn model needs `clf.booster_.save_model("model.txt")` before Treelite can load it.
- Cross-compiling for ARM/MIPS: use `generate_c_code` or `export_srcpkg`, then compile the plain C99 sources with the cross gcc (e.g. `arm-linux-gnueabihf-gcc`, `mipsel-linux-gnu-gcc`). That needs no Python on the device. `parallel_comp` also helps with compile time on a ~2100-tree model.
- `union Entry` uses `float fvalue` in the documented interface. If thresholds are compared in float32 while LightGBM uses double thresholds, rows whose feature value lies within float rounding of a threshold can take a different branch. See Q8.

### Gaps
- The documented pages did not state the current TL2cgen or Treelite version numbers, the exact multiclass `predict` signature, or the threshold/leaf types for models imported from LightGBM (float32 vs float64).
- I found no Treelite/TL2cgen latency benchmark on ARM.

## Q3. lleaves (LLVM compiler for LightGBM)

### Takeaway
lleaves compiles LightGBM text models with LLVM. It claims ≥10x faster prediction than LightGBM and was fastest in its own benchmarks against ONNX Runtime and Treelite. It supports multiclass (with a safe softmax since 1.2.2) and float32 mode, and since 1.3.0 lets you set the target CPU. But it is Linux/macOS only, its Python package caches native ELF/Mach-O objects, and there is no documented target-triple cross-compile, so it is a poor fit for Windows/MinGW and MIPS.

### Cited Findings
- Claim: "≥10x" faster prediction. NYC taxi example: 12.77 s (LightGBM) vs 0.90 s (lleaves). — [lleaves README](https://github.com/siboehm/lleaves)
- NYC-taxi per-batch latency (LightGBM / ONNX Runtime / Treelite / lleaves): batch 1: 52.31 / 11.00 / 28.03 / 9.61 µs; batch 10: 84.46 / 36.74 / 40.81 / 14.06 µs; batch 100: 441.15 / 190.87 / 94.14 / 31.88 µs. MTPL2 at 10k rows: 95.14 / 38.83 / 38.15 / 5.90 ms. Hardware: Intel i7-4770, minimum over 20,000 runs. — [lleaves README](https://github.com/siboehm/lleaves)
- Installation is "Linux and MacOS only". `compile(cache=path)` stores "an ELF (Linux) / Mach-O (macOS) file". You can link the binary from C (see `benchmarks/c_bench/`), but "the function signature might change between major versions". — [lleaves README](https://github.com/siboehm/lleaves)
- `compile()` options: `cache`, `fblocksize` (default 34; for single-row prediction set it to `num_trees()`), `finline`, `fcodemodel` ("small" can segfault on very large forests), `target_cpu` / `target_cpu_features` (default host), `raw_score`, `use_fp64`, `froot_func_name` (entry point defaults to `forest_root`). No target-triple option is documented. `num_model_per_iteration()` returns the number of classes for multiclass models. — [lleaves docs](https://lleaves.readthedocs.io/en/latest/)
- Release notes: 1.3.0 added setting the target CPU/features; 1.2.2 added safe softmax for multiclass; 1.2.1 added float32 mode; 1.1.0 added random-forest support; 1.0.0 made the C interface overwrite the results array; 0.2.7 fixed NaN handling before `fptosi` and categorical predictions with NaN on ARM. — [lleaves releases](https://github.com/siboehm/lleaves/releases)
- Design goal: "the only correct behaviour is for lleaves to behave exactly like LightGBM". — [lleaves dev docs](https://lleaves.readthedocs.io/en/latest/development.html)

### Inferences
- lleaves is a good reference point for Python-side latency (run under WSL/Linux), not a delivery path for MinGW or MIPS. In principle you could emit LLVM IR for another target, but that is not a supported, documented workflow.
- The benchmark shows that single-row latency is dominated by call overhead in LightGBM (52 µs). Compiled code reaches ~10 µs for one row on a desktop CPU.

### Gaps
- The release page showed no years. The 1.3.0 date (likely Dec 2024 or later) is unconfirmed.
- I did not find the original lleaves author blog post, and found no ARM benchmarks.

## Q4. emlearn (microcontrollers)

### Takeaway
emlearn targets MCUs and supports scikit-learn trees (DecisionTree, RandomForest, ExtraTrees), not LightGBM or XGBoost. It offers inline (if/else, no header dependency) or loadable (`EmlTrees` data structure) inference, int16 features by default, and quantized leaves. It fits a backup RF model on very small devices.

### Cited Findings
- Tree support covers sklearn RandomForest, ExtraTrees and DecisionTree. LightGBM and XGBoost are not mentioned. — [emlearn README](https://github.com/emlearn/emlearn); [emlearn tree docs](https://emlearn.readthedocs.io/en/latest/tree_based_models.html)
- API: `cmodel = emlearn.convert(estimator, method='inline')`; `cmodel.save(file='sonar.h', name='sonar')`. In C: `sonar_predict(values, length)` or `eml_trees_predict(&sonar, ...)`. — [emlearn README](https://github.com/emlearn/emlearn)
- Footprint claim: "from 2kB FLASH", about 50 bytes of RAM. No per-model figures are given. — [emlearn README](https://github.com/emlearn/emlearn)
- Features are `int16_t` by default, with "practically identical performance" to float32. The data must be scaled to the int16 range. Inline mode also supports float, int32 and int8 via `dtype`. Leaves use either hard voting (`leaf_bits=0`) or soft voting (`leaf_bits` 3–8), and identical leaves are deduplicated. `include_proba=False` reduces code size. — [emlearn tree docs](https://emlearn.readthedocs.io/en/latest/tree_based_models.html)

### Inferences
- With 1147 features, int16 scaling needs per-feature min/max that you must reproduce on the device. An emlearn RF would be a second, lighter baseline model, not a conversion of the LightGBM model.

### Gaps
- No version number or concrete size/latency numbers for a given model were on the pages I fetched.

## Q5. LightGBM built-in `convert_model` (task=convert_model, convert_model_language=cpp)

### Takeaway
It is CLI-only (not exposed in the Python package), and the generated C++ is not standalone. It defines `LightGBM::GBDT::PredictRaw` etc. and includes internal LightGBM headers, so it must be compiled into LightGBM itself. It is unsuitable for dependency-free C on IoT devices.

### Cited Findings
- `task`, `convert_model_language` and `convert_model`: "can be used only in CLI version". — [LightGBM Parameters](https://lightgbm.readthedocs.io/en/latest/Parameters.html)
- The generated code includes `"gbdt.h"`, `<LightGBM/utils/common.h>`, `<LightGBM/objective_function.h>`, `<LightGBM/metric.h>` and `<LightGBM/prediction_early_stop.h>`. It opens `namespace LightGBM {` and defines `void GBDT::PredictRaw(const double* features, double *output, const PredictionEarlyStopInstance* early_stop) const`, `GBDT::Predict` and `GBDT::PredictLeafIndex`, guarded by `USE_HARD_CODE`. — [LightGBM src/boosting/gbdt_model_text.cpp](https://raw.githubusercontent.com/microsoft/LightGBM/master/src/boosting/gbdt_model_text.cpp)
- The default output filename is `gbdt_prediction.cpp` (seen in Galaxy tool configs). — [Galaxy toolshed changeset](https://toolshed.g2.bx.psu.edu/repos/bgruening/sklearn_nn_classifier/rev/aa83e7e3c398)
- Third-party alternative: `lgbm-to-code` (PyPI, 2024 releases) converts to Python, C++ or JavaScript conditionals. — [lgbm-to-code PyPI](https://pypi.org/project/lgbm-to-code)

### Inferences
- You could hand-extract the per-tree `if/else` bodies (generated by `Tree::ToIfElse`), but that is effectively writing your own generator. Q6 is cleaner.

### Gaps
- I did not verify whether the per-tree functions alone compile in plain C.

## Q6. Hand-written C evaluator from the LightGBM text model (`model_to_string` / `save_model`)

### Takeaway
This is feasible and fully dependency-free. Parse (offline, in Python) the text model's per-tree arrays (`split_feature`, `threshold`, `decision_type`, `left_child`, `right_child`, `leaf_value`) into static C arrays, then evaluate in a loop. You must replicate LightGBM's `NumericalDecision` semantics exactly.

### Cited Findings
- `decision_type` bits: bit 0 = categorical (`kCategoricalMask 1`), bit 1 = default-left (`kDefaultLeftMask 2`), bits 2–3 = missing type (`(decision_type >> 2) & 3`). — [LightGBM include/LightGBM/tree.h](https://raw.githubusercontent.com/microsoft/LightGBM/master/include/LightGBM/tree.h)
- `NumericalDecision`: if `isnan(fval)` and the missing type is not NaN, then `fval = 0`. If (missing type is Zero and |fval| ≤ kZeroThreshold) or (missing type is NaN and isnan(fval)), go to the default direction (left if the default-left bit is set). Otherwise go left if `fval <= threshold`. Thresholds are stored as `std::vector<double>`. — [LightGBM tree.h](https://raw.githubusercontent.com/microsoft/LightGBM/master/include/LightGBM/tree.h)

### Inferences
- Data-driven arrays (instead of inline if/else) keep compile time trivial and binary size predictable. Each internal node needs 2B feature index + 8B double threshold + 1B type + 2x2B children (int16 is enough for ≤255 nodes). That is about 15 B/node, so ~2100 trees x ~255 nodes ≈ 8 MB worst case. With float thresholds and leaves it shrinks, at the cost of the Q8 mismatch risk. The real size is smaller: max_depth 8 does not mean full trees, and `num_leaves` caps them (default 31).
- Multiclass layout: trees are interleaved by class (tree i belongs to class i % num_class). Sum per class, then softmax. The model text header gives `num_class` and `num_tree_per_iteration`.
- Child index convention in the LightGBM text model: negative child = leaf `~child` (bitwise NOT). Check this against tree.h before relying on it.

### Gaps
- I did not fetch the official text model format spec. The leaf encoding and tree ordering above come from common knowledge of tree.h and should be validated against Python predictions.

## Q7. Published benchmarks: latency (Python vs compiled C), binary size, ARM

### Takeaway
The only concrete published per-row numbers I found are lleaves' x86 desktop benchmarks: LightGBM Python ~52 µs/row vs compiled code ~10–28 µs/row, a gap that widens at larger batches. I found no published ARM/MIPS latency or binary-size benchmarks for Treelite, TL2cgen or m2cgen. The project must measure its own.

### Cited Findings
- lleaves NYC-taxi and MTPL2 tables (see Q3), from an i7-4770 with the minimum over 20k runs. — [lleaves README](https://github.com/siboehm/lleaves)
- emlearn: "from 2kB FLASH", ~50 B RAM (generic claim). — [emlearn README](https://github.com/emlearn/emlearn)
- Measurement on Windows: use `QueryPerformanceCounter`/`QueryPerformanceFrequency` for ≤1 µs resolution. Multiply ticks by 1,000,000 before dividing by the frequency. Calling QPC costs tens to hundreds of cycles on TSC systems, or ~0.8–1.0 µs on platform timers. Precision = max(resolution, access time). — [Microsoft Learn: Acquiring high-resolution time stamps](https://learn.microsoft.com/en-us/windows/win32/sysinfo/acquiring-high-resolution-time-stamps)
- On Raspberry Pi-class boards, thermal throttling and high variance can distort benchmarks. — [Apache TVM forum](https://discuss.tvm.apache.org/t/unable-to-reproduce-benchmark-results-on-raspberry-pi-3b/672)

### Inferences
- Recommended protocol:
  1. Use the same N test rows (e.g. 10k) in all variants.
  2. Run warm-up iterations.
  3. Time each row individually (QPC on Windows, `clock_gettime(CLOCK_MONOTONIC)` on Linux/ARM), or time a loop of R repeats per row when per-row time is close to the timer resolution.
  4. Report median, p95, p99 and mean µs/row.
  5. Separately measure batch throughput (rows/s).
  6. Python baseline: `clf.predict_proba(X[i:i+1])` per row with `time.perf_counter_ns`, plus batched `predict_proba(X)`.
  7. Report the binary size (`size` / file size of `.text` + `.rodata`), compile time, and the peak RSS of the process.
  8. Prevent dead-code elimination by accumulating outputs into a volatile sink.
- Expect large Python per-row overhead (tens of µs) relative to compiled C (~µs). Present the speedup for single-row latency, since IoT detection is per-flow or per-sample.

### Gaps
- No published Treelite/TL2cgen/m2cgen benchmarks on ARM or MIPS, and no binary-size comparisons across tools.
- I did not find the original Treelite paper's numbers in this session.

## Q8. Pitfalls: float vs double, numerical mismatch, NaN/missing, multiclass softmax

### Takeaway
Most C-vs-Python mismatches come from four things: float32 thresholds or inputs versus LightGBM's double thresholds; not replicating the NaN/zero-as-missing default-direction logic; tree ordering or summation for multiclass; and softmax overflow. Validate by checking argmax agreement and max |Δprob| on the full test set.

### Cited Findings
- LightGBM thresholds are `double`. Comparison is `fval <= threshold`. NaN is mapped to 0 unless the missing type is NaN, and Zero/NaN missing values go to the default direction. — [LightGBM tree.h](https://raw.githubusercontent.com/microsoft/LightGBM/master/include/LightGBM/tree.h)
- LightGBM handles missing values by default (`use_missing=true`) and uses NaN as missing. With `zero_as_missing=true`, both zeros and NaN are treated as missing. — [LightGBM Advanced Topics](https://lightgbm.readthedocs.io/en/latest/Advanced-Topics.html)
- The TL2cgen C interface uses `float fvalue`, with `missing = -1` to flag missing values. — [TL2cgen deploy](https://tl2cgen.readthedocs.io/en/latest/tutorials/deploy.html)
- m2cgen uses only float64 inputs and has an open issue, "Improve support for missing values in LightGBM" (#385). — [m2cgen README](https://github.com/BayesWitnesses/m2cgen); [m2cgen issues](https://github.com/BayesWitnesses/m2cgen/issues?q=lightgbm)
- lleaves offers `use_fp64` and float32 modes, added a "safe softmax for multiclass" in 1.2.2, and fixed NaN undefined behaviour and ARM categorical NaN issues in 0.2.7. — [lleaves docs](https://lleaves.readthedocs.io/en/latest/); [lleaves releases](https://github.com/siboehm/lleaves/releases)
- The m2cgen softmax subtracts the max before `exp` (numerically stable). — [m2cgen lightgbm.c example](https://raw.githubusercontent.com/BayesWitnesses/m2cgen/master/generated_code_examples/c/classification/lightgbm.c)

### Inferences
- Keep double thresholds and double accumulation on the PC. On MCUs or MIPS without an FPU, consider float32, but measure the argmax agreement rate.
- If feature extraction in C produces NaN or Inf (e.g. division by zero in ratios), the C model must reproduce LightGBM's NaN rule, and the C feature extractor must reproduce Python's NaN/Inf handling. Inf compares normally against `<=`.
- Python's `predict_proba` applies softmax over the raw class sums. If you only need the class label, argmax over raw sums is enough and the softmax can be skipped (saves `exp`, no `libm` needed).
- MinGW: link with `-lm`. Very large inline-generated files may need `-O1` or splitting to keep compile memory reasonable.

### Gaps
- No source quantified how often float32 thresholds flip predictions for real LightGBM models.
