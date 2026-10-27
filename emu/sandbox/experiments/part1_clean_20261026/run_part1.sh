#!/bin/bash
# Phần I, bộ sạch 26/10: cùng 360 hash (part1_set.txt), 8 vCPU / 4 máy / RUN_GAP, KHÔNG realtime; INetSim (chuẩn) rồi
# cô lập (đối chiếu); mỗi điều kiện: lành tính → dọn worker → mẫu thật. Chạy trong tmux sbxrun (dashboard thấy, nút Dừng
# = Ctrl+C dừng hẳn cả chuỗi). Dùng: bash run_part1.sh <part1_set.txt>
set -e
trap 'echo "[dừng theo yêu cầu]"; exit 130' INT
SET="${1:?thiếu file bộ hash}"
for net in "--inetsim" ""; do
  echo "==== điều kiện: ${net:-cô lập} · lành tính"
  sandbox run --only "$SET" --benign $net
  sandbox stop && sandbox start
  echo "==== điều kiện: ${net:-cô lập} · mẫu thật"
  sandbox run --only "$SET" $net
  sandbox stop && sandbox start
done
echo "==== xong bộ sạch Phần I"
