# Handoff 2026-10-24: tắt Hyper-V bằng mục khởi động riêng, chỉ 1 lần (Quang)

Nhánh `feature/realtime`, sau commit `7700140`. Viết lại cách `lab.ps1` tắt Hyper-V để **không thể** khoá đăng nhập
Windows nữa. Sự cố đã gặp: `docs/journal/quang.md` mục "Tắt Hyper-V/VBS bằng script làm khoá đăng nhập Windows".

## Prompt (dán vào phiên mới)

```text
Repo Squad_3_IOC, nhánh feature/realtime. Trả lời tiếng Việt. Xong việc ghi docs/worklog/quang.md + docs/journal/quang.md
(CLAUDE.local.md). Commit không có Co-Authored-By. Sửa gì ở lab.ps1 thì lab.sh cũng phải có lệnh tương ứng (với phần
chỉ có trên Windows thì lab.sh in "chỉ có trên Windows").

LUẬT CỨNG CHO PHIÊN NÀY:
- KHÔNG chạy trên máy thật bất kỳ lệnh nào đổi cấu hình: bcdedit /set|/copy|/delete|/bootsequence|/default|/timeout,
  reg add/delete, manage-bde -protectors, Enable/Disable-WindowsOptionalFeature, shutdown. Không chạy thật
  `lab.ps1 doctor`, `hyperv-*`. Lệnh chỉ đọc cũng phải hỏi trước nếu cần quyền admin.
- Chỉ sửa code + thử khô (Start-Process / bcdedit / manage-bde bị thay bằng hàm giả), parse bằng
  [System.Management.Automation.Language.Parser]::ParseFile.
- Thử thật lần đầu chỉ trên máy ảo Windows 11 có snapshot, rồi mới tới laptop, từng bước và khi người dùng đồng ý.

Việc: thay cách tắt Hyper-V trong emu/sandbox/lab.ps1 bằng "mục khởi động riêng, chỉ khởi động 1 lần".
Đọc trước: docs/handoff_2026-10-24_hyperv_boot_entry.md (file này) — thiết kế, điều kiện fail-safe, cách thử,
tiêu chí xong. Rồi đọc lab.ps1: Fix, RestartWindows, HyperVOff, HyperVRestore, đoạn "Ảo hoá phần cứng và Hyper-V"
trong Doctor; README.md mục 10.9 "Không đăng nhập được sau khi tắt Hyper-V/VBS".
Trước khi sửa: nói lại thiết kế bằng lời của bạn + danh sách lệnh sẽ đổi gì trên máy, chờ người dùng xác nhận.
```

## Vì sao cách hiện tại (HyperVOff) vẫn chưa đủ

`HyperVOff` (commit `7700140`) đã an toàn hơn: không đụng Windows Hello / ESS / Credential Guard / policy, cần
`-ConfirmHelloRemoved`, sao lưu `hyperv_backup.json`, treo BitLocker, có `hyperv-restore`. Nhưng nó vẫn **sửa mục
khởi động chính** (`{current}`) và registry VBS/HVCI, nên nếu có gì sai thì lần khởi động sau vẫn hỏng, và phải vào
được Windows (hoặc WinRE) mới quay lại được. Đó là chỗ còn có thể "bị lại".

## Thiết kế mới

Ý chính: **không bao giờ sửa mục khởi động chính, không sửa registry, không sửa tính năng Windows.** Chỉ tạo thêm 1 mục
khởi động bản sao có `hypervisorlaunchtype off`, và chỉ vào mục đó **1 lần** bằng `bcdedit /bootsequence`. Lần khởi
động sau, Windows tự về mục chính, không cần làm gì.

```
bcdedit /copy {current} /d "Windows - lab (khong Hyper-V)"     -> in ra {GUID mới}
bcdedit /set {GUID} hypervisorlaunchtype off
# mỗi lần muốn chạy sandbox nhanh:
manage-bde -protectors -disable C: -RebootCount 1                (chỉ khi BitLocker đang bật)
bcdedit /bootsequence {GUID}                                     (chỉ lần khởi động kế tiếp)
shutdown /r /t 3
# gỡ hẳn:
bcdedit /delete {GUID}
```

Vì sao fail-safe:

| Rủi ro | Vì sao không còn khoá máy |
|---|---|
| Windows Hello PIN / ESS hỏng trong mục không Hyper-V (khoá PIN nằm trong VBS) | Chỉ hỏng trong lần khởi động đó. Ở màn hình đăng nhập bấm nút nguồn → Restart: `bootsequence` đã dùng xong nên máy về mục chính, PIN chạy lại. Không cần WinRE, không cần internet |
| Registry VBS / HVCI / ESS bị đổi | Không đổi gì. Không có hypervisor thì VBS tự không chạy trong lần đó; mục chính vẫn y nguyên |
| Tính năng VirtualMachinePlatform / WSL2 / Docker | Không gỡ. Chỉ không chạy trong lần khởi động không Hyper-V |
| Tạo mục bị lỗi giữa chừng | Mục mặc định (`bcdedit /default`) và `timeout` không bị đụng; mục mới lỗi thì `bcdedit /delete` |
| BitLocker đòi recovery key | Treo 1 lần khởi động trước `/bootsequence`. Mục chính không đổi nên lần về sau đo khớp như cũ. Vẫn in vị trí recovery key trước |
| Script chạy lại nhiều lần | Tìm mục đã có theo mô tả + GUID lưu trong `emu/sandbox/hyperv_entry.json`; không tạo bản sao thứ 2 |

## Lệnh cần làm trong lab.ps1 (và lab.sh in "chỉ có trên Windows")

| Lệnh | Làm gì |
|---|---|
| `doctor` | Hyper-V bật chỉ là LƯU Ý (như hiện tại). Gợi ý `hyperv-boot` nếu muốn đo không Hyper-V. **Bỏ** đường tắt bằng registry (`HyperVOff`) |
| `hyperv-boot` | Kiểm trước → tạo mục nếu chưa có (lưu GUID) → treo BitLocker nếu bật → `/bootsequence {GUID}` → hỏi y/n khởi động lại (`RestartWindows`, tắt mềm máy ảo trước) |
| `hyperv-entry-remove` | `bcdedit /delete {GUID}` (chỉ GUID đã lưu và mô tả khớp), xoá `hyperv_entry.json` |
| `hyperv-restore` | Giữ lại cho máy đã bị bản cũ sửa registry (đọc `hyperv_backup.json`) |

Kiểm trước khi `hyperv-boot` (chỉ đọc, in kết quả):
- ESS (`Scenarios\SecureBiometrics` Enabled=1), Windows Hello / KeyGuard, "chỉ cho đăng nhập bằng Windows Hello"
  (`HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\PasswordLess\Device` `DevicePasswordLessBuildVersion=2`):
  không chặn nữa, nhưng nói rõ "lần khởi động này có thể không đăng nhập được bằng PIN/khuôn mặt; dùng mật khẩu, hoặc
  bấm Restart ở màn hình đăng nhập để về Windows bình thường".
- BitLocker ổ hệ thống (như `$BitLockerCmd` hiện tại; không đọc được trạng thái thì dừng).
- Đang ở đâu: không admin thì dựa vào `HypervisorPresent` + VBS status; đang ở mục không Hyper-V thì in "đang trong
  lần khởi động không Hyper-V; khởi động lại là về bình thường".
- Đã có `/bootsequence` đang chờ thì báo, không đặt chồng.

Ghi chú khi viết:
- `{current}`, `{GUID}` phải để trong nháy khi gọi từ PowerShell (`bcdedit /copy '{current}' ...`), nếu không PowerShell
  hiểu `{...}` là scriptblock.
- Lấy GUID từ đầu ra `bcdedit /copy` bằng regex `\{[0-9a-fA-F-]{36}\}`, không dựa vào câu chữ (Windows tiếng Việt khác).
- Mọi lệnh admin đi qua `Fix -Admin` (dừng ở lệnh lỗi đầu tiên, đọc lại lỗi). Bước tạo mục và bước ghi GUID phải ở
  cùng 1 cửa sổ admin; ghi GUID hỏng thì xoá luôn mục vừa tạo.
- Không dùng `-Yes` để tự đồng ý bước khởi động lại.

## Cách thử

1. Parse `lab.ps1`, `bash -n lab.sh`.
2. Thử khô như `t_hv.ps1` của phiên trước: dot-source lab.ps1 (bỏ dòng `Main ...`, đổi `$HostDir`), thay
   `Start-Process`, `AskYN`, `RestartWindows`, `RegVal` bằng hàm giả; script admin sinh ra phải parse 0 lỗi; kiểm
   trước tiên là hàm giả được gọi (ghi file đánh dấu), không phải cmdlet thật.
3. Thử thật trên máy ảo Windows 11 (VMware, chụp snapshot trước), có PIN Windows Hello: `hyperv-boot` → vào mục không
   Hyper-V → kiểm `HypervisorPresent=False` → Restart → về mục chính, PIN chạy; `hyperv-entry-remove`. Có thể thêm
   BitLocker trong máy ảo (vTPM) để thử bước treo.
4. Chỉ sau đó, nếu người dùng đồng ý, mới thử trên laptop.

## Tiêu chí xong

- Không còn đường nào trong `lab.ps1` sửa `{current}` / `{default}`, `timeout`, registry DeviceGuard hay tính năng
  Windows, trừ `hyperv-restore` (chỉ để gỡ hậu quả bản cũ).
- Bước 1–3 ở trên đạt; README mục 10.9 cập nhật (dùng `hyperv-boot`; bị kẹt ở màn hình đăng nhập thì bấm Restart;
  vẫn giữ hướng dẫn WinRE).
- Đo 1 lượt mẫu Hyper-V bật vs tắt để biết có đáng tắt không (journal).

## Trạng thái máy Quang (đọc lúc 2026-10-24 ~11:15, chưa sửa)

- `hypervisorlaunchtype` đã về auto (hypervisor chạy, VBS status 2).
- `DeviceGuard\EnableVirtualizationBasedSecurity` = 0; `Scenarios\HypervisorEnforcedCodeIntegrity` Enabled = 0;
  `Scenarios\WindowsHello` Enabled = 0 (do bản cũ); `Scenarios\SecureBiometrics` Enabled = 1.
- Có khoá gõ sai `Scenarios\HypervisorEnforcedCodeIntegirity` (tạo lúc sửa trong WinRE) — vô dụng, có thể xoá.
- Không có `hyperv_backup.json` (bản cũ không sao lưu). Đặt lại về mặc định: `.\lab.ps1 hyperv-restore` (auto / VBS 1 /
  HVCI 1) — chỉ chạy khi người dùng muốn; `WindowsHello` = 1 thì đặt tay.

## Câu hỏi mở

- Nút "Sign in with an external camera or fingerprint reader": bật hay tắt mới là tắt ESS? Doctor đang ghi "tắt"
  theo người dùng; tài liệu Microsoft (theo trí nhớ) nói **bật** mục này thì ESS tắt. Kiểm trên máy thật rồi sửa chữ.
- GitHub báo repo đã chuyển sang `https://github.com/Mrgintamago/Squad_3_IOT.git`: `git remote set-url origin ...`.
