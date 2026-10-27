"""
Tra các hash MalwareBazaar không có (mb_status=hash_not_found trong outputs/results/mb_lookup.csv)
trên các nguồn khác: MalShare, URLhaus, YARAify, VirusShare, Hybrid Analysis, Triage (tria.ge). Kết quả gộp thẳng vào
mb_lookup.csv.
CHỈ TRA THÔNG TIN THEO HASH, KHÔNG TẢI FILE MẪU.

Key lấy từ biến môi trường hoặc file .env ở thư mục gốc:
    MALSHARE_API_KEY, MB_AUTH_KEY (dùng cho URLhaus và YARAify), VIRUSSHARE_API_KEY,
    HYBRID_ANALYSIS_API_KEY, TRIAGE_API_KEY (tria.ge → Account → API key; gửi dạng Authorization: Bearer)

Cách chạy (mỗi nguồn một lệnh, ngắt giữa chừng chạy lại được, --limit N để thử):
    python src/sample_sources.py malshare     # hashlookup hàng loạt, rồi details cho hash trúng
    python src/sample_sources.py urlhaus      # 1 request/hash, ~1 giờ cho 8.423 hash
    python src/sample_sources.py yaraify      # 1 request/hash, ~1 giờ
    python src/sample_sources.py hybrid       # Hybrid Analysis, giới hạn 2.000 request/giờ, ~3,2 giờ cho 6.000 hash
    python src/sample_sources.py virusshare   # 4 request/phút, chỉ tra hash chưa thấy ở MB/MalShare/URLhaus/YARAify
    python src/sample_sources.py triage       # tria.ge search sha256:<hash>, chỉ tra hash chưa có mẫu ở nguồn nào
    python src/sample_sources.py merge        # gộp kết quả vào outputs/results/mb_lookup.csv
    --skip-unknown (yaraify, hybrid, virusshare): không tra hash họ Unknown, cột pending của chúng vẫn ghi nguồn chưa tra

Cột thêm vào mb_lookup.csv (mỗi hash 1 dòng, 1 link duy nhất thay cho mb_url):
    any_found  1 nếu có mẫu ở ít nhất 1 nguồn
    source     nguồn của link, ưu tiên mb > malshare > urlhaus > yaraify > virusshare > hybrid
    url        link trang mẫu trên nguồn đó (trang web có nút tải khi đăng nhập, không phải link tải API)
    found_in   mọi nguồn có mẫu, cách nhau bởi ;
    pending    nguồn chưa tra cho hash chưa có link (để trống = đã có link hoặc đã tra đủ)
Chạy lại mb_check_hashes.py sẽ ghi đè mb_lookup.csv, khi đó chạy lại lệnh merge.

MalShare: giới hạn 2.000 request/ngày. Action hashlookup nhận nhiều hash trong 1 request
(POST raw body, mỗi dòng 1 hash; gửi dạng form thì API luôn trả []), nên cả danh sách chỉ tốn
vài request. Hash trúng hashlookup được gọi thêm details để xác nhận MalShare còn mẫu
(details trả 404 "Sample not found" nếu không còn). Mỗi request ghi 1 dòng source=malshare_request;
script dừng khi đã dùng ~1.900 request trong ngày (UTC) hoặc getlimit báo còn <= 100.

MalShare, URLhaus tra mọi hash MB không có. YARAify, Hybrid Analysis, VirusShare chỉ tra hash chưa có
mẫu ở nguồn nào (đã có link thì bỏ qua, không tốn request). Trong lúc chạy, cache được đọc lại (VirusShare mỗi
request, YARAify/Hybrid Analysis mỗi 50 hash) nên chạy song song các nguồn thì hash nguồn kia vừa tìm thấy cũng được bỏ qua.

YARAify: lookup_hash trả metadata và danh sách task (mỗi lần quét). Chỉ tính là có mẫu
(yf_found=1) khi ít nhất 1 task có share_file=1; hash YARAify biết nhưng không task nào chia sẻ
file thì yf_status=known_not_shared.

Hybrid Analysis: API v2 overview/{sha256} (header api-key). HTTP 200 = Hybrid Analysis có file (trang mẫu,
tải được với tài khoản đã xác minh), 404 "Not Found" = không có. Không dùng search/hash: nó chỉ trả báo cáo
sandbox (dict {"sha256s", "reports"}), nhiều mẫu chỉ được quét đa engine (tên file bounty-...) có overview
nhưng reports rỗng. API không có endpoint tra nhiều hash một lần (search/hashes trả 404, search/hash chỉ nhận
1 hash). Giới hạn 200 request/phút và 2.000 request/giờ (header api-limits) -> nghỉ 1.85s (~1.950/giờ).

VirusShare: API v2 /quick, response 0 = không có, 1 = malware, 2 = benign. Giới hạn 4 request/phút
(nghỉ 16s giữa 2 request). HTTP 204 = vượt giới hạn: nghỉ 5 phút rồi thử lại, 3 lần 204 liên tiếp
thì dừng hẳn để tránh bị khóa key. Thứ tự tra: họ ít mẫu trước (Tsunami, Agent, Rudedevil,
Gafgyt, Generic, DarkNexus), rồi chip MIPS, rồi phần còn lại (--max-prio 1 để dừng sau chip MIPS).

Cache: outputs/results/sample_sources_cache.jsonl, mỗi dòng 1 bản ghi JSON có trường source
(malshare, malshare_request, urlhaus, yaraify, virusshare, hybrid); với cùng source và hash, bản ghi sau
ghi đè trường của bản ghi trước.
"""

import argparse
import json
import os
import sys
import time
from datetime import datetime, timezone

import pandas as pd
import requests

SRC_DIR = os.path.dirname(os.path.abspath(__file__))
PROJECT_ROOT = os.path.dirname(SRC_DIR)
RESULTS_DIR = os.path.join(PROJECT_ROOT, "outputs", "results")
MB_LOOKUP = os.path.join(RESULTS_DIR, "mb_lookup.csv")
CACHE_PATH = os.path.join(RESULTS_DIR, "sample_sources_cache.jsonl")

MS_API = "https://malshare.com/api.php"
# trang chi tiết mẫu trên web MalShare, đăng nhập để thấy nút tải
MS_PAGE = "https://www.malshare.com/sample.php?action=detail&hash={}"
MS_DAILY_BUDGET = 1900
MB_PAGE = "https://bazaar.abuse.ch/sample/{}/"
UH_API = "https://urlhaus-api.abuse.ch/v1/payload/"
UH_PAGE = "https://urlhaus.abuse.ch/browse.php?search={}"
YF_API = "https://yaraify-api.abuse.ch/api/v1/"
YF_PAGE = "https://yaraify.abuse.ch/sample/{}/"
HA_API = "https://www.hybrid-analysis.com/api/v2/overview/{}"
HA_PAGE = "https://www.hybrid-analysis.com/sample/{}"
# Triage (tria.ge, Recorded Future): search theo sha256 trả các lần nộp (data[].id); tải bằng /samples/<id>/sample
TG_API = "https://tria.ge/api/v0/search"
TG_PAGE = "https://tria.ge/s?q=sha256%3A{}"
VS_API = "https://virusshare.com/apiv2/quick"
VS_PAGE = "https://virusshare.com/file?{}"

RARE_FAMILIES = ["Tsunami", "Agent", "Rudedevil", "Gafgyt", "Generic", "DarkNexus"]
SOURCES = ["mb", "malshare", "urlhaus", "yaraify", "virusshare", "hybrid", "triage"]  # cũng là thứ tự ưu tiên link
ADDED_COLS = ["any_found", "source", "url", "found_in", "pending"]


def load_key(name):
    key = os.environ.get(name, "").strip()
    if key:
        return key
    env_file = os.path.join(PROJECT_ROOT, ".env")
    if os.path.exists(env_file):
        with open(env_file, encoding="utf-8") as f:
            for line in f:
                k, _, value = line.strip().partition("=")
                if k.strip() == name and value.strip():
                    return value.strip().strip('"').strip("'")
    return ""


def now_utc():
    return datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M:%S")


def load_cache(source):
    """Bản ghi của 1 nguồn, gộp theo hash, bản ghi sau ghi đè trường của bản ghi trước."""
    done = {}
    if os.path.exists(CACHE_PATH):
        with open(CACHE_PATH, encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if not line:
                    continue
                try:
                    rec = json.loads(line)
                except ValueError:
                    # dòng cuối bị cắt dở (container khởi động lại lúc đang ghi), hash đó sẽ được tra lại
                    print(f"  bỏ qua dòng hỏng trong {os.path.basename(CACHE_PATH)}")
                    continue
                if rec.get("source") == source:
                    done.setdefault(rec["hash"], {}).update(rec)
    return done


def append(source, rec):
    with open(CACHE_PATH, "a", encoding="utf-8") as f:
        f.write(json.dumps({"source": source, **rec}, ensure_ascii=False) + "\n")


FOUND_KEYS = {"malshare": "ms_found", "urlhaus": "uh_found", "yaraify": "yf_found",
              "virusshare": "vs_found", "hybrid": "ha_found", "triage": "tg_found"}


def found_anywhere():
    """Hash đã có mẫu ở ít nhất 1 nguồn (ngoài MB), để nguồn tra sau bỏ qua."""
    return {h for src, k in FOUND_KEYS.items() for h, r in load_cache(src).items() if r.get(k)}


def load_targets():
    """Hash mã độc MalwareBazaar không có, kèm họ và chip."""
    mb = pd.read_csv(MB_LOOKUP)
    return mb[mb["mb_status"] == "hash_not_found"][["Hash", "MalwareFamily", "Arch"]]


# ---------------------------------------------------------------- MalShare

def ms_requests_today():
    today = datetime.now(timezone.utc).strftime("%Y-%m-%d")
    n = 0
    if os.path.exists(CACHE_PATH):
        with open(CACHE_PATH, encoding="utf-8") as f:
            for line in f:
                if line.startswith('{"source": "malshare_request", "utc": "' + today):
                    n += 1
    return n


class MalShare:
    def __init__(self, key):
        self.key = key
        self.session = requests.Session()
        self.session.headers["User-Agent"] = "squad3-iot-hash-check"

    def remaining(self):
        """Số request còn lại theo getlimit (getlimit không bị tính vào quota)."""
        try:
            r = self.session.get(MS_API, params={"api_key": self.key, "action": "getlimit"}, timeout=30)
            return int(r.json()["REMAINING"])
        except (requests.RequestException, ValueError, KeyError) as e:
            print(f"  getlimit lỗi ({e.__class__.__name__}), chỉ dựa vào bộ đếm trong cache")
            return None

    def call(self, action, **kw):
        if ms_requests_today() >= MS_DAILY_BUDGET:
            sys.exit(f"Đã dùng {MS_DAILY_BUDGET} request MalShare hôm nay (UTC). Dừng, mai chạy tiếp.")
        for attempt in range(4):
            append("malshare_request", {"utc": now_utc(), "action": action})
            try:
                r = self.session.request("POST" if "data" in kw else "GET", MS_API,
                                         params={"api_key": self.key, "action": action, **kw.get("params", {})},
                                         data=kw.get("data"), timeout=120)
            except requests.RequestException as e:
                # không in e trực tiếp: thông báo lỗi có thể chứa URL kèm api_key
                wait = 2 ** (attempt + 2)
                print(f"  lỗi mạng ({e.__class__.__name__}), thử lại sau {wait}s")
                time.sleep(wait)
                continue
            if r.status_code in (401, 403):
                sys.exit(f"MalShare trả {r.status_code}: key sai hoặc hết quota. Dừng.")
            if r.status_code == 429 or r.status_code >= 500:
                wait = 2 ** (attempt + 3)
                print(f"  HTTP {r.status_code}, thử lại sau {wait}s")
                time.sleep(wait)
                continue
            return r
        sys.exit("MalShare lỗi liên tục. Dừng.")


def run_malshare(args):
    key = load_key("MALSHARE_API_KEY")
    if not key:
        sys.exit("Không thấy MALSHARE_API_KEY.")
    ms = MalShare(key)
    rem = ms.remaining()
    print(f"MalShare getlimit: còn {rem} request; trong cache đã dùng {ms_requests_today()} hôm nay (UTC)")
    if rem is not None and rem <= 2000 - MS_DAILY_BUDGET:
        sys.exit("Quota MalShare hôm nay gần hết. Dừng.")

    targets = load_targets()["Hash"].tolist()
    cache = load_cache("malshare")

    # Bước 1: hashlookup hàng loạt cho hash chưa có trong cache
    todo = [h for h in targets if h not in cache]
    if args.limit is not None:
        todo = todo[:args.limit]
    print(f"{len(targets)} hash, {len(targets) - len([h for h in targets if h not in cache])} đã có cache, "
          f"hashlookup {len(todo)} hash (lô {args.batch})")
    for i in range(0, len(todo), args.batch):
        batch = todo[i:i + args.batch]
        r = ms.call("hashlookup", data="\n".join(batch) + "\n")
        try:
            hits = {d["sha256"].lower() for d in r.json() if d.get("sha256")}
        except ValueError:
            sys.exit(f"hashlookup trả nội dung không phải JSON (HTTP {r.status_code}). Dừng.")
        for h in batch:
            rec = {"hash": h, "ms_indexed": int(h in hits), "ms_lookup_utc": now_utc()}
            if h not in hits:
                rec.update({"ms_status": "not_indexed", "ms_found": 0, "ms_url": ""})
            append("malshare", rec)
            cache.setdefault(h, {}).update(rec)
        print(f"  lô {i // args.batch + 1}: {len(batch)} hash, trúng {len(hits)}")
        time.sleep(args.sleep)

    # Bước 2: details cho hash trúng hashlookup để xác nhận còn mẫu
    pending = [h for h in targets if cache.get(h, {}).get("ms_indexed") == 1 and "ms_status" not in cache[h]]
    print(f"details cho {len(pending)} hash trúng hashlookup")
    for i, h in enumerate(pending, 1):
        r = ms.call("details", params={"hash": h})
        rec = {"hash": h, "ms_details_utc": now_utc()}
        if r.status_code == 200:
            d = r.json()
            rec.update({
                "ms_status": "ok", "ms_found": 1, "ms_url": MS_PAGE.format(h),
                "ms_file_type": d.get("F_TYPE") or "", "ms_file_size": d.get("SIZE"),
                "ms_filenames": ";".join(d.get("FILENAMES") or []),
            })
        elif r.status_code == 404:
            rec.update({"ms_status": "sample_not_found", "ms_found": 0, "ms_url": ""})
        else:
            print(f"  details HTTP {r.status_code}, để lần sau")
            continue
        append("malshare", rec)
        cache[h].update(rec)
        if i % 50 == 0 or i == len(pending):
            print(f"  {i}/{len(pending)}")
        time.sleep(args.sleep)

    done = [cache[h] for h in targets if h in cache]
    print(f"\nMalShare: đã tra {len(done)}/{len(targets)}, trúng hashlookup "
          f"{sum(r.get('ms_indexed', 0) for r in done)}, còn mẫu {sum(r.get('ms_found', 0) for r in done)}")
    print(f"Request hôm nay (UTC) theo cache: {ms_requests_today()}, getlimit còn: {ms.remaining()}")


# ---------------------------------------------------------------- URLhaus

def run_abusech(args, name, source, prefix, request, parse, key_name="MB_AUTH_KEY", key_header="Auth-Key",
                skip_found=True, key_prefix=""):
    """Tra từng hash, 1 request/hash (URLhaus, YARAify dùng key MB_AUTH_KEY; Hybrid Analysis key riêng).
    skip_found: bỏ qua hash đã có mẫu ở nguồn khác (chỉ tìm link cho hash còn thiếu)."""
    key = load_key(key_name)
    session = requests.Session()
    session.headers["User-Agent"] = "squad3-iot-hash-check"
    if key:
        session.headers[key_header] = key_prefix + key
    else:
        print(f"Không thấy {key_name}, thử gọi không key (chỉ chạy được nếu proxy tự gắn key).")

    t = load_targets()
    if args.skip_unknown:
        t = t[t["MalwareFamily"] != "Unknown"]
    targets = t["Hash"].tolist()
    cache = load_cache(source)
    todo = [h for h in targets if h not in cache or cache[h].get(f"{prefix}_status") == "request_failed"]
    have = set()
    if skip_found:
        have = found_anywhere()
        n0 = len(todo)
        todo = [h for h in todo if h not in have]
        print(f"Bỏ qua {n0 - len(todo)} hash đã có mẫu ở nguồn khác")
    if args.limit is not None:
        todo = todo[:args.limit]
    print(f"{len(targets)} hash, lần này tra {len(todo)} trên {name}")

    skipped = 0
    for i, h in enumerate(todo, 1):
        if skip_found and i % 50 == 0:
            have = found_anywhere()  # nguồn khác chạy song song có thể vừa tìm thấy hash
        if h in have:
            skipped += 1
            continue
        rec = {"hash": h, f"{prefix}_status": "request_failed", f"{prefix}_found": 0, f"{prefix}_url": ""}
        for attempt in range(4):
            try:
                r = request(session, h)
            except requests.RequestException as e:
                wait = 2 ** (attempt + 1)
                print(f"  lỗi mạng ({e.__class__.__name__}), thử lại sau {wait}s")
                time.sleep(wait)
                continue
            if r.status_code in (401, 403):
                sys.exit(f"{name} trả {r.status_code}: key sai hoặc chưa có key. Dừng.")
            if r.status_code == 429 or r.status_code >= 500:
                wait = 60 if r.status_code == 429 else 2 ** (attempt + 2)
                print(f"  HTTP {r.status_code}, thử lại sau {wait}s")
                time.sleep(wait)
                continue
            rec = {"hash": h, **parse(h, r.json())}
            break
        rec[f"{prefix}_utc"] = now_utc()
        append(source, rec)
        cache[h] = rec
        if i % 200 == 0 or i == len(todo):
            found = sum(1 for x in todo[:i] if cache.get(x, {}).get(f"{prefix}_found"))
            print(f"  {i}/{len(todo)}  có trên {name}: {found}, bỏ qua vì nguồn khác vừa tìm thấy: {skipped}",
                  flush=True)
        time.sleep(args.sleep)

    statuses = pd.Series([cache[h][f"{prefix}_status"] for h in targets if h in cache]).value_counts()
    print(f"\n{name} trạng thái:\n" + statuses.to_string())


def parse_urlhaus(h, body):
    status = body.get("query_status", "")
    rec = {"uh_status": status, "uh_found": 0, "uh_url": ""}
    if status == "ok":
        rec.update({
            "uh_found": 1, "uh_url": UH_PAGE.format(h),
            "uh_signature": body.get("signature") or "",
            "uh_file_type": body.get("file_type") or "",
            "uh_firstseen": body.get("firstseen") or "",
            "uh_lastseen": body.get("lastseen") or "",
            "uh_url_count": int(body["url_count"]) if str(body.get("url_count")).isdigit() else None,
        })
    return rec


def parse_yaraify(h, body):
    status = body.get("query_status", "")
    rec = {"yf_status": status, "yf_found": 0, "yf_url": ""}
    data = body.get("data")
    if status == "ok" and isinstance(data, dict):
        meta = data.get("metadata") or {}
        tasks = data.get("tasks") or []
        shared = sum(1 for t in tasks if (t.get("task_parameters") or {}).get("share_file") == 1)
        clamav = sorted({c for t in tasks for c in (t.get("clamav_results") or [])})
        rec.update({
            "yf_status": "ok" if shared else "known_not_shared",
            "yf_found": int(shared > 0), "yf_url": YF_PAGE.format(h) if shared else "",
            "yf_tasks": len(tasks), "yf_shared_tasks": shared,
            "yf_first_seen": meta.get("first_seen") or "",
            "yf_file_type_mime": meta.get("file_type_mime") or "",
            "yf_clamav": ";".join(clamav),
        })
    return rec


def parse_hybrid(h, body):
    """overview/{sha256}: dict thông tin file nếu có, {"message": "Not Found"} (HTTP 404) nếu không."""
    if not isinstance(body, dict):
        raise ValueError(f"Hybrid Analysis trả kiểu lạ: {type(body).__name__}")
    if str(body.get("sha256", "")).lower() != h.lower():
        if body.get("message") == "Not Found":
            return {"ha_status": "not_found", "ha_found": 0, "ha_url": ""}
        raise ValueError(f"Hybrid Analysis trả nội dung lạ: {sorted(body)[:5]}")
    return {
        "ha_status": "ok", "ha_found": 1, "ha_url": HA_PAGE.format(h),
        "ha_verdict": body.get("verdict") or "", "ha_vx_family": body.get("vx_family") or "",
        "ha_type": body.get("type") or "", "ha_size": body.get("size"),
        "ha_submitted_at": body.get("submitted_at") or "", "ha_multiscan": body.get("multiscan_result"),
        "ha_reports": len(body.get("reports") or []),
    }


def parse_triage(h, body):
    """search?query=sha256:<h>: data = các lần nộp mẫu có hash này (mỗi phần tử có id); rỗng = Triage không có."""
    data = body.get("data") if isinstance(body, dict) else None
    if data is None:
        raise ValueError(f"Triage trả nội dung lạ: {str(body)[:120]}")
    if not data:
        return {"tg_status": "not_found", "tg_found": 0, "tg_url": ""}
    first = data[0]
    return {"tg_status": "ok", "tg_found": 1, "tg_url": TG_PAGE.format(h), "tg_id": first.get("id") or "",
            "tg_ids": [d.get("id") for d in data if d.get("id")][:10], "tg_count": len(data),
            "tg_filename": first.get("filename") or "", "tg_tags": first.get("tags") or [],
            "tg_submitted": first.get("submitted") or ""}


def run_triage(args):
    run_abusech(args, "Triage", "triage", "tg",
                lambda s, h: s.get(TG_API, params={"query": f"sha256:{h}"}, timeout=60), parse_triage,
                key_name="TRIAGE_API_KEY", key_header="Authorization", key_prefix="Bearer ")


def run_hybrid(args):
    run_abusech(args, "Hybrid Analysis", "hybrid", "ha",
                lambda s, h: s.get(HA_API.format(h), timeout=60), parse_hybrid,
                key_name="HYBRID_ANALYSIS_API_KEY", key_header="api-key")


def run_urlhaus(args):
    run_abusech(args, "URLhaus", "urlhaus", "uh",
                lambda s, h: s.post(UH_API, data={"sha256_hash": h}, timeout=60), parse_urlhaus, skip_found=False)


def run_yaraify(args):
    run_abusech(args, "YARAify", "yaraify", "yf",
                lambda s, h: s.post(YF_API, json={"query": "lookup_hash", "search_term": h}, timeout=60),
                parse_yaraify)


# ---------------------------------------------------------------- VirusShare

def vs_queue():
    """Hash chưa thấy ở MB/MalShare/URLhaus/YARAify/Hybrid Analysis, theo thứ tự ưu tiên: họ ít mẫu, chip MIPS,
    còn lại. YARAify, Hybrid Analysis chưa tra xong thì vẫn đưa vào hàng đợi (là nguồn thêm sau)."""
    t = load_targets()
    ms, uh = load_cache("malshare"), load_cache("urlhaus")
    unchecked = [h for h in t["Hash"] if h not in ms or h not in uh
                 or uh[h].get("uh_status") == "request_failed"
                 or (ms[h].get("ms_indexed") == 1 and "ms_status" not in ms[h])]
    if unchecked:
        print(f"Cảnh báo: {len(unchecked)} hash chưa tra xong MalShare/URLhaus, tạm bỏ qua")
    found_elsewhere = found_anywhere()
    t = t[~t["Hash"].isin(found_elsewhere | set(unchecked))].copy()
    t["prio"] = 2
    t.loc[t["Arch"] == "MIPS", "prio"] = 1
    t.loc[t["MalwareFamily"].isin(RARE_FAMILIES), "prio"] = 0
    t["rare_rank"] = t["MalwareFamily"].map({f: i for i, f in enumerate(RARE_FAMILIES)}).fillna(99)
    return t.sort_values(["prio", "rare_rank", "MalwareFamily", "Arch"], kind="stable")


def run_virusshare(args):
    key = load_key("VIRUSSHARE_API_KEY")
    if not key:
        sys.exit("Không thấy VIRUSSHARE_API_KEY.")
    session = requests.Session()
    session.headers["User-Agent"] = "squad3-iot-hash-check"

    queue = vs_queue()
    if args.skip_unknown:
        queue = queue[queue["MalwareFamily"] != "Unknown"]
    if args.max_prio is not None:
        queue = queue[queue["prio"] <= args.max_prio]
    cache = load_cache("virusshare")
    todo = [h for h in queue["Hash"] if h not in cache]
    total = len(queue)
    if args.limit is not None:
        todo = todo[:args.limit]
    print(f"VirusShare: {total} hash cần tra, đã tra {total - len([h for h in queue['Hash'] if h not in cache])}, "
          f"lần này {len(todo)} (~{len(todo) * args.sleep / 3600:.1f} giờ)")

    n204 = 0
    i = 0
    skipped = 0
    last = 0.0
    while i < len(todo):
        h = todo[i]
        # Hybrid Analysis chạy song song có thể vừa tìm thấy hash, khỏi tốn request VirusShare
        have = found_anywhere()
        if h in have:
            skipped += 1
            i += 1
            continue
        wait = args.sleep - (time.time() - last)
        if wait > 0:
            time.sleep(wait)
        last = time.time()
        try:
            r = session.get(VS_API, params={"apikey": key, "hash": h}, timeout=60)
        except requests.RequestException as e:
            print(f"  lỗi mạng ({e.__class__.__name__}), thử lại")
            time.sleep(30)
            continue
        if r.status_code == 204:
            n204 += 1
            if n204 >= 3:
                sys.exit("VirusShare trả 204 ba lần liên tiếp. Dừng để tránh bị khóa key, chạy lại sau.")
            print(f"  HTTP 204 (vượt giới hạn), nghỉ 5 phút ({n204}/3)")
            time.sleep(300)
            continue
        if r.status_code in (401, 403):
            sys.exit(f"VirusShare trả {r.status_code}: key sai hoặc bị khóa. Dừng.")
        if r.status_code != 200:
            print(f"  HTTP {r.status_code}, nghỉ 60s rồi thử lại")
            time.sleep(60)
            continue
        n204 = 0
        try:
            resp = int(r.json()["response"])
        except (ValueError, KeyError, TypeError):
            sys.exit(f"VirusShare trả nội dung lạ (HTTP 200, {len(r.content)} byte). Dừng để kiểm tra.")
        rec = {"hash": h, "vs_response": resp, "vs_found": int(resp in (1, 2)),
               "vs_url": VS_PAGE.format(h) if resp in (1, 2) else "", "vs_utc": now_utc()}
        append("virusshare", rec)
        cache[h] = rec
        i += 1
        if i % 20 == 0 or i == len(todo):
            found = sum(cache.get(x, {}).get("vs_found", 0) for x in todo[:i])
            left = sum(1 for x in queue["Hash"] if x not in cache and x not in have)
            print(f"  {i}/{len(todo)}  có trên VirusShare: {found}, bỏ qua vì nguồn khác vừa tìm thấy: {skipped}  "
                  f"còn {left} hash (~{left * args.sleep / 3600:.1f} giờ)", flush=True)


# ---------------------------------------------------------------- Gộp

def source_flags():
    """Bảng found theo từng nguồn cho hash MB không có: 1 có, 0 không, NaN chưa tra."""
    rows = {}
    for src, prefix in [("malshare", "ms"), ("urlhaus", "uh"), ("yaraify", "yf"), ("virusshare", "vs"), ("hybrid", "ha"),
                        ("triage", "tg")]:
        for h, r in load_cache(src).items():
            found = r.get(f"{prefix}_found")
            if src == "malshare" and r.get("ms_indexed") == 1 and "ms_status" not in r:
                found = None  # trúng hashlookup nhưng chưa gọi details
            if r.get(f"{prefix}_status") == "request_failed":
                found = None
            rows.setdefault(h, {})[src] = found
    return pd.DataFrame.from_dict(rows, orient="index", columns=SOURCES[1:]).astype("Float64")


def run_merge(args):
    mb = pd.read_csv(MB_LOOKUP)
    # bỏ cột do lần merge trước thêm vào (và cột cũ mb_url/malshare_*), dựng lại từ cache
    mb = mb.drop(columns=ADDED_COLS + ["mb_url", "malshare_found", "malshare_url"], errors="ignore")

    flags = source_flags().reindex(mb["Hash"])
    flags["mb"] = mb["mb_found"].to_numpy()
    flags = flags[SOURCES]
    nf = (mb["mb_status"] == "hash_not_found").to_numpy()
    flags.loc[~nf, SOURCES[1:]] = pd.NA  # hash MB đã có thì không tra nguồn khác

    pages = {"mb": MB_PAGE, "malshare": MS_PAGE, "urlhaus": UH_PAGE, "yaraify": YF_PAGE, "virusshare": VS_PAGE,
             "hybrid": HA_PAGE, "triage": TG_PAGE}
    found_in, source, url, pending = [], [], [], []
    for h, is_nf, row in zip(mb["Hash"], nf, flags.itertuples(index=False)):
        f = dict(zip(SOURCES, row))
        hit = [s for s in SOURCES if pd.notna(f[s]) and f[s] == 1]
        found_in.append(";".join(hit))
        source.append(hit[0] if hit else "")
        url.append(pages[hit[0]].format(h) if hit else "")
        todo = []
        if is_nf:
            # MalShare, URLhaus tra hết; YARAify, Hybrid Analysis, VirusShare chỉ tra hash chưa có link
            todo = [s for s in ["malshare", "urlhaus"] if pd.isna(f[s])]
            if not hit:
                todo += [s for s in ["yaraify", "hybrid", "virusshare", "triage"] if pd.isna(f[s])]
        pending.append(";".join(todo))
    mb["any_found"] = [int(bool(x)) for x in found_in]
    mb["source"], mb["url"], mb["found_in"], mb["pending"] = source, url, found_in, pending
    mb.to_csv(MB_LOOKUP, index=False)
    print(f"Đã ghi {MB_LOOKUP} ({len(mb)} dòng)\n")

    sub = flags[nf]
    print(f"Trong {nf.sum()} hash MB không có:")
    for s in SOURCES[1:]:
        print(f"  {s:11s} đã tra {sub[s].notna().sum():5d}  có {int(sub[s].fillna(0).sum()):5d}")
    print(f"  có thêm ở >=1 nguồn: {int(mb.loc[nf, 'any_found'].sum())}")
    print(f"\nTổng ({len(mb)} hash mã độc) có ở >=1 nguồn: {int(mb['any_found'].sum())}")
    print("Link theo nguồn: " + mb.loc[mb["source"] != "", "source"].value_counts().to_dict().__repr__())
    print("\nCó ở >=1 nguồn / tổng, theo họ x chip:")
    tab = mb.pivot_table(index="MalwareFamily", columns="Arch", values="any_found",
                         aggfunc=lambda s: f"{int(s.sum())}/{len(s)}", fill_value="-")
    print(tab.to_string())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("source", choices=["malshare", "urlhaus", "yaraify", "hybrid", "virusshare", "triage", "merge"])
    ap.add_argument("--limit", type=int, default=None, help="chỉ tra N hash chưa có trong cache")
    ap.add_argument("--sleep", type=float, default=None,
                    help="giây giữa 2 request (mặc định: malshare 1, urlhaus/yaraify 0.3, hybrid 1.85, virusshare 16)")
    ap.add_argument("--max-prio", type=int, default=None,
                    help="VirusShare: chỉ tra mức ưu tiên <= N (0 = họ ít mẫu, 1 = thêm chip MIPS, 2 = tất cả)")
    ap.add_argument("--skip-unknown", action="store_true",
                    help="YARAify/Hybrid Analysis/VirusShare: không tra hash họ Unknown (link đã có vẫn giữ khi merge)")
    ap.add_argument("--batch", type=int, default=1000, help="số hash mỗi request hashlookup MalShare")
    args = ap.parse_args()
    if args.sleep is None:
        args.sleep = {"malshare": 1.0, "urlhaus": 0.3, "yaraify": 0.3, "hybrid": 1.85,
                      "virusshare": 16.0, "triage": 1.0}.get(args.source, 0)
    if args.source == "virusshare" and args.sleep < 15:
        sys.exit("VirusShare cần nghỉ >= 15s giữa 2 request.")
    {"malshare": run_malshare, "urlhaus": run_urlhaus, "yaraify": run_yaraify, "hybrid": run_hybrid,
     "virusshare": run_virusshare, "triage": run_triage, "merge": run_merge}[args.source](args)


if __name__ == "__main__":
    main()
