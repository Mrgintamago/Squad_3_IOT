"""
File cấu hình trung tâm cho đồ án phân loại mã độc IoT (CIC-YNU-IoTMal).

Tên cột dưới đây đã được XÁC NHẬN CHÍNH XÁC từ file description.xlsx chính
thức đi kèm dataset (sheet 'sar', 'pcap', 'strace').

CẤU TRÚC PROJECT (chuẩn hóa):
    <PROJECT_ROOT>/
    ├── src/                  <- toàn bộ file .py (file này nằm ở đây)
    ├── dataset/<arch>/       <- dữ liệu .parquet gốc, theo từng kiến trúc (chữ thường)
    └── outputs/
        ├── models/           <- .joblib, .keras
        ├── results/          <- .csv, .parquet (bảng kết quả, cache, tập test)
        └── figures/          <- .png (biểu đồ SHAP...)

Mọi đường dẫn bên dưới được tính TUYỆT ĐỐI dựa trên vị trí của chính file
config.py này (qua __file__) - vì vậy chạy lệnh "python train_tree_models.py"
từ BẤT KỲ thư mục nào (trong src/ hay ở thư mục gốc) đều cho kết quả đúng,
không phụ thuộc vào thư mục hiện tại (current working directory) như trước.
"""

import hashlib
import os

# ----------------------------------------------------------------------
# 0. ĐƯỜNG DẪN GỐC - tính tự động, KHÔNG cần chỉnh tay
# ----------------------------------------------------------------------
# config.py nằm trong src/, nên thư mục gốc project là thư mục CHA của src/
SRC_DIR = os.path.dirname(os.path.abspath(__file__))
PROJECT_ROOT = os.path.dirname(SRC_DIR)

# ----------------------------------------------------------------------
# 1. ĐƯỜNG DẪN DỮ LIỆU
# ----------------------------------------------------------------------
# Mỗi kiến trúc nằm trong 1 thư mục con riêng của dataset/ (tên chữ thường), ví dụ:
#   dataset/arm/sar.parquet, dataset/arm/strace.parquet, dataset/arm/pcap.parquet
#   dataset/mips/..., dataset/mipsel/..., dataset/x86/...
DEFAULT_DATASET_ROOT = os.path.join(PROJECT_ROOT, "dataset")
DATASET_ROOT = DEFAULT_DATASET_ROOT   # trỏ thẳng tới dataset/ hiện có

# Danh sách kiến trúc sẽ được gộp lại khi chạy pipeline. Nếu chỉ muốn chạy
# 1 kiến trúc, để danh sách chỉ còn 1 phần tử, ví dụ ["MIPS"].
ARCHITECTURES = ["ARM", "MIPS", "MIPSEL", "x86"]

# Tên gộp dùng để đặt tên file cache (VD tabular_merged_ALL4ARCH.parquet)
ARCHITECTURE_TAG = "ALL4ARCH" if len(ARCHITECTURES) > 1 else ARCHITECTURES[0]


def get_arch_paths(arch: str) -> dict:
    """Trả về đường dẫn 3 file parquet (sar/strace/pcap) của 1 kiến trúc."""
    # Thư mục thật là chữ thường (dataset/arm, mips...) - .lower() để chạy được trên Linux/WSL
    arch_dir = os.path.join(DATASET_ROOT, arch.lower())
    return {
        "sar": os.path.join(arch_dir, "sar.parquet"),
        "strace": os.path.join(arch_dir, "strace.parquet"),
        "pcap": os.path.join(arch_dir, "pcap.parquet"),
    }


# Mô tả cột chính thức của dataset (sheet 'sar', 'pcap', 'strace')
DESCRIPTION_XLSX_PATH = os.path.join(PROJECT_ROOT, "description.xlsx")

# Giữ lại 3 biến này để tương thích ngược với code cũ chỉ chạy 1 kiến trúc
# (mặc định trỏ tới kiến trúc ĐẦU TIÊN trong ARCHITECTURES)
_first_arch_paths = get_arch_paths(ARCHITECTURES[0])
SAR_PATH = _first_arch_paths["sar"]
STRACE_PATH = _first_arch_paths["strace"]
PCAP_PATH = _first_arch_paths["pcap"]

# ----------------------------------------------------------------------
# 2. TÊN CỘT - ĐÃ XÁC NHẬN từ description.xlsx (chính xác, không cần đoán)
# ----------------------------------------------------------------------
COL_LABEL = "MalwareFamily"     # cột nhãn (Mirai, Benign, DarkNexus, ...)
COL_HASH = "Hash"               # SHA-256 định danh mẫu - dùng để join SAR+STRACE+PCAP
COL_ARCH = "Arch"               # kiến trúc (dùng khi làm cross-architecture)

# Nhãn cần loại bỏ trước khi train (theo bài báo gốc)
DROP_LABELS = ["Unknown", "unknown"]

# Tên lớp tấn công dùng để test riêng ở bước cuối (theo yêu cầu đồ án)
TARGET_ATTACK = "Mirai"

# STRACE: mọi cột đặc trưng đều bắt đầu bằng tiền tố "Call_" (VD: Call_read,
# Call_write, Call_connect...). MỖI DÒNG trong strace.parquet đã là 1 cửa sổ
# trượt 20 bước được đếm sẵn (KHÔNG phải syscall thô theo thứ tự) - theo đúng
# mô tả trong description.xlsx sheet 'strace':
#   "Features begin with 'Call_' counts the occurrence of the system call
#    in the last 20 rows."
STRACE_CALL_PREFIX = "Call_"

# ----------------------------------------------------------------------
# 3. THAM SỐ HUẤN LUYỆN
# ----------------------------------------------------------------------
RANDOM_STATE = 42
TEST_SIZE = 0.20          # hold-out test set độc lập (giống bài báo gốc: 20%)
N_CV_FOLDS = 5            # 5-fold cross-validation

# Với mô hình chuỗi (LSTM) trên chuỗi các cửa sổ Call_ liên tiếp theo Hash
# (mỗi "bước thời gian" ở đây là 1 dòng/1 cửa sổ 20-syscall, KHÔNG phải 1 syscall)
SEQ_MAX_LEN = 30   # số cửa sổ liên tiếp tối đa giữ lại cho mỗi mẫu (pad/truncate)

# ----------------------------------------------------------------------
# 4. OUTPUT - chia 3 thư mục con theo loại file, chuyên nghiệp và dễ tìm
# ----------------------------------------------------------------------
OUTPUT_DIR = os.path.join(PROJECT_ROOT, "outputs")          # giữ để tương thích ngược
MODELS_DIR = os.path.join(OUTPUT_DIR, "models")              # .joblib, .keras
RESULTS_DIR = os.path.join(OUTPUT_DIR, "results")            # .csv, .parquet
FIGURES_DIR = os.path.join(OUTPUT_DIR, "figures")            # .png

for _d in (OUTPUT_DIR, MODELS_DIR, RESULTS_DIR, FIGURES_DIR):
    os.makedirs(_d, exist_ok=True)

# ----------------------------------------------------------------------
# 5. FILE TRUNG GIAN GIỮA CÁC BƯỚC - mỗi đường dẫn khai báo ĐÚNG 1 CHỖ ở đây
# ----------------------------------------------------------------------
# Cache bảng đã ghép SAR+PCAP+STRACE, CHƯA điền NaN/lọc NZV (việc đó làm sau
# khi chia train/test, xem preprocess.fit_transform). Đổi tên so với bản cũ
# (tabular_merged_*) để không vô tình dùng lại cache đã bị rò rỉ dữ liệu test.
TABULAR_CACHE_PATH = os.path.join(RESULTS_DIR, f"tabular_raw_{ARCHITECTURE_TAG}.parquet")
X_TEST_PATH = os.path.join(RESULTS_DIR, "X_test_tabular.parquet")
Y_TEST_PATH = os.path.join(RESULTS_DIR, "y_test_tabular.parquet")
COMPARISON_CSV_PATH = os.path.join(RESULTS_DIR, "tree_models_comparison.csv")
LABEL_ENCODER_PATH = os.path.join(MODELS_DIR, "label_encoder.joblib")
# Danh sách Hash train/test chia 1 LẦN, mọi mô hình trong bảng so sánh dùng chung
SPLIT_PATH = os.path.join(RESULTS_DIR, "split.json")
# Contract đặc trưng (thứ tự cột, giá trị điền NaN, danh sách nhãn) - Python
# và chương trình C cùng đọc file này để tạo đúng vector đặc trưng
FEATURE_CONTRACT_PATH = os.path.join(MODELS_DIR, "feature_contract.json")

# Tên biến thể (ghi trong bảng so sánh) -> tên file .joblib.
# train_tree_models.py lưu theo dict này, các script khác load theo dict này.
TREE_MODEL_FILES = {
    "RandomForest_CW": "rf_cw_model.joblib",
    "XGBoost_CW": "xgboost_cw_model.joblib",
    "LightGBM_CW": "lightgbm_cw_model.joblib",
    "RandomForest_SM": "rf_sm_model.joblib",
    "XGBoost_SM": "xgboost_sm_model.joblib",
    "LightGBM_SM": "lightgbm_sm_model.joblib",
}
LSTM_MODEL_NAME = "LSTM_call_window_sequence"

# ----------------------------------------------------------------------
# 6. PIPELINE OFFLINE (src/offline/, chạy bằng: python src/run_offline.py)
# ----------------------------------------------------------------------
# Kết quả (csv/json/md) và hình được đưa lên git; bảng đặc trưng trung gian
# (cache, có thể vài trăm MB) để ở outputs/cache/ và KHÔNG đưa lên git.
OFFLINE_RESULTS_DIR = os.path.join(RESULTS_DIR, "offline")
OFFLINE_FIGURES_DIR = os.path.join(FIGURES_DIR, "offline")
CACHE_DIR = os.path.join(OUTPUT_DIR, "cache")


def is_default_dataset_root() -> bool:
    """DATASET_ROOT hiện tại (đọc lúc gọi) có phải dataset/ gốc không."""
    return os.path.abspath(DATASET_ROOT) == os.path.abspath(DEFAULT_DATASET_ROOT)


def feature_cache_dir() -> str:
    """Thư mục cache đặc trưng offline của DATASET_ROOT hiện tại (đọc lúc gọi). dataset/ gốc dùng CACHE_DIR như cũ;
    thư mục dữ liệu khác (vd 1 lần chạy sandbox) có thư mục con riêng, để không đọc nhầm cache của dataset gốc."""
    if is_default_dataset_root():
        return CACHE_DIR
    root = os.path.abspath(DATASET_ROOT)
    tag = hashlib.sha1(root.encode("utf-8")).hexdigest()[:8]
    return os.path.join(CACHE_DIR, "roots", f"{os.path.basename(root)}_{tag}")


# Chế độ chia: mặc định "hash" (chia theo Hash, split_id 12c71c5d, kết quả trong báo cáo). Đặt biến môi trường
# IOT_OFFLINE_SPLIT=grouped để chia theo NHÓM bản ghi strace giống hệt (không nhóm nào nằm ở 2 phần) và ghi mọi
# kết quả vào outputs/*/offline_grouped/ (không đè kết quả chính).
OFFLINE_SPLIT_MODE = os.environ.get("IOT_OFFLINE_SPLIT", "hash")
if OFFLINE_SPLIT_MODE == "grouped":
    OFFLINE_RESULTS_DIR = os.path.join(RESULTS_DIR, "offline_grouped")
    OFFLINE_FIGURES_DIR = os.path.join(FIGURES_DIR, "offline_grouped")
# Bộ đặc trưng: mặc định "full" (đủ cột). Đặt IOT_OFFLINE_FEATURES=noenv để bỏ các nhóm cột SAR đo trạng thái máy ảo
# (đĩa, cổng nối tiếp, hệ thống tệp, bảng trang, file_nr; xem exp_validity4.py); kết quả ghi riêng vào offline_noenv/.
# IOT_OFFLINE_FEATURES=archinv: bỏ cột lệch phân phối giữa các kiến trúc (KS một-so-với-còn-lại >= ARCHINV_TAU, không dùng nhãn);
# danh sách cột bị bỏ do bước `archinv` ghi vào outputs/cache/archinv_drop.json (chạy bước đó trước). Kết quả vào offline_archinv/.
ARCHINV_TAU = 0.8
ARCHINV_DROP_PATH = os.path.join(CACHE_DIR, "archinv_drop.json")
OFFLINE_FEATURE_MODE = os.environ.get("IOT_OFFLINE_FEATURES", "full")
if OFFLINE_FEATURE_MODE == "noenv":
    OFFLINE_RESULTS_DIR = os.path.join(RESULTS_DIR, "offline_noenv")
    OFFLINE_FIGURES_DIR = os.path.join(FIGURES_DIR, "offline_noenv")
if OFFLINE_FEATURE_MODE == "archinv":
    OFFLINE_RESULTS_DIR = os.path.join(RESULTS_DIR, "offline_archinv")
    OFFLINE_FIGURES_DIR = os.path.join(FIGURES_DIR, "offline_archinv")
OFFLINE_SPLIT_PATH = os.path.join(OFFLINE_RESULTS_DIR, "split_offline.json")
# Dữ liệu sandbox của Quang (cùng bố cục dataset/, mỗi lần chạy 1 thư mục), E10 / E11 và test đọc
SANDBOX_DIR = os.path.join(RESULTS_DIR, "sandbox")
# Tên thư mục sandbox mà E10 / E11 và test đọc (Quang đổi tên ở 8676dc8). Đổi tên thư mục thì sửa ở đây;
# test_thu_muc_sandbox_trong_config_ton_tai báo lỗi nếu thiếu.
SANDBOX_1027_DIR = os.path.join(SANDBOX_DIR, "20261027")          # E10: lành tính 25-26/10 + Mirai, tách thư mục
SANDBOX_SUBDIR = {"malware": "runs", "benign": "benign"}          # thư mục con của SANDBOX_1027_DIR theo loại
SANDBOX_MAIN_RUNS = {"ARM": "arm_K3_final", "MIPS": "mips_K4", "MIPSEL": "mipsel_round1", "x86": "x86_batch1_1vm"}
SANDBOX_REPEAT_RUNS = {"ARM": ("arm_K3_final", "arm_K3_rep1", "arm_K3_rep2"),   # chạy lại y nguyên (nhiễu T3)
                       "MIPS": ("mips_K2_final", "mips_K2_rep1", "mips_K2_rep2")}
SANDBOX_1029_RUNS_DIR = os.path.join(SANDBOX_DIR, "20261029", "runs")  # E11: lành tính + mã độc cùng khung giờ (D17)


def sandbox_1027_dir(kind: str, run: str = None) -> str:
    """Thư mục lần chạy `run` của đợt sandbox 27/10 theo loại ('malware' / 'benign'); không có run: thư mục của loại."""
    sub = os.path.join(SANDBOX_1027_DIR, SANDBOX_SUBDIR[kind])
    return os.path.join(sub, run) if run else sub


def sandbox_run_kind(run: str) -> str:
    """'benign' / 'malware' theo tên thư mục lần chạy <chip>_<loại>[_<cấu hình>] (vd arm_benign, x86_malware_1vm)."""
    kind = run.split("_")[1] if "_" in run else ""
    if kind not in ("benign", "malware"):
        raise ValueError(f"tên lần chạy sandbox không theo mẫu <chip>_<benign|malware>[_...]: {run}")
    return kind


OFFLINE_SEED = 42
OFFLINE_VAL_SIZE = 0.20      # validation tách từ phần còn lại sau khi tách test 20% -> 64/16/20
MIN_CLASS_HASHES = 10        # họ có ít Hash hơn bị loại khỏi bài toán đa lớp (Tsunami, Agent, Rudedevil)
N_JOBS = 2                   # số luồng cho mỗi mô hình (máy 4 lõi, có thể chạy 2 việc song song)
N_BOOTSTRAP = 1000           # số lần lấy mẫu lại (theo Hash) cho khoảng tin cậy 95%

# Phát hiện sớm: đặc trưng chỉ tính trên phần ĐẦU của lần chạy (nhân quả)
PREFIX_STRACE_N = [1, 2, 5, 10, 20, 50, 100, 200, 500, 1000]   # N syscall đầu tiên
PREFIX_SAR_T = [1, 2, 5, 10, 20, 30, 60, 120]                  # T giây đầu tiên
PREFIX_PCAP_N = [1, 2, 5, 10, 20, 50]                          # N bản ghi PCAP đầu tiên

TARGET_FPR = 0.01            # ngưỡng cảnh báo chọn trên validation: FPR lành tính <= 1%
FEW_SHOT_FRACS = [0.005, 0.01, 0.05]   # tỉ lệ Hash của kiến trúc mới cho học thêm (E4)

for _d in (OFFLINE_RESULTS_DIR, OFFLINE_FIGURES_DIR, CACHE_DIR):
    os.makedirs(_d, exist_ok=True)
