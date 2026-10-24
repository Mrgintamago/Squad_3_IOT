# Handoff 2026-10-24: tiếp tục dựng sandbox trên máy thật (Quang)

## Prompt (dán vào session mới)

```text
Repo D:\DATN\Squad_3_IOC, nhánh feature/realtime. Trả lời tiếng Việt. Xong việc ghi docs/worklog/quang.md
(+ journal nếu có bài học). Commit không Co-Authored-By. Sửa lab.ps1 thì lab.sh phải sửa tương ứng.

Trạng thái (đã test trên máy thật 2026-10-24):
- lab.conf: VM_IP=192.168.252.129, VM_USER=wang, VMX D:\A\Ubuntu 64-bit.vmx (4 vCPU / 8 GB).
- Hyper-V ĐANG BẬT, chấp nhận (VMware chạy chậm hơn chút; không tắt vì Windows Hello ESS giữ VBS — xem
  handoff_2026-10-24_hyperv_boot_entry.md nếu sau này muốn tắt an toàn bằng mục khởi động riêng).
- lab doctor chạy thông: tự bật VM, bỏ IP card NAT, chép khoá SSH cho wang, SSH được.
- Ubuntu (wang@192.168.252.129): có internet (card NAT), CHƯA cài sandbox, CHƯA clone repo.

Việc:
1. Cài sandbox trong Ubuntu: SSH vào wang@192.168.252.129 (khoá C:\Users\xuanq\.ssh\id_ed25519),
   git clone repo, chạy bash emu/sandbox/lab.sh install. Xong thì lab doctor phải hết HỎNG.
2. Chạy thử trọn vòng: .\lab.ps1 (mục 8 / lab e2e) — bật → push Drive → chạy → kéo kết quả.
   CHẠY MẪU THẬT cần Sab/GVHD đồng ý, KHÔNG tự bật; dừng ở selftest / mẫu lành tính.
3. Test convert cần pyarrow (máy chưa có).
Mỗi lệnh lab tự đồng bộ code emu/sandbox sang Ubuntu. Theo dõi lab.log chỉ khi dùng bản lab.ps1 mới.
```

## Lỗi doctor đã sửa hôm nay (đã commit)
- `vmrun list` lúc 0 máy chạy trả 1 dòng → `$false.Count`=1 → tưởng VM đang chạy: bọc `@()` (lab.ps1).
- Nâng VM 4 vCPU/8 GB: trước kẹt vì lỗi trên; đã ghi được vào .vmx.
- Tắt Hyper-V làm khoá đăng nhập: bỏ, chỉ LƯU Ý; không đụng Windows Hello/ESS/CredGuard/policy;
  cần -ConfirmHelloRemoved + sao lưu + hyperv-restore.
- Dò IP nhận card NAT (192.168.100.130) lúc mới bật: bỏ qua NAT khi có card Host-only.
- doctor gọi `lab start` mà start dùng `die/exit` → doctor thoát trước bước SSH: StartFail/start_fail quay về doctor.

## Còn mở
- User Ubuntu thật là `wang` (không phải `sandbox`/`mychos` trong autoinst cũ). lab.conf đã đúng.
- Nút ESS: bật hay tắt mới là tắt ESS? kiểm trên máy rồi sửa chữ trong doctor.
- Repo GitHub đổi tên sang Squad_3_IOT.git: `git remote set-url origin https://github.com/Mrgintamago/Squad_3_IOT.git`.
