"""
Chuẩn hóa tên cột lời gọi hệ thống (strace) giữa bốn kiến trúc: bảng trước -> sau cho phụ lục báo cáo.

Không đổi cách tính đặc trưng: chỉ đọc lại đúng các hàm đang dùng trong features.py
(truncated_calls, semantic_name, _ALIASES, _sem_groups) và ghi ra mỗi tên gốc đi đâu, theo quy tắc nào, căn cứ gì.

Hai quy tắc của semantic_name (features.py):
    1. Cắt theo mẫu: bỏ "_" đầu; bỏ tiền tố "rt_"; bỏ hậu tố "_time64"; bỏ hậu tố "32" / "64".
    2. Tra bảng bí danh _ALIASES (vd mmap2 -> mmap, openat -> open, set_tls -> set_thread_area).
Trong cùng một kiến trúc, các cột có cùng tên chung được cộng số đếm theo từng dòng (_sem_expr).

Tệp này thuộc phần rà soát báo cáo (docs/review), KHÔNG phải một bước của pipeline chung (run_offline.py).

Đầu ra docs/review/tamhv14_rename/:
    tamhv14_names.csv           một dòng cho mỗi tên cột Call_* gốc (hợp 4 kiến trúc = 181): có ở kiến trúc nào, xử lý (bỏ /
                        giữ nguyên / đổi tên), các bước quy tắc đã áp dụng, tên chung, nhóm biến thể, mã nguồn căn cứ,
                        mô tả trong description.xlsx, số Hash khác 0 ở từng kiến trúc (lấy từ tamhv14_domain.py nếu có)
    tamhv14_per_arch.csv        số cột theo kiến trúc: Call_* gốc -> bỏ 23 cột cắt cụt -> sau chuẩn hóa; số tên chung gom >= 2 cột
    tamhv14_merged_within_arch.csv  các tên chung gom >= 2 cột trong CÙNG một kiến trúc: từng cột thành phần, số Hash khác 0 theo
                        nhóm nhãn, số Hash dùng >= 2 biến thể (nơi việc cộng số đếm thực sự gộp hai biến thể)
    tamhv14_sources.csv         nguồn căn cứ: mã, tài liệu, vị trí, câu trích nguyên văn
    tamhv14_rename_diff.txt     dạng diff: mỗi tên chung bị thay đổi, các dòng "-" là tên gốc, dòng "+" là tên chung
    tamhv14_summary.json        181 -> 158 -> 133, giao 4 kiến trúc, số tên đổi theo nhóm, số tên chưa có căn cứ

Chạy (từ gốc repo):  python docs/review/scripts/tamhv14_rename_table.py
"""

import json
import os
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "src"))

import duckdb
import pandas as pd
import pyarrow.parquet as pq

import config as cfg
from offline import features as F

OUT_DIR = os.path.join(ROOT, "docs", "review", "tamhv14_rename")
PFX = "tamhv14_"   # quy ước: mọi tệp code / đầu ra của phần rà soát này có tiền tố tamhv14
DOMAIN_COLUMNS = os.path.join(ROOT, "docs", "review", "tamhv14_domain", "tamhv14_columns.csv")
PREFIX = cfg.STRACE_CALL_PREFIX
GROUP_SQL = ("CASE WHEN MalwareFamily = 'Benign' THEN 'Benign' WHEN MalwareFamily = 'Mirai' THEN 'Mirai' "
             "WHEN MalwareFamily IN ('Unknown', 'unknown') THEN 'Unknown' ELSE 'Mã độc khác' END")
LABEL_GROUPS = ("Benign", "Mirai", "Mã độc khác", "Unknown")

# Mã nguồn căn cứ. M = Linux man-pages, commit ae6b2218 (bản sao github.com/mkerrisk/man-pages; bản web
# man7.org/linux/man-pages/man2/<trang>.2.html); G = glibc, commit 04e750e7 (bản sao github.com/bminor/glibc);
# D1 = description.xlsx của bộ dữ liệu.
MAN = "https://github.com/mkerrisk/man-pages/blob/ae6b221882ce71ba82fcdbe02419a225111502f0/man2/"
GLIBC = "https://github.com/bminor/glibc/blob/04e750e75b73957cf1c791535a3f4319534a52fc/"
SOURCES = [
    ("M-llseek", "llseek(2)", MAN + "llseek.2",
     "The _llseek() system call repositions the offset of the open file description associated with the file "
     "descriptor fd to the value (offset_high << 32) | offset_low"),
    ("M-syscalls-select", "syscalls(2)", MAN + "syscalls.2",
     "while other architectures have sys_select() and sys_mmap() corresponding to __NR_select and __NR_mmap, on i386 "
     "one finds old_select() and old_mmap() ... there is a __NR__newselect that corresponds directly to sys_select()"),
    ("M-syscalls-getrlimit", "syscalls(2)", MAN + "syscalls.2",
     "In Linux 2.4, a new version of getrlimit(2) appeared, with the old and the new kernel routines being named "
     "sys_old_getrlimit() (slot __NR_getrlimit) and sys_getrlimit() (slot __NR_ugetrlimit)."),
    ("M-syscalls-set_tls", "syscalls(2)", MAN + "syscalls.2",
     "set_tls(2) 2.6.11 ARM OABI/EABI only (constant has __ARM_NR prefix)"),
    ("M-chown", "chown(2)", MAN + "chown.2",
     "The original Linux chown(), fchown(), and lchown() system calls supported only 16-bit user and group IDs. "
     "Subsequently, Linux 2.4 added chown32(), fchown32(), and lchown32(), supporting 32-bit IDs."),
    ("M-getuid", "getuid(2)", MAN + "getuid.2",
     "The original Linux getuid() and geteuid() system calls supported only 16-bit user IDs. Subsequently, Linux 2.4 "
     "added getuid32() and geteuid32(), supporting 32-bit IDs."),
    ("M-getgid", "getgid(2)", MAN + "getgid.2",
     "The original Linux getgid() and getegid() system calls supported only 16-bit group IDs. Subsequently, Linux 2.4 "
     "added getgid32() and getegid32(), supporting 32-bit IDs."),
    ("M-setuid", "setuid(2)", MAN + "setuid.2",
     "The original Linux setuid() system call supported only 16-bit user IDs. Subsequently, Linux 2.4 added "
     "setuid32() supporting 32-bit IDs."),
    ("M-setgid", "setgid(2)", MAN + "setgid.2",
     "The original Linux setgid() system call supported only 16-bit group IDs. Subsequently, Linux 2.4 added "
     "setgid32() supporting 32-bit IDs."),
    ("M-setresuid", "setresuid(2)", MAN + "setresuid.2",
     "The original Linux setresuid() and setresgid() system calls supported only 16-bit user and group IDs. "
     "Subsequently, Linux 2.4 added setresuid32() and setresgid32(), supporting 32-bit IDs."),
    ("M-fcntl", "fcntl(2)", MAN + "fcntl.2",
     "The original Linux fcntl() system call was not designed to handle large file offsets (in the flock structure). "
     "Consequently, an fcntl64() system call was added in Linux 2.4."),
    ("M-stat", "stat(2)", MAN + "stat.2",
     "three successive versions of stat(): sys_stat() (slot __NR_oldstat), sys_newstat() (slot __NR_stat), and "
     "sys_stat64() (slot __NR_stat64) on 32-bit platforms such as i386. ... Similar remarks apply for fstat() and "
     "lstat()."),
    ("M-truncate", "truncate(2)", MAN + "truncate.2",
     "The original Linux truncate() and ftruncate() system calls were not designed to handle large file offsets. "
     "Consequently, Linux 2.4 added truncate64() and ftruncate64() system calls that handle large files."),
    ("M-getdents", "getdents(2)", MAN + "getdents.2",
     "The original Linux getdents() system call did not handle large filesystems and large file offsets. "
     "Consequently, Linux 2.4 added getdents64(), with wider types for the d_ino and d_off fields."),
    ("M-statfs", "statfs(2)", MAN + "statfs.2",
     "The original Linux statfs() and fstatfs() system calls were not designed with extremely large file sizes in "
     "mind. Subsequently, Linux 2.6 added new statfs64() and fstatfs64() system calls that employ a new structure, "
     "statfs64."),
    ("M-sendfile", "sendfile(2)", MAN + "sendfile.2",
     "The original Linux sendfile() system call was not designed to handle large file offsets. Consequently, "
     "Linux 2.4 added sendfile64(), with a wider type for the offset argument."),
    ("M-pread", "pread(2)", MAN + "pread.2",
     "On Linux, the underlying system calls were renamed in kernel 2.6: pread() became pread64(), and pwrite() "
     "became pwrite64(). The system call numbers remained the same."),
    ("M-getrlimit", "getrlimit(2)", MAN + "getrlimit.2",
     "The name of the glibc wrapper function is prlimit(); the underlying system call is prlimit64()."),
    ("M-mmap2", "mmap2(2)", MAN + "mmap2.2",
     "The mmap2() system call provides the same interface as mmap(2), except that the final argument specifies the "
     "offset into the file in 4096-byte units (instead of bytes, as is done by mmap(2))."),
    ("M-sigaction", "sigaction(2)", MAN + "sigaction.2",
     "with the addition of real-time signals in Linux 2.2, the fixed-size, 32-bit sigset_t type supported by that "
     "system call was no longer fit for purpose. Consequently, a new system call, rt_sigaction(), was added to "
     "support an enlarged sigset_t type."),
    ("M-sigprocmask", "sigprocmask(2)", MAN + "sigprocmask.2",
     "The original Linux system call was named sigprocmask(). However, with the addition of real-time signals in "
     "Linux 2.2 ... a new system call, rt_sigprocmask(), was added to support an enlarged sigset_t type."),
    ("M-sigreturn", "sigreturn(2)", MAN + "sigreturn.2",
     "The original Linux system call was named sigreturn(). However, with the addition of real-time signals in "
     "Linux 2.2, a new system call, rt_sigreturn() was added to support an enlarged sigset_t type."),
    ("M-sigsuspend", "sigsuspend(2)", MAN + "sigsuspend.2",
     "The original Linux system call was named sigsuspend(). However, with the addition of real-time signals in "
     "Linux 2.2 ... a new system call, rt_sigsuspend(), was added to support an enlarged sigset_t type."),
    ("M-open", "open(2)", MAN + "open.2",
     "The openat() system call operates in exactly the same way as open(), except for the differences described "
     "here."),
    ("M-unlink", "unlink(2)", MAN + "unlink.2",
     "The unlinkat() system call operates in exactly the same way as either unlink() or rmdir(2) (depending on "
     "whether or not flags includes the AT_REMOVEDIR flag) except for the differences described here."),
    ("M-pipe", "pipe(2)", MAN + "pipe.2", "If flags is 0, then pipe2() is the same as pipe()."),
    ("M-inotify_init", "inotify_init(2)", MAN + "inotify_init.2",
     "If flags is 0, then inotify_init1() is the same as inotify_init()."),
    ("M-umount", "umount(2)", MAN + "umount.2",
     "umount() and umount2() remove the attachment of the (topmost) filesystem mounted on target."),
    ("M-epoll_wait", "epoll_wait(2)", MAN + "epoll_wait.2",
     "The following epoll_pwait() call ... is equivalent to atomically executing the following calls: "
     "pthread_sigmask(SIG_SETMASK, &sigmask, &origmask); ready = epoll_wait(epfd, &events, maxevents, timeout); "
     "pthread_sigmask(SIG_SETMASK, &origmask, NULL);"),
    ("G-fstat", "glibc sysdeps/unix/sysv/linux/fstat64.c dòng 62-70",
     GLIBC + "sysdeps/unix/sysv/linux/fstat64.c#L62-L70",
     "kABI có non-LFS và time_t 32 bit cũ (arm, csky, i386, ...): fstat() được cài bằng "
     "__fstatat64_time64 (fd, \"\", buf, AT_EMPTY_PATH), hàm này gọi statx hoặc lời gọi fstatat64"),
    ("G-tls", "glibc TLS_INIT_TP: arm/tls.h dòng 35; mips/nptl/tls.h dòng 117; i386/nptl/tls.h dòng 193",
     GLIBC + "sysdeps/unix/sysv/linux/arm/tls.h#L35",
     "ARM: INTERNAL_SYSCALL_CALL (set_tls, (tcbp)); MIPS, i386: INTERNAL_SYSCALL_CALL (set_thread_area, ...)"),
    ("G-clock_gettime", "glibc sysdeps/unix/sysv/linux/clock_gettime.c dòng 33-34, 68",
     GLIBC + "sysdeps/unix/sysv/linux/clock_gettime.c#L33-L68",
     "#ifndef __NR_clock_gettime64 / # define __NR_clock_gettime64 __NR_clock_gettime ... "
     "r = INTERNAL_SYSCALL_CALL (clock_gettime64, clock_id, tp);"),
    ("G-clock_nanosleep", "glibc sysdeps/unix/sysv/linux/clock_nanosleep.c dòng 42-43, 48",
     GLIBC + "sysdeps/unix/sysv/linux/clock_nanosleep.c#L42-L48",
     "#ifndef __NR_clock_nanosleep_time64 / # define __NR_clock_nanosleep_time64 __NR_clock_nanosleep ... "
     "INTERNAL_SYSCALL_CANCEL (clock_nanosleep_time64, clock_id, flags, req, ...)"),
    ("D1", "description.xlsx, sheet strace (cột Description)", "description.xlsx",
     "Tên gốc và tên chung có cùng mô tả (vd Call_openat / Call_open: \"open and possibly create a file\")."),
    ("D1-trunc", "description.xlsx, sheet strace", "description.xlsx",
     "Incomplete output due to program termination"),
]

# Mỗi tên gốc bị đổi: (nhóm biến thể, các mã nguồn căn cứ). Nhóm:
#   64bit  = bản 64 bit của offset / kích thước / thời gian trên máy 32 bit
#   id32   = bản UID/GID 32 bit (bản cũ chỉ 16 bit)
#   rt     = bản hỗ trợ tín hiệu thời gian thực (sigset_t lớn hơn)
#   doiten = cùng hàm thư viện, nhân đặt tên lời gọi khác
#   thamso = bản mới thêm tham số / cờ; với tham số mặc định thì như bản gốc
#   kientruc = tên riêng của một kiến trúc cho cùng một việc
BASIS = {
    "_llseek": ("64bit", "M-llseek"), "mmap2": ("64bit", "M-mmap2"),
    "fcntl64": ("64bit", "M-fcntl"), "fstat64": ("64bit", "M-stat"), "lstat64": ("64bit", "M-stat"),
    "stat64": ("64bit", "M-stat"), "truncate64": ("64bit", "M-truncate"), "ftruncate64": ("64bit", "M-truncate"),
    "getdents64": ("64bit", "M-getdents"), "statfs64": ("64bit", "M-statfs"), "sendfile64": ("64bit", "M-sendfile"),
    "clock_gettime64": ("64bit", "G-clock_gettime; D1"), "clock_nanosleep_time64": ("64bit", "G-clock_nanosleep; D1"),
    "chown32": ("id32", "M-chown"), "geteuid32": ("id32", "M-getuid"), "getuid32": ("id32", "M-getuid"),
    "getgid32": ("id32", "M-getgid"), "setuid32": ("id32", "M-setuid"), "setgid32": ("id32", "M-setgid"),
    "setresuid32": ("id32", "M-setresuid"),
    "rt_sigaction": ("rt", "M-sigaction"), "rt_sigprocmask": ("rt", "M-sigprocmask"),
    "rt_sigreturn": ("rt", "M-sigreturn"), "rt_sigsuspend": ("rt", "M-sigsuspend"),
    "_newselect": ("doiten", "M-syscalls-select"), "ugetrlimit": ("doiten", "M-syscalls-getrlimit"),
    "pread64": ("doiten", "M-pread"), "pwrite64": ("doiten", "M-pread"), "prlimit64": ("doiten", "M-getrlimit"),
    "openat": ("thamso", "M-open; D1"), "unlinkat": ("thamso", "M-unlink; D1"), "pipe2": ("thamso", "M-pipe; D1"),
    "umount2": ("thamso", "M-umount; D1"), "epoll_pwait": ("thamso", "M-epoll_wait; D1"),
    "inotify_init1": ("thamso", "M-inotify_init; D1"), "fstatat64": ("thamso", "G-fstat; M-stat; D1"),
    "set_tls": ("kientruc", "M-syscalls-set_tls; G-tls; D1"),
}
GROUP_NAMES = {"64bit": "bản 64 bit trên máy 32 bit", "id32": "UID/GID 32 bit", "rt": "tín hiệu thời gian thực (rt_)",
               "doiten": "cùng hàm thư viện, khác tên lời gọi", "thamso": "bản mới thêm tham số / cờ",
               "kientruc": "tên riêng của kiến trúc"}


def _steps(call: str) -> list:
    """Các bước quy tắc mà semantic_name áp dụng cho một tên (theo đúng thứ tự trong features.semantic_name)."""
    import re
    n = call[len(PREFIX):]
    out = []
    if n.startswith("_"):
        n = n.lstrip("_")
        out.append('bỏ "_" đầu')
    if re.match(r"^rt_", n):
        n = re.sub(r"^rt_", "", n)
        out.append('bỏ "rt_"')
    if re.search(r"_time64$", n):
        n = re.sub(r"_time64$", "", n)
        out.append('bỏ "_time64"')
    m = re.search(r"(32|64)$", n)
    if m:
        n = n[:m.start()]
        out.append(f'bỏ "{m.group(1)}"')
    if n in F._ALIASES:
        out.append(f"bí danh {n} -> {F._ALIASES[n]}")
        n = F._ALIASES[n]
    assert n == F.semantic_name(call), (call, n)
    return out


def _schemas() -> dict:
    return {a: [c for c in pq.ParquetFile(cfg.get_arch_paths(a)["strace"]).schema_arrow.names if c.startswith(PREFIX)]
            for a in cfg.ARCHITECTURES}


def _descriptions() -> dict:
    d = pd.read_excel(cfg.DESCRIPTION_XLSX_PATH, sheet_name="strace", header=1)
    return dict(zip(d["Feature"].astype(str), d["Description"].astype(str)))


def _names_table(cols: dict, truncated: set) -> pd.DataFrame:
    desc = _descriptions()
    nz = {}
    if os.path.exists(DOMAIN_COLUMNS):
        d = pd.read_csv(DOMAIN_COLUMNS)
        d = d[d["source"] == "strace"]
        nz = {(r.arch, r.column): r.n_hash_nonzero for r in d.itertuples()}
    rows = []
    for c in sorted(set(x for v in cols.values() for x in v)):
        orig = c[len(PREFIX):]
        r = {"ten_cot_goc": c, "ten_goi_goc": orig}
        for a in cfg.ARCHITECTURES:
            r[a] = int(c in cols[a])
        if c in truncated:
            r.update(xu_ly="bỏ (tên bị cắt cụt)", quy_tac="", ten_chung="", nhom="", can_cu="D1-trunc")
        else:
            steps = _steps(c)
            new = F.semantic_name(c)
            if new == orig:
                r.update(xu_ly="giữ nguyên", quy_tac="", ten_chung=new, nhom="", can_cu="")
            else:
                g, src = BASIS.get(orig, ("", "CHƯA CÓ CĂN CỨ"))
                r.update(xu_ly="đổi tên", quy_tac="; ".join(steps), ten_chung=new, nhom=GROUP_NAMES.get(g, ""),
                         can_cu=src)
        r["mo_ta_description_xlsx"] = desc.get(c, "")
        for a in cfg.ARCHITECTURES:
            v = nz.get((a, c))
            r[f"so_hash_khac_0_{a}"] = "" if v is None or pd.isna(v) else int(v)
        rows.append(r)
    return pd.DataFrame(rows)


def _per_arch(cols: dict, truncated: set) -> pd.DataFrame:
    rows = []
    for a in cfg.ARCHITECTURES:
        g = F._sem_groups(cols[a], truncated)
        rows.append({"kien_truc": a, "call_goc": len(cols[a]), "bo_cat_cut": len(cols[a]) - len(set(cols[a]) & truncated),
                     "sau_chuan_hoa": len(g), "so_ten_chung_gom_tu_2_cot": sum(len(m) >= 2 for m in g.values()),
                     "so_cot_doi_ten": sum(F.semantic_name(c) != c[len(PREFIX):] for c in cols[a] if c not in truncated)})
    union_raw = set(x for v in cols.values() for x in v)
    union_clean = union_raw - truncated
    sems = [set(F._sem_groups(cols[a], truncated)) for a in cfg.ARCHITECTURES]
    rows.append({"kien_truc": "hợp (∪)", "call_goc": len(union_raw), "bo_cat_cut": len(union_clean),
                 "sau_chuan_hoa": len(set.union(*sems)), "so_ten_chung_gom_tu_2_cot": "",
                 "so_cot_doi_ten": sum(F.semantic_name(c) != c[len(PREFIX):] for c in union_clean)})
    raw_inter = set.intersection(*[set(v) for v in cols.values()]) - truncated
    rows.append({"kien_truc": "giao (∩)", "call_goc": len(set.intersection(*[set(v) for v in cols.values()])),
                 "bo_cat_cut": len(raw_inter), "sau_chuan_hoa": len(set.intersection(*sems)),
                 "so_ten_chung_gom_tu_2_cot": "", "so_cot_doi_ten": ""})
    return pd.DataFrame(rows)


def _merged(cols: dict, truncated: set) -> pd.DataFrame:
    """Tên chung gom >= 2 cột trong cùng kiến trúc: số Hash khác 0 của từng cột thành phần theo nhóm nhãn."""
    con = F._con()
    rows = []
    for a in cfg.ARCHITECTURES:
        groups = {k: m for k, m in F._sem_groups(cols[a], truncated).items() if len(m) >= 2}
        if not groups:
            continue
        members = sorted(set(c for m in groups.values() for c in m))
        sel = ", ".join(f'(max("{c}") > 0)::INT AS "{c}"' for c in members)
        per_hash = con.sql(f"SELECT Hash, any_value({GROUP_SQL}) AS grp, {sel} "
                           f"FROM read_parquet('{cfg.get_arch_paths(a)['strace']}') GROUP BY Hash").df()
        for sem, m in sorted(groups.items()):
            used = per_hash[m].sum(axis=1)
            for c in m:
                r = {"kien_truc": a, "ten_chung": sem, "cot_thanh_phan": c,
                     "so_cot_trong_nhom": len(m), "so_hash_khac_0": int(per_hash[c].sum())}
                for g in LABEL_GROUPS:
                    r[f"so_hash_khac_0_{g}"] = int(per_hash.loc[per_hash["grp"] == g, c].sum())
                r["so_hash_dung_tu_2_bien_the"] = int((used >= 2).sum())
                rows.append(r)
    return pd.DataFrame(rows)


def _diff_text(names: pd.DataFrame, per_arch: pd.DataFrame) -> str:
    ch = names[names["xu_ly"] == "đổi tên"]
    lines = ["# Chuẩn hóa tên cột lời gọi hệ thống (strace) giữa 4 kiến trúc - bảng trước/sau dạng diff",
             "# Sinh bởi docs/review/scripts/tamhv14_rename_table.py. Dòng '-' = tên cột gốc [kiến trúc có cột đó];",
             "# dòng '+' = tên chung sau chuẩn hóa. Tên giữ nguyên không liệt kê (xem names.csv).", "#"]
    for r in per_arch.itertuples():
        lines.append(f"# {r.kien_truc:9s} Call_* gốc {r.call_goc:>4}  bỏ cắt cụt {r.bo_cat_cut:>4}  "
                     f"sau chuẩn hóa {r.sau_chuan_hoa:>4}")
    lines.append("")
    for sem in sorted(ch["ten_chung"].unique()):
        grp = names[(names["ten_chung"] == sem)]
        lines.append(f"@@ {sem} @@")
        for r in grp.itertuples():
            archs = " ".join(a for a in cfg.ARCHITECTURES if getattr(r, a))
            if r.xu_ly == "giữ nguyên":
                lines.append(f"  {r.ten_cot_goc:30s} [{archs}]  (đã đúng tên chung)")
            else:
                lines.append(f"- {r.ten_cot_goc:30s} [{archs}]  {r.quy_tac}  | căn cứ: {r.can_cu}")
        lines.append(f"+ {sem}")
        lines.append("")
    tr = names[names["xu_ly"].str.startswith("bỏ")]
    lines.append(f"@@ bỏ: {len(tr)} cột tên bị cắt cụt (description.xlsx: Incomplete output due to program "
                 f"termination) @@")
    for r in tr.itertuples():
        archs = " ".join(a for a in cfg.ARCHITECTURES if getattr(r, a))
        lines.append(f"- {r.ten_cot_goc:30s} [{archs}]")
    return "\n".join(lines) + "\n"


def run() -> dict:
    t = time.time()
    os.makedirs(OUT_DIR, exist_ok=True)
    truncated = set(F.truncated_calls())
    cols = _schemas()
    names = _names_table(cols, truncated)
    per_arch = _per_arch(cols, truncated)
    merged = _merged(cols, truncated)
    names.to_csv(os.path.join(OUT_DIR, PFX + "names.csv"), index=False)
    per_arch.to_csv(os.path.join(OUT_DIR, PFX + "per_arch.csv"), index=False)
    merged.to_csv(os.path.join(OUT_DIR, PFX + "merged_within_arch.csv"), index=False)
    pd.DataFrame(SOURCES, columns=["ma", "tai_lieu", "duong_dan", "trich"]).to_csv(
        os.path.join(OUT_DIR, PFX + "sources.csv"), index=False)
    with open(os.path.join(OUT_DIR, PFX + "rename_diff.txt"), "w", encoding="utf-8") as f:
        f.write(_diff_text(names, per_arch))

    ch = names[names["xu_ly"] == "đổi tên"]
    alias_used = sorted(set(k for k in F._ALIASES
                            for q in ch["quy_tac"] if f"bí danh {k} ->" in q))
    summ = {
        "per_arch": per_arch.to_dict(orient="records"),
        "n_doi_ten": int(len(ch)),
        "n_doi_ten_theo_nhom": ch["nhom"].value_counts().to_dict(),
        "n_chua_co_can_cu": int((ch["can_cu"] == "CHƯA CÓ CĂN CỨ").sum()),
        "bi_danh_duoc_dung": alias_used,
        "bi_danh_khong_xuat_hien": sorted(set(F._ALIASES) - set(alias_used)),
        "n_ten_chung_gom_tu_2_cot_trong_1_kien_truc": int(merged.groupby(["kien_truc", "ten_chung"]).ngroups)
        if len(merged) else 0,
        "seconds": round(time.time() - t, 1),
    }
    with open(os.path.join(OUT_DIR, PFX + "summary.json"), "w", encoding="utf-8") as f:
        json.dump(summ, f, ensure_ascii=False, indent=1)
    print(per_arch.to_string(index=False))
    print(f"[rename] đổi tên {summ['n_doi_ten']}, chưa có căn cứ {summ['n_chua_co_can_cu']}, "
          f"nhóm gom trong 1 kiến trúc {summ['n_ten_chung_gom_tu_2_cot_trong_1_kien_truc']} -> {OUT_DIR}")
    return summ


if __name__ == "__main__":
    run()
