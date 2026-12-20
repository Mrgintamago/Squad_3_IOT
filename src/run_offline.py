"""
Chạy toàn bộ pipeline offline - KHÔNG cần máy ảo, chỉ cần dataset/ trong repo.

    python src/run_offline.py                       # mọi bước theo thứ tự
    python src/run_offline.py --steps audit early   # chỉ các bước chọn
    python src/run_offline.py --rebuild             # dựng lại bảng đặc trưng

Các bước (mỗi bước là src/offline/exp_<tên>.py, có hàm run() trả về dict tóm tắt):
    features   bảng đặc trưng 1 dòng / Hash + bảng tiền tố (outputs/cache/)
    audit      E0 - kiểm tra chất lượng dữ liệu: ngày thu thập, bản ghi trùng, lối tắt
    domain     miền giá trị mọi cột của 12 tệp parquet (3 nguồn x 4 kiến trúc), lát cắt 23 cột strace bị cắt cụt
    rename     chuẩn hóa tên cột strace giữa 4 kiến trúc: bảng trước -> sau (181 -> 133), quy tắc, căn cứ, dạng diff
    benchmark  T3/T6 - so sánh 6 mô hình trên 4 bài toán, tách báo nhầm Mirai
    modality   E3 - từng nguồn / cặp nguồn / cả 3 nguồn
    crossarch  E4 - giữ lại từng kiến trúc, đặc trưng chung, học thêm ít mẫu
    early      E1 - phát hiện sớm theo N syscall / T giây / N bản ghi PCAP
    select     T2/E2 - chọn đặc trưng không rò rỉ, đường K, độ ổn định, chi phí
    select_sens  độ nhạy chọn đặc trưng + kiểm tra tiền xử lý (nhóm trùng, Hash bị bỏ); không đổi kết quả chính
    temporal     chia theo thời gian cho malfam (mã độc 04-09/2025); lành tính không chia được
    normlen      thử chuẩn hóa đặc trưng strace theo độ dài bản ghi (tỉ trọng, tổng số lần gọi)
    shapstab     độ ổn định xếp hạng SHAP theo bootstrap dữ liệu huấn luyện
    validity2    kiểm tra bổ sung sau phản biện lần 2 (bỏ cột tương quan độ dài mọi nguồn, logreg công bằng, CI log-loss)
    validity3    kiểm tra bổ sung sau phản biện lần 3 (nhãn x tháng, SHAP malfam, bỏ nhóm 71 Hash, thiết kế 2x2, log-loss/Brier trên test)
    loaosets     LOAO cho bộ K* đã chọn, KS các cột SAR giữa ARM và còn lại, loại từng nhóm SAR môi trường
    loaosets2    bỏ sạch từng nhóm SAR môi trường, cơ chế nhóm đĩa, strace tiền tố N giữ lại ARM, chọn lại đặc trưng trong từng lần giữ lại
    diskproxy    cột đĩa avgqu_sz có phải đại diện độ dài không (AUC theo khoảng n_strace); 5 lời gọi đầu theo kiến trúc x nhãn
    archinv      bộ lọc cột bất biến theo kiến trúc (KS, không nhãn); ghi archinv_drop.json cho IOT_OFFLINE_FEATURES=archinv
    archinv_eval LOAO cho bộ K* chọn trong chế độ archinv và chọn lại trong từng lần giữ lại
    chooseset    so sánh các bộ đặc trưng ứng viên theo quy tắc đặt trước và chọn bộ khuyến nghị (final_features.json)
    remedy       thử cách khắc phục LOAO: lọc lệch miền không nhãn (KS), vai trò PCAP, học thêm ít mẫu ARM
    ordfeat      đặc trưng có thứ tự/ít phụ thuộc độ dài (entropy, số lời gọi khác nhau, đổi pha, thời điểm socket)
    validity4    trạng thái chạy của bản ghi strace (exit, tên cột bị cắt, cửa sổ đầu) và nhóm cột SAR môi trường
    validity     kiểm tra hợp lệ nội dung: lối tắt kiến trúc, độ dài theo kiến trúc, tiêu chí chọn K, SHAP theo họ, logreg
    explain    T4/T5 - SHAP toàn cục / theo họ / từng ca, độ ổn định giữa kiến trúc
    response   E5 - mô phỏng cảnh báo và chặn theo nấc
    robust     Phản biện - CV lặp trên train+val, so sánh cách xử lý mất cân bằng lớp

Kết quả: outputs/results/offline/<bước>/, hình: outputs/figures/offline/<bước>/,
tóm tắt mọi bước: outputs/results/offline/summary.json
"""

import argparse
import importlib
import json
import os
import sys
import time
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import config as cfg  # noqa: E402
from offline import features  # noqa: E402

STEPS = ["features", "audit", "domain", "rename", "benchmark", "modality", "crossarch", "early", "select", "select_sens", "temporal", "normlen", "shapstab", "validity", "validity2", "validity3", "validity4", "ordfeat", "loaosets", "loaosets2", "diskproxy", "remedy", "archinv", "archinv_eval", "chooseset", "explain", "response", "robust"]
# Các bước phân tích bổ sung (độ nhạy, kiểm tra hợp lệ) không nằm trong lần chạy mặc định để không kéo dài pipeline của cả nhóm;
# chọn rõ bằng --steps (xem docs/feature_analysis_review_2026-11-22.md).
OPTIONAL_STEPS = ("domain", "rename", "select_sens", "temporal", "normlen", "shapstab", "validity", "validity2", "validity3", "validity4", "ordfeat", "loaosets", "loaosets2", "diskproxy", "remedy", "archinv", "archinv_eval", "chooseset")
DEFAULT_STEPS = [s for s in STEPS if s not in OPTIONAL_STEPS]
SUMMARY_PATH = os.path.join(cfg.OFFLINE_RESULTS_DIR, "summary.json")


def run_step(step: str, rebuild: bool) -> dict:
    if step == "features":
        full = features.build_all(force=rebuild)
        return {"n_hash": int(len(full)), "n_columns": int(full.shape[1])}
    try:
        module = importlib.import_module(f"offline.exp_{step}")
    except ModuleNotFoundError as e:
        if e.name != f"offline.exp_{step}":
            raise
        print(f"[run_offline] Bỏ qua {step}: chưa có src/offline/exp_{step}.py (xem docs/offline_pipeline_specs.md)")
        return {"skipped": "chưa có module"}
    return module.run()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--steps", nargs="+", choices=STEPS, default=DEFAULT_STEPS)
    ap.add_argument("--rebuild", action="store_true", help="dựng lại bảng đặc trưng trong outputs/cache/")
    args = ap.parse_args()

    summary = {}
    if os.path.exists(SUMMARY_PATH):
        with open(SUMMARY_PATH, encoding="utf-8") as f:
            summary = json.load(f)
    failed = []
    for step in [s for s in STEPS if s in args.steps]:
        print(f"\n{'=' * 70}\n[run_offline] Bước: {step}\n{'=' * 70}")
        t = time.time()
        try:
            result = run_step(step, args.rebuild)
            summary[step] = {"status": "ok", "seconds": round(time.time() - t, 1), "result": result}
        except Exception as e:  # ghi lỗi rồi chạy tiếp bước sau
            traceback.print_exc()
            summary[step] = {"status": "error", "seconds": round(time.time() - t, 1), "error": repr(e)}
            failed.append(step)
        with open(SUMMARY_PATH, "w", encoding="utf-8") as f:
            json.dump(summary, f, ensure_ascii=False, indent=1, default=str)
        print(f"[run_offline] {step}: {summary[step]['status']} ({summary[step]['seconds']}s)")
    print(f"\n[run_offline] Tóm tắt: {SUMMARY_PATH}")
    if failed:
        print(f"[run_offline] LỖI ở: {failed}")
        sys.exit(1)


if __name__ == "__main__":
    main()
