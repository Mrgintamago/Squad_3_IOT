# Gói nhận còn thiếu ở đâu (28/10)

Lệch lớn nhất còn lại sau bộ 160: sar gói nhận của máy IoT −87 … −93 %, cửa sổ pcap −40 … −62 %, trong khi `recvfrom`
lại **cao hơn** dataset → tăng responder không lấp được. Câu hỏi: dataset nhận gói gì?

## 1. Gói nhận theo từng lớp của kernel (`inbound_layers.py` → `inbound_layers.md`)

sar cùng hash (bộ 160, bỏ hash test), trung bình mỗi giây:

| MIPS | dataset | sandbox |
|---|---|---|
| card `rxpck` | 17,7 | 1,2 |
| IP `irec` (mọi gói IP tới) | 16,5 | 1,15 |
| IP `idel` (giao lên TCP / UDP / ICMP) | **0,40** | 1,12 |
| IP `fwddgm` (chuyển tiếp) | 0 | 0 |
| lỗi địa chỉ / giao thức lạ / bỏ (`iadrerr`, `iukwnpr`, `idisc`) | 0 | 0 |

MIPSEL giống MIPS (`irec` 15,2, `idel` 0,42). x86: `irec` 8,3, `idel` 1,1, **`fwddgm` 2,1**. ARM: sar không có bộ đếm IP.

→ Ở CIC ~16 gói IP / giây tới máy IoT rồi **không giao lên, không chuyển tiếp, không tính là lỗi**. Trên Linux gói bị
tường lửa (netfilter) chặn trong lúc chuyển tiếp hay trước khi giao chỉ được đếm ở `irec` — tức gói **không dành cho máy
IoT** (đích là IP khác), OpenWrt định tuyến rồi tường lửa chặn (x86: một phần được chuyển tiếp). Ở sandbox gần như mọi gói
tới đều được giao lên (`idel` ≈ `irec`): gói responder trả lời đúng máy, mã độc đọc được → `recvfrom` thừa.

## 2. Gói lạ đến từ máy chạy cùng lúc, không phải trả lời cho chính mẫu

Mọi hash mã độc của dataset (bỏ hash test), "lạ" = `irec − idel` / giây, chia theo lượng gói chính mẫu gửi (`txpck`):

| Chip | Mẫu gần như im (tx < 1 gói/s) | tx ≥ 20 gói/s | tương quan (lạ, tx) | Lành tính (đợt riêng 01/2026) |
|---|---|---|---|---|
| MIPS | **10,2** (50 hash) | 18,2 | 0,20 | 1,3 |
| MIPSEL | 3,3 (232) — p90 12,9 | 17,6 | 0,13 | 1,3 |
| x86 | 3,6 (674) — p90 16,0 | (tx 5–20: 10,9) | 0,22 | 1,4 |

Mẫu không gửi gì vẫn nhận 10 gói lạ / giây (MIPS) — không thể là trả lời cho chính nó. Lành tính chạy đợt riêng (các máy
bên cạnh cũng lành tính, không quét) chỉ ~1,3. → Gói lạ là **lưu lượng của các máy IoT khác chạy cùng lúc** (trả lời
Internet cho máy bên cạnh), lọt sang vì các máy chung 1 mạng lớp 2.

Vì sao lọt sang — từ code CIC công bố (`emu/sandbox/worker`, repo UNBCIC/CIC-YNU-IoTMal-Sandbox):
- QEMU tạo card mạng **không đặt MAC** (`analysis.py`: `-device pcnet,netdev=net0`, ARM `virtio-net-pci`) → mọi máy IoT
  cùng MAC mặc định `52:54:00:12:34:56`.
- `run.sh`: `tap0` của máy IoT nằm chung bridge `br0` với card của container; mọi worker chung mạng Docker `sandboxnet`
  (192.168.60.0/24); máy IoT IP = IP worker + 1 (worker 2 trong `docker-compose.yml` mẫu là `.3` = IP máy IoT của worker 1).
- Cùng MAC trên cùng mạng lớp 2: bảng MAC của bridge Docker nhảy liên tục giữa các cổng → gói trả lời cho máy A đến máy B
  (đích IP của A) → B đếm `irec`, định tuyến, tường lửa chặn. (Chưa chắc CIC chạy bao nhiêu worker / chip nào chung mạng;
  dataset cho thấy ~3 máy cùng chip chạy cùng lúc, D14.)

Ước lượng: MIPS ~16 gói lạ / giây × ~95 s ≈ 1.500 gói / lượt, dataset pcap ~3.400 gói / lượt → **~45 % gói trong pcap
MIPS của dataset là gói của máy khác** (MIPSEL ~40 %). tshark bắt trên `tap0` nên pcap có cả gói này; số cửa sổ pcap
sandbox thiếu (~2.000 gói / lượt MIPS) khớp cỡ này.

## 3. Hệ quả

- Lệch sar gói nhận và số cửa sổ pcap **không phải do thiếu Internet trả lời cho mẫu**, mà do thiếu "hàng xóm": tăng
  responder chỉ làm `recvfrom` thừa thêm (đã thấy từ K / K′).
- Cờ pcap của dataset (RST / ACK / ICMP / TTL) trộn cả trả lời cho máy khác → hiệu chỉnh responder theo tỉ lệ cờ pcap
  đã gộp hai thứ; trả lời cho chính mẫu có thể còn ít hơn đang đặt.
- Muốn giống: máy IoT phải nhận thêm gói **đích IP khác** (không được giao lên → không đổi strace), cỡ trả lời của 2–3
  máy cùng chip đang chạy. Cần bàn cách làm (đụng thiết kế cô lập), chưa làm gì:
  1. Chéo trả lời giữa các máy cùng đợt: gói responder trả cho máy B gửi bản sao vào máy A (MAC của A, giữ IP đích B) —
     giống CIC nhất; các phòng mạng (netns) nối nhau một chiều, chỉ gói do responder sinh, không gói của mã độc.
  2. Responder tự sinh gói lạ (đích IP khác trong subnet) theo phân phối đo từ dataset — đơn giản, giữ cô lập hoàn toàn,
     nhưng phải đoán nội dung.

## 4. Gói lạ là gói QUÉT đi ra của máy bên cạnh, không phải trả lời (sửa mục 2–3)

pcap dataset của mẫu im (tx < 1 gói / s, nhận ≥ 5 lạ / s), trung vị theo hash, bỏ hash test:

| | SYN | ACK | Telnet | TTL | cửa sổ pcap |
|---|---|---|---|---|---|
| MIPS im (37 hash) | 0,69 | 0,01 | 0,69 | 62,5 | 138 |
| MIPSEL im (94) | 0,72 | 0,00 | 0,71 | 62,7 | 120 |
| x86 im (291) | 0,75 | 0,01 | 0,70 | 63,2 | 154 |
| MIPS quét mạnh (993) | 0,72 | 0,08 | 0,69 | 67,5 | 456 |

Trả lời phải có ACK (SYN-ACK / RST-ACK); đây là SYN Telnet TTL ~63 = Mirai đi quét (TTL 64) qua 1 chặng → **gói đi ra
của máy cùng đợt**, lọt sang. Không mẫu im nào sạch gói lạ. Hai cách ở mục 3 (chéo / tự sinh **trả lời**) bỏ.

Làm (28/10, chưa chạy lượt nào): `net/neighbors.py` — đọc gói mỗi máy IoT gửi ra trên `tap0`, xác suất p chép sang
`tap0` của mỗi máy khác cùng chip (MAC đích = máy nhận, TTL − 1). Chỉ gói IPv4 nguồn = IP máy, đích ngoài 192.168/16
(không chép gói chuyển tiếp → không vòng; không chép gói tới máy IoT / worker / gateway → máy nhận không giao lên, strace
không đổi). Một chiều, socket thô mở trong từng netns, không có đường lớp mạng nào giữa các netns. Bật bằng `NB_ON=1` +
`NB_<CHIP>` trong `responder.conf` (`sandbox_net.sh nb-up / nb-down`, `sandbox run --silent` tự bật / tắt), ghi vào
`run.json` `fake_net.neighbors`, convert tách tập `+nb-<6 hex>`.

p từ dataset (`neighbor_calib.py`): rx của mẫu im / ((số máy CIC − 1) × tx trung bình mọi hash) — ARM 0,206, MIPS 0,322,
MIPSEL 0,225, x86 0,944. x86 cần gần như mọi gói (máy x86 CIC gửi ít, 4,7 / s, mà mẫu im nhận 8,8 / s): có thể CIC
chạy nhiều máy x86 hơn 3 hoặc lọt chéo chip — chưa rõ.

Lượt kế tiếp (chờ duyệt): đúng `set300_20261027/hashes160.txt` (cùng thứ tự, như bộ 160 đêm 28/10), chỉ thêm hàng xóm:

```
NB=1 HASHES=~/Squad_3_IOC/emu/sandbox/experiments/set300_20261027/hashes160.txt CHIPS="arm mips mipsel" bash run_resp.sh
```

x86 bộ 160 chạy 1 máy (strace khớp hơn, worklog 27/10) → hàng xóm không có tác dụng; muốn thử x86 phải lên 3 máy = 2
thay đổi.

## 5. Lượt 1 có hàng xóm (28/10 20:09–22:41): gói nhận tăng đúng hướng nhưng sai MAC → máy nhận trả RST

Bộ 160 ARM / MIPS / MIPSEL, cùng thứ tự, chỉ thêm hàng xóm (p như mục 4). 120 lượt, bỏ hash test còn 99 = đúng 99 lượt
bộ 160 cùng hash → so cặp. `analyze.sh` → `dist_nb1.md`, `report_nb1.md`, `direction_nb1.md` (`index_nb1.jsonl`;
tên tập trong các file này còn `+hx-` vì convert chạy trước khi đổi tên, trên Ubuntu nay là `+nb-`).

| Chip | cửa sổ pcap sb/ds trung vị | rxpck gói/s (ds) | KS-D rxpck | rst % (ds) | ack % (ds) | syn % (ds) | dòng strace mới/cũ cùng hash |
|---|---|---|---|---|---|---|---|
| ARM | 0,34 → 0,62 | 1,44 → 3,53 (3,16) | 0,60 → 0,46 | 8 → 25 (5) | 22 → 31 (7) | 72 → 63 (71) | 1,00 |
| MIPS | 0,38 → 0,73 | 1,20 → 9,78 (18,19) | 0,78 → 0,48 | 3 → 34 (7) | 4 → 34 (7) | 81 → 60 (72) | 0,66 (sendto 0,54) |
| MIPSEL | 0,39 → 0,80 | 1,16 → 10,13 (16,68) | 0,76 → 0,47 | 3 → 27 (8) | 5 → 28 (8) | 85 → 67 (72) | 0,70 (sendto 0,66) |

KS-D TB pcap xấu đi (ARM 0,173 → 0,249, MIPS 0,191 → 0,312, MIPSEL 0,196 → 0,293) vì rst / ack.

Vì sao (`pcap_sources.py`, 1 lượt MIPS): 2 666 SYN của hàng xóm chép sang → **2 645 RST/ACK do chính máy nhận gửi**
(MAC nguồn = máy, TTL 64, IP nguồn giả = IP đích của SYN). `neighbors.py` đổi MAC đích = MAC máy nhận → nhân máy nhận
nhận gói lên tầng IP và trả lời. Ở CIC gói lọt mang MAC đích của gateway bên kia: tshark (`tshark -i tap0` phía
Ubuntu) vẫn bắt, nhân bỏ ở tầng 2 → không trả lời (ACK ~0 ở mục 4). Máy MIPS / MIPSEL (TCG chậm) mất sức xử lý
gói + trả RST → strace cùng hash còn 0,66–0,70 (`pair_strace.py` trên `pairs_nb1.txt`); ARM 2 máy ít gói hơn, không đổi.

Sửa: `neighbors.py` giữ nguyên MAC đích gốc (chỉ TTL − 1). Cần chạy lại đúng lệnh mục 4 (lượt 2) để đo.

## 6. Lượt 2 có hàng xóm, đã sửa MAC (29/10 01:50–05:00): hết RST, pcap / sar gần dataset hơn nhưng SYN thừa, TTL lệch

Bộ `set300_20261027/hashes165_nb.txt` (55 / chip ARM / MIPS / MIPSEL), 165/165 đạt, bỏ hash test còn 165
(`index_nb2.jsonl`). So cặp trên đúng 99 hash chung với bộ 160 và lượt 1 (`index_nb2_pair.jsonl` → `dist_nb2.md`,
`report_nb2.md`, `direction_nb2.md`; bộ 160 và lượt 1 chạy lại `analyze.sh` cùng phiên bản trên cùng 99 hash). Số dạng
bộ 160 → lượt 1 → lượt 2 (dataset).

| Chip | KS-D TB strace / sar / pcap | cửa sổ pcap sb/ds (TB) | rxpck gói/s (ds) | rst % (ds) | ack % (ds) | syn % (ds) | dòng strace lượt 2 / bộ 160 cùng hash |
|---|---|---|---|---|---|---|---|
| ARM | 0,126 / 0,113 / 0,173 → 0,034 / 0,108 / 0,249 → 0,026 / 0,112 / 0,180 | 0,61 → 0,91 → 0,96 | 1,44 → 3,53 → 1,62 (3,16) | 8 → 25 → 8 (5) | 22 → 31 → 17 (7) | 72 → 63 → 76 (71) | 1,00 |
| MIPS | 0,038 / 0,243 / 0,191 → 0,043 / 0,257 / 0,312 → 0,039 / 0,215 / 0,228 | 0,38 → 0,91 → 0,70 | 1,20 → 9,78 → 9,94 (18,19) | 3 → 34 → 2 (7) | 4 → 34 → 2 (7) | 81 → 60 → 90 (72) | 0,95 (sendto 0,91) |
| MIPSEL | 0,022 / 0,251 / 0,196 → 0,048 / 0,214 / 0,293 → 0,027 / 0,224 / 0,221 | 0,55 → 1,07 → 0,75 | 1,16 → 10,13 → 9,94 (16,68) | 3 → 27 → 2 (8) | 5 → 28 → 3 (8) | 85 → 67 → 89 (72) | 0,96 (sendto 0,95) |

KS-D từng đặc trưng pcap, bộ 160 → lượt 2: Rate / IAT tốt lên rõ (MIPS 0,67 → 0,33, MIPSEL 0,37 → 0,24); KS-D rxpck
MIPS 0,78 → 0,34, MIPSEL 0,76 → 0,44, ARM 0,60 → 0,57; rst / ack về mức bộ 160. Xấu đi: `Time_To_Live` (MIPS 0,14 →
0,48, MIPSEL 0,15 → 0,43), syn (MIPS 0,19 → 0,31, MIPSEL 0,25 → 0,31), Header_Length / TCP / Tot sum. Nên KS-D TB pcap
MIPS / MIPSEL vẫn cao hơn bộ 160 (0,228 / 0,221 so với 0,191 / 0,196); ARM ngang (0,180 / 0,173).

- **Sửa đúng:** `pcap_sources.py` trên 6 lượt: RST do máy gửi chỉ 0–43 / lượt (lượt 1: 2 645), strace cùng hash về
  0,95–1,00 so với bộ 160 (lượt 1: 0,66–0,70).
- **TTL và syn lệch cùng một gốc:** gói hàng xóm toàn SYN TTL 63, trong khi phần dataset có mà sandbox thiếu là gói trả
  lời (RST / ACK / ICMP, TTL khác 64; TTL TB dataset 66,2–66,5, lượt 2 63,7–64,8). Thêm hàng xóm làm cửa sổ đầy hơn
  nhưng toàn SYN → tỉ lệ syn vượt, TTL TB kéo về 63–64. Phần còn thiếu thuộc responder (tỉ lệ / loại gói trả lời), không
  thuộc hàng xóm.
- **ARM gần như không nhận thêm ở sar** (rxpck 1,44 → 1,62) dù pcap thấy gói hàng xóm: tshark bắt ở `tap0` phía Ubuntu
  nên pcap thấy hết, còn sar đếm trong máy. MIPS / MIPSEL: `eth0` là cổng của `br-lan` → promiscuous → QEMU chuyển cả gói
  khác MAC vào, `eth0` đếm (9,85) còn `br-lan` bỏ (1,33). ARM (OpenWrt 18.06): mạng ra qua `eth1`, không thuộc bridge,
  không promiscuous → nhiều khả năng QEMU virtio-net lọc MAC, gói không vào máy (giả thuyết, chưa kiểm). Lượt 1 ARM khớp rxpck (3,53) chỉ vì MAC đích bị đổi.
  Chưa biết máy ARM của CIC có nhận gói lọt hay không (rxpck dataset 3,16 so với 1,44 không hàng xóm).
- MIPS / MIPSEL còn thiếu một nửa: rxpck 9,9 so với 17–18, txpck 9,6 so với 16–18, cửa sổ strace 0,65–0,70 dataset →
  mẫu tự gửi ít hơn (TCG chậm), không phải do hàng xóm.

Toàn bộ 165 hash (`index_nb2.jsonl`, gồm 66 hash chưa từng chạy): KS-D TB pcap ARM 0,143, MIPS 0,232, MIPSEL 0,227.

## Tái lập

```
python -I -X utf8 inbound_layers.py <thư mục kéo về bộ 160 (analyze.sh, đã bỏ hash test)> ../../../../dataset > inbound_layers.md
python -I -X utf8 neighbor_traffic.py ../../../../dataset ../../../../outputs/results/offline/split_offline.json > neighbor_traffic.md
python -I -X utf8 neighbor_calib.py ../../../../dataset ../../../../outputs/results/offline/split_offline.json
python3 -I ../../net/neighbors.py --check
INDEX=../inbound_packets_20261028/index_nb1.jsonl bash ../responder_20261027/analyze.sh <tmp>     # lượt 1 → *_nb1.md
ssh wang@192.168.252.10 'python3 -I - <thư mục lượt> ...' < pcap_sources.py                       # gói theo nguồn / cờ
ssh wang@192.168.252.10 'cat > ~/sandbox_var/tmp/nb_pairs.txt' < pairs_nb1.txt
ssh wang@192.168.252.10 'python3 -I - ~/sandbox_var/tmp/nb_pairs.txt' < pair_strace.py              # strace cùng hash
INDEX=../inbound_packets_20261028/index_nb2_pair.jsonl bash ../responder_20261027/analyze.sh <tmp>  # lượt 2, 99 hash → *_nb2.md
INDEX=../responder_20261027/index_set160.jsonl …   # bộ 160 cùng 99 hash: lọc index_set160.jsonl theo sha của index_nb1.jsonl
ssh wang@192.168.252.10 'cat > ~/sandbox_var/tmp/p.txt' < pairs_set160_nb2.txt; …pair_strace.py   # strace lượt 2 / bộ 160
```
