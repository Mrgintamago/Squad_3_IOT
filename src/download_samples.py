"""
Tải file mẫu cho các hash đã có link trong outputs/results/mb_lookup.csv (any_found=1), mỗi nguồn gọi đúng API tải
của nó, rồi đóng gói lại thành zip mã hoá AES-256 (1 file/hash, tên <sha256>.zip). Tuỳ chọn đẩy lên Google Drive
bằng rclone.

Chỉ tải, KHÔNG chạy, và file chạy được KHÔNG BAO GIỜ được ghi ra đĩa: nội dung tải về được giải nén trong RAM,
kiểm SHA-256, rồi nén lại ngay; zip ghi với quyền 0600 (không có quyền thực thi). Mẫu sai hash bị bỏ, thử nguồn kế
tiếp trong found_in. Giải nén chỉ làm trong Ubuntu sandbox (sandbox queue), không trên laptop.

Nguồn và API tải (key lấy từ biến môi trường hoặc file .env ở thư mục gốc, như sample_sources.py):
    mb          POST mb-api.abuse.ch/api/v1/ query=get_file         MB_AUTH_KEY (header Auth-Key), trả zip AES "infected"
    malshare    GET  malshare.com/api.php action=getfile            MALSHARE_API_KEY, trả file thô, tính vào quota ngày
    urlhaus     GET  urlhaus-api.abuse.ch/v1/download/<sha256>/      MB_AUTH_KEY, trả zip
    yaraify     POST yaraify-api.abuse.ch/api/v1/ query=get_file    MB_AUTH_KEY, trả zip "infected"
    virusshare  GET  virusshare.com/apiv2/download                  VIRUSSHARE_API_KEY, trả zip "infected", 4 request/phút
    hybrid      GET  hybrid-analysis.com/api/v2/overview/<sha256>/sample   HYBRID_ANALYSIS_API_KEY, trả gzip,
                cần tài khoản đã xác minh (vetted)
    triage      GET  tria.ge/api/v0/samples/<id>/sample                   TRIAGE_API_KEY (Authorization: Bearer), trả file
                thô (không nén); <id> lấy từ cache tra của sample_sources.py triage
Định dạng trả về được nhận theo nội dung (zip có/không mật khẩu, gzip, file thô) nên nguồn đổi kiểu đóng gói vẫn chạy.

Mật khẩu zip đầu ra: --password, hoặc SAMPLE_ZIP_PASSWORD trong .env, mặc định "infected" (khớp SAMPLE_ZIP_PASSWORD
mặc định của sandbox). Đổi mật khẩu thì thêm nó vào SAMPLE_ZIP_PASSWORD trong ~/sandbox_var/sandbox.conf (nhiều mật
khẩu cách nhau |). Log không ghi mật khẩu.

Thư mục đầu ra: --out, mặc định SAMPLES_DIR trong emu/sandbox/lab.conf (trống = ~/sandbox_samples), để `lab push` gửi
thẳng vào sandbox. Không cho đặt trong repo. Cần: pip install pyzipper

Cách chạy (ngắt giữa chừng chạy lại được, hash đã tải xong được bỏ qua):
    python src/download_samples.py --limit 5                  # thử 5 hash
    python src/download_samples.py --source mb --arch MIPS     # chỉ link MalwareBazaar, chip MIPS
    python src/download_samples.py --family Gafgyt Tsunami --skip-unknown
    python src/download_samples.py --upload                    # tải xong đẩy lên thư mục Drive GDRIVE_FOLDER trong .env
    python src/download_samples.py --upload https://drive.google.com/drive/folders/<id>   # hoặc đưa link thẳng
    python src/download_samples.py --upload --upload-only      # chỉ đẩy zip đã có, không tải
Google Drive (đẩy bằng rclone): cài rclone, chạy `rclone config` 1 lần, tạo remote kiểu "drive" tên gdrive (đổi tên
bằng --rclone-remote). Link thư mục Drive (hoặc chỉ id của nó) được đổi thành --drive-root-folder-id, nên zip lên
đúng thư mục đó. Cũng nhận dạng remote:đường_dẫn của rclone (vd gdrive:iot_samples). --move-after-upload dùng
`rclone move` (xoá bản trên máy sau khi lên Drive).

Log: outputs/results/sample_download_log.jsonl (mỗi lần thử 1 dòng: hash, source, status; git bỏ qua).
"""

import argparse
import gzip
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import time
import zipfile

import pandas as pd
import requests

from sample_sources import (MB_LOOKUP, PROJECT_ROOT, RESULTS_DIR, SOURCES, MalShare, load_cache, load_key,
                            now_utc)

try:
    import pyzipper
except ImportError:
    sys.exit("Thiếu pyzipper (đọc/ghi zip AES): pip install pyzipper")

LOG_PATH = os.path.join(RESULTS_DIR, "sample_download_log.jsonl")
LAB_CONF = os.path.join(PROJECT_ROOT, "emu", "sandbox", "lab.conf")

MB_API = "https://mb-api.abuse.ch/api/v1/"
UH_DOWNLOAD = "https://urlhaus-api.abuse.ch/v1/download/{}/"
YF_API = "https://yaraify-api.abuse.ch/api/v1/"
VS_DOWNLOAD = "https://virusshare.com/apiv2/download"
HA_DOWNLOAD = "https://www.hybrid-analysis.com/api/v2/overview/{}/sample"
TG_DOWNLOAD = "https://tria.ge/api/v0/samples/{}/sample"

# giây tối thiểu giữa 2 request cùng nguồn
SLEEP = {"mb": 1.0, "malshare": 1.0, "urlhaus": 1.0, "yaraify": 1.0, "virusshare": 16.0, "hybrid": 1.85, "triage": 1.0}
SOURCE_PASSWORDS = [None, b"infected", b"virus"]  # thử lần lượt khi zip của nguồn có mật khẩu


class Stop(Exception):
    """Nguồn không dùng tiếp được trong lần chạy này (key sai, hết quota, bị chặn)."""


# ---------------------------------------------------------------- giải nén / nén lại trong RAM

def unpack(content):
    """Nội dung tải về -> danh sách bytes các file bên trong (zip có/không mật khẩu, gzip, hoặc file thô)."""
    if content[:2] == b"\x1f\x8b":
        return [gzip.decompress(content)]
    if content[:4] != b"PK\x03\x04":
        return [content]
    with pyzipper.AESZipFile(io.BytesIO(content)) as zf:
        members = [i for i in zf.infolist() if not i.is_dir()]
        for pw in SOURCE_PASSWORDS:
            try:
                zf.setpassword(pw)
                return [zf.read(i) for i in members]
            except (RuntimeError, zipfile.BadZipFile, ValueError):
                continue
    raise ValueError("zip của nguồn không mở được với các mật khẩu đã biết")


def pick(files, sha256):
    for data in files:
        if hashlib.sha256(data).hexdigest() == sha256:
            return data
    return None


def write_zip(path, sha256, data, password):
    """Ghi zip AES-256 chứa 1 file tên <sha256>; ghi vào file ẩn tạm rồi đổi tên (lab push bỏ qua file ẩn)."""
    tmp = os.path.join(os.path.dirname(path), "." + os.path.basename(path) + ".part")
    with pyzipper.AESZipFile(tmp, "w", compression=pyzipper.ZIP_DEFLATED, encryption=pyzipper.WZ_AES) as zf:
        zf.setpassword(password)
        zf.setencryption(pyzipper.WZ_AES, nbits=256)
        zf.writestr(sha256, data)
    os.chmod(tmp, 0o600)
    os.replace(tmp, path)


# ---------------------------------------------------------------- gọi API từng nguồn

def json_status(r):
    """Body JSON (thay vì file) = API báo lỗi; trả query_status/message để ghi log."""
    if r.content[:1] not in (b"{", b"["):
        return None
    try:
        body = r.json()
    except ValueError:
        return None
    if isinstance(body, dict):
        return str(body.get("query_status") or body.get("message") or body.get("response") or "json")
    return "json"


class Downloader:
    def __init__(self):
        self.keys = {
            "abusech": load_key("MB_AUTH_KEY"),
            "malshare": load_key("MALSHARE_API_KEY"),
            "virusshare": load_key("VIRUSSHARE_API_KEY"),
            "hybrid": load_key("HYBRID_ANALYSIS_API_KEY"),
            "triage": load_key("TRIAGE_API_KEY"),
        }
        self.triage_ids = None          # sha256 -> id lần nộp trên Triage (đọc cache tra 1 lần khi cần)
        self.session = requests.Session()
        self.session.headers["User-Agent"] = "squad3-iot-sample-download"
        self.last = {}
        self.stopped = {}  # nguồn -> lý do dừng
        self.malshare = MalShare(self.keys["malshare"]) if self.keys["malshare"] else None

    def wait(self, source):
        w = SLEEP[source] - (time.time() - self.last.get(source, 0))
        if w > 0:
            time.sleep(w)
        self.last[source] = time.time()

    def request(self, source, sha256):
        abusech = {"Auth-Key": self.keys["abusech"]} if self.keys["abusech"] else {}
        if source == "mb":
            return self.session.post(MB_API, data={"query": "get_file", "sha256_hash": sha256},
                                     headers=abusech, timeout=120)
        if source == "urlhaus":
            return self.session.get(UH_DOWNLOAD.format(sha256), headers=abusech, timeout=120)
        if source == "yaraify":
            return self.session.post(YF_API, json={"query": "get_file", "sha256_hash": sha256},
                                     headers=abusech, timeout=120)
        if source == "malshare":
            if not self.malshare:
                raise Stop("không thấy MALSHARE_API_KEY")
            try:
                return self.malshare.call("getfile", params={"hash": sha256})
            except SystemExit as e:  # MalShare.call thoát khi hết quota ngày / key sai
                raise Stop(str(e))
        if source == "virusshare":
            if not self.keys["virusshare"]:
                raise Stop("không thấy VIRUSSHARE_API_KEY")
            return self.session.get(VS_DOWNLOAD, params={"apikey": self.keys["virusshare"], "hash": sha256},
                                    timeout=120)
        if source == "hybrid":
            if not self.keys["hybrid"]:
                raise Stop("không thấy HYBRID_ANALYSIS_API_KEY")
            return self.session.get(HA_DOWNLOAD.format(sha256), timeout=120,
                                    headers={"api-key": self.keys["hybrid"], "User-Agent": "Falcon Sandbox",
                                             "accept": "application/gzip"})
        if source == "triage":
            if not self.keys["triage"]:
                raise Stop("không thấy TRIAGE_API_KEY")
            if self.triage_ids is None:
                self.triage_ids = {h: r.get("tg_id") for h, r in load_cache("triage").items() if r.get("tg_found")}
            sid = self.triage_ids.get(sha256)
            if not sid:
                raise Stop("chưa có id Triage của hash này: chạy python src/sample_sources.py triage trước")
            return self.session.get(TG_DOWNLOAD.format(sid), timeout=120,
                                    headers={"Authorization": "Bearer " + self.keys["triage"]})
        raise ValueError(source)

    def fetch(self, source, sha256):
        """Trả (status, bytes file đúng hash hoặc None)."""
        n204 = 0
        for attempt in range(4):
            self.wait(source)
            try:
                r = self.request(source, sha256)
            except requests.RequestException as e:
                # không in e: thông báo lỗi có thể chứa URL kèm key (MalShare, VirusShare để key trong URL)
                wait = 2 ** (attempt + 2)
                print(f"    {source}: lỗi mạng ({e.__class__.__name__}), thử lại sau {wait}s")
                time.sleep(wait)
                continue
            if r.status_code in (401, 403):
                raise Stop(f"HTTP {r.status_code} (key sai, chưa có key, hoặc tài khoản chưa được phép tải)")
            if source == "virusshare" and r.status_code == 204:
                n204 += 1
                if n204 >= 3:
                    raise Stop("HTTP 204 ba lần liên tiếp (vượt giới hạn)")
                print("    virusshare: HTTP 204 (vượt giới hạn), nghỉ 5 phút")
                time.sleep(300)
                continue
            if r.status_code == 429 or r.status_code >= 500:
                wait = 60 if r.status_code == 429 else 2 ** (attempt + 2)
                print(f"    {source}: HTTP {r.status_code}, thử lại sau {wait}s")
                time.sleep(wait)
                continue
            if r.status_code == 404:
                return "not_found", None
            if r.status_code != 200:
                return f"http_{r.status_code}", None
            st = json_status(r)
            if st is not None:
                return f"api_{st}", None
            try:
                data = pick(unpack(r.content), sha256)
            except (ValueError, OSError, zipfile.BadZipFile, EOFError) as e:
                return f"unpack_error: {e}"[:200], None
            return ("ok", data) if data is not None else ("hash_mismatch", None)
        return "request_failed", None


# ---------------------------------------------------------------- chọn hash, chạy

def samples_dir():
    d = ""
    if os.path.exists(LAB_CONF):
        with open(LAB_CONF, encoding="utf-8") as f:
            for line in f:
                k, _, v = line.strip().partition("=")
                if k.strip() == "SAMPLES_DIR":
                    d = v.strip().strip('"').strip("'")
    return os.path.expanduser(d or "~/sandbox_samples")


def in_repo(path):
    root = os.path.realpath(PROJECT_ROOT) + os.sep
    return (os.path.realpath(path) + os.sep).startswith(root)


def load_done():
    done = set()
    if os.path.exists(LOG_PATH):
        with open(LOG_PATH, encoding="utf-8") as f:
            for line in f:
                try:
                    rec = json.loads(line)
                except ValueError:
                    continue
                if rec.get("status") == "ok":
                    done.add(rec["hash"])
    return done


def log(rec):
    with open(LOG_PATH, "a", encoding="utf-8") as f:
        f.write(json.dumps({"utc": now_utc(), **rec}, ensure_ascii=False) + "\n")


def load_targets(args):
    mb = pd.read_csv(MB_LOOKUP, dtype={"found_in": str}, keep_default_na=False)
    t = mb[mb["any_found"].astype(str) == "1"].copy()
    t = t[t["Hash"].str.fullmatch(r"[0-9a-f]{64}")]
    if args.skip_unknown:
        t = t[t["MalwareFamily"] != "Unknown"]
    if args.family:
        t = t[t["MalwareFamily"].isin(args.family)]
    if args.arch:
        t = t[t["Arch"].str.upper().isin([a.upper() for a in args.arch])]
    t["sources"] = [[s for s in SOURCES if s in f.split(";")] for f in t["found_in"]]
    if args.source:
        t["sources"] = [[s for s in srcs if s in args.source] for srcs in t["sources"]]
        t = t[t["sources"].str.len() > 0]
    return t


def upload_target(args):
    """--upload (hoặc GDRIVE_FOLDER trong .env) -> (đích rclone, cờ thêm). Nhận link thư mục Drive, id thư mục,
    hoặc remote:đường_dẫn của rclone."""
    dest = (args.upload if isinstance(args.upload, str) else "") or load_key("GDRIVE_FOLDER")
    if not dest:
        sys.exit("Chưa có thư mục Drive: điền GDRIVE_FOLDER=<link thư mục> trong .env hoặc --upload <link>.")
    m = re.search(r"/folders/([A-Za-z0-9_-]+)", dest) or re.search(r"[?&]id=([A-Za-z0-9_-]+)", dest)
    if m:
        return f"{args.rclone_remote}:", ["--drive-root-folder-id", m.group(1)]
    if re.fullmatch(r"[A-Za-z0-9_-]{20,}", dest):
        return f"{args.rclone_remote}:", ["--drive-root-folder-id", dest]
    if ":" in dest and not dest.startswith("http"):
        return dest, []
    sys.exit(f"Không hiểu đích upload: {dest} (cần link https://drive.google.com/drive/folders/<id>)")


def upload(args, out):
    exe = shutil.which("rclone")
    if not exe:
        sys.exit("Chưa có rclone (https://rclone.org/install/), rồi `rclone config` tạo remote Google Drive.")
    dest, extra = upload_target(args)
    cmd = [exe, "move" if args.move_after_upload else "copy", out, dest, *extra, "--include", "*.zip", "-P"]
    print("\n$ " + " ".join(cmd))
    r = subprocess.run(cmd)
    if r.returncode != 0:
        sys.exit(f"rclone lỗi (mã {r.returncode})")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", help="thư mục ghi zip (mặc định SAMPLES_DIR trong emu/sandbox/lab.conf, ~/sandbox_samples)")
    ap.add_argument("--limit", type=int, default=None, help="chỉ tải N hash chưa tải")
    ap.add_argument("--source", nargs="+", choices=SOURCES, help="chỉ dùng các nguồn này")
    ap.add_argument("--family", nargs="+", help="chỉ các họ này (cột MalwareFamily)")
    ap.add_argument("--arch", nargs="+", help="chỉ các chip này (ARM MIPS MIPSEL X86)")
    ap.add_argument("--skip-unknown", action="store_true", help="bỏ họ Unknown (sandbox mặc định không chạy họ này)")
    ap.add_argument("--password", help="mật khẩu zip đầu ra (mặc định SAMPLE_ZIP_PASSWORD trong .env, hoặc infected)")
    ap.add_argument("--upload", nargs="?", const=True, metavar="LINK",
                    help="đẩy zip lên Drive: link thư mục (bỏ trống = GDRIVE_FOLDER trong .env) hoặc remote:đường_dẫn")
    ap.add_argument("--rclone-remote", default="gdrive", help="tên remote Google Drive trong rclone (mặc định gdrive)")
    ap.add_argument("--upload-only", action="store_true", help="chỉ đẩy zip đã có lên Drive, không tải")
    ap.add_argument("--move-after-upload", action="store_true", help="rclone move: xoá zip trên máy sau khi đẩy lên")
    args = ap.parse_args()

    out = os.path.abspath(os.path.expanduser(args.out or samples_dir()))
    if in_repo(out):
        sys.exit(f"{out} nằm trong repo: mẫu dễ bị git add nhầm. Chọn --out ngoài repo.")
    os.makedirs(out, exist_ok=True)
    if args.upload_only:
        upload(args, out)
        return
    if args.upload:
        upload_target(args)  # báo lỗi thiếu link / rclone trước khi tải hàng giờ
        if not shutil.which("rclone"):
            sys.exit("Chưa có rclone (https://rclone.org/install/), rồi `rclone config` tạo remote Google Drive.")

    password = (args.password or load_key("SAMPLE_ZIP_PASSWORD") or "infected").encode()

    t = load_targets(args)
    done = load_done()
    todo = t[~t["Hash"].isin(done)]
    if args.limit is not None:
        todo = todo.head(args.limit)
    print(f"{len(t)} hash có link, đã tải {t['Hash'].isin(done).sum()}, lần này tải {len(todo)} vào {out}")
    print("Theo nguồn ưu tiên: " + repr(todo["sources"].str[0].value_counts().to_dict()))

    dl = Downloader()
    n_ok = n_fail = 0
    try:
        for i, (h, fam, arch, srcs) in enumerate(todo[["Hash", "MalwareFamily", "Arch", "sources"]].itertuples(
                index=False), 1):
            path = os.path.join(out, h + ".zip")
            got = False
            for s in srcs:
                if s in dl.stopped:
                    continue
                try:
                    status, data = dl.fetch(s, h)
                except Stop as e:
                    dl.stopped[s] = str(e)
                    print(f"  dừng dùng {s}: {e}")
                    continue
                rec = {"hash": h, "source": s, "status": status, "family": fam, "arch": arch}
                if data is not None:
                    write_zip(path, h, data, password)
                    rec.update({"size": len(data), "file": os.path.basename(path)})
                    got = True
                log(rec)
                if got:
                    break
                print(f"  {h[:12]} {s}: {status}", flush=True)
            n_ok += got
            n_fail += not got
            if i % 20 == 0 or i == len(todo):
                print(f"  {i}/{len(todo)}  tải được {n_ok}, không tải được {n_fail}", flush=True)
            if len(dl.stopped) == len(SOURCES):
                print("Mọi nguồn đều đã dừng.")
                break
    finally:
        if dl.stopped:
            print("\nNguồn đã dừng trong lần chạy này:")
            for s, why in dl.stopped.items():
                print(f"  {s}: {why}")
        print(f"\nTải được {n_ok}, không tải được {n_fail}. Log: {LOG_PATH}")

    if args.upload:
        upload(args, out)


if __name__ == "__main__":
    main()
