"""
Pipeline offline: chạy toàn bộ thí nghiệm trên dataset có sẵn, KHÔNG cần máy ảo.

    python src/run_offline.py                  # chạy mọi bước
    python src/run_offline.py --steps audit    # chỉ chạy 1 vài bước

Các module:
    features  - bảng đặc trưng 1 dòng / Hash (cả lần chạy và tiền tố N syscall / T giây)
    splits    - chia train/validation/test theo Hash, giữ lại kiến trúc, học thêm ít mẫu
    data      - định nghĩa bài toán (task) và nhóm đặc trưng (feature set)
    zoo       - các mô hình (baseline -> LightGBM), cùng 1 cách fit/predict
    metrics   - chỉ số đánh giá, tách báo nhầm Mirai, khoảng tin cậy bootstrap
    report    - ghi bảng / hình / json vào outputs/results/offline, outputs/figures/offline
    exp_*     - từng thí nghiệm, mỗi file có hàm run() trả về dict tóm tắt
"""
