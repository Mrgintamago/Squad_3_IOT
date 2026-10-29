# sar môi trường: dataset vs sandbox, 120 s đầu (trung vị của trung vị theo hash)

Cột = khúc giây. Mã độc: cùng hash (đợt 29/10). Lành tính: Benign dataset (train + val) vs lành tính Phần I 29/10.

## arm (mã độc 10 hash, Benign ds 150, lành sb 10)

| Cột | ds mã độc 0–10s | ds mã độc 10–60s | ds mã độc 60–120s | sb mã độc 0–10s | sb mã độc 10–60s | sb mã độc 60–120s | ds Benign 0–10s | ds Benign 10–60s | ds Benign 60–120s | sb lành 0–10s | sb lành 10–60s | sb lành 60–120s |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| disk[0].avgqu-sz | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| disk[0].await | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| disk[0].tps | 1.5 | 0 | 0 | 0.998 | 0 | 0 | 1.5 | 0 | 0 | 0.978 | 0 | 0 |
| disk[0].wkB | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| filesystems[0].MBfsused | 9 | 10 | 10 | 9 | 10 | 10 | 9 | 9 | 10 | 9 | 10 | 10 |
| filesystems[0].MBfsfree | 243 | 242 | 242 | 243 | 242 | 242 | 243 | 242 | 242 | 243 | 242 | 242 |
| filesystems[0].%fsused | 3.71 | 3.81 | 3.96 | 3.71 | 3.8 | 3.97 | 3.69 | 3.76 | 3.9 | 3.69 | 3.77 | 3.93 |
| memory.dirty | 78 | 122 | 160 | 60 | 147 | 150 | 56 | 120 | 130 | 47 | 129 | 136 |
| memory.cached | 4.82e+03 | 5.09e+03 | 5.5e+03 | 4.79e+03 | 5.08e+03 | 5.51e+03 | 4.77e+03 | 4.98e+03 | 5.34e+03 | 4.73e+03 | 5.02e+03 | 5.43e+03 |
| memory.commit | 4.83e+03 | 4.52e+03 | 4.52e+03 | 5.06e+03 | 4.52e+03 | 4.52e+03 | 4.39e+03 | 4.24e+03 | 4.24e+03 | 5.36e+03 | 4.55e+03 | 4.55e+03 |
| power-management.cpu-frequency[0].frequency | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| network.net-sock.tcpsck | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| process-and-context-switch.cswch | 476 | 215 | 222 | 424 | 235 | 219 | 443 | 144 | 143 | 409 | 258 | 202 |

## mips (mã độc 10 hash, Benign ds 150, lành sb 10)

| Cột | ds mã độc 0–10s | ds mã độc 10–60s | ds mã độc 60–120s | sb mã độc 0–10s | sb mã độc 10–60s | sb mã độc 60–120s | ds Benign 0–10s | ds Benign 10–60s | ds Benign 60–120s | sb lành 0–10s | sb lành 10–60s | sb lành 60–120s |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| disk[0].avgqu-sz | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| disk[0].await | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| disk[0].tps | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| disk[0].wkB | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| filesystems[0].MBfsused | 18 | 19 | 19 | 18 | 18.5 | 19 | 18 | 18 | 19 | 18 | 18 | 19 |
| filesystems[0].MBfsfree | 80 | 80 | 79 | 80 | 80 | 79 | 80 | 80 | 80 | 80 | 80 | 80 |
| filesystems[0].%fsused | 18.5 | 19.1 | 19.8 | 18.5 | 18.9 | 19.4 | 18.5 | 18.7 | 18.9 | 18.5 | 18.6 | 18.8 |
| memory.dirty | 57 | 296 | 253 | 54 | 188 | 146 | 48 | 105 | 64 | 42 | 94 | 77 |
| memory.cached | 1.28e+04 | 1.34e+04 | 1.4e+04 | 1.27e+04 | 1.31e+04 | 1.36e+04 | 1.27e+04 | 1.3e+04 | 1.31e+04 | 1.27e+04 | 1.28e+04 | 1.31e+04 |
| memory.commit | 1.23e+04 | 1.23e+04 | 1.23e+04 | 1.26e+04 | 1.23e+04 | 1.23e+04 | 1.21e+04 | 1.11e+04 | 1.12e+04 | 1.25e+04 | 1.17e+04 | 1.17e+04 |
| power-management.cpu-frequency[0].frequency | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| network.net-sock.tcpsck | 4 | 4 | 4 | 3.75 | 4 | 4 | 3 | 3 | 3 | 3 | 3 | 3 |
| process-and-context-switch.cswch | 763 | 680 | 655 | 523 | 482 | 483 | 578 | 138 | 87 | 456 | 201 | 186 |

## mipsel (mã độc 9 hash, Benign ds 150, lành sb 10)

| Cột | ds mã độc 0–10s | ds mã độc 10–60s | ds mã độc 60–120s | sb mã độc 0–10s | sb mã độc 10–60s | sb mã độc 60–120s | ds Benign 0–10s | ds Benign 10–60s | ds Benign 60–120s | sb lành 0–10s | sb lành 10–60s | sb lành 60–120s |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| disk[0].avgqu-sz | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| disk[0].await | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| disk[0].tps | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0.233 | 0 | 0 |
| disk[0].wkB | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| filesystems[0].MBfsused | 18 | 19 | 20 | 18 | 19 | 19 | 18 | 18 | 19 | 18 | 18 | 18 |
| filesystems[0].MBfsfree | 80 | 79 | 78 | 80 | 80 | 79 | 80 | 80 | 80 | 80 | 80 | 80 |
| filesystems[0].%fsused | 18.6 | 19.2 | 20.2 | 18.5 | 18.8 | 19.4 | 18.5 | 18.7 | 18.9 | 18.5 | 18.6 | 18.8 |
| memory.dirty | 62 | 188 | 224 | 64 | 124 | 148 | 49 | 96 | 66 | 42 | 78 | 73 |
| memory.cached | 1.28e+04 | 1.34e+04 | 1.44e+04 | 1.27e+04 | 1.3e+04 | 1.36e+04 | 1.27e+04 | 1.3e+04 | 1.31e+04 | 1.27e+04 | 1.28e+04 | 1.3e+04 |
| memory.commit | 1.27e+04 | 1.27e+04 | 1.27e+04 | 1.31e+04 | 1.27e+04 | 1.27e+04 | 1.28e+04 | 1.11e+04 | 1.12e+04 | 1.34e+04 | 1.19e+04 | 1.17e+04 |
| power-management.cpu-frequency[0].frequency | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| network.net-sock.tcpsck | 4 | 4 | 4 | 4 | 4 | 5 | 3 | 3 | 3 | 3 | 3 | 3 |
| process-and-context-switch.cswch | 738 | 818 | 838 | 538 | 556 | 571 | 587 | 132 | 90 | 392 | 271 | 230 |

## x86 (mã độc 10 hash, Benign ds 150, lành sb 10)

| Cột | ds mã độc 0–10s | ds mã độc 10–60s | ds mã độc 60–120s | sb mã độc 0–10s | sb mã độc 10–60s | sb mã độc 60–120s | ds Benign 0–10s | ds Benign 10–60s | ds Benign 60–120s | sb lành 0–10s | sb lành 10–60s | sb lành 60–120s |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| disk[0].avgqu-sz | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| disk[0].await | 0 | 0 | 0 | 0.25 | 0 | 0 | 0 | 0 | 0 | 0.5 | 0 | 0 |
| disk[0].tps | 0 | 0 | 0 | 0.5 | 0 | 0 | 0 | 0 | 0 | 0.49 | 0 | 0 |
| disk[0].wkB | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| filesystems[0].MBfsused | 19 | 19 | 20 | 19 | 19 | 20 | 19 | 19 | 20 | 19 | 19 | 19 |
| filesystems[0].MBfsfree | 79 | 79 | 79 | 79 | 79 | 79 | 79 | 79 | 79 | 79 | 79 | 79 |
| filesystems[0].%fsused | 19.5 | 19.7 | 20.1 | 19.5 | 19.6 | 20 | 19.5 | 19.7 | 19.8 | 19.5 | 19.6 | 19.8 |
| memory.dirty | 135 | 175 | 113 | 83 | 131 | 93 | 104 | 102 | 56 | 53 | 95 | 79 |
| memory.cached | 1.25e+04 | 1.27e+04 | 1.31e+04 | 1.24e+04 | 1.26e+04 | 1.29e+04 | 1.25e+04 | 1.27e+04 | 1.29e+04 | 1.24e+04 | 1.26e+04 | 1.28e+04 |
| memory.commit | 7.63e+03 | 7.74e+03 | 7.75e+03 | 7.94e+03 | 7.63e+03 | 7.73e+03 | 7.65e+03 | 6.68e+03 | 6.69e+03 | 8.37e+03 | 7.42e+03 | 7.43e+03 |
| power-management.cpu-frequency[0].frequency | 2.92e+03 | 2.92e+03 | 2.92e+03 | 3.19e+03 | 3.19e+03 | 3.19e+03 | 3.41e+03 | 3.41e+03 | 3.41e+03 | 3.19e+03 | 3.19e+03 | 3.19e+03 |
| network.net-sock.tcpsck | 4 | 4 | 4.5 | 3 | 4 | 4.75 | 3 | 3 | 3 | 3 | 3 | 3 |
| process-and-context-switch.cswch | 355 | 330 | 337 | 437 | 259 | 256 | 358 | 137 | 93.5 | 384 | 204 | 196 |

