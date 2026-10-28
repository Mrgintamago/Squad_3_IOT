"""Đổi tên file / thư mục / dữ liệu sandbox Phần I sang tiếng Anh (28/10) và sửa mọi chỗ trỏ tới trong repo.
python -I -X utf8 rename_en.py <repo> [--apply] [--also <file>...]
Không --apply: chỉ in số file đổi tên + số chỗ thay theo từng luật. --also: file ngoài git cũng sửa nội dung (memory,
CLAUDE.local.md). Đổi tên = os.renames rồi `git add -A` (git tự nhận rename); không xoá gì.
"""
import os
import re
import subprocess
import sys

# Thư mục lần chạy đã xuất (outputs/results/sandbox/20261027/lan/<tên>) → tên mới
RUN_DIRS = {
    "arm_R1_im_lang_q82": "arm_R1_silent_q82", "arm_R2_co_lap_q82": "arm_R2_isolated_q82",
    "arm_K3_chot": "arm_K3_final", "arm_K3_lap1": "arm_K3_rep1", "arm_K3_lap2": "arm_K3_rep2",
    "arm_dot1": "arm_batch1", "arm_dot2": "arm_batch2",
    "mips_A_1may": "mips_A_1vm", "mips_K2_chot": "mips_K2_final", "mips_K2_lap1": "mips_K2_rep1",
    "mips_K2_lap2": "mips_K2_rep2", "mips_K3_2may": "mips_K3_2vm", "mips_K_1may": "mips_K_1vm",
    "mips_Kp_1may": "mips_Kp_1vm", "mips_R1_3may_q82": "mips_R1_3vm_q82", "mips_R3_1may_q82": "mips_R3_1vm_q82",
    "mips_dot1": "mips_batch1", "mips_dot2": "mips_batch2",
    "mipsel_dot1": "mipsel_batch1", "mipsel_dot2": "mipsel_batch2", "mipsel_lan1": "mipsel_round1",
    "x86_bo160_1may": "x86_set160_1vm", "x86_dot1_1may": "x86_batch1_1vm", "x86_dot2_1may": "x86_batch2_1vm",
    "x86_lan1_3may": "x86_round1_3vm",
}
# Cột runs.csv (lan_chay.csv cũ)
COLS = {"thu_muc": "folder", "nhan": "label", "ghi_chu": "note", "luot": "run", "bat_dau": "started",
        "tap_convert": "subset", "trang_thai": "status", "may_hong": "guest_damaged", "cuu_tu_dia": "recovered_from_disk",
        "sar_loi": "sar_error", "cua_so_strace": "strace_windows", "dong_sar": "sar_rows", "cua_so_pcap": "pcap_windows",
        "chat_luong": "quality"}

# (mẫu regex, thay bằng) theo thứ tự; dùng cho cả đường dẫn lẫn nội dung
RULES = [(re.escape(a), b) for a, b in [
    ("bo300_20261027", "set300_20261027"), ("cham_mo_hinh_20261027", "model_scoring_20261027"),
    ("do_may_20261026", "host_load_20261026"), ("dot_inetsim_20261025", "inetsim_batch_20261025"),
    ("goi_nhan_20261028", "inbound_packets_20261028"), ("so_dataset_20261026", "dataset_compare_20261026"),
    ("bao_cao_so_dataset_20261027", "dataset_comparison_20261027"), ("bao_cao_20261027", "report_20261027"),
    ("sua_script_cho_duyet", "script_changes_for_review"), ("tong_ket_20261027", "summary_20261027"),
    ("co_tren_ubuntu", "on_ubuntu"), ("hashes300_test_kin", "hashes300_sealed_test"),
    ("hashes300_san2", "hashes300_floor2"), ("pick_con", "pick_subset"),
    ("cham_e9_chi_tiet", "score_e9_detail"), ("cham_e9", "score_e9"), ("lan_cham", "scoring_runs"),
    ("net/hang_xom.py", "net/neighbors.py"), ("goi_nhan.py", "inbound_layers.py"), ("goi_nhan.md", "inbound_layers.md"),
    ("hang_xom.py", "neighbor_traffic.py"), ("hang_xom.md", "neighbor_traffic.md"), ("hx_calib", "neighbor_calib"),
    ("ket_qua_ram_2026-10-21", "results_ram_2026-10-21"), ("ket_qua.md", "results.md"),
    ("bang_so", "numbers_table"), ("bo_hash", "per_hash"), ("bo160", "set160"),
    ("index_ca_ngay", "index_full_day"), ("k4_so", "k4_numbers"), ("lan_chay_20261027", "runs_20261027"),
    ("lap_lai_tong", "repeatability_total"), ("lap_lai", "repeatability"),
    ("tan_cong", "attacks"), ("xuat_cho_tam", "export_for_tam"), ("bo_muc3", "set_section3"),
    ("01_kien_truc", "01_architecture"), ("02_cai_dat", "02_install"), ("03_du_lieu_cho_Tam", "03_data_for_tam"),
    ("04_cach_hoat_dong", "04_how_it_works"), ("05_so_voi_cic", "05_compare_with_cic"),
    ("lanh_tinh", "benign"), ("tap_gop", "merged"), ("lan_chay.csv", "runs.csv"), ("20261027/lan/", "20261027/runs/"),
    ("testkin", "sealed"), ("truoc_hx", "before_nb"),
]] + [
    (r"\ban_(345|5|chip_cost|chip_wave|short|auc|batch|host)\.py", r"analyze_\1.py"),
    (r"\bhuong(?=\.py|_k2|_k3|_kp|_set160\b|\b)", "direction"),
    (r"\bphan_tich(?=\.sh|\b)", "analyze"),
    (r"\bsar_so(?=\.py|_arm|_mips|\b)", "sar_numbers"),
    (r"_gio\b", "_time"),
] + [(rf"\b{re.escape(a)}\b", b) for a, b in RUN_DIRS.items()]
# Chỉ nội dung (khoá cấu hình / JSON / lệnh của máy hàng xóm)
CONTENT = [
    (r"\bhang_xom\b", "neighbors"), (r"\bHX_(ON|ARM|MIPS|MIPSEL|X86|PID|<CHIP>)\b", r"NB_\1"),
    (r"\bhx-(up|down)\b", r"nb-\1"), (r"\+hx-", "+nb-"), (r"\bhx_(param|down)\b", r"nb_\1"), (r"\bHX=1\b", "NB=1"),
    (r"`hx-<", "`nb-<"),
]
TEXT_EXT = {".md", ".py", ".sh", ".ps1", ".txt", ".jsonl", ".json", ".csv", ".conf", ".example", ".tsv", ".html", ""}
ROOTS = ("emu/sandbox/", "docs/sandbox/", "outputs/results/sandbox/")


def sub_all(s, rules, counts):
    for i, (p, r) in enumerate(rules):
        s, n = re.subn(p, r, s)
        counts[i] = counts.get(i, 0) + n
    return s


def main():
    repo = sys.argv[1]
    apply = "--apply" in sys.argv
    also = sys.argv[sys.argv.index("--also") + 1:] if "--also" in sys.argv else []
    files = subprocess.run(["git", "-C", repo, "ls-files", "-z"], capture_output=True, text=True,
                           encoding="utf-8").stdout.split("\0")
    files = [f for f in files if f and not f.startswith("dataset/")]
    moves, pc = {}, {}
    for f in files:
        if f.startswith(ROOTS):
            n = sub_all(f, RULES, pc)
            if n != f:
                moves[f] = n
    print(f"đổi tên {len(moves)} file")
    cc = {}
    changed = []
    for f in files + also:
        path = f if os.path.isabs(f) else os.path.join(repo, f)
        if os.path.splitext(f)[1].lower() not in TEXT_EXT or not os.path.isfile(path):
            continue
        if "/run_json/" in f or f.endswith("rename_20261028/rename_en.py"):
            continue                             # run.json là bản ghi gốc (đường dẫn lúc chạy): giữ nguyên
        raw = open(path, "rb").read()
        if b"\0" in raw:
            continue
        try:
            s = raw.decode("utf-8")
        except UnicodeDecodeError:
            continue
        n = sub_all(sub_all(s, RULES, cc), CONTENT, {})
        if f.endswith("lan_chay.csv"):           # tiêu đề cột
            head, _, rest = n.partition("\n")
            n = ",".join(COLS.get(c, c) for c in head.split(",")) + "\n" + rest
        if n != s:
            changed.append(f)
            if apply:
                open(path, "wb").write(n.encode("utf-8"))
    print(f"sửa nội dung {len(changed)} file")
    for i, (p, r) in enumerate(RULES):
        if pc.get(i) or cc.get(i):
            print(f"  {p[:40]:40} → {r:28} tên {pc.get(i, 0):4}  nội dung {cc.get(i, 0):4}")
    if apply:
        for a, b in moves.items():
            os.renames(os.path.join(repo, a), os.path.join(repo, b))
        subprocess.run(["git", "-C", repo, "add", "-A", "--", *ROOTS], check=True)
        print("đã đổi tên + git add")
    else:
        for a, b in list(moves.items())[:400]:
            if "/runs/" not in b and "/benign/" not in b and "/merged/" not in b and "run_json" not in b:
                print(f"  {a} → {b}")


if __name__ == "__main__":
    main()
