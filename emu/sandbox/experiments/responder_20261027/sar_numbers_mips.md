# sar mips: 3 lần chạy, 10 hash, 3455 giây sandbox vs 875 giây dataset

Card: card 0 = `lo`, card 1 = `eth0`

| Cột sar | sandbox TB | dataset TB | lệch | KS-D |
|---|---|---|---|---|
| CPU user % (`cpu-load[0].usr`) | 30.80 | 30.36 | +1 % | 0.041 |
| CPU system % (`cpu-load[0].sys`) | 40.68 | 39.84 | +2 % | 0.069 |
| CPU rảnh % (`cpu-load[0].idle`) | 28.47 | 28.75 | -1 % | 0.051 |
| tải TB 1 phút (`queue.ldavg-1`) | 1.25 | 1.19 | +5 % | 0.133 |
| hàng đợi chạy (`queue.runq-sz`) | 1.16 | 1.21 | -5 % | 0.026 |
| tiến trình mới / s (`process-and-context-switch.proc`) | 12.97 | 19.79 | -34 % | 0.374 |
| đổi ngữ cảnh / s (`process-and-context-switch.cswch`) | 475.12 | 598.95 | -21 % | 0.367 |
| RAM dùng % (`memory.memused-percent`) | 41.39 | 41.63 | -1 % | 0.431 |
| lỗi trang / s (`paging.fault`) | 2456.67 | 3732.42 | -34 % | 0.400 |
| card 0 nhận gói/s (`network.net-dev[0].rxpck`) | 0.00 | 0.04 | -100 % | 0.021 |
| card 0 gửi gói/s (`network.net-dev[0].txpck`) | 0.00 | 0.04 | -100 % | 0.021 |
| card 1 nhận gói/s (`network.net-dev[1].rxpck`) | 0.94 | 22.18 | -96 % | 0.874 |
| card 1 gửi gói/s (`network.net-dev[1].txpck`) | 13.37 | 21.53 | -38 % | 0.326 |
