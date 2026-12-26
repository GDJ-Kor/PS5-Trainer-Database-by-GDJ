#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
GDJ PS5 Trainer Downloader for macOS (Apple Silicon & Intel Mac)
https://github.com/GDJ-Kor/PS5-Trainer-Database-by-GDJ 저장소에서
Windows 버전과 100% 동일한 기능과 GitHub 다크 테이블 스타일로 트레이너를 검색하고,
- 신규 트레이너 NEW 배지 최상단 표시 및 NEW 필터
- 정식 게임 아이콘 자동 로딩 및 캐시
- 게임명 / Cheats 배지 클릭 시 치트 제목 목록 팝업 (.mc4 AES-256-CBC 자체 복호화)
- Mac 폴더 저장 (단일 클릭 바로 다운로드 / 다중 선택 일괄 다운로드 / Finder 열기)
- PS5 FTP 바로 전송 (연결 테스트 및 디렉터리 자동 생성)
- 꿀딴지(GDJ) PS5_Trainer.elf 페이로드 내장 저장 (내장 파일 없을 시 GitHub 릴리즈 자동 다운로드)
- macOS 전용(.app / .dmg / .zip) GitHub 자동 업데이트 확인 및 설치
기능을 모두 제공합니다.
"""

from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timedelta, timezone
import ftplib
import io
import json
import os
import platform
import re
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk
import urllib.error
import urllib.parse
import urllib.request
import uuid
import webbrowser

import mc4_parser

try:
    from PIL import Image, ImageOps, ImageTk
    HAS_PIL = True
except ImportError:
    HAS_PIL = False

IS_MAC = sys.platform == "darwin"
IS_WIN = sys.platform == "win32"

FONT_UI = "Apple SD Gothic Neo" if IS_MAC else ("Malgun Gothic" if IS_WIN else "sans-serif")
FONT_MONO = "Menlo" if IS_MAC else ("Consolas" if IS_WIN else "monospace")

APP_VERSION = "1.0"
APP_BUNDLE_NAME = "GDJ_PS5_Trainer_Downloader.app"
REPO_OWNER = "GDJ-Kor"
REPO_NAME = "PS5-Trainer-Database-by-GDJ"
BRANCH = "main"
MC4_DIR = "mc4"
CATALOG_FILE = "catalog.json"
MAC_VERSION_FILE = "downloader_mac_version.json"
PAYLOAD_TAG = "ps5-trainer-v2.0"
NEW_DAYS_THRESHOLD = 14

RAW_BASE = f"https://raw.githubusercontent.com/{REPO_OWNER}/{REPO_NAME}/{BRANCH}"
API_BASE = f"https://api.github.com/repos/{REPO_OWNER}/{REPO_NAME}"


def get_app_dir():
    if getattr(sys, "frozen", False):
        return os.path.dirname(os.path.abspath(sys.executable))
    return os.path.dirname(os.path.abspath(__file__))


def get_mac_bundle_path():
    """macOS .app 번들 내부에서 실행 중일 때 최상위 .app 경로를 반환합니다."""
    if not IS_MAC or not getattr(sys, "frozen", False):
        return None
    cur = os.path.abspath(sys.executable)
    while cur and cur != os.path.dirname(cur):
        if cur.lower().endswith(".app"):
            return cur
        cur = os.path.dirname(cur)
    return None


def get_data_dir():
    """
    macOS에서는 .app 번들이 읽기 전용 DMG 볼륨이나 /Applications 내부에서 실행되어도
    설정과 아이콘 캐시가 안전하게 유지되도록 ~/Library/Application Support 경로를 사용합니다.
    """
    if IS_MAC:
        app_sup = os.path.expanduser("~/Library/Application Support/GDJ_PS5_Trainer_Downloader")
        try:
            os.makedirs(app_sup, exist_ok=True)
            return app_sup
        except Exception:
            pass
    return get_app_dir()


def get_default_save_dir():
    if IS_MAC:
        return os.path.expanduser("~/Downloads/GDJ_PS5_Trainers")
    return os.path.join(get_app_dir(), "downloads")


BASE_DIR = get_app_dir()
DATA_DIR = get_data_dir()
CONFIG_FILE = os.path.join(DATA_DIR, "downloader_config.json")
ICON_CACHE_DIR = os.path.join(DATA_DIR, "icon_cache")

LINK_PATTERN = re.compile(r"\[([^\]]+)\]\(([^)]+)\)")
FILENAME_PATTERN = re.compile(r"^((?:PPSA|CUSA)\d{5})_([0-9.]+)\.(mc4|shn|json|xml)$", re.IGNORECASE)
OG_IMAGE_PATTERN = re.compile(r'<meta[^>]+property=["\']og:image["\'][^>]+content=["\']([^"\']+)["\']', re.IGNORECASE)
OG_IMAGE_PATTERN_REV = re.compile(r'<meta[^>]+content=["\']([^"\']+)["\'][^>]+property=["\']og:image["\']', re.IGNORECASE)

BG_MAIN = "#0d1117"
BG_HEADER = "#161b22"
BG_ROW = "#0d1117"
BG_ROW_ALT = "#11161d"
BG_ROW_NEW = "#131f33"
BORDER_COLOR = "#30363d"
TEXT_PRIMARY = "#e6edf3"
TEXT_MUTED = "#8b949e"
LINK_BLUE = "#58a6ff"
ACCENT_BLUE = "#1f6feb"
NEW_BG = "#da3633"
NEW_FG = "#ffffff"
CHEAT_BADGE_BG = "#1f2937"
CHEAT_BADGE_FG = "#79c0ff"


def parse_version_tuple(ver_str):
    nums = re.findall(r"\d+", str(ver_str or ""))
    return tuple(int(n) for n in nums) if nums else (0,)


def _build_ssl_context():
    try:
        import certifi
        return ssl.create_default_context(cafile=certifi.where())
    except Exception:
        return ssl.create_default_context()


_SSL_CTX = _build_ssl_context()
_SSL_UNVERIFIED_CTX = ssl._create_unverified_context()


def _urlopen_safe(req, timeout=15):
    try:
        return urllib.request.urlopen(req, timeout=timeout, context=_SSL_CTX)
    except (ssl.SSLError, urllib.error.URLError) as e:
        reason = getattr(e, "reason", e)
        if isinstance(reason, ssl.SSLError) or "CERTIFICATE_VERIFY_FAILED" in str(e):
            return urllib.request.urlopen(req, timeout=timeout, context=_SSL_UNVERIFIED_CTX)
        raise


def fetch_url_bytes(url, timeout=15):
    req_url = url
    headers = {
        "User-Agent": f"Mozilla/5.0 (Macintosh; Mac OS X) GDJ-PS5-Trainer-Downloader-Mac/{APP_VERSION}",
        "Accept": "*/*",
    }
    if url.startswith(RAW_BASE):
        sep = "&" if "?" in url else "?"
        req_url = f"{url}{sep}t={int(datetime.now(timezone.utc).timestamp() * 1000)}"
        headers["Cache-Control"] = "no-cache"
        headers["Pragma"] = "no-cache"
    req = urllib.request.Request(req_url, headers=headers)
    with _urlopen_safe(req, timeout=timeout) as resp:
        return resp.read()


def find_embedded_payload():
    """번들 내장 또는 인접 폴더의 PS5_Trainer.elf 경로를 탐색합니다."""
    candidates = []
    meipass = getattr(sys, "_MEIPASS", None)
    if meipass:
        candidates.append(os.path.join(meipass, "PS5_Trainer.elf"))
    bundle = get_mac_bundle_path()
    if bundle:
        candidates.append(os.path.join(bundle, "Contents", "Resources", "PS5_Trainer.elf"))
        candidates.append(os.path.join(bundle, "Contents", "MacOS", "PS5_Trainer.elf"))
        candidates.append(os.path.join(os.path.dirname(bundle), "PS5_Trainer.elf"))
    candidates.append(os.path.join(BASE_DIR, "PS5_Trainer.elf"))
    candidates.append(os.path.normpath(os.path.join(BASE_DIR, "..", "PS5_Trainer.elf")))
    for p in candidates:
        if os.path.isfile(p):
            return p
    return None


def resolve_remote_payload_url():
    """내장 PS5_Trainer.elf가 없을 때 GitHub Releases에서 다운로드 URL을 조회합니다."""
    fallback_url = f"https://github.com/{REPO_OWNER}/{REPO_NAME}/releases/download/{PAYLOAD_TAG}/PS5_Trainer.elf"
    try:
        raw = fetch_url_bytes(f"{API_BASE}/releases", timeout=10)
        releases = json.loads(raw.decode("utf-8", errors="replace"))
        if isinstance(releases, list):
            for rel in releases:
                if not isinstance(rel, dict) or rel.get("draft"):
                    continue
                for asset in rel.get("assets", []):
                    aname = str(asset.get("name") or "")
                    if aname.lower() == "ps5_trainer.elf" and asset.get("browser_download_url"):
                        return asset["browser_download_url"]
    except Exception:
        pass
    return fallback_url


def _pick_best_mac_asset(assets):
    """현재 Mac CPU 아키텍처(arm64 / x86_64)에 가장 적합한 macOS 릴리즈 에셋(.zip / .dmg)을 선택합니다."""
    is_intel = platform.machine().lower() in ("x86_64", "amd64", "i386")
    mac_assets = []
    for asset in assets or []:
        aname = str(asset.get("name") or "")
        low = aname.lower()
        is_mac_ext = low.endswith(".dmg") or (low.endswith(".zip") and ("mac" in low or "darwin" in low or "osx" in low))
        if is_mac_ext and ("downloader" in low or "gdj" in low):
            mac_assets.append(asset)

    if not mac_assets:
        return None, None

    def score_asset(a, prefer_ext):
        low = str(a.get("name") or "").lower()
        s = 0
        if low.endswith(prefer_ext):
            s += 10
        is_asset_intel = "intel" in low or "x86_64" in low or "x64" in low
        is_asset_arm = "arm64" in low or "applesilicon" in low or "silicon" in low
        if is_intel:
            if is_asset_intel or "universal" in low:
                s += 5
            elif not is_asset_arm:
                s += 2
        else:
            if is_asset_arm or "universal" in low:
                s += 5
            elif not is_asset_intel:
                s += 4
        return s

    best_dmg = max(mac_assets, key=lambda a: score_asset(a, ".dmg"))
    best_zip = max(mac_assets, key=lambda a: score_asset(a, ".zip"))
    dmg_asset = best_dmg if str(best_dmg.get("name", "")).lower().endswith(".dmg") else None
    zip_asset = best_zip if str(best_zip.get("name", "")).lower().endswith(".zip") else None
    return dmg_asset, zip_asset


def fetch_latest_mac_downloader_update():
    """GitHub Releases 및 downloader_mac_version.json에서 최신 macOS 다운로더 버전을 확인합니다."""
    best = None

    # 1. GitHub Releases 확인 (downloader-mac-vX.Y 또는 downloader-vX.Y의 Mac 에셋)
    try:
        raw = fetch_url_bytes(f"{API_BASE}/releases", timeout=10)
        releases = json.loads(raw.decode("utf-8", errors="replace"))
        if isinstance(releases, list):
            for rel in releases:
                if not isinstance(rel, dict) or rel.get("draft"):
                    continue
                tag = str(rel.get("tag_name") or "")
                name = str(rel.get("name") or "")
                dmg_asset, zip_asset = _pick_best_mac_asset(rel.get("assets", []))
                primary = dmg_asset or zip_asset
                is_mac_rel = tag.lower().startswith("downloader-mac-v") or primary is not None
                if not is_mac_rel:
                    continue
                m = re.search(r"v?(\d+(?:\.\d+)+)", tag) or re.search(r"v?(\d+(?:\.\d+)+)", name)
                if not m:
                    continue
                ver_str = m.group(1)
                cand = {
                    "version": ver_str,
                    "tuple": parse_version_tuple(ver_str),
                    "download_url": primary.get("browser_download_url", "") if primary else "",
                    "asset_name": primary.get("name", "GDJ_PS5_Trainer_Downloader_Mac.dmg") if primary else "GDJ_PS5_Trainer_Downloader_Mac.dmg",
                    "dmg_url": dmg_asset.get("browser_download_url", "") if dmg_asset else "",
                    "dmg_name": dmg_asset.get("name", "") if dmg_asset else "",
                    "zip_url": zip_asset.get("browser_download_url", "") if zip_asset else "",
                    "zip_name": zip_asset.get("name", "") if zip_asset else "",
                    "release_url": rel.get("html_url", ""),
                    "notes": (rel.get("body") or "").strip(),
                }
                if best is None or cand["tuple"] > best["tuple"]:
                    best = cand
    except Exception:
        pass

    # 2. RAW downloader_mac_version.json 보조 확인 (GitHub API 한도 대비)
    try:
        raw = fetch_url_bytes(f"{RAW_BASE}/{MAC_VERSION_FILE}", timeout=8)
        meta = json.loads(raw.decode("utf-8", errors="replace"))
        if isinstance(meta, dict) and meta.get("version"):
            ver_str = str(meta["version"]).lstrip("vV")
            is_intel = platform.machine().lower() in ("x86_64", "amd64", "i386")
            dmg_url = (meta.get("intel_dmg_url") if is_intel and meta.get("intel_dmg_url") else meta.get("dmg_url")) or meta.get("download_url", "")
            zip_url = (meta.get("intel_zip_url") if is_intel and meta.get("intel_zip_url") else meta.get("zip_url")) or ""
            cand = {
                "version": ver_str,
                "tuple": parse_version_tuple(ver_str),
                "download_url": dmg_url or zip_url,
                "asset_name": meta.get("asset_name", "GDJ_PS5_Trainer_Downloader_Mac.dmg"),
                "dmg_url": dmg_url,
                "dmg_name": meta.get("dmg_name", "GDJ_PS5_Trainer_Downloader_Mac.dmg"),
                "zip_url": zip_url,
                "zip_name": meta.get("zip_name", "GDJ_PS5_Trainer_Downloader_Mac.zip"),
                "release_url": meta.get("release_url", ""),
                "notes": (meta.get("notes") or "").strip(),
            }
            if best is None or cand["tuple"] > best["tuple"]:
                best = cand
    except Exception:
        pass

    return best


def get_remote_path_for_item(item_or_filename):
    if isinstance(item_or_filename, dict) and item_or_filename.get("remote_path"):
        return item_or_filename["remote_path"]
    fname = item_or_filename["filename"] if isinstance(item_or_filename, dict) else str(item_or_filename)
    ext = os.path.splitext(fname)[1].lower().lstrip(".")
    folder = ext if ext in ("mc4", "shn", "json") else MC4_DIR
    return f"{folder}/{fname}"


def parse_iso_utc(ts_str):
    if not ts_str:
        return None
    try:
        return datetime.strptime(ts_str, "%Y-%m-%dT%H:%M:%SZ").replace(tzinfo=timezone.utc)
    except Exception:
        return None


def parse_readme_trainers(readme_text):
    lines = readme_text.splitlines()
    header_idx = -1
    for i, line in enumerate(lines):
        if "|" in line and "Title ID" in line and "File" in line:
            header_idx = i
            break
    if header_idx == -1:
        return []

    rows = []
    for line in lines[header_idx + 2 :]:
        s = line.strip()
        if not s.startswith("|"):
            break
        parts = [p.strip() for p in s.strip("|").split("|")]
        if len(parts) >= 6:
            game_en, game_ko, title_id, version, cheats, file_cell = parts[:6]
            m = LINK_PATTERN.search(file_cell)
            filename = m.group(1).strip() if m else file_cell.strip("` ")
            remote_path = m.group(2).strip() if m else f"{MC4_DIR}/{filename}"
            rows.append({
                "game_en": game_en,
                "game_ko": game_ko,
                "title_id": title_id,
                "version": version,
                "cheats": cheats,
                "cheat_titles": [],
                "filename": filename,
                "remote_path": remote_path,
                "uploaded_at": "",
                "is_new": False,
            })
    return rows


def fetch_recent_commit_files():
    recent_map = {}
    try:
        commits_raw = fetch_url_bytes(f"{API_BASE}/commits?sha={BRANCH}&per_page=5", timeout=10)
        commits = json.loads(commits_raw.decode("utf-8"))
        if not isinstance(commits, list):
            return recent_map
        for c in commits[:3]:
            sha = c.get("sha")
            c_date = c.get("commit", {}).get("committer", {}).get("date", "")
            if not sha:
                continue
            detail_raw = fetch_url_bytes(f"{API_BASE}/commits/{sha}", timeout=10)
            detail = json.loads(detail_raw.decode("utf-8"))
            files = detail.get("files", [])
            mc4_files = [
                f for f in files
                if f.get("filename", "").startswith(f"{MC4_DIR}/") and f.get("filename", "").lower().endswith(".mc4")
            ]
            if 0 < len(mc4_files) <= 25:
                for f in mc4_files:
                    fname = os.path.basename(f["filename"]).lower()
                    if fname not in recent_map:
                        recent_map[fname] = c_date
    except Exception:
        pass
    return recent_map


def fetch_trainer_catalog(known_files=None):
    known_set = {f.lower() for f in (known_files or [])}
    by_file = {}

    try:
        readme_bytes = fetch_url_bytes(f"{RAW_BASE}/README.md", timeout=15)
        readme_text = readme_bytes.decode("utf-8", errors="replace")
        for row in parse_readme_trainers(readme_text):
            by_file[row["filename"].lower()] = row
    except Exception:
        pass

    catalog_loaded = False
    try:
        cat_bytes = fetch_url_bytes(f"{RAW_BASE}/{CATALOG_FILE}", timeout=10)
        cat_json = json.loads(cat_bytes.decode("utf-8", errors="replace"))
        items = cat_json.get("items", {}) if isinstance(cat_json, dict) else {}
        if items:
            catalog_loaded = True
            for fname, meta in items.items():
                key = fname.lower()
                if key in by_file:
                    by_file[key]["uploaded_at"] = meta.get("uploaded_at", "")
                    if meta.get("game_en") and meta.get("game_en") != "-":
                        by_file[key]["game_en"] = meta["game_en"]
                    if meta.get("game_ko") and meta.get("game_ko") != "-":
                        by_file[key]["game_ko"] = meta["game_ko"]
                    if meta.get("cheats") and str(meta.get("cheats")).strip() != "-":
                        by_file[key]["cheats"] = str(meta["cheats"])
                    if meta.get("cheat_titles"):
                        by_file[key]["cheat_titles"] = meta["cheat_titles"]
                else:
                    by_file[key] = {
                        "game_en": meta.get("game_en", "-"),
                        "game_ko": meta.get("game_ko", "-"),
                        "title_id": meta.get("title_id", "-"),
                        "version": meta.get("version", "-"),
                        "cheats": str(meta.get("cheats", "-")),
                        "cheat_titles": meta.get("cheat_titles", []),
                        "filename": fname,
                        "uploaded_at": meta.get("uploaded_at", ""),
                        "is_new": False,
                    }
    except Exception:
        pass

    try:
        api_bytes = fetch_url_bytes(f"{API_BASE}/contents/{MC4_DIR}?ref={BRANCH}", timeout=10)
        files = json.loads(api_bytes.decode("utf-8"))
        if isinstance(files, list):
            for f in files:
                name = f.get("name", "")
                if not name.lower().endswith(".mc4"):
                    continue
                if name.lower() not in by_file:
                    m = FILENAME_PATTERN.match(name)
                    title_id = m.group(1).upper() if m else "-"
                    version = m.group(2) if m else "-"
                    by_file[name.lower()] = {
                        "game_en": "-",
                        "game_ko": "-",
                        "title_id": title_id,
                        "version": version,
                        "cheats": "-",
                        "cheat_titles": [],
                        "filename": name,
                        "uploaded_at": "",
                        "is_new": False,
                    }
    except Exception:
        pass

    if not catalog_loaded:
        recent_map = fetch_recent_commit_files()
        for key, dt_str in recent_map.items():
            if key in by_file and not by_file[key]["uploaded_at"]:
                by_file[key]["uploaded_at"] = dt_str

    now_utc = datetime.now(timezone.utc)
    cutoff = now_utc - timedelta(days=NEW_DAYS_THRESHOLD)

    for key, item in by_file.items():
        dt = parse_iso_utc(item.get("uploaded_at", ""))
        is_recent_upload = bool(dt and dt >= cutoff)
        is_newly_seen = bool(known_set and key not in known_set)
        item["is_new"] = is_recent_upload or is_newly_seen
        item["_sort_ts"] = dt.timestamp() if dt else 0.0

    catalog = sorted(
        by_file.values(),
        key=lambda r: (
            0 if r["is_new"] else 1,
            -r["_sort_ts"],
            r["title_id"].upper(),
            r["version"],
            r["filename"].lower(),
        ),
    )
    return catalog


def fetch_official_icon_bytes(title_id, game_en):
    os.makedirs(ICON_CACHE_DIR, exist_ok=True)
    safe_key = re.sub(r"[^A-Za-z0-9_-]", "_", (title_id or game_en or "unknown").upper())

    # Application Support 캐시 및 로컬 icon_cache 모두 확인
    cache_candidates = [
        os.path.join(ICON_CACHE_DIR, f"{safe_key}.img"),
        os.path.join(BASE_DIR, "icon_cache", f"{safe_key}.img"),
    ]
    for cp in cache_candidates:
        if os.path.exists(cp) and os.path.getsize(cp) > 100:
            try:
                with open(cp, "rb") as f:
                    return f.read()
            except Exception:
                pass

    cache_path = cache_candidates[0]
    img_bytes = None
    tid = (title_id or "").upper().strip()
    if tid.startswith("PPSA") or tid.startswith("CUSA"):
        host = "https://prosperopatches.com" if tid.startswith("PPSA") else "https://orbispatches.com"
        try:
            html = fetch_url_bytes(f"{host}/{tid}", timeout=8).decode("utf-8", errors="ignore")
            m = OG_IMAGE_PATTERN.search(html) or OG_IMAGE_PATTERN_REV.search(html)
            if m:
                img_url = m.group(1).strip()
                if img_url.startswith("//"):
                    img_url = "https:" + img_url
                elif img_url.startswith("/"):
                    img_url = host + img_url
                if "logo" not in img_url.lower() and img_url.startswith("http"):
                    candidate = fetch_url_bytes(img_url, timeout=8)
                    if len(candidate) > 500:
                        img_bytes = candidate
        except Exception:
            pass

    if not img_bytes and game_en and game_en != "-":
        clean_term = re.sub(r"[:™®©]", " ", game_en).strip()
        try:
            q = urllib.parse.quote(clean_term)
            search_url = f"https://store.steampowered.com/api/storesearch/?term={q}&l=english&cc=US"
            raw = fetch_url_bytes(search_url, timeout=8)
            data = json.loads(raw.decode("utf-8", errors="replace"))
            items = data.get("items", [])
            if items:
                img_url = items[0].get("tiny_image") or ""
                if img_url.startswith("http"):
                    candidate = fetch_url_bytes(img_url, timeout=8)
                    if len(candidate) > 500:
                        img_bytes = candidate
        except Exception:
            pass

    if img_bytes:
        try:
            with open(cache_path, "wb") as f:
                f.write(img_bytes)
        except Exception:
            pass

    return img_bytes


def ensure_ftp_dir(ftp, remote_dir):
    parts = [p for p in remote_dir.replace("\\", "/").split("/") if p]
    current = ""
    for part in parts:
        current += "/" + part
        try:
            ftp.cwd(current)
        except ftplib.error_perm:
            ftp.mkd(current)
            ftp.cwd(current)


def upload_via_ps5_web_api(ip, port, filename, file_bytes):
    boundary = f"----GDJBoundary{uuid.uuid4().hex}"
    body = (
        f"--{boundary}\r\n"
        f'Content-Disposition: form-data; name="file"; filename="{filename}"\r\n'
        f"Content-Type: application/octet-stream\r\n\r\n"
    ).encode("utf-8") + file_bytes + f"\r\n--{boundary}--\r\n".encode("utf-8")

    url = f"http://{ip}:{port}/api/v1/cheats/upload"
    req = urllib.request.Request(
        url,
        data=body,
        headers={
            "Content-Type": f"multipart/form-data; boundary={boundary}",
            "Content-Length": str(len(body)),
            "User-Agent": f"GDJ-PS5-Trainer-Downloader-Mac/{APP_VERSION}",
        },
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=15) as resp:
        return resp.status, resp.read().decode("utf-8", errors="replace")


def open_in_file_manager(path, reveal_file=False):
    """macOS Finder(또는 현재 OS 파일 탐색기)로 폴더나 파일을 엽니다."""
    if IS_MAC:
        cmd = ["open", "-R", path] if reveal_file else ["open", path]
        subprocess.Popen(cmd)
    elif IS_WIN:
        if reveal_file:
            subprocess.Popen(["explorer", f"/select,{os.path.normpath(path)}"])
        else:
            os.startfile(path)
    else:
        target = os.path.dirname(path) if reveal_file else path
        subprocess.Popen(["xdg-open", target])


class DownloaderApp:
    COL_WIDTHS = [48, 66, 275, 255, 122, 120, 102, 290]

    def __init__(self, root):
        self.root = root
        plat_suffix = " (macOS)" if IS_MAC else ""
        self.root.title(f"GDJ PS5 Trainer Downloader v{APP_VERSION}{plat_suffix}")
        self.root.geometry("1360x880")
        self.root.minsize(960, 680)
        self._last_normal_geometry = ""
        self.root.configure(bg=BG_MAIN)
        self._app_icon_photo = None
        self._apply_window_icon()

        self.catalog = []
        self.filtered = []
        self.selected_files = set()
        self.known_files = []
        self.row_check_vars = {}
        self.icon_labels = {}
        self.cheat_labels = {}
        self.cheat_titles_cache = {}
        self.photo_cache = {}
        self.icon_executor = ThreadPoolExecutor(max_workers=6)
        self.render_generation = 0
        self.is_busy = False

        self._setup_styles()
        self._build_ui()
        self._setup_mac_bindings()
        self._load_config()
        self.root.bind("<Configure>", self._on_window_configure)
        self.root.protocol("WM_DELETE_WINDOW", self._on_close)
        self._refresh_catalog()
        self.root.after(1500, lambda: self._check_for_updates(silent=True))

    def _apply_window_icon(self):
        candidates = []
        meipass = getattr(sys, "_MEIPASS", None)
        if meipass:
            candidates.append(os.path.join(meipass, "downloader_icon.png"))
        bundle = get_mac_bundle_path()
        if bundle:
            candidates.append(os.path.join(bundle, "Contents", "Resources", "downloader_icon.png"))
        candidates.append(os.path.join(BASE_DIR, "downloader_icon.png"))
        png_path = next((p for p in candidates if os.path.isfile(p)), None)

        if not png_path and not getattr(sys, "frozen", False) and HAS_PIL:
            try:
                import generate_mac_icon
                png_path, _ = generate_mac_icon.ensure_mac_icons(DATA_DIR)
            except Exception:
                png_path = None

        if png_path and os.path.isfile(png_path):
            try:
                if HAS_PIL:
                    pil_icon = Image.open(png_path).convert("RGBA")
                    self._app_icon_photo = ImageTk.PhotoImage(pil_icon)
                else:
                    self._app_icon_photo = tk.PhotoImage(file=png_path)
                self.root.iconphoto(True, self._app_icon_photo)
            except Exception:
                pass

    def _setup_mac_bindings(self):
        """macOS 표준 단축키(Cmd+F 검색, Cmd+R 새로고침, Cmd+Q 종료) 및 Dock 종료 훅을 연결합니다."""
        if IS_MAC:
            try:
                self.root.createcommand("tk::mac::Quit", self._on_close)
            except Exception:
                pass
            self.root.bind_all("<Command-f>", lambda _e: self._focus_search())
            self.root.bind_all("<Command-r>", lambda _e: self._refresh_catalog())
            self.root.bind_all("<Command-q>", lambda _e: self._on_close())
        else:
            self.root.bind_all("<Control-f>", lambda _e: self._focus_search())
            self.root.bind_all("<F5>", lambda _e: self._refresh_catalog())

    def _focus_search(self):
        try:
            self.search_entry.focus_set()
            self.search_entry.select_range(0, "end")
        except Exception:
            pass

    def _setup_styles(self):
        style = ttk.Style()
        style.theme_use("clam")
        style.configure("TFrame", background=BG_MAIN)
        style.configure("Card.TFrame", background=BG_HEADER)
        style.configure("TLabel", background=BG_MAIN, foreground=TEXT_PRIMARY, font=(FONT_UI, 12 if IS_MAC else 11))
        style.configure("Card.TLabel", background=BG_HEADER, foreground=TEXT_PRIMARY, font=(FONT_UI, 12 if IS_MAC else 11))
        style.configure("Title.TLabel", background=BG_MAIN, foreground=LINK_BLUE, font=(FONT_UI, 19 if IS_MAC else 18, "bold"))
        style.configure("Sub.TLabel", background=BG_MAIN, foreground=TEXT_MUTED, font=(FONT_UI, 12 if IS_MAC else 11))
        style.configure("NewChk.TCheckbutton", background=BG_HEADER, foreground="#ff7b72", font=(FONT_UI, 12 if IS_MAC else 11, "bold"))
        style.map("NewChk.TCheckbutton", background=[("active", BG_HEADER)])

        # macOS에서도 다크 테마에 깔끔하게 어우러지는 행별 체크박스 스타일
        for style_name, bg_col in (
            ("Row.TCheckbutton", BG_ROW),
            ("RowAlt.TCheckbutton", BG_ROW_ALT),
            ("RowNew.TCheckbutton", BG_ROW_NEW),
        ):
            style.configure(
                style_name,
                background=bg_col,
                foreground=TEXT_PRIMARY,
                indicatorbackground=BG_HEADER,
                indicatorcolor=ACCENT_BLUE,
            )
            style.map(
                style_name,
                background=[("active", bg_col)],
                indicatorcolor=[("selected", ACCENT_BLUE), ("!selected", BG_HEADER)],
            )

        style.configure(
            "Accent.TButton",
            background=ACCENT_BLUE,
            foreground="#ffffff",
            font=(FONT_UI, 12 if IS_MAC else 11, "bold"),
            padding=(14, 7),
        )
        style.map("Accent.TButton", background=[("active", "#388bfd"), ("disabled", "#30363d")])

        style.configure(
            "Secondary.TButton",
            background="#21262d",
            foreground=TEXT_PRIMARY,
            font=(FONT_UI, 12 if IS_MAC else 11),
            padding=(10, 6),
        )
        style.map("Secondary.TButton", background=[("active", "#30363d")])

        style.configure("TNotebook", background=BG_MAIN, borderwidth=0)
        style.configure("TNotebook.Tab", background=BG_HEADER, foreground=TEXT_MUTED, padding=(16, 8), font=(FONT_UI, 12 if IS_MAC else 11, "bold"))
        style.map("TNotebook.Tab", background=[("selected", ACCENT_BLUE)], foreground=[("selected", "#ffffff")])

    def _build_ui(self):
        header = ttk.Frame(self.root, padding=(16, 12, 16, 6))
        header.pack(fill="x")
        title_suffix = " (Mac)" if IS_MAC else ""
        ttk.Label(header, text=f"GDJ PS5 Trainer 다운로더 v{APP_VERSION}{title_suffix}", style="Title.TLabel").pack(side="left")
        self.stats_label = ttk.Label(header, text="목록 불러오는 중...", style="Sub.TLabel")
        self.stats_label.pack(side="left", padx=(14, 0), pady=(5, 0))

        ttk.Button(
            header,
            text="🌐 GitHub 저장소",
            style="Secondary.TButton",
            command=lambda: webbrowser.open(f"https://github.com/{REPO_OWNER}/{REPO_NAME}"),
        ).pack(side="right", padx=(6, 0))
        ttk.Button(
            header,
            text="⬆ 업데이트 확인",
            style="Secondary.TButton",
            command=lambda: self._check_for_updates(silent=False),
        ).pack(side="right", padx=(6, 0))
        ttk.Button(header, text="🔄 목록 새로고침", style="Secondary.TButton", command=self._refresh_catalog).pack(side="right")

        search_card = tk.Frame(self.root, bg=BG_HEADER, highlightbackground=BORDER_COLOR, highlightthickness=1, padx=10, pady=8)
        search_card.pack(fill="x", padx=16, pady=(4, 8))

        tk.Label(search_card, text="🔍 게임 검색:", bg=BG_HEADER, fg=TEXT_PRIMARY, font=(FONT_UI, 12 if IS_MAC else 11, "bold")).pack(side="left")
        self.search_var = tk.StringVar()
        self.search_var.trace_add("write", lambda *_: self._apply_filter())
        self.search_entry = tk.Entry(
            search_card,
            textvariable=self.search_var,
            width=32,
            bg=BG_MAIN,
            fg=TEXT_PRIMARY,
            insertbackground=TEXT_PRIMARY,
            highlightbackground=BORDER_COLOR,
            highlightthickness=1,
            relief="flat",
            font=(FONT_UI, 13 if IS_MAC else 12),
        )
        self.search_entry.pack(side="left", padx=(8, 12), ipady=5)

        self.only_new_var = tk.BooleanVar(value=False)
        ttk.Checkbutton(
            search_card,
            text="NEW만 보기",
            style="NewChk.TCheckbutton",
            variable=self.only_new_var,
            command=self._apply_filter,
        ).pack(side="left", padx=(0, 12))

        ttk.Button(search_card, text="현재 목록 전체 선택", style="Secondary.TButton", command=self._select_all_visible).pack(side="left", padx=4)
        ttk.Button(search_card, text="선택 해제", style="Secondary.TButton", command=self._deselect_all).pack(side="left", padx=4)

        self.sel_count_label = tk.Label(search_card, text="선택됨: 0개", bg=BG_HEADER, fg=LINK_BLUE, font=(FONT_UI, 12 if IS_MAC else 11, "bold"))
        self.sel_count_label.pack(side="right", padx=(6, 4))

        # GitHub 스타일 테이블
        table_outer = tk.Frame(self.root, bg=BORDER_COLOR, bd=1)
        table_outer.pack(fill="both", expand=True, padx=16, pady=(0, 8))

        hdr_frame = tk.Frame(table_outer, bg=BG_HEADER)
        hdr_frame.pack(fill="x")
        col_titles = ["선택", "아이콘", "Game (EN)", "게임 (한글)", "Title ID", "Version", "Cheats (클릭)", "File (클릭 다운로드)"]
        for idx, (title, w) in enumerate(zip(col_titles, self.COL_WIDTHS)):
            cell = tk.Frame(hdr_frame, bg=BG_HEADER, width=w, height=40, highlightbackground=BORDER_COLOR, highlightthickness=1)
            cell.pack_propagate(False)
            cell.grid(row=0, column=idx, sticky="nsew")
            tk.Label(cell, text=title, bg=BG_HEADER, fg=TEXT_PRIMARY, font=(FONT_UI, 12 if IS_MAC else 11, "bold")).pack(expand=True)

        body_container = tk.Frame(table_outer, bg=BG_MAIN)
        body_container.pack(fill="both", expand=True)

        self.canvas = tk.Canvas(body_container, bg=BG_MAIN, highlightthickness=0)
        self.vscroll = ttk.Scrollbar(body_container, orient="vertical", command=self.canvas.yview)
        self.rows_frame = tk.Frame(self.canvas, bg=BG_MAIN)

        self.rows_frame.bind(
            "<Configure>",
            lambda _e: self.canvas.configure(scrollregion=self.canvas.bbox("all")),
        )
        self.canvas_window = self.canvas.create_window((0, 0), window=self.rows_frame, anchor="nw")
        self.canvas.configure(yscrollcommand=self.vscroll.set)

        self.canvas.pack(side="left", fill="both", expand=True)
        self.vscroll.pack(side="right", fill="y")
        self.canvas.bind_all("<MouseWheel>", self._on_mousewheel)
        self.canvas.bind_all("<Button-4>", lambda e: self._on_linux_scroll(e, -1))
        self.canvas.bind_all("<Button-5>", lambda e: self._on_linux_scroll(e, 1))

        # 하단 전송/저장 탭
        notebook = ttk.Notebook(self.root)
        notebook.pack(fill="x", padx=16, pady=(0, 8))

        tab_local = ttk.Frame(notebook, style="Card.TFrame", padding=12)
        local_tab_label = "💾 Mac 폴더에 저장" if IS_MAC else "💾 로컬 폴더에 저장"
        local_btn_label = "⬇ 선택한 트레이너 Mac으로 다운로드" if IS_MAC else "⬇ 선택한 트레이너 다운로드"
        notebook.add(tab_local, text=local_tab_label)

        ttk.Label(tab_local, text="저장 폴더:", style="Card.TLabel").pack(side="left")
        self.save_dir_var = tk.StringVar(value=get_default_save_dir())
        save_dir_entry = tk.Entry(
            tab_local,
            textvariable=self.save_dir_var,
            width=48,
            bg=BG_MAIN,
            fg=TEXT_PRIMARY,
            insertbackground=TEXT_PRIMARY,
            highlightbackground=BORDER_COLOR,
            highlightthickness=1,
            relief="flat",
            font=(FONT_UI, 12 if IS_MAC else 11),
        )
        save_dir_entry.pack(side="left", padx=(8, 6), ipady=5)
        save_dir_entry.bind("<FocusOut>", lambda _e: self._save_config())
        save_dir_entry.bind("<Return>", lambda _e: self._save_config())
        ttk.Button(tab_local, text="찾아보기", style="Secondary.TButton", command=self._choose_save_dir).pack(side="left", padx=4)
        ttk.Button(tab_local, text="폴더 열기", style="Secondary.TButton", command=self._open_save_dir).pack(side="left", padx=4)
        self.btn_dl_pc = ttk.Button(tab_local, text=local_btn_label, style="Accent.TButton", command=self._download_to_local)
        self.btn_dl_pc.pack(side="right")

        tab_ftp = ttk.Frame(notebook, style="Card.TFrame", padding=12)
        notebook.add(tab_ftp, text="📡 PS5 FTP 바로 전송")

        ttk.Label(tab_ftp, text="PS5 IP:", style="Card.TLabel").pack(side="left")
        self.ftp_ip_var = tk.StringVar(value="192.168.0.100")
        ftp_ip_entry = tk.Entry(tab_ftp, textvariable=self.ftp_ip_var, width=15, bg=BG_MAIN, fg=TEXT_PRIMARY, insertbackground=TEXT_PRIMARY, highlightbackground=BORDER_COLOR, highlightthickness=1, relief="flat", font=(FONT_MONO, 12 if IS_MAC else 11))
        ftp_ip_entry.pack(side="left", padx=(6, 10), ipady=5)

        ttk.Label(tab_ftp, text="포트:", style="Card.TLabel").pack(side="left")
        self.ftp_port_var = tk.StringVar(value="2121")
        ftp_port_entry = tk.Entry(tab_ftp, textvariable=self.ftp_port_var, width=6, bg=BG_MAIN, fg=TEXT_PRIMARY, insertbackground=TEXT_PRIMARY, highlightbackground=BORDER_COLOR, highlightthickness=1, relief="flat", font=(FONT_MONO, 12 if IS_MAC else 11))
        ftp_port_entry.pack(side="left", padx=(6, 10), ipady=5)

        ttk.Label(tab_ftp, text="PS5 저장 경로:", style="Card.TLabel").pack(side="left")
        self.ftp_path_var = tk.StringVar(value="/data/etaHEN/cheats/mc4/")
        ftp_path_entry = tk.Entry(tab_ftp, textvariable=self.ftp_path_var, width=26, bg=BG_MAIN, fg=TEXT_PRIMARY, insertbackground=TEXT_PRIMARY, highlightbackground=BORDER_COLOR, highlightthickness=1, relief="flat", font=(FONT_MONO, 12 if IS_MAC else 11))
        ftp_path_entry.pack(side="left", padx=(6, 10), ipady=5)

        ttk.Button(tab_ftp, text="연결 테스트", style="Secondary.TButton", command=self._test_ftp).pack(side="left", padx=4)
        self.btn_dl_ftp = ttk.Button(tab_ftp, text="📤 선택 항목 PS5 FTP 전송", style="Accent.TButton", command=self._send_via_ftp)
        self.btn_dl_ftp.pack(side="right")

        for _entry in (ftp_ip_entry, ftp_port_entry, ftp_path_entry):
            _entry.bind("<FocusOut>", lambda _e: self._save_config())
            _entry.bind("<Return>", lambda _e: self._save_config())

        bottom = ttk.Frame(self.root, padding=(16, 0, 16, 8))
        bottom.pack(fill="x")
        self.progress = ttk.Progressbar(bottom, mode="determinate")
        self.progress.pack(fill="x", pady=(0, 6))
        self.log_text = tk.Text(
            bottom,
            height=4,
            bg="#010409",
            fg="#c9d1d9",
            font=(FONT_MONO, 11 if IS_MAC else 10),
            relief="flat",
            state="disabled",
        )
        self.log_text.pack(fill="x")

        # 하단 꿀딴지(GDJ) PS5 트레이너 페이로드 권장 배너 (클릭 시 내장 파일 또는 GitHub 릴리즈 바로 저장)
        payload_banner = tk.Frame(
            self.root,
            bg="#13233a",
            highlightbackground="#1f6feb",
            highlightthickness=1,
            cursor="hand2",
            padx=16,
            pady=10,
        )
        payload_banner.pack(fill="x", padx=16, pady=(0, 12))

        payload_lbl = tk.Label(
            payload_banner,
            text="💡 꿀딴지(GDJ) PS5 트레이너 페이로드 설치를 권장드립니다.",
            bg="#13233a",
            fg="#e6edf3",
            font=(FONT_UI, 13 if IS_MAC else 12, "bold"),
            cursor="hand2",
        )
        payload_lbl.pack(side="left")

        self.payload_dl_lbl = tk.Label(
            payload_banner,
            text="⬇ PS5_Trainer.elf 바로 다운로드",
            bg="#1f6feb",
            fg="#ffffff",
            font=(FONT_UI, 12 if IS_MAC else 11, "bold"),
            padx=14,
            pady=5,
            cursor="hand2",
        )
        self.payload_dl_lbl.pack(side="right")

        for _w in (payload_banner, payload_lbl, self.payload_dl_lbl):
            _w.bind("<Button-1>", lambda _e: self._save_embedded_payload())

        if not HAS_PIL:
            self._log("[안내] Pillow가 설치되어 있지 않아 일부 JPEG 아이콘이 제한될 수 있습니다. (1_맥_다운로더_바로실행.command 실행 권장)")

    def _is_in_popup(self, widget):
        try:
            return widget is not None and widget.winfo_toplevel() is not self.root
        except Exception:
            return False

    def _on_mousewheel(self, event):
        # 치트 목록 팝업 등 별도 창 위에서 스크롤할 때는 메인 테이블이 움직이지 않도록 분리
        if self._is_in_popup(getattr(event, "widget", None)):
            return
        delta = getattr(event, "delta", 0)
        if not delta:
            return
        if IS_MAC:
            # macOS 트랙패드/마우스는 delta가 ±1 ~ 수십 단위로 전달됨
            step = -delta if abs(delta) < 120 else int(-1 * (delta / 120))
            if step == 0:
                step = -1 if delta > 0 else 1
            self.canvas.yview_scroll(step, "units")
        else:
            self.canvas.yview_scroll(int(-1 * (delta / 120)) or (-1 if delta > 0 else 1), "units")

    def _on_linux_scroll(self, event, step):
        if self._is_in_popup(getattr(event, "widget", None)):
            return
        self.canvas.yview_scroll(step, "units")

    def _log(self, msg):
        def _append():
            self.log_text.configure(state="normal")
            self.log_text.insert("end", msg + "\n")
            self.log_text.see("end")
            self.log_text.configure(state="disabled")

        self.root.after(0, _append)

    def _on_window_configure(self, event):
        if event.widget is self.root:
            try:
                if self.root.state() == "normal":
                    self._last_normal_geometry = self.root.geometry()
            except Exception:
                pass

    def _restore_window_geometry(self, cfg):
        geom = (cfg.get("window_geometry") or "").strip()
        if geom:
            m = re.match(r"^(\d+)x(\d+)([+-]-?\d+)([+-]-?\d+)$", geom)
            if m:
                w, h, x, y = int(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4))
                sw, sh = self.root.winfo_screenwidth(), self.root.winfo_screenheight()
                if w >= 600 and h >= 400 and x > -w + 80 and y > -40 and x < sw - 80 and y < sh - 80:
                    self.root.geometry(geom)
                    self._last_normal_geometry = geom
        if cfg.get("window_zoomed", False):
            try:
                self.root.state("zoomed")
            except Exception:
                pass

    def _load_config(self):
        if os.path.exists(CONFIG_FILE):
            try:
                with open(CONFIG_FILE, "r", encoding="utf-8") as f:
                    cfg = json.load(f)
                self._restore_window_geometry(cfg)
                if cfg.get("save_dir"):
                    self.save_dir_var.set(cfg["save_dir"])
                if cfg.get("ftp_ip"):
                    self.ftp_ip_var.set(cfg["ftp_ip"])
                if cfg.get("ftp_port"):
                    self.ftp_port_var.set(str(cfg["ftp_port"]))
                if cfg.get("ftp_path"):
                    self.ftp_path_var.set(cfg["ftp_path"])
                if isinstance(cfg.get("known_files"), list):
                    self.known_files = cfg["known_files"]
            except Exception:
                pass

    def _save_config(self):
        win_zoomed = False
        win_geom = self._last_normal_geometry
        try:
            st = self.root.state()
            win_zoomed = st == "zoomed"
            if st == "normal":
                win_geom = self.root.geometry()
                self._last_normal_geometry = win_geom
        except Exception:
            pass
        cfg = {
            "save_dir": self.save_dir_var.get().strip(),
            "ftp_ip": self.ftp_ip_var.get().strip(),
            "ftp_port": self.ftp_port_var.get().strip(),
            "ftp_path": self.ftp_path_var.get().strip(),
            "known_files": self.known_files,
            "window_geometry": win_geom,
            "window_zoomed": win_zoomed,
        }
        try:
            os.makedirs(os.path.dirname(CONFIG_FILE), exist_ok=True)
            with open(CONFIG_FILE, "w", encoding="utf-8") as f:
                json.dump(cfg, f, indent=2, ensure_ascii=False)
        except Exception:
            pass

    def _on_close(self):
        self._save_config()
        try:
            self.icon_executor.shutdown(wait=False, cancel_futures=True)
        except Exception:
            pass
        self.root.destroy()

    def _refresh_catalog(self):
        self.stats_label.configure(text="GitHub에서 최신 목록 불러오는 중...")
        self.cheat_titles_cache.clear()

        def _worker():
            try:
                items = fetch_trainer_catalog(known_files=self.known_files)
                self.catalog = items
                for it in items:
                    if it.get("cheat_titles"):
                        self.cheat_titles_cache[it["filename"]] = it["cheat_titles"]

                new_cnt = sum(1 for i in items if i.get("is_new"))
                self._log(f"[목록] 총 {len(items)}개의 트레이너 로드 완료 (신규 NEW: {new_cnt}개) — Cheats 숫자를 클릭하면 치트 제목을 볼 수 있습니다.")

                if not self.known_files and items:
                    self.known_files = [i["filename"] for i in items]
                    self._save_config()

                self.root.after(0, self._apply_filter)
                self.root.after(
                    0,
                    lambda: self.stats_label.configure(
                        text=f"총 {len(items)}개 트레이너 · 신규 NEW {new_cnt}개 ({REPO_OWNER}/{REPO_NAME})"
                    ),
                )
            except Exception as e:
                self._log(f"[오류] 목록 로드 실패: {e}")
                self.root.after(0, lambda: self.stats_label.configure(text="목록 로드 실패 (인터넷 연결 확인)"))

        threading.Thread(target=_worker, daemon=True).start()

    def _apply_filter(self):
        q = self.search_var.get().strip().lower()
        only_new = self.only_new_var.get()

        self.render_generation += 1
        gen = self.render_generation

        for child in self.rows_frame.winfo_children():
            child.destroy()
        self.row_check_vars.clear()
        self.icon_labels.clear()
        self.cheat_labels.clear()
        self.filtered = []

        for item in self.catalog:
            if only_new and not item.get("is_new"):
                continue
            haystack = f"{item['game_ko']} {item['game_en']} {item['title_id']} {item['version']} {item['filename']}".lower()
            if q and q not in haystack:
                continue
            self.filtered.append(item)

        for row_idx, item in enumerate(self.filtered):
            self._create_table_row(row_idx, item, gen)

        self.canvas.yview_moveto(0)
        self._update_sel_count()

    def _create_table_row(self, row_idx, item, gen):
        fname = item["filename"]
        tid = item["title_id"]
        is_new = item.get("is_new", False)
        row_bg = BG_ROW_NEW if is_new else (BG_ROW if row_idx % 2 == 0 else BG_ROW_ALT)
        chk_style = "RowNew.TCheckbutton" if is_new else ("Row.TCheckbutton" if row_idx % 2 == 0 else "RowAlt.TCheckbutton")
        row_h = 70

        def make_cell(col_idx):
            c = tk.Frame(
                self.rows_frame,
                bg=row_bg,
                width=self.COL_WIDTHS[col_idx],
                height=row_h,
                highlightbackground=BORDER_COLOR,
                highlightthickness=1,
            )
            c.pack_propagate(False)
            c.grid(row=row_idx, column=col_idx, sticky="nsew")
            return c

        # 0. 체크박스
        c0 = make_cell(0)
        var = tk.BooleanVar(value=(fname in self.selected_files))
        self.row_check_vars[fname] = var
        ttk.Checkbutton(
            c0,
            variable=var,
            style=chk_style,
            command=lambda f=fname, v=var: self._on_toggle_check(f, v),
        ).pack(expand=True)

        # 1. 정식 게임 아이콘 (48x48)
        c1 = make_cell(1)
        icon_lbl = tk.Label(
            c1,
            text="PS5" if tid.startswith("PPSA") else "PS4",
            bg="#161b22",
            fg=TEXT_MUTED,
            font=(FONT_UI, 11 if IS_MAC else 10, "bold"),
            width=6,
            height=3,
        )
        icon_lbl.pack(expand=True)
        self.icon_labels[fname] = icon_lbl

        cache_key = (tid or fname).upper()
        if cache_key in self.photo_cache:
            photo = self.photo_cache[cache_key]
            if photo is not None:
                icon_lbl.configure(image=photo, text="", width=48, height=48, bg=row_bg)
        else:
            self.icon_executor.submit(self._load_icon_async, cache_key, tid, item["game_en"], fname, gen)

        # 2. Game (EN) + NEW 배지
        c2 = make_cell(2)
        c2_inner = tk.Frame(c2, bg=row_bg)
        c2_inner.pack(fill="both", expand=True, padx=10, pady=4)
        if is_new:
            tk.Label(
                c2_inner,
                text="NEW",
                bg=NEW_BG,
                fg=NEW_FG,
                font=(FONT_UI, 10 if IS_MAC else 9, "bold"),
                padx=6,
                pady=1,
            ).pack(anchor="w", pady=(0, 2))
        en_lbl = tk.Label(
            c2_inner,
            text=item["game_en"],
            bg=row_bg,
            fg=TEXT_PRIMARY,
            font=(FONT_UI, 12 if IS_MAC else 11),
            justify="left",
            anchor="w",
            wraplength=self.COL_WIDTHS[2] - 20,
            cursor="hand2",
        )
        en_lbl.pack(fill="x", anchor="w")
        en_lbl.bind("<Button-1>", lambda _e, it=item: self._show_cheat_titles_popup(it))

        # 3. 게임 (한글)
        c3 = make_cell(3)
        ko_lbl = tk.Label(
            c3,
            text=item["game_ko"],
            bg=row_bg,
            fg=TEXT_PRIMARY,
            font=(FONT_UI, 12 if IS_MAC else 11),
            justify="left",
            anchor="w",
            wraplength=self.COL_WIDTHS[3] - 20,
            cursor="hand2",
        )
        ko_lbl.pack(fill="both", expand=True, padx=10, pady=4)
        ko_lbl.bind("<Button-1>", lambda _e, it=item: self._show_cheat_titles_popup(it))

        # 4. Title ID
        c4 = make_cell(4)
        tk.Label(c4, text=tid, bg=row_bg, fg=TEXT_PRIMARY, font=(FONT_MONO, 12 if IS_MAC else 11)).pack(expand=True)

        # 5. Version
        c5 = make_cell(5)
        tk.Label(c5, text=item["version"], bg=row_bg, fg=TEXT_PRIMARY, font=(FONT_MONO, 12 if IS_MAC else 11)).pack(expand=True)

        # 6. Cheats (클릭 시 치트 제목 목록 팝업 표시)
        c6 = make_cell(6)
        cheats_txt = str(item["cheats"]) if str(item["cheats"]).strip() else "-"
        cheat_btn = tk.Label(
            c6,
            text=f"{cheats_txt}개" if cheats_txt.isdigit() else "보기",
            bg=CHEAT_BADGE_BG,
            fg=CHEAT_BADGE_FG,
            font=(FONT_UI, 12 if IS_MAC else 11, "bold"),
            padx=10,
            pady=4,
            cursor="hand2",
            highlightbackground="#388bfd",
            highlightthickness=1,
        )
        cheat_btn.pack(expand=True)
        cheat_btn.bind("<Button-1>", lambda _e, it=item: self._show_cheat_titles_popup(it))
        self.cheat_labels[fname] = cheat_btn

        # 7. File (파란색 밑줄 링크 -> 클릭 시 바로 다운로드)
        c7 = make_cell(7)
        link_lbl = tk.Label(
            c7,
            text=fname,
            bg=row_bg,
            fg=LINK_BLUE,
            font=(FONT_MONO, 12 if IS_MAC else 11, "underline"),
            cursor="hand2",
        )
        link_lbl.pack(expand=True, padx=6)
        link_lbl.bind("<Button-1>", lambda _e, f=fname: self._quick_download_single(f))

    def _show_cheat_titles_popup(self, item):
        """게임명 또는 Cheats 배지 클릭 시 해당 트레이너의 치트 제목 목록을 깔끔하게 팝업으로 표시합니다."""
        fname = item["filename"]
        display_name = item["game_ko"] if item["game_ko"] and item["game_ko"] != "-" else item["game_en"]

        win = tk.Toplevel(self.root)
        win.title(f"치트 목록 — {display_name}")
        win.geometry("640x560")
        win.configure(bg=BG_MAIN)
        win.transient(self.root)

        hdr = tk.Frame(win, bg=BG_HEADER, padx=16, pady=12, highlightbackground=BORDER_COLOR, highlightthickness=1)
        hdr.pack(fill="x")
        tk.Label(hdr, text=display_name, bg=BG_HEADER, fg=LINK_BLUE, font=(FONT_UI, 15 if IS_MAC else 14, "bold")).pack(anchor="w")
        sub_lbl = tk.Label(
            hdr,
            text=f"{item['title_id']} · v{item['version']} · {fname}",
            bg=BG_HEADER,
            fg=TEXT_MUTED,
            font=(FONT_MONO, 12 if IS_MAC else 11),
        )
        sub_lbl.pack(anchor="w", pady=(4, 0))

        body = tk.Frame(win, bg=BG_MAIN, padx=16, pady=12)
        body.pack(fill="both", expand=True)

        listbox_frame = tk.Frame(body, bg=BG_MAIN)
        listbox_frame.pack(fill="both", expand=True)

        text_box = tk.Text(
            listbox_frame,
            bg="#010409",
            fg=TEXT_PRIMARY,
            font=(FONT_UI, 13 if IS_MAC else 12),
            relief="flat",
            highlightbackground=BORDER_COLOR,
            highlightthickness=1,
            padx=14,
            pady=12,
            wrap="word",
        )
        sb = ttk.Scrollbar(listbox_frame, orient="vertical", command=text_box.yview)
        text_box.configure(yscrollcommand=sb.set)
        text_box.pack(side="left", fill="both", expand=True)
        sb.pack(side="right", fill="y")

        btn_bar = tk.Frame(win, bg=BG_MAIN, padx=14, pady=10)
        btn_bar.pack(fill="x")
        ttk.Button(btn_bar, text="⬇ 이 파일 바로 다운로드", style="Accent.TButton", command=lambda: self._quick_download_single(fname)).pack(side="left")
        ttk.Button(btn_bar, text="닫기", style="Secondary.TButton", command=win.destroy).pack(side="right")

        def _render_titles(titles):
            if not win.winfo_exists():
                return
            text_box.configure(state="normal")
            text_box.delete("1.0", "end")
            if titles:
                sub_lbl.configure(text=f"{item['title_id']} · v{item['version']} · 총 {len(titles)}개 치트")
                for idx, title in enumerate(titles, 1):
                    text_box.insert("end", f"{idx:02d}. {title}\n")
                lbl = self.cheat_labels.get(fname)
                if lbl and lbl.winfo_exists():
                    lbl.configure(text=f"{len(titles)}개")
            else:
                text_box.insert("end", "치트 제목을 불러오지 못했습니다.")
            text_box.configure(state="disabled")

        cached = self.cheat_titles_cache.get(fname)
        if cached:
            _render_titles(cached)
            return

        text_box.insert("end", "GitHub에서 트레이너 파일을 불러와 치트 제목을 추출하는 중...")
        text_box.configure(state="disabled")

        def _fetch_worker():
            try:
                rpath = get_remote_path_for_item(item)
                url = f"{RAW_BASE}/{urllib.parse.quote(rpath)}"
                raw = fetch_url_bytes(url, timeout=15)
                parsed = mc4_parser.parse_trainer_bytes(raw, filename=fname)
                titles = parsed.get("cheat_titles", [])
                if titles:
                    self.cheat_titles_cache[fname] = titles
                self.root.after(0, lambda: _render_titles(titles))
            except Exception as e:
                self.root.after(0, lambda err=str(e): _render_titles([f"불러오기 오류: {err}"]))

        threading.Thread(target=_fetch_worker, daemon=True).start()

    def _load_icon_async(self, cache_key, title_id, game_en, filename, gen):
        img_bytes = fetch_official_icon_bytes(title_id, game_en)
        if not img_bytes:
            self.photo_cache[cache_key] = None
            return

        def _apply():
            if gen != self.render_generation:
                return
            try:
                if HAS_PIL:
                    pil_img = Image.open(io.BytesIO(img_bytes)).convert("RGBA")
                    pil_img = ImageOps.fit(pil_img, (48, 48), method=Image.Resampling.LANCZOS)
                    photo = ImageTk.PhotoImage(pil_img)
                else:
                    photo = tk.PhotoImage(data=img_bytes)
                self.photo_cache[cache_key] = photo
                lbl = self.icon_labels.get(filename)
                if lbl and lbl.winfo_exists():
                    lbl.configure(image=photo, text="", width=48, height=48)
            except Exception:
                self.photo_cache[cache_key] = None

        self.root.after(0, _apply)

    def _on_toggle_check(self, fname, var):
        if var.get():
            self.selected_files.add(fname)
        else:
            self.selected_files.discard(fname)
        self._update_sel_count()

    def _select_all_visible(self):
        for fname, var in self.row_check_vars.items():
            var.set(True)
            self.selected_files.add(fname)
        self._update_sel_count()

    def _deselect_all(self):
        self.selected_files.clear()
        for var in self.row_check_vars.values():
            var.set(False)
        self._update_sel_count()

    def _update_sel_count(self):
        self.sel_count_label.configure(text=f"선택됨: {len(self.selected_files)}개")

    def _choose_save_dir(self):
        cur = self.save_dir_var.get().strip()
        initial = cur if cur and os.path.isdir(cur) else os.path.expanduser("~")
        d = filedialog.askdirectory(title="트레이너를 저장할 폴더 선택", initialdir=initial)
        if d:
            d = os.path.normpath(d)
            self.save_dir_var.set(d)
            self._save_config()
            self._log(f"[설정] 저장 위치가 자동 저장되었습니다: {d}")

    def _open_save_dir(self):
        d = self.save_dir_var.get().strip() or get_default_save_dir()
        os.makedirs(d, exist_ok=True)
        try:
            open_in_file_manager(d)
        except Exception as e:
            messagebox.showerror("폴더 열기 오류", str(e))

    def _set_busy(self, busy):
        self.is_busy = busy
        state = "disabled" if busy else "normal"
        self.root.after(0, lambda: self.btn_dl_pc.configure(state=state))
        self.root.after(0, lambda: self.btn_dl_ftp.configure(state=state))

    def _quick_download_single(self, fname):
        if self.is_busy:
            return
        save_dir = self.save_dir_var.get().strip() or get_default_save_dir()
        os.makedirs(save_dir, exist_ok=True)
        self._save_config()

        self._set_busy(True)
        self.progress.configure(maximum=1, value=0)

        def _worker():
            try:
                url = f"{RAW_BASE}/{urllib.parse.quote(get_remote_path_for_item(fname))}"
                data = fetch_url_bytes(url)
                out_path = os.path.join(save_dir, fname)
                with open(out_path, "wb") as f:
                    f.write(data)
                self._log(f"[바로 다운로드] {fname} -> {out_path} ({len(data):,} bytes)")
                self.root.after(0, lambda: self.progress.configure(value=1))
                self.root.after(0, lambda: messagebox.showinfo("다운로드 완료", f"{fname}\n저장 위치: {out_path}"))
            except Exception as e:
                self._log(f"[다운로드 실패] {fname}: {e}")
                self.root.after(0, lambda err=str(e): messagebox.showerror("다운로드 실패", err))
            finally:
                self._set_busy(False)

        threading.Thread(target=_worker, daemon=True).start()

    def _download_to_local(self):
        if self.is_busy:
            return
        files = sorted(self.selected_files)
        if not files:
            messagebox.showwarning("선택 없음", "다운로드할 트레이너를 먼저 체크하거나, 파일명 링크를 직접 클릭해 주세요.")
            return
        save_dir = self.save_dir_var.get().strip()
        if not save_dir:
            messagebox.showwarning("경로 필요", "저장 폴더를 지정해 주세요.")
            return
        self._save_config()
        os.makedirs(save_dir, exist_ok=True)

        self._set_busy(True)
        self.progress.configure(maximum=len(files), value=0)
        target_label = "Mac 저장" if IS_MAC else "로컬 저장"

        def _worker():
            ok, fail = 0, 0
            try:
                for idx, fname in enumerate(files, 1):
                    url = f"{RAW_BASE}/{urllib.parse.quote(get_remote_path_for_item(fname))}"
                    try:
                        data = fetch_url_bytes(url)
                        out_path = os.path.join(save_dir, fname)
                        with open(out_path, "wb") as f:
                            f.write(data)
                        ok += 1
                        self._log(f"[{target_label}] {fname} ({len(data):,} bytes)")
                    except Exception as e:
                        fail += 1
                        self._log(f"[실패] {fname}: {e}")
                    self.root.after(0, lambda v=idx: self.progress.configure(value=v))
                msg = f"{target_label} 완료: 성공 {ok}개, 실패 {fail}개\n저장 위치: {save_dir}"
                self._log(f"=== {msg.splitlines()[0]} ===")
                self.root.after(0, lambda: messagebox.showinfo("다운로드 완료", msg))
            finally:
                self._set_busy(False)

        threading.Thread(target=_worker, daemon=True).start()

    def _test_ftp(self):
        ip = self.ftp_ip_var.get().strip()
        try:
            port = int(self.ftp_port_var.get().strip())
        except ValueError:
            messagebox.showerror("포트 오류", "FTP 포트는 숫자로 입력해 주세요. (예: 2121)")
            return
        self._save_config()

        def _worker():
            try:
                ftp = ftplib.FTP()
                ftp.connect(ip, port, timeout=8)
                ftp.login()
                welcome = ftp.getwelcome()
                ftp.quit()
                self._log(f"[FTP 연결 성공] {ip}:{port} - {welcome}")
                self.root.after(0, lambda: messagebox.showinfo("FTP 연결 성공", f"{ip}:{port} 연결되었습니다."))
            except Exception as e:
                self._log(f"[FTP 연결 실패] {e}")
                self.root.after(0, lambda err=str(e): messagebox.showerror("FTP 연결 실패", err))

        threading.Thread(target=_worker, daemon=True).start()

    def _send_via_ftp(self):
        if self.is_busy:
            return
        files = sorted(self.selected_files)
        if not files:
            messagebox.showwarning("선택 없음", "전송할 트레이너를 먼저 체크해 주세요.")
            return
        ip = self.ftp_ip_var.get().strip()
        remote_dir = self.ftp_path_var.get().strip() or "/data/etaHEN/cheats/mc4/"
        try:
            port = int(self.ftp_port_var.get().strip())
        except ValueError:
            messagebox.showerror("포트 오류", "FTP 포트는 숫자로 입력해 주세요.")
            return
        self._save_config()

        self._set_busy(True)
        self.progress.configure(maximum=len(files), value=0)

        def _worker():
            ok, fail = 0, 0
            ftp = None
            try:
                self._log(f"[FTP] {ip}:{port} 접속 중...")
                ftp = ftplib.FTP()
                ftp.connect(ip, port, timeout=12)
                ftp.login()
                ensure_ftp_dir(ftp, remote_dir)

                for idx, fname in enumerate(files, 1):
                    url = f"{RAW_BASE}/{urllib.parse.quote(get_remote_path_for_item(fname))}"
                    try:
                        data = fetch_url_bytes(url)
                        ftp.storbinary(f"STOR {fname}", io.BytesIO(data))
                        ok += 1
                        self._log(f"[FTP 전송] {remote_dir.rstrip('/')}/{fname} 완료")
                    except Exception as e:
                        fail += 1
                        self._log(f"[FTP 실패] {fname}: {e}")
                    self.root.after(0, lambda v=idx: self.progress.configure(value=v))

                ftp.quit()
                msg = f"PS5 FTP 전송 완료: 성공 {ok}개, 실패 {fail}개"
                self._log(f"=== {msg} ===")
                self.root.after(0, lambda: messagebox.showinfo("FTP 전송 완료", msg))
            except Exception as e:
                self._log(f"[FTP 오류] {e}")
                self.root.after(0, lambda err=str(e): messagebox.showerror("FTP 오류", err))
            finally:
                if ftp:
                    try:
                        ftp.close()
                    except Exception:
                        pass
                self._set_busy(False)

        threading.Thread(target=_worker, daemon=True).start()

    def _save_embedded_payload(self):
        if self.is_busy:
            return
        save_dir = self.save_dir_var.get().strip() or get_default_save_dir()
        os.makedirs(save_dir, exist_ok=True)
        self._save_config()

        out_path = os.path.join(save_dir, "PS5_Trainer.elf")
        src_path = find_embedded_payload()

        if src_path:
            try:
                self.progress.configure(maximum=100, value=30)
                if os.path.abspath(src_path) != os.path.abspath(out_path):
                    shutil.copy2(src_path, out_path)
                size = os.path.getsize(out_path)
                self.progress.configure(value=100)
                self._log(f"[페이로드 저장 완료] PS5_Trainer.elf -> {out_path} ({size:,} bytes)")
                messagebox.showinfo(
                    "페이로드 저장 완료",
                    f"꿀딴지(GDJ) PS5_Trainer 페이로드가 저장되었습니다.\n\n"
                    f"파일: PS5_Trainer.elf ({size:,} bytes)\n"
                    f"저장 위치: {out_path}",
                )
            except Exception as e:
                self._log(f"[페이로드 저장 실패] {e}")
                messagebox.showerror("페이로드 저장 실패", str(e))
            return

        # 내장 페이로드가 없는 경우(예: 파이썬 스크립트 단독 실행 시) GitHub Releases에서 즉시 다운로드
        self._set_busy(True)
        self.progress.configure(maximum=100, value=0)
        self._log("[페이로드] 내장 파일을 찾지 못해 GitHub Releases에서 PS5_Trainer.elf를 직접 다운로드합니다...")

        def _dl_payload_worker():
            try:
                dl_url = resolve_remote_payload_url()
                req = urllib.request.Request(
                    dl_url,
                    headers={"User-Agent": f"GDJ-PS5-Trainer-Downloader-Mac/{APP_VERSION}"},
                )
                total = 0
                done = 0
                with _urlopen_safe(req, timeout=120) as resp:
                    cl = resp.headers.get("Content-Length")
                    if cl and cl.isdigit():
                        total = int(cl)
                    with open(out_path, "wb") as f:
                        while True:
                            chunk = resp.read(65536)
                            if not chunk:
                                break
                            f.write(chunk)
                            done += len(chunk)
                            if total > 0:
                                pct = min(100, int(done * 100 / total))
                                self.root.after(0, lambda v=pct: self.progress.configure(value=v))
                self.root.after(0, lambda: self.progress.configure(value=100))
                self._log(f"[페이로드 다운로드 완료] PS5_Trainer.elf -> {out_path} ({done:,} bytes)")
                self.root.after(
                    0,
                    lambda: messagebox.showinfo(
                        "페이로드 다운로드 완료",
                        f"꿀딴지(GDJ) PS5_Trainer 페이로드가 다운로드되었습니다.\n\n"
                        f"파일: PS5_Trainer.elf ({done:,} bytes)\n"
                        f"저장 위치: {out_path}",
                    ),
                )
            except Exception as e:
                self._log(f"[페이로드 다운로드 실패] {e}")
                self.root.after(0, lambda err=str(e): messagebox.showerror("페이로드 다운로드 실패", err))
            finally:
                self._set_busy(False)

        threading.Thread(target=_dl_payload_worker, daemon=True).start()

    def _check_for_updates(self, silent=True):
        if not silent:
            self._log(f"[업데이트] GitHub에서 macOS 최신 버전 확인 중... (현재 v{APP_VERSION})")

        def _worker():
            try:
                info = fetch_latest_mac_downloader_update()
                cur_tuple = parse_version_tuple(APP_VERSION)
                if not info:
                    if not silent:
                        self._log("[업데이트] GitHub에 등록된 macOS 다운로더 릴리즈가 아직 없습니다.")
                        self.root.after(
                            0,
                            lambda: messagebox.showinfo(
                                "업데이트 확인",
                                f"현재 버전: v{APP_VERSION}\n아직 GitHub에 등록된 새 macOS 업데이트가 없습니다.",
                            ),
                        )
                    return

                if info["tuple"] > cur_tuple:
                    self._log(f"[업데이트 발견] 새 버전 v{info['version']} (현재 v{APP_VERSION})")
                    self.root.after(0, lambda u=info: self._prompt_and_apply_update(u))
                else:
                    if not silent:
                        self._log(f"[업데이트] 최신 버전입니다. (현재 v{APP_VERSION} / GitHub v{info['version']})")
                        self.root.after(
                            0,
                            lambda: messagebox.showinfo(
                                "최신 버전",
                                f"현재 최신 버전(v{APP_VERSION})을 사용 중입니다.",
                            ),
                        )
            except Exception as e:
                if not silent:
                    self._log(f"[업데이트 확인 실패] {e}")
                    self.root.after(0, lambda err=str(e): messagebox.showerror("업데이트 확인 실패", err))

        threading.Thread(target=_worker, daemon=True).start()

    def _prompt_and_apply_update(self, info):
        notes_preview = info.get("notes", "")
        if len(notes_preview) > 280:
            notes_preview = notes_preview[:280].rstrip() + "..."
        msg = f"새 macOS 버전(v{info['version']})이 GitHub에 업데이트되었습니다!\n(현재 버전: v{APP_VERSION})\n"
        if notes_preview:
            msg += f"\n[변경 사항]\n{notes_preview}\n"

        bundle_path = get_mac_bundle_path()
        can_auto_swap_app = bool(
            IS_MAC
            and bundle_path
            and info.get("zip_url")
            and os.access(os.path.dirname(bundle_path), os.W_OK)
        )
        if can_auto_swap_app:
            msg += "\n지금 자동으로 다운로드하여 앱(.app)을 업데이트하고 재시작할까요?"
        else:
            msg += "\n지금 새 버전 설치 파일(.dmg / .zip)을 다운로드하고 열까요?"

        if not messagebox.askyesno("새 버전 업데이트 안내", msg):
            return

        dl_url = info.get("zip_url") if can_auto_swap_app else (info.get("dmg_url") or info.get("download_url") or info.get("zip_url"))
        asset_name = (
            info.get("zip_name") or "GDJ_PS5_Trainer_Downloader_Mac.zip"
            if can_auto_swap_app
            else (info.get("dmg_name") or info.get("asset_name") or "GDJ_PS5_Trainer_Downloader_Mac.dmg")
        )

        if not dl_url:
            if info.get("release_url"):
                webbrowser.open(info["release_url"])
            else:
                messagebox.showwarning("다운로드 링크 없음", "릴리즈에 첨부된 macOS 설치 파일을 찾지 못했습니다.")
            return

        self._set_busy(True)
        self.progress.configure(maximum=100, value=0)
        self._log(f"[업데이트] v{info['version']} ({asset_name}) 다운로드 시작...")

        def _download_worker():
            try:
                req = urllib.request.Request(
                    dl_url,
                    headers={"User-Agent": f"GDJ-PS5-Trainer-Downloader-Mac/{APP_VERSION}"},
                )
                if can_auto_swap_app:
                    tmp_dir = tempfile.mkdtemp(prefix="gdj_mac_update_")
                    out_file = os.path.join(tmp_dir, asset_name)
                else:
                    dl_folder = os.path.expanduser("~/Downloads") if IS_MAC else (self.save_dir_var.get().strip() or BASE_DIR)
                    os.makedirs(dl_folder, exist_ok=True)
                    out_file = os.path.join(dl_folder, asset_name)

                total = 0
                done = 0
                with _urlopen_safe(req, timeout=180) as resp:
                    cl = resp.headers.get("Content-Length")
                    if cl and cl.isdigit():
                        total = int(cl)
                    with open(out_file, "wb") as f:
                        while True:
                            chunk = resp.read(65536)
                            if not chunk:
                                break
                            f.write(chunk)
                            done += len(chunk)
                            if total > 0:
                                pct = min(100, int(done * 100 / total))
                                self.root.after(0, lambda v=pct: self.progress.configure(value=v))

                self.root.after(0, lambda: self.progress.configure(value=100))
                self._log(f"[업데이트] 다운로드 완료 ({done:,} bytes)")

                if can_auto_swap_app:
                    extract_dir = os.path.join(tmp_dir, "extracted")
                    os.makedirs(extract_dir, exist_ok=True)
                    # macOS ditto 명령으로 심볼릭 링크·권한·번들 구조를 보존한 채 압축 해제
                    subprocess.run(["ditto", "-x", "-k", out_file, extract_dir], check=True)
                    new_app = None
                    for root_d, dirs, _files in os.walk(extract_dir):
                        for d in dirs:
                            if d.lower().endswith(".app"):
                                new_app = os.path.join(root_d, d)
                                break
                        if new_app:
                            break
                    if not new_app:
                        raise RuntimeError("업데이트 압축 파일에서 .app 번들을 찾지 못했습니다.")

                    subprocess.run(["xattr", "-cr", new_app], check=False)
                    sh_path = os.path.join(tmp_dir, "apply_mac_update.sh")
                    sh_script = (
                        "#!/bin/sh\n"
                        "sleep 2\n"
                        f'rm -rf "{bundle_path}"\n'
                        f'mv "{new_app}" "{bundle_path}"\n'
                        f'xattr -cr "{bundle_path}" >/dev/null 2>&1 || true\n'
                        f'open -n "{bundle_path}"\n'
                        f'rm -rf "{tmp_dir}"\n'
                    )
                    with open(sh_path, "w", encoding="utf-8", newline="\n") as sf:
                        sf.write(sh_script)
                    os.chmod(sh_path, 0o755)
                    subprocess.Popen(["/bin/sh", sh_path])
                    self.root.after(100, self._on_close)
                else:
                    if IS_MAC:
                        subprocess.run(["xattr", "-cr", out_file], check=False)
                        subprocess.Popen(["open", out_file])
                    self.root.after(
                        0,
                        lambda p=out_file: messagebox.showinfo(
                            "업데이트 파일 다운로드 완료",
                            f"새 버전 파일이 다운로드되었습니다.\n저장 위치: {p}\n\n"
                            "열린 DMG(또는 압축 파일)에서 앱을 Applications 폴더로 드래그해 교체해 주세요.",
                        ),
                    )
            except Exception as e:
                self._log(f"[업데이트 실패] {e}")
                self.root.after(0, lambda err=str(e): messagebox.showerror("업데이트 실패", err))
            finally:
                self._set_busy(False)

        threading.Thread(target=_download_worker, daemon=True).start()


def main():
    root = tk.Tk()
    DownloaderApp(root)
    root.mainloop()


if __name__ == "__main__":
    main()
