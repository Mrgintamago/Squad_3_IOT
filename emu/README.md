# emu/ — Giả lập thiết bị IoT

| Thư mục | Làm gì | Hướng dẫn |
|---|---|---|
| `cic_images/` | 4 image QEMU gốc của CIC (ARM, MIPS, MIPSEL, x86), SHA-256 trùng file CIC, Apache-2.0. Không sửa | `docs/research_notes/Phát hiện mã độc IoT bằng C/iot_emulation_kiem_chung.md` |
| `sandbox/` | **Hướng mới**: VMware Ubuntu chạy 4 máy IoT QEMU + máy biên, quy trình giống sandbox CIC (worker CIC, QEMU 6.2 / tshark 3.6 như CIC, mạng cô lập + responder giả Internet trả lời) để thu `strace`/`sar`/pcap | `sandbox/README.md` (cài từ đầu: mục 10) |
| `edge_openwrt/` | Hướng cũ, dùng cho demo: 1 máy ảo OpenWrt làm thiết bị biên, chạy `detector.py` nhận đặc trưng phát lại qua TCP | `edge_openwrt/README.md` |

Đã bỏ `setup_windows.ps1` (cài WSL2) ngày 2026-10-21: nhóm chốt dùng máy ảo VMware Ubuntu, không dùng WSL.
