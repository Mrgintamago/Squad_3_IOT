# Sandbox IoT: kiến trúc

> Đọc cho cả nhóm, không cần biết trước về mạng Linux. Cài và chạy: [`02_install.md`](02_install.md) · dữ liệu cho mô
> hình: [`03_data_for_tam.md`](03_data_for_tam.md) · từng script làm gì: [`04_how_it_works.md`](04_how_it_works.md)
> · giống CIC tới đâu, cách đo: [`05_compare_with_cic.md`](05_compare_with_cic.md) · quyết định chung: [`../DECISIONS.md`](../DECISIONS.md).

## 1. Bối cảnh và mục tiêu

Mô hình phát hiện mã độc của nhóm được **train trên dataset CIC-YNU-IoTMal** (strace / sar / pcap của mã độc IoT chạy
trong sandbox của CIC). Muốn mô hình nhận ra mã độc trên dữ liệu mình tự thu, dữ liệu đó phải có **đặc trưng giống dataset
nhất có thể**. Sandbox này vì vậy chạy lại **đúng quy trình của CIC** và ra 3 bảng **cùng định dạng, cùng cách chia cửa
sổ** với dataset.

| Phần | Làm gì | Trạng thái (19/12) |
|---|---|---|
| **I. Tái tạo dataset** | Chạy mẫu mã độc thật, thu strace / sar / pcap như CIC, so phân phối với dataset từng đặc trưng | Đã hiệu chỉnh (D17, D18, D20); bộ xác nhận 300 mã độc + 40 lành tính 2/11: 340/340 lượt đủ log, sar / pcap gần dataset hơn hẳn (`05`). Kiểm lại trên bộ 400 mã độc khác hash + 40 lành tính 7/12: 440/440 lượt đạt, luật không sar bắt Mirai 370/382, lành tính báo nhầm 7/40 (`experiments/set400_20261207/`). Chưa chạy hết hàng đợi |
| **II. Realtime** | Đọc log **trong lúc** mẫu chạy, máy biên chấm và báo động theo thời gian | **Đã triển khai**: bộ thu thập đọc RAM máy IoT → luồng NDJSON → đường hầm `ssh -R 9900` → máy biên `src/realtime/live.py` trên laptop (luật không sar D19). Chạy sống 3/11: 80/80 lượt, Mirai 36/37 trung vị 4,8 s, báo nhầm lành tính 10/40, khớp phát lại 80/80 (`experiments/live_nosar_20261103/`). Dashboard chạy Phần II tự mở máy biên + đường hầm (8/11); báo động kèm nhãn gốc và nhãn web để biết đúng / sai. Demo (15/12): khu **Hành vi** trên dashboard (console máy IoT + nhãn hành vi từ strace sống + mốc báo động), nút **Tạo hồ sơ hành vi** (trang HTML từ log thô, `showcase/behavior_report.py`), cờ `SHOW_PROOF=1` gõ `ps` / `netstat` trong máy IoT cuối lượt; kịch bản quay: `experiments/demo_video/` |

Ràng buộc: **máy IoT không được ra Internet thật** (không có phòng lab / người chịu trách nhiệm cho việc đó), trong khi
CIC cho ra Internet. Mọi chỗ "giống CIC" ở phía mạng vì vậy là **giả lập** (mục 3).

## 2. Thiết kế tổng thể: cái gì chạy ở đâu

Chỉ **máy IoT** (và mã độc bên trong nó) là máy ảo QEMU. Mọi thứ khác — kể cả mạng giả và tường lửa — chạy **trên
Ubuntu**, trong các **phòng mạng riêng** (netns, mục 3.1) do Ubuntu tạo.

```
Laptop (Windows hoặc Linux)
├─ lab.ps1 / lab.sh ............ 1 script, menu: cài, kiểm, bật / tắt, gửi mẫu, lấy kết quả
├─ dashboard 127.0.0.1:8765 .... chọn chạy, theo dõi, dừng (cổng bận thì cổng kế tiếp)
├─ MÁY BIÊN (Phần II) .......... src/realtime/live.py nghe 127.0.0.1:9900: đặc trưng cộng dồn → mô hình theo tầm
│                                (luật không sar, D19) → báo động kèm nhãn gốc / nhãn web; dashboard tự mở khi chạy Phần II
│     ▲ đường hầm ssh -R 9900 (laptop mở ra Ubuntu, tự nối lại; laptop không mở cổng nào)
│     │ SSH qua card Host-only của VMware (chỉ laptop ↔ Ubuntu; máy IoT không đi qua đường này)
└─ VMware
   └─ Ubuntu 24.04 (1 kernel Linux, 8 vCPU / 12 GB; không có đường ra Internet khi chạy mẫu)
      ├─ phòng gốc: ens160 (nói chuyện với laptop), SSH, lệnh `sandbox` (hàng đợi, chạy, kiểm cô lập, convert),
      │             ~/sandbox_var/ (samples/ hàng đợi · runs/ log thô + run.json · features/ bảng như dataset)
      │             Phần II: bộ thu thập cli/realtime.py đọc RAM tiến trình QEMU (strace, sar) + network.pcap
      │             → cli/edge_ndjson.py gửi luồng NDJSON tới 127.0.0.1:9900 (= đầu đường hầm về máy biên)
      │
      ├─ phòng sbx-mips-2 ........ "phòng của máy IoT" (mỗi máy 1 phòng)
      │   ├─ card ảo tap0, eth0 (2 cổng của switch ảo br0; mục 3.2)
      │   ├─ worker CIC (server.py, analysis.py — chép nguyên): đưa mẫu vào, điều khiển máy IoT qua console
      │   ├─ tshark: ghi mọi gói ra / vào máy IoT (bắt ở tap0) → network.pcap
      │   └─ QEMU 6.2 ─────────── chỉ đến đây mới là "máy khác":
      │        └─ máy IoT = firmware OpenWrt của CIC trên con chip giả lập (kernel riêng)
      │             ├─ mã độc
      │             ├─ strace → strace.log   (syscall)
      │             └─ sar    → sar.out      (CPU / RAM / mạng mỗi giây)
      │
      └─ phòng sbxg-mips-2 ....... "Internet giả" riêng của máy đó
          ├─ card ảo gw0 (.1)
          ├─ tường lửa iptables (của kernel Ubuntu, áp riêng cho phòng này)
          └─ dnsmasq (DNS), INetSim (dịch vụ giả), responder (RST / SYN-ACK / ICMP giả)

      16 máy IoT = 4 chip (ARM, MIPS, MIPSEL, x86) × 4 máy → 32 phòng (sbx-* và sbxg-*), dựng sẵn lúc Ubuntu khởi động
```

Máy IoT có "chạm" Ubuntu không:

| | |
|---|---|
| **Mạng: không** | Gói của mã độc đi máy IoT → `tap0` → `br0` → `eth0` → (cáp veth) → `gw0` rồi dừng (`tap0` và `eth0` là 2 cổng của switch ảo `br0`). Phòng gốc của Ubuntu (`ens160`, SSH, laptop) không có cáp nối tới các phòng này |
| **Tài nguyên: có** | Mọi thứ dùng chung CPU / RAM / kernel của Ubuntu → số máy chạy cùng lúc ảnh hưởng tốc độ máy IoT (vd x86 3 máy chậm hơn 1 máy) |
| **Mã độc thoát ra Ubuntu?** | Mã độc chạy trong kernel riêng của máy IoT; muốn đụng Ubuntu phải phá được QEMU (mã độc IoT như Mirai, Gafgyt không làm việc này). QEMU chạy bằng user thường, không có quyền root trên Ubuntu |

## 3. Mạng của mỗi máy IoT

### 3.1 Vài thuật ngữ

| Thuật ngữ | Là gì | Ví dụ ở đây |
|---|---|---|
| **Card mạng (network interface)** | "Cửa" để gửi / nhận gói. Có card thật (gắn với phần cứng, hoặc phần cứng giả của VMware) và card ảo (kernel Linux tạo, chỉ là phần mềm) | Thật: `ens160` (Host-only). Ảo: `tap0`, `br0`, `eth0`, `gw0` |
| **tap** | Card ảo nối với một máy ảo: gói máy ảo gửi ra hiện ở đây | `tap0` nối với QEMU |
| **bridge** | Switch ảo, nối nhiều card với nhau | `br0` |
| **veth** | Cặp card ảo nối với nhau như 1 sợi cáp 2 đầu | `eth0` ↔ `gw0` |
| **Network namespace (netns)** | Một "phòng" mạng riêng: card, IP, bảng định tuyến, tường lửa riêng. Card ở phòng nào chỉ thấy phòng đó (trừ khi có cáp veth nối sang) | `sbx-mips-2`, `sbxg-mips-2` |
| **iptables** | **Tường lửa có sẵn trong kernel Linux**: danh sách luật xét từng gói. Luật có thể **cho qua** (ACCEPT), **bỏ im lặng** (DROP), **từ chối** (REJECT: trả gói báo lỗi), hoặc **đổi đích** (REDIRECT: chuyển gói về một cổng trên chính máy này) | Luật cô lập, luật responder |
| **ip_forward** | Công tắc cho kernel chuyển gói từ card này sang card khác (làm router). Tắt (= 0) thì gói tới đâu dừng ở đó | `0` ở mọi netns của máy IoT |

### 3.2 Một máy IoT nối với gì

```
 Máy IoT (QEMU)            netns sbx-mips-2 = "phòng máy IoT"                netns sbxg-mips-2 = "Internet giả"
 ┌──────────────────┐      ┌────────────────────────────────────────┐      ┌──────────────────────────────────────┐
 │                  │      │          ┌───────────────────┐         │      │                                      │
 │ card mạng ───────┼──────┼─ tap0 ───┤ br0 = switch ảo   ├── eth0 ═╪══════╪═ gw0  192.168.n.1                    │
 │                  │ tap  │  cổng 1  │ IP 192.168.n.2    │  cổng 2 │ veth │                                      │
 │ IP 192.168.n.3   │      │          │ = IP worker CIC   │         │      │  dnsmasq   (DNS: mọi tên → .1)       │
 │ cổng mặc định .1 │      │          │   (cổng 8011)     │         │      │  INetSim   (HTTP, FTP, IRC… giả)     │
 │ DNS 8.8.8.8      │      │          └───────────────────┘         │      │  responder (RST / SYN-ACK / ICMP giả)│
 │ (theo lệnh CIC)  │      │                                        │      │  ip_forward = 0 → gói dừng ở đây     │
 │                  │      │  tshark bắt gói ở tap0 → network.pcap  │      │                                      │
 └──────────────────┘      └────────────────────────────────────────┘      └──────────────────────────────────────┘
 Ubuntu (phòng mạng gốc): ens160 (Host-only, laptop ↔ Ubuntu) và card NAT (rút khi chạy mẫu).
 Không có card / IP nào trong dải 192.168.n.x  →  không có "cáp" nào từ máy IoT tới Ubuntu, laptop hay Internet.
```

- `br0` là **switch ảo**, có 2 cổng: `tap0` và `eth0`. `br0` không "đổi thành" `eth0`. `eth0` chỉ là một cổng cắm vào
  switch, như 1 đầu cáp cắm vào switch thật.
- `eth0` và `gw0` là **2 đầu của cùng 1 sợi cáp ảo** (cặp veth). Mỗi đầu nằm ở 1 phòng (netns) khác nhau, và đây là
  đường duy nhất nối 2 phòng.
- Gói máy IoT gửi ra: card mạng máy IoT → `tap0` → `br0` → `eth0` ═cáp veth═ `gw0`, rồi dừng.

| Card | Ở đâu | Vì sao cần |
|---|---|---|
| `tap0` | Phòng máy IoT, cổng 1 của `br0` | QEMU là chương trình chạy trên Ubuntu: card mạng giả lập của máy IoT đẩy gói ra kernel Linux qua `tap0`. tshark bắt ở đây thì thấy đúng và đủ gói của riêng máy IoT, giống CIC (`tshark -i tap0`) |
| `br0` | Phòng máy IoT | Để máy IoT (`.3`), worker (`.2`) và gateway (`.1`) cùng 1 mạng LAN, không NAT, giống `run.sh` của CIC → TTL, ARP trong pcap như dataset. IP worker đặt trên `br0` để máy IoT `curl` tải mẫu từ cổng 8011 |
| `eth0` | Phòng máy IoT, cổng 2 của `br0` | Đầu cáp veth phía máy IoT. Giữ tên `eth0` như card của container worker CIC, để chép nguyên code CIC |
| `gw0` | Phòng "Internet giả" | Đầu cáp veth bên kia, IP `.1` = cổng mặc định của máy IoT. Đặt ở phòng riêng (không ở phòng gốc Ubuntu) để Ubuntu không có IP nào trong dải của máy IoT → mã độc không có đường tới Ubuntu, laptop hay Internet |

- Mỗi máy IoT có **dải IP riêng** (`n` khác nhau) và 2 phòng riêng (mục 2) → máy này không gửi được gì tới máy kia. Chỉ
  có **bản chép** một chiều gói quét của máy cùng chip (máy hàng xóm, mục 3.4).
- Mọi gói máy IoT gửi ra chỉ đi được tới `gw0` (`.1`), trừ TCP 8011 của worker trên `br0` (`.2`) để tải mẫu. Ở đó tường lửa (iptables) quyết định trả lời gì; **không gói nào
  được chuyển đi tiếp** (`ip_forward = 0`, không có đường).
- Log `strace.log` / `sar.out` **không đi qua mạng**: worker đọc thẳng từ ổ đĩa ảo sau khi tắt máy IoT.

### 3.3 Gói gửi ra được xử lý thế nào (chế độ chuẩn `--silent`)

CIC cho máy IoT ra Internet thật: mã độc quét IP ngẫu nhiên, đa số đích **im lặng**, một phần trả **RST** (cổng đóng),
**SYN-ACK** (cổng mở), hay router báo **ICMP unreachable**; DNS thì được trả lời. Mình giả đúng phần đó tại `gw0`, bằng
luật tường lửa xét **theo thứ tự**.

**Nhóm đích.** Mỗi IP đích được xếp cố định vào 1 nhóm, theo **10 bit cuối của IP** (một số 0–1023). Tỉ lệ IP đích của
mỗi nhóm đặt trong `emu/sandbox/net/responder.conf` theo từng chip (khoá `synack`, `rst`, `unreach`). Vì nhóm tính từ
chính IP đích, mã độc gửi lại tới cùng 1 IP bao nhiêu lần cũng được trả lời cùng kiểu, như một máy thật trên Internet.
Ví dụ MIPS (`rst=0.044 synack=0.002 unreach=0.05`):

| Nhóm | Số từ IP đích | Tỉ lệ IP đích | Trả lời |
|---|---|---|---|
| `synack` | 0–1 | 0,2 % | SYN-ACK nếu tới cổng hay bị quét; cổng khác thì RST |
| `rst` | 2–46 | 4,4 % | RST |
| `unreach` | 47–97 | 5 % | ICMP host unreachable |
| (không nhóm) | 98–1023 | ~90 % | Im lặng |

| # | Gói gửi ra | Luật tường lửa | Ai trả lời | Máy IoT thấy |
|---|---|---|---|---|
| 1 | DNS (cổng 53, tới bất kỳ IP nào, kể cả 8.8.8.8) | REDIRECT về cổng 53 của `.1` | dnsmasq | Mọi tên miền → `.1` |
| 2 | TCP 21, 25, 80, 110, 443, 6667; UDP 69, 123 | REDIRECT về cùng cổng trên `.1` | INetSim | Dịch vụ giả: trang web, FTP, IRC… |
| 3 | TCP SYN tới cổng hay bị quét (23, 2323, 22, 8080, 37215…), IP đích thuộc nhóm `synack` | REDIRECT → cổng 60001 | Python nhỏ (nhận rồi giữ kết nối 20 s) | SYN-ACK: "cổng mở" |
| 4 | TCP SYN, IP đích thuộc nhóm `synack` (cổng khác) hoặc `rst` | REDIRECT → cổng 60002 (không ai nghe) | Kernel | RST: "cổng đóng" |
| 5 | TCP SYN / UDP, IP đích thuộc nhóm `unreach` | REDIRECT → 60003 + REJECT | Kernel | ICMP host unreachable |
| 6 | Còn lại, cả ping | DROP | Không ai | Im lặng |

**Tường lửa chọn luật thế nào:**

- **Một luật khớp khi gói đúng *tất cả* điều kiện của luật đó**, không phải chỉ đúng 1 điều kiện. Điều kiện có thể là: vào
  card nào (`gw0`), giao thức (TCP / UDP), cổng đích, cờ SYN (gói mở kết nối), 10 bit cuối của IP đích (IP thuộc nhóm
  đích nào, bảng trên). Vd luật 4 cần đủ: TCP + có cờ SYN + IP đích thuộc nhóm `synack` hoặc `rst`.
- **Gói được so với các luật lần lượt từ luật 1 xuống.** Gặp luật đầu tiên khớp thì làm theo luật đó và **dừng, không xét
  các luật sau**. Không khớp luật nào trong 1–5 thì rơi vào luật 6 (im lặng).
- **Chỉ gói đầu của mỗi kết nối được xét.** Các gói sau của cùng kết nối đi theo kết quả của gói đầu (Linux ghi nhớ kết
  nối — conntrack).

Kernel làm việc này qua **2 bước**, mỗi gói đi lần lượt qua cả 2:

1. **Bảng `nat` — đổi đích (luật 1–5).** Gói khớp luật nào thì được chuyển hướng (REDIRECT) về cổng tương ứng trên chính
   gateway `.1`. Gói không khớp luật nào thì giữ nguyên IP đích ở ngoài, mà gateway không chuyển tiếp gói đi đâu
   (`ip_forward = 0`) nên gói bị bỏ (luật 6).
2. **Bảng `filter` — cho vào hay không.** Gateway chỉ nhận gói tới cổng 53, các cổng INetSim và 60001–60003 (60003 thì
   trả ICMP unreachable). Gói tới cổng khác bị DROP.

**Ví dụ (MIPS):** mã độc gửi 2 gói SYN tới cùng IP `203.0.112.1`. 10 bit cuối = 0 × 256 + 1 = 1 → nhóm `synack` (0–1).

| Luật | SYN tới `:23` (Telnet, cổng hay bị quét) | SYN tới `:9999` (cổng khác) |
|---|---|---|
| 1 (DNS cổng 53) | Không khớp: cổng 23 | Không khớp: cổng 9999 |
| 2 (cổng INetSim) | Không khớp: 23 không trong danh sách | Không khớp: 9999 không trong danh sách |
| 3 (SYN + cổng quét + nhóm `synack`) | **Khớp đủ 3 điều kiện → REDIRECT về `.1:60001`, dừng** | Không khớp: thiếu điều kiện cổng quét |
| 4 (SYN + nhóm `synack` / `rst`) | Không xét (đã dừng ở luật 3), dù gói này cũng đủ điều kiện luật 4 | **Khớp → REDIRECT về `.1:60002`, dừng** |
| Bước 2, `filter` | Cổng 60001 được nhận → chương trình Python trả SYN-ACK | Cổng 60002 được nhận nhưng không ai nghe → kernel trả RST |
| Máy IoT thấy | "Cổng mở" | "Cổng đóng" |

Gói `:23` cho thấy vì sao thứ tự quan trọng: nó khớp cả luật 3 lẫn luật 4, nhưng luật 3 đứng trước nên được SYN-ACK
chứ không phải RST.

| Gói mã độc gửi | Số từ IP đích | Khớp | Kết quả |
|---|---|---|---|
| UDP 8.8.8.8:53 hỏi tên C2 | — | luật 1 | dnsmasq trả "C2 = 192.168.n.1" |
| SYN tới `203.0.112.10:23` (Telnet) | 10 bit cuối = 10 → nhóm `rst` (2–46) | luật 4 | RST: "cổng đóng" |
| SYN tới `203.0.113.45:23` | 10 bit cuối = 1 × 256 + 45 = 301 → không nhóm nào | luật 6 | Im lặng |
- Gói trả lời được gắn **TTL** như gói từ máy ở xa (48–60, 112–118), vì dataset có đặc trưng TTL.
- Tỉ lệ hiệu chỉnh theo số đo trong dataset (`recvfrom` của strace, cờ RST / ACK / ICMP của pcap): cách làm và kết quả ở
  [`05_compare_with_cic.md`](05_compare_with_cic.md).
- Chế độ đối chiếu: `--inetsim` (INetSim trả lời **mọi** cổng — làm mã độc gửi ít đi, lệch dataset) và không cờ = cô lập
  (không ai trả lời gì).

### 3.4 Máy hàng xóm (D17, D18: MIPS / MIPSEL)

Ở CIC các máy IoT chạy cùng đợt chung **một mạng lớp 2** và **cùng MAC** (QEMU không đặt MAC), nên gói quét đi ra của máy
B lọt vào card mạng của máy A. tshark của A ghi gói đó vào pcap, card của A đếm vào sar; nhân của A thấy MAC đích không
phải của mình (là gateway bên B) nên bỏ ở tầng 2 → không trả lời, strace không đổi. Trong dataset khoảng 45 % gói pcap
MIPS là gói như vậy (SYN Telnet, TTL ~63); mẫu gần như im vẫn nhận ~10 gói lạ / giây.

```
 máy B (QEMU) ──gói SYN ra──► tap0 (netns sbx-mips-2) ──► gw0 (responder / im lặng) như mục 3.3
                                 │
                                 │ neighbors.py (Ubuntu, root): socket AF_PACKET trên tap0 của từng máy
                                 │   chép với xác suất p, TTL − 1, GIỮ MAC đích gốc
                                 ▼
 máy A (QEMU) ◄── bản chép ── tap0 (netns sbx-mips) ── tshark ghi vào network.pcap của A; nhân A bỏ (MAC khác)
```

| Điểm | Cách |
|---|---|
| Chép gói nào | Chỉ IPv4 do **chính máy gửi** (IP nguồn = IP máy), tới đích **ngoài 192.168.0.0/16**, gửi ra (không chép gói đi vào máy, kể cả bản chép → không có vòng). Không chép gói tới gateway / worker / máy IoT → strace máy nhận không đổi |
| Chép sang đâu | Mọi máy **cùng chip** đang chạy (đã gửi gói), mỗi máy nhận với xác suất `NB_<CHIP>` |
| Xác suất | Đo từ dataset (`experiments/inbound_packets_20261028/neighbor_calib.py`): ARM 0,206, MIPS 0,322, MIPSEL 0,225. Dùng MIPS / MIPSEL (D18); ARM tắt (theo đầu ra E9 pcap xấu đi), x86 tắt (p 0,944 làm gói nhận gấp 3,5 dataset; 3 máy làm máy chậm). Chép thêm quảng bá (`NB_BCAST=1`) đã thử, bỏ |
| Bật / tắt | `NB_ON` + `NB_<CHIP>` trong `$SBX_VAR/responder.conf`; `sandbox run --silent` tự `sandbox_net.sh nb-up` (1 tiến trình cho mọi máy của lượt) và `nb-down` khi xong; `run_resp.sh NB=1` bật cho riêng 1 lượt rồi trả lại. Thông số ghi ở `run.json` → `fake_net.neighbors`, tên tập thêm `+nb-<mã>` |
| Log | `$SBX_VAR/run/neighbors.log`: mỗi phút số gói ra / bản chép vào từng máy |

Giới hạn đã biết:
- ARM: card ra (`eth1`) không thuộc bridge, không promiscuous → bản chép gần như không vào máy, **sar ARM không tăng**
  (pcap vẫn có vì tshark bắt ở `tap0`). MIPS / MIPSEL: `eth0` là cổng `br-lan` nên nhận và đếm.
- Lượng gói hàng xóm phụ thuộc mẫu chạy cùng lúc (một máy quét mạnh chiếm phần lớn) → đổi bộ hash là đổi nền gói lạ.
- Lượt 1 (28/10) từng đổi MAC đích = MAC máy nhận → máy nhận trả RST cho mọi SYN, strace MIPS −34 %; bỏ từ lượt 2.

### 3.5 Bảo đảm cô lập

| Lớp | Cách |
|---|---|
| Cấu trúc | Máy IoT chỉ có cáp tới `gw0`; Ubuntu không có IP trong dải của máy IoT; `ip_forward = 0` |
| Tường lửa phòng máy IoT | Gói từ máy IoT vào worker chỉ được tới cổng 8011 (tải mẫu); đi qua `br0` chỉ được ra `gw0` |
| Máy hàng xóm | Chỉ chép khung một chiều giữa các `tap0` (socket mở trong từng netns rồi quay về netns gốc); không tạo card, route hay đường IP nào giữa các phòng |
| Card NAT của Ubuntu | Rút khi chạy mẫu (lab tự cắm lúc cài phần mềm rồi rút); không có route ra ngoài |
| Kiểm thật trước mỗi lượt | Đặt một máy dò vào đúng vị trí máy IoT, thử kết nối đi mọi nơi: chỉ tới được cổng 8011; Ubuntu, laptop, máy IoT khác, Internet đều phải bị chặn. Không đạt → không chạy mẫu |

## 4. Luồng dữ liệu

```
 mẫu (zip mã hoá) ─► Ubuntu: giải nén + xếp hàng theo chip ─► sandbox run (theo đợt từng chip)
   ─► máy IoT: strace + sar 120 s, tshark ghi gói ─► runs/<chip>/<lượt>/: strace.log, sar.out, network.pcap, run.json
   ─► sandbox convert ─► features/_<tập>/<chip>/{strace,sar,pcap}.parquet  (cùng cột, cùng cửa sổ dataset)
   ─► laptop (menu "Lấy kết quả") ─► so với dataset (05) / pipeline mô hình (03)
```

| Bước | Chi tiết |
|---|---|
| Mẫu vào | `src/download_samples.py` tải theo `hash_list.csv`, nén zip AES → Google Drive → Ubuntu kéo về, **chỉ giải nén trong Ubuntu**, nhận chip bằng lệnh `file` như CIC |
| Chạy | Theo đợt từng chip (hết chip này sang chip khác), số máy và khoảng cách bắt đầu theo chip như CIC |
| Trong máy IoT | Worker CIC không sửa chuỗi lệnh: image mới mỗi mẫu, tải mẫu, `sar -o sar.out 1`, `strace -f -tt -T -y -yy -s 2048`, 120 s |
| Lấy log | `sync` xong mới tắt, đọc log từ ổ đĩa ảo (mẫu phá máy IoT vẫn lấy được) |
| Convert | strace: cửa sổ 20 syscall trượt 1 · sar: 1 dòng / giây (sadf 12.7.9) · pcap: 10 gói, 39 đặc trưng CICIoT2023 |
| Ghi lại | `run.json` mỗi lượt: bản code đã chạy, QEMU / tshark, thông số mạng + responder, phần cứng, tải máy chủ, chất lượng log |

Tên tập ghi điều kiện chạy, không trộn: vd `_silent+resp-835db3+q62+hw8x3` = mạng im lặng + responder bộ tỉ lệ `835db3`,
QEMU 6.2, máy ảo 8 vCPU, 3 máy IoT cùng chip (chi tiết: [`03_data_for_tam.md`](03_data_for_tam.md) mục 2).

## 5. Quyết định chính và đánh đổi

| Quyết định | Vì sao | Đổi lại |
|---|---|---|
| Giữ nguyên image, lệnh QEMU, worker CIC | Chính chúng sinh ra cột dataset (số card = số cột sar…) | Không tối ưu được gì bên trong máy IoT |
| QEMU 6.2 / tshark 3.6 như worker CIC (D15) | Như Dockerfile CIC; sar MIPS gần dataset hơn ~13 % | Thêm `/opt/jammy` 1,8 GB; bản lúc CIC chạy không chắc chắn |
| Mạng im lặng + responder (D15) | Giống "Internet thật nhìn từ máy IoT" mà vẫn cô lập; INetSim trả lời quá nhiều → mã độc gửi ít đi | Không giả được gói Internet gửi về không phải trả lời (sar nhận thiếu 85–95 %), không có C2 thật (họ hiếm im lặng) |
| Máy hàng xóm cho MIPS / MIPSEL (D17, D18) | Gói lạ ở CIC là gói quét của máy cùng đợt; sar nhận MIPS / MIPSEL 1,2 → 9,9 gói/s (ds 17–18), strace không đổi | pcap: gói thêm toàn SYN → tỉ lệ syn vượt, TTL lệch (thiếu gói trả lời là việc của responder); ARM pcap xấu đi theo E9 → tắt (D18); x86 không dùng được |
| Số máy / nhịp theo chip như CIC; phần cứng máy ảo tính động (D14) | CIC không công bố máy chủ; số máy đọc được từ dataset | x86 máy IoT chậm hơn CIC (3 máy chỉ ~½ dataset; 1 máy ~70 %) |
| Lấy log từ ổ đĩa ảo thay vì boot lại như CIC | Mẫu phá máy IoT vẫn lấy được log | Khác cách CIC (cùng file) |
| Phần I không realtime (D9 cho Phần II) | Bộ đọc realtime ăn 40–75 % vCPU / máy → máy IoT chậm | Phải chạy xong mới có dữ liệu |
| Tách tập theo điều kiện (D7) | Mạng, QEMU, phần cứng đều đổi phân phối | Nhiều tập nhỏ |
| Chỉ so lượt chạy cùng tốc độ máy IoT (D21) | Máy IoT là QEMU giả lập trong máy ảo: máy IoT chậm thì mã độc gửi ít gói hơn. Sau khi VMware chạy tiếp Ubuntu từ trạng thái tạm dừng, x86 boot 46–74 s (bật mới 37–42 s), sar xa dataset gấp đôi, lệch hơn mọi núm đã chỉnh | Trước lượt đo tắt hẳn Ubuntu rồi bật lại, không để laptop sleep / tắt giữa lượt, không chạy việc nặng trên laptop; sau lượt kiểm boot (`experiments/ntp_x86_20261030/boot_time.py`) |

## 6. Cấu hình hiện tại

| | Giá trị |
|---|---|
| Máy ảo | Ubuntu 24.04 (kernel 7.0), 8 vCPU / 12 GB, ổ 50 GB |
| QEMU / tshark | 6.2 / 3.6 (gói Ubuntu 22.04, `/opt/jammy-qemu/switch.sh on`) |
| Thời gian / mẫu | 120 s |
| Số máy, nhịp | ARM 2 máy cách 60 s · MIPS / MIPSEL 3 máy cách 25 s · x86 1 máy (D17, D18; mặc định repo từ 6/12: `SLOTS_ARM="2"`, `SLOTS_X86="1"`) |
| Mạng | Im lặng + responder + DNS AAAA NODATA (D18) + máy hàng xóm MIPS / MIPSEL (D17, D18) + x86 tắt `sysntpd` (D20, `NTP_OFF`), `emu/sandbox/net/responder.conf`, `net/neighbors.py` |
| Kết quả so dataset | [`05_compare_with_cic.md`](05_compare_with_cic.md) mục 4 · `emu/sandbox/experiments/summary_20261027.md` |
