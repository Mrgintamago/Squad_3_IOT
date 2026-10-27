# sar arm: 3 lần chạy, 10 hash, 3570 giây sandbox vs 1194 giây dataset

Card: card 0 = `lo`, card 1 = `eth1`

| Cột sar | sandbox TB | dataset TB | lệch | KS-D |
|---|---|---|---|---|
| CPU user % (`cpu-load[0].usr`) | 14.20 | 12.96 | +9 % | 0.102 |
| CPU system % (`cpu-load[0].sys`) | 33.08 | 33.06 | +0 % | 0.105 |
| CPU rảnh % (`cpu-load[0].idle`) | 52.69 | 53.86 | -2 % | 0.110 |
| tải TB 1 phút (`queue.ldavg-1`) | 0.83 | 0.90 | -7 % | 0.090 |
| hàng đợi chạy (`queue.runq-sz`) | 0.75 | 0.71 | +5 % | 0.018 |
| tiến trình mới / s (`process-and-context-switch.proc`) | 13.96 | 13.85 | +1 % | 0.080 |
| đổi ngữ cảnh / s (`process-and-context-switch.cswch`) | 462.76 | 477.01 | -3 % | 0.167 |
| RAM dùng % (`memory.memused-percent`) | 29.36 | 29.35 | +0 % | 0.091 |
| lỗi trang / s (`paging.fault`) | 0.00 | 0.00 | +nan % | 0.000 |
| card 0 nhận gói/s (`network.net-dev[0].rxpck`) | 0.92 | 0.93 | -1 % | 0.016 |
| card 0 gửi gói/s (`network.net-dev[0].txpck`) | 0.92 | 0.93 | -1 % | 0.016 |
| card 1 nhận gói/s (`network.net-dev[1].rxpck`) | 1.69 | 3.67 | -54 % | 0.523 |
| card 1 gửi gói/s (`network.net-dev[1].txpck`) | 8.15 | 9.62 | -15 % | 0.089 |
