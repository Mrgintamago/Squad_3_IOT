#!/bin/bash
# Phần I, chỉ mẫu thật (26/10: bỏ lành tính, ưu tiên dữ liệu gần dataset nhất): INetSim, KHÔNG realtime,
# 8 vCPU / 4 máy / RUN_GAP. (1) 180 mẫu thật của bộ cố định (part1_set.txt, theo tỉ lệ họ dataset) → (2) phần còn lại
# của hàng đợi. Chạy trong tmux sbxrun; nút Dừng của dashboard = Ctrl+C dừng hẳn cả chuỗi.
# Dùng: bash run_part1_real.sh <part1_set.txt>
set -e
trap 'echo "[dừng theo yêu cầu]"; exit 130' INT
SET="${1:?thiếu file bộ hash}"
echo "==== (1) bộ cố định · mẫu thật · INetSim"
sandbox run --only "$SET" --inetsim
echo "==== (2) cả hàng đợi mẫu thật · INetSim"
sandbox run --inetsim
echo "==== xong"
