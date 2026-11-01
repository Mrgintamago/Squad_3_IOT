# Gói nhận của máy IoT: dataset vs sandbox (cùng hash, gói / giây)

Nguồn sandbox: `set160` (132 lượt, đã bỏ hash test). Card: dòng ghi tên card có nhiều gói nhận nhất của chip đó.

## arm: 31 hash, dataset 3597 giây / sandbox 3689 giây; card net-dev[1] = dataset ['eth1'], sandbox ['eth1']

| bộ đếm | dataset | sandbox | sandbox / dataset |
|---|---|---|---|
| card: rxpck | 3.16 | 1.44 | 0.45 |
| card: rxmcst (multicast) | 0.00 | 0.00 | — |
| card: txpck | 8.58 | 5.83 | 0.68 |
| IP irec (mọi gói IP tới) | 0.00 | 0.00 | — |
| IP idel (giao lên tầng trên) | 0.00 | 0.00 | — |
| IP fwddgm (chuyển tiếp) | 0.00 | 0.00 | — |
| IP orq (gói IP tự gửi) | 0.00 | 0.00 | — |
| IP iadrerr (sai địa chỉ) | 0.00 | 0.00 | — |
| IP idisc | 0.00 | 0.00 | — |
| IP iukwnpr (giao thức lạ) | 0.00 | 0.00 | — |
| IP onort (không có đường) | 0.00 | 0.00 | — |
| TCP iseg | 0.00 | 0.00 | — |
| TCP isegerr | 0.00 | 0.00 | — |
| TCP orsts (RST gửi) | 0.00 | 0.00 | — |
| UDP idgm | 0.00 | 0.00 | — |
| UDP noport | 0.00 | 0.00 | — |
| ICMP imsg | 0.00 | 0.00 | — |
| ICMP idstunr | 0.00 | 0.00 | — |
| ICMP itmex | 0.00 | 0.00 | — |
| ICMP iech (ping tới) | 0.00 | 0.00 | — |

## mips: 36 hash, dataset 3267 giây / sandbox 4276 giây; card net-dev[1] = dataset ['eth0'], sandbox ['eth0']

| bộ đếm | dataset | sandbox | sandbox / dataset |
|---|---|---|---|
| card: rxpck | 17.72 | 1.20 | 0.07 |
| card: rxmcst (multicast) | 0.00 | 0.00 | — |
| card: txpck | 17.99 | 9.80 | 0.55 |
| IP irec (mọi gói IP tới) | 16.50 | 1.15 | 0.07 |
| IP idel (giao lên tầng trên) | 0.40 | 1.12 | 2.78 |
| IP fwddgm (chuyển tiếp) | 0.00 | 0.00 | — |
| IP orq (gói IP tự gửi) | 4.96 | 2.52 | 0.51 |
| IP iadrerr (sai địa chỉ) | 0.00 | 0.00 | — |
| IP idisc | 0.00 | 0.00 | — |
| IP iukwnpr (giao thức lạ) | 0.00 | 0.00 | — |
| IP onort (không có đường) | 0.00 | 0.00 | — |
| TCP iseg | 0.14 | 0.35 | 2.45 |
| TCP isegerr | 0.00 | 0.00 | — |
| TCP orsts (RST gửi) | 0.02 | 0.01 | 0.75 |
| UDP idgm | 0.16 | 0.40 | 2.44 |
| UDP noport | 0.00 | 0.00 | 0.00 |
| ICMP imsg | 0.09 | 0.37 | 3.92 |
| ICMP idstunr | 0.07 | 0.37 | 5.09 |
| ICMP itmex | 0.02 | 0.00 | 0.00 |
| ICMP iech (ping tới) | 0.00 | 0.00 | — |

## mipsel: 30 hash, dataset 2558 giây / sandbox 3469 giây; card net-dev[1] = dataset ['eth0'], sandbox ['eth0']

| bộ đếm | dataset | sandbox | sandbox / dataset |
|---|---|---|---|
| card: rxpck | 16.36 | 1.16 | 0.07 |
| card: rxmcst (multicast) | 0.00 | 0.00 | — |
| card: txpck | 15.52 | 8.52 | 0.55 |
| IP irec (mọi gói IP tới) | 15.21 | 1.11 | 0.07 |
| IP idel (giao lên tầng trên) | 0.42 | 1.05 | 2.49 |
| IP fwddgm (chuyển tiếp) | 0.00 | 0.00 | — |
| IP orq (gói IP tự gửi) | 2.21 | 1.03 | 0.47 |
| IP iadrerr (sai địa chỉ) | 0.00 | 0.00 | — |
| IP idisc | 0.00 | 0.00 | — |
| IP iukwnpr (giao thức lạ) | 0.00 | 0.00 | — |
| IP onort (không có đường) | 0.00 | 0.00 | — |
| TCP iseg | 0.12 | 0.31 | 2.50 |
| TCP isegerr | 0.00 | 0.00 | — |
| TCP orsts (RST gửi) | 0.01 | 0.06 | 4.10 |
| UDP idgm | 0.17 | 0.41 | 2.43 |
| UDP noport | 0.00 | 0.00 | 0.00 |
| ICMP imsg | 0.13 | 0.34 | 2.67 |
| ICMP idstunr | 0.11 | 0.34 | 3.08 |
| ICMP itmex | 0.02 | 0.00 | 0.00 |
| ICMP iech (ping tới) | 0.00 | 0.00 | — |

## x86: 33 hash, dataset 3957 giây / sandbox 3988 giây; card net-dev[1] = dataset ['eth0'], sandbox ['eth0']

| bộ đếm | dataset | sandbox | sandbox / dataset |
|---|---|---|---|
| card: rxpck | 8.16 | 0.98 | 0.12 |
| card: rxmcst (multicast) | 0.00 | 0.00 | — |
| card: txpck | 4.71 | 3.56 | 0.76 |
| IP irec (mọi gói IP tới) | 8.34 | 1.31 | 0.16 |
| IP idel (giao lên tầng trên) | 1.06 | 1.23 | 1.17 |
| IP fwddgm (chuyển tiếp) | 2.08 | 0.00 | 0.00 |
| IP orq (gói IP tự gửi) | 2.06 | 1.61 | 0.78 |
| IP iadrerr (sai địa chỉ) | 0.00 | 0.00 | — |
| IP idisc | 0.00 | 0.00 | — |
| IP iukwnpr (giao thức lạ) | 0.00 | 0.00 | — |
| IP onort (không có đường) | 0.00 | 0.00 | — |
| TCP iseg | 0.05 | 0.35 | 6.38 |
| TCP isegerr | 0.00 | 0.00 | — |
| TCP orsts (RST gửi) | 0.01 | 0.22 | 19.82 |
| UDP idgm | 0.97 | 0.62 | 0.64 |
| UDP noport | 0.00 | 0.00 | — |
| ICMP imsg | 0.03 | 0.26 | 9.17 |
| ICMP idstunr | 0.02 | 0.26 | 11.19 |
| ICMP itmex | 0.01 | 0.00 | 0.00 |
| ICMP iech (ping tới) | 0.00 | 0.00 | — |

