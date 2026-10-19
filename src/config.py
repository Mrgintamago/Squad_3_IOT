"""
File cấu hình trung tâm cho đồ án phân loại mã độc IoT (CIC-YNU-IoTMal).

Tên cột dưới đây đã được XÁC NHẬN CHÍNH XÁC từ file description.xlsx chính
thức đi kèm dataset (sheet 'sar', 'pcap', 'strace').

CẤU TRÚC PROJECT (chuẩn hóa):
    <PROJECT_ROOT>/
    ├── src/                  <- toàn bộ file .py (file này nằm ở đây)
    ├── data/raw/<ARCH>/      <- dữ liệu .parquet gốc, theo từng kiến trúc
    └── outputs/
        ├── models/           <- .joblib, .keras
        ├── results/          <- .csv, .parquet (bảng kết quả, cache, tập test)
        └── figures/          <- .png (biểu đồ SHAP...)

Mọi đường dẫn bên dưới được tính TUYỆT ĐỐI dựa trên vị trí của chính file
config.py này (qua __file__) - vì vậy chạy lệnh "python train_tree_models.py"
từ BẤT KỲ thư mục nào (trong src/ hay ở thư mục gốc) đều cho kết quả đúng,
không phụ thuộc vào thư mục hiện tại (current working directory) như trước.
"""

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
# Mỗi kiến trúc nằm trong 1 thư mục con riêng của data/raw/, ví dụ:
#   data/raw/ARM/sar.parquet, data/raw/ARM/strace.parquet, data/raw/ARM/pcap.parquet
#   data/raw/MIPS/..., data/raw/MIPSEL/..., data/raw/x86/...
DATASET_ROOT = os.path.join(PROJECT_ROOT, "dataset")   # trỏ thẳng tới dataset/ hiện có

# Danh sách kiến trúc sẽ được gộp lại khi chạy pipeline. Nếu chỉ muốn chạy
# 1 kiến trúc, để danh sách chỉ còn 1 phần tử, ví dụ ["MIPS"].
ARCHITECTURES = ["ARM", "MIPS", "MIPSEL", "x86"]

# Tên gộp dùng để đặt tên file cache (VD tabular_merged_ALL4ARCH.parquet)
ARCHITECTURE_TAG = "ALL4ARCH" if len(ARCHITECTURES) > 1 else ARCHITECTURES[0]


def get_arch_paths(arch: str) -> dict:
    """Trả về đường dẫn 3 file parquet (sar/strace/pcap) của 1 kiến trúc."""
    arch_dir = os.path.join(DATASET_ROOT, arch)
    return {
        "sar": os.path.join(arch_dir, "sar.parquet"),
        "strace": os.path.join(arch_dir, "strace.parquet"),
        "pcap": os.path.join(arch_dir, "pcap.parquet"),
    }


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
