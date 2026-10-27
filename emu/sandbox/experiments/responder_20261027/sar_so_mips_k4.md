# sar mips: 1 lần chạy, 10 hash, 1191 giây sandbox vs 875 giây dataset

Card: card 0 = `lo`, card 1 = `eth0`

| Cột sar | sandbox TB | dataset TB | lệch | KS-D |
|---|---|---|---|---|
| CPU user % (`cpu-load[0].usr`) | 30.74 | 30.36 | +1 % | 0.040 |
| CPU system % (`cpu-load[0].sys`) | 41.52 | 39.84 | +4 % | 0.100 |
| CPU rảnh % (`cpu-load[0].idle`) | 27.68 | 28.75 | -4 % | 0.064 |
| tải TB 1 phút (`queue.ldavg-1`) | 1.29 | 1.19 | +8 % | 0.175 |
| hàng đợi chạy (`queue.runq-sz`) | 1.20 | 1.21 | -1 % | 0.039 |
| tiến trình mới / s (`process-and-context-switch.proc`) | 14.12 | 19.79 | -29 % | 0.377 |
| đổi ngữ cảnh / s (`process-and-context-switch.cswch`) | 496.25 | 598.95 | -17 % | 0.344 |
| RAM dùng % (`memory.memused-percent`) | 41.42 | 41.63 | -1 % | 0.450 |
| lỗi trang / s (`paging.fault`) | 2687.72 | 3732.42 | -28 % | 0.400 |
| card 0 nhận gói/s (`network.net-dev[0].rxpck`) | 0.15 | 0.04 | +264 % | 0.024 |
| card 0 gửi gói/s (`network.net-dev[0].txpck`) | 0.15 | 0.04 | +264 % | 0.024 |
| card 1 nhận gói/s (`network.net-dev[1].rxpck`) | 1.44 | 22.18 | -94 % | 0.814 |
| card 1 gửi gói/s (`network.net-dev[1].txpck`) | 13.93 | 21.53 | -35 % | 0.335 |
