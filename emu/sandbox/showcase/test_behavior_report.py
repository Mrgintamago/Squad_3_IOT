"""Kiểm quy tắc nhãn, gộp quét, ghép dòng unfinished, thoát chuỗi khi nhúng (spec 003, T004)."""
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import behavior_report as br  # noqa: E402

MIRAI = """983   14:54:04.580302 execve("./exec", ["./exec"], 0xbec20e94 /* 6 vars */) = 0 <0.073074>
983   14:54:04.770820 ioctl(0</dev/ttyAMA0<char 204:64>>, TCGETS, {B38400 opost}) = 0 <0.055752>
983   14:54:05.533632 connect(3<UDP:[1028]>, {sa_family=AF_INET, sin_port=htons(53), sin_addr=inet_addr("8.8.8.8")}, 16) = 0 <0.001568>
983   14:54:05.926756 getsockname(3<UDP:[1028]>, {sa_family=AF_INET, sin_port=htons(53109), sin_addr=inet_addr("192.168.60.3")}, [16]) = 0 <0.000309>
983   14:54:08.302809 bind(3<TCP:[1176]>, {sa_family=AF_INET, sin_port=htons(63841), sin_addr=inet_addr("127.0.0.1")}, 16) = 0 <0.001097>
983   14:54:08.809389 prctl(PR_SET_NAME, "a") = 0 <0.000251>
983   14:54:08.811086 write(1</dev/ttyAMA0<char 204:64>>, "xXxSlicexXxxVEGA.\\0", 18) = 18 <0.000562>
983   14:54:08.816889 clone(child_stack=NULL, flags=SIGCHLD, child_tidptr=0x1303068) = 1062 <0.004477>
983   14:54:08.835745 exit_group(0)     = ?
1062  14:54:08.867304 setsid()          = 1062 <0.000283>
1062  14:54:08.869328 close(0</dev/ttyAMA0<char 204:64>>) = 0 <0.006653>
1062  14:54:08.914045 open("/dev/watchdog", O_RDWR <unfinished ...>
1065  14:54:08.917239 getpid() = 1065 <0.000100>
1062  14:54:08.966816 <... open resumed> ) = 3</dev/watchdog> <0.051729>
1062  14:54:09.100000 socket(AF_INET, SOCK_RAW, IPPROTO_TCP) = 4 <0.000300>
"""
SCAN = "".join(f'1062  14:54:{10 + i // 2:02d}.{(i % 2) * 5}00000 sendto(4, "E", 40, 0, {{sa_family=AF_INET, '
               f'sin_port=htons(23), sin_addr=inet_addr("1.2.{i}.4")}}, 16) = 40 <0.0001>\n' for i in range(12))
BENIGN = """500   10:00:00.000000 execve("./exec", ["./exec"], 0x0 /* 6 vars */) = 0 <0.01>
500   10:00:00.100000 open("/etc/hosts", O_RDONLY) = 3</etc/hosts> <0.01>
500   10:00:00.200000 open("/tmp/out.txt", O_WRONLY|O_CREAT|O_TRUNC, 0644) = 4</tmp/out.txt> <0.01>
500   10:00:00.300000 write(1</dev/ttyS0<char 4:64>>, "done\\n", 5) = 5 <0.01>
500   10:00:00.400000 connect(3<UDP:[1]>, {sa_family=AF_INET, sin_port=htons(53), sin_addr=inet_addr("192.168.60.1")}, 16) = 0 <0.01>
500   10:00:00.500000 exit_group(0) = ?
"""


def _run(tmp_path, text, extra=""):
    d = tmp_path / "run"
    d.mkdir()
    (d / "strace.log").write_bytes((text + extra).encode() + b"\0\0")       # đuôi NUL như lượt bị cắt
    return br.build_run(str(d))


def test_mirai_groups(tmp_path):
    r = _run(tmp_path, MIRAI, SCAN)
    groups = {e["group"] for e in r["events"]}
    assert {"exec", "dns", "lock", "rename", "print", "spawn", "daemon", "watchdog", "rawsock", "scan"} <= groups
    assert any(e["group"] == "watchdog" and e["detail"] == "/dev/watchdog" for e in r["events"])   # ghép unfinished/resumed
    scan = next(e for e in r["events"] if e["group"] == "scan")
    assert "12 IP" in scan["detail"] and scan["t"] > 0
    assert {"/dev/ttyAMA0", "192.168.60.3"} <= {e["value"] for e in r["evidence"]}
    assert next(p for p in r["procs"] if p["pid"] == 1062)["ppid"] == 983


def test_benign_no_suspicious(tmp_path):
    r = _run(tmp_path, BENIGN)
    groups = {e["group"] for e in r["events"]}
    assert not groups & {"rename", "scan", "watchdog", "rawsock", "lock"}
    assert {"exec", "file", "print", "dns"} <= groups
    assert not any(e["group"] == "file" and e["detail"] == "/etc/hosts" for e in r["events"])   # chỉ đọc: không nhãn


def test_few_destinations_not_scan():
    att = [(float(i), 1, f"10.0.0.{i % 3}", 23) for i in range(30)]       # 30 lần nhưng chỉ 3 đích
    assert br.find_scans(att) == []


def test_render_escapes_script(tmp_path):
    evil = MIRAI.replace('"a"', '"</script><img src=x onerror=alert(1)>"')
    r = _run(tmp_path, evil)
    out = br.render([r], str(tmp_path / "o.html"))
    html = open(out, encoding="utf-8").read()
    data = re.search(r"const DATA = (.*?);\n", html).group(1)
    assert "</script>" not in data and "<img" not in data
    assert "</script><img" in json.dumps(json.loads(data))          # vẫn giữ nguyên chữ để hiện dạng chữ thuần


def test_live_parser_and_scan():
    """Luồng sống (US3): ghép dòng bị tách, quét báo 1 lần rồi cộng dồn số IP."""
    sp = br.StraceParser()
    assert sp.feed('7 10:00:00.000001 connect(3, {sa_family=AF_INET, sin_port=htons(23), '
                   'sin_addr=inet_addr("1.2.3.4")}, 16 <unfinished ...>') is None
    c = sp.feed("7 10:00:00.200000 <... connect resumed>) = -1 EINPROGRESS")
    assert c[3] == "connect" and c[5].startswith("-1") and "1.2.3.4" in c[4]
    st = br.ScanTracker()
    new = [st.feed(i * 0.1, f"10.0.0.{i}", 23) for i in range(15)]
    assert sum(x is not None for x in new) == 1 and st.cur[23]["n_dst"] == 15
    assert st.feed(100.0, "10.0.0.1", 23) is None          # đợt mới chưa đủ đích
