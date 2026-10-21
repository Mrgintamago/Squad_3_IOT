"""
Chạy toàn bộ pipeline offline - KHÔNG cần máy ảo, chỉ cần dataset/ trong repo.

    python src/run_offline.py                       # mọi bước theo thứ tự
    python src/run_offline.py --steps audit early   # chỉ các bước chọn
    python src/run_offline.py --rebuild             # dựng lại bảng đặc trưng

Các bước (mỗi bước là src/offline/exp_<tên>.py, có hàm run() trả về dict tóm tắt):
    features   bảng đặc trưng 1 dòng / Hash + bảng tiền tố (outputs/cache/)
    audit      E0 - kiểm tra chất lượng dữ liệu: ngày thu thập, bản ghi trùng, lối tắt
    benchmark  T3/T6 - so sánh 6 mô hình trên 4 bài toán, tách báo nhầm Mirai
    modality   E3 - từng nguồn / cặp nguồn / cả 3 nguồn
    crossarch  E4 - giữ lại từng kiến trúc, đặc trưng chung, học thêm ít mẫu
    early      E1 - phát hiện sớm theo N syscall / T giây / N bản ghi PCAP
    select     T2/E2 - chọn đặc trưng không rò rỉ, đường K, độ ổn định, chi phí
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

STEPS = ["features", "audit", "benchmark", "modality", "crossarch", "early", "select", "explain", "response", "robust"]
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
    ap.add_argument("--steps", nargs="+", choices=STEPS, default=STEPS)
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
