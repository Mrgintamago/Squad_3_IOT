# Benign vs mã độc trong dataset: dấu môi trường lúc thu

Train + val, bỏ hash test (D16) và Unknown. sar = 120 s đầu, pcap = 50 cửa sổ đầu; trung vị theo hash rồi trung vị theo nhãn (`có DNS` = tỉ lệ hash có cửa sổ DNS > 0).

| chip | nhãn | hash | `file-nr` | có NTP (x86) | `disk await` ms | CPU MHz | `serial xmtin` /s | pcap `DNS` TB | có DNS |
|---|---|---|---|---|---|---|---|---|---|
| arm | Benign | 1556 | 256 | — | 0.00 | 0 | — | 0.002 | 14 % |
| arm | mã độc | 2278 | 256 | — | 0.02 | 0 | — | 0.010 | 22 % |
| mips | Benign | 1946 | 320 | — | 4.21 | 0 | 5.66 | 0.053 | 97 % |
| mips | mã độc | 1289 | 352 | — | 0.90 | 0 | 0.23 | 0.059 | 99 % |
| mipsel | Benign | 1900 | 320 | — | 4.66 | 0 | 5.72 | 0.060 | 98 % |
| mipsel | mã độc | 1239 | 352 | — | 0.91 | 0 | 0.23 | 0.062 | 100 % |
| x86 | Benign | 2056 | 224 | 99.9 % | 4.23 | 3408 | 5.12 | 0.047 | 92 % |
| x86 | mã độc | 1354 | 224 | 8.5 % | 1.05 | 2918 | 0.52 | 0.010 | 58 % |
