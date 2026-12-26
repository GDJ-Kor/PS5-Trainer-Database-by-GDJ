#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Unified PS4/PS5 Trainer Parser (.mc4 / .shn / .json / .xml)
외부 암호화 라이브러리 없이 순수 파이썬만으로
- .mc4 (AES-256-CBC 암호화 XML / 평문 XML)
- .shn (GoldHEN / PS4Cheater XML)
- .json (GoldHEN / PS4·PS5 Trainer JSON)
- .xml (트레이너 XML)
파일을 자체 분석해 게임명, Title ID, 버전, 치트 개수, 치트 제목 목록을 추출합니다.
"""

import base64
import html as html_lib
import json
import os
import re
import xml.etree.ElementTree as ET

SUPPORTED_EXTENSIONS = (".mc4", ".shn", ".json", ".xml")

MC4_AES256CBC_KEY = b"304c6528f659c766110239a51cl5dd9c"
MC4_AES256CBC_IV = b"u@}kzW2u[u(8DWar"

_INV_SBOX = [
    0x52, 0x09, 0x6A, 0xD5, 0x30, 0x36, 0xA5, 0x38, 0xBF, 0x40, 0xA3, 0x9E, 0x81, 0xF3, 0xD7, 0xFB,
    0x7C, 0xE3, 0x39, 0x82, 0x9B, 0x2F, 0xFF, 0x87, 0x34, 0x8E, 0x43, 0x44, 0xC4, 0xDE, 0xE9, 0xCB,
    0x54, 0x7B, 0x94, 0x32, 0xA6, 0xC2, 0x23, 0x3D, 0xEE, 0x4C, 0x95, 0x0B, 0x42, 0xFA, 0xC3, 0x4E,
    0x08, 0x2E, 0xA1, 0x66, 0x28, 0xD9, 0x24, 0xB2, 0x76, 0x5B, 0xA2, 0x49, 0x6D, 0x8B, 0xD1, 0x25,
    0x72, 0xF8, 0xF6, 0x64, 0x86, 0x68, 0x98, 0x16, 0xD4, 0xA4, 0x5C, 0xCC, 0x5D, 0x65, 0xB6, 0x92,
    0x6C, 0x70, 0x48, 0x50, 0xFD, 0xED, 0xB9, 0xDA, 0x5E, 0x15, 0x46, 0x57, 0xA7, 0x8D, 0x9D, 0x84,
    0x90, 0xD8, 0xAB, 0x00, 0x8C, 0xBC, 0xD3, 0x0A, 0xF7, 0xE4, 0x58, 0x05, 0xB8, 0xB3, 0x45, 0x06,
    0xD0, 0x2C, 0x1E, 0x8F, 0xCA, 0x3F, 0x0F, 0x02, 0xC1, 0xAF, 0xBD, 0x03, 0x01, 0x13, 0x8A, 0x6B,
    0x3A, 0x91, 0x11, 0x41, 0x4F, 0x67, 0xDC, 0xEA, 0x97, 0xF2, 0xCF, 0xCE, 0xF0, 0xB4, 0xE6, 0x73,
    0x96, 0xAC, 0x74, 0x22, 0xE7, 0xAD, 0x35, 0x85, 0xE2, 0xF9, 0x37, 0xE8, 0x1C, 0x75, 0xDF, 0x6E,
    0x47, 0xF1, 0x1A, 0x71, 0x1D, 0x29, 0xC5, 0x89, 0x6F, 0xB7, 0x62, 0x0E, 0xAA, 0x18, 0xBE, 0x1B,
    0xFC, 0x56, 0x3E, 0x4B, 0xC6, 0xD2, 0x79, 0x20, 0x9A, 0xDB, 0xC0, 0xFE, 0x78, 0xCD, 0x5A, 0xF4,
    0x1F, 0xDD, 0xA8, 0x33, 0x88, 0x07, 0xC7, 0x31, 0xB1, 0x12, 0x10, 0x59, 0x27, 0x80, 0xEC, 0x5F,
    0x60, 0x51, 0x7F, 0xA9, 0x19, 0xB5, 0x4A, 0x0D, 0x2D, 0xE5, 0x7A, 0x9F, 0x93, 0xC9, 0x9C, 0xEF,
    0xA0, 0xE0, 0x3B, 0x4D, 0xAE, 0x2A, 0xF5, 0xB0, 0xC8, 0xEB, 0xBB, 0x3C, 0x83, 0x53, 0x99, 0x61,
    0x17, 0x2B, 0x04, 0x7E, 0xBA, 0x77, 0xD6, 0x26, 0xE1, 0x69, 0x14, 0x63, 0x55, 0x21, 0x0C, 0x7D,
]

_SBOX = [0] * 256
for _idx, _val in enumerate(_INV_SBOX):
    _SBOX[_val] = _idx


def _xtime(a):
    return ((a << 1) ^ 0x1B) & 0xFF if (a & 0x80) else (a << 1)


def _gmul(a, b):
    p = 0
    for _ in range(8):
        if b & 1:
            p ^= a
        a = _xtime(a)
        b >>= 1
    return p


_M9 = [_gmul(i, 9) for i in range(256)]
_M11 = [_gmul(i, 11) for i in range(256)]
_M13 = [_gmul(i, 13) for i in range(256)]
_M14 = [_gmul(i, 14) for i in range(256)]


def _expand_key_256(key):
    w = list(key)
    rcon = 1
    while len(w) < 240:
        t = w[-4:]
        if len(w) % 32 == 0:
            t = [_SBOX[t[1]] ^ rcon, _SBOX[t[2]], _SBOX[t[3]], _SBOX[t[0]]]
            rcon = _xtime(rcon)
        elif len(w) % 32 == 16:
            t = [_SBOX[b] for b in t]
        for i in range(4):
            w.append(w[-32] ^ t[i])
    return [w[i : i + 16] for i in range(0, 240, 16)]


_MC4_ROUND_KEYS = _expand_key_256(MC4_AES256CBC_KEY)


def _aes256_cbc_decrypt(ct, iv=MC4_AES256CBC_IV):
    rks = _MC4_ROUND_KEYS
    out = bytearray(len(ct))
    prev = iv
    inv_s = _INV_SBOX
    m9, m11, m13, m14 = _M9, _M11, _M13, _M14

    for off in range(0, len(ct), 16):
        blk = ct[off : off + 16]
        rk = rks[14]
        s = [blk[i] ^ rk[i] for i in range(16)]
        for r in range(13, 0, -1):
            s = [
                inv_s[s[0]],  inv_s[s[13]], inv_s[s[10]], inv_s[s[7]],
                inv_s[s[4]],  inv_s[s[1]],  inv_s[s[14]], inv_s[s[11]],
                inv_s[s[8]],  inv_s[s[5]],  inv_s[s[2]],  inv_s[s[15]],
                inv_s[s[12]], inv_s[s[9]],  inv_s[s[6]],  inv_s[s[3]],
            ]
            rk = rks[r]
            for i in range(16):
                s[i] ^= rk[i]
            for c in range(0, 16, 4):
                a0, a1, a2, a3 = s[c], s[c + 1], s[c + 2], s[c + 3]
                s[c] = m14[a0] ^ m11[a1] ^ m13[a2] ^ m9[a3]
                s[c + 1] = m9[a0] ^ m14[a1] ^ m11[a2] ^ m13[a3]
                s[c + 2] = m13[a0] ^ m9[a1] ^ m14[a2] ^ m11[a3]
                s[c + 3] = m11[a0] ^ m13[a1] ^ m9[a2] ^ m14[a3]
        rk = rks[0]
        s = [
            inv_s[s[0]] ^ rk[0],   inv_s[s[13]] ^ rk[1],  inv_s[s[10]] ^ rk[2],  inv_s[s[7]] ^ rk[3],
            inv_s[s[4]] ^ rk[4],   inv_s[s[1]] ^ rk[5],   inv_s[s[14]] ^ rk[6],  inv_s[s[11]] ^ rk[7],
            inv_s[s[8]] ^ rk[8],   inv_s[s[5]] ^ rk[9],   inv_s[s[2]] ^ rk[10],  inv_s[s[15]] ^ rk[11],
            inv_s[s[12]] ^ rk[12], inv_s[s[9]] ^ rk[13],  inv_s[s[6]] ^ rk[14],  inv_s[s[3]] ^ rk[15],
        ]
        for i in range(16):
            out[off + i] = s[i] ^ prev[i]
        prev = blk

    if out:
        pad = out[-1]
        if 1 <= pad <= 16 and out.endswith(bytes([pad]) * pad):
            del out[-pad:]
    return bytes(out)


def has_korean(text):
    return bool(re.search(r"[가-힣]", text or ""))


def is_supported_trainer_file(filename):
    return os.path.splitext(filename or "")[1].lower() in SUPPORTED_EXTENSIONS


def decode_trainer_to_text(raw_bytes):
    """
    .mc4 / .shn / .json / .xml 바이트를 평문 UTF-8 문자열로 디코딩합니다.
    평문 XML/JSON은 그대로 UTF-8 디코딩하고, 암호화된 MC4는 Base64 + AES-256-CBC 복호화합니다.
    """
    stripped = raw_bytes.lstrip(b"\xef\xbb\xbf").strip()
    if stripped.startswith(b"<") or stripped.startswith(b"{") or stripped.startswith(b"["):
        return stripped.decode("utf-8", errors="replace")

    ct = base64.b64decode(stripped)
    if len(ct) % 16 != 0:
        raise ValueError("Invalid MC4 ciphertext block length")
    pt = _aes256_cbc_decrypt(ct)
    return pt.decode("utf-8", errors="replace").lstrip("\ufeff").strip("\x00 \r\n")


def _parse_json_trainer(text):
    result = {"game": "", "title_id": "", "version": "", "cheat_count": 0, "cheat_titles": [], "format": "json"}
    obj = json.loads(text)
    if not isinstance(obj, dict):
        return result

    result["game"] = str(obj.get("name") or obj.get("title") or obj.get("game") or "").strip()
    raw_id = obj.get("id") or obj.get("title_id") or obj.get("titleId") or obj.get("cusa") or ""
    if isinstance(raw_id, list) and raw_id:
        raw_id = raw_id[0]
    result["title_id"] = str(raw_id).strip().upper()
    result["version"] = str(obj.get("version") or obj.get("app_ver") or "").strip()

    mods = obj.get("mods") or obj.get("cheats") or obj.get("items") or []
    titles = []
    if isinstance(mods, list):
        for m in mods:
            if isinstance(m, dict):
                t = str(m.get("name") or m.get("text") or m.get("title") or m.get("description") or "").strip()
                if t:
                    titles.append(t)
            elif isinstance(m, str) and m.strip():
                titles.append(m.strip())
    result["cheat_titles"] = titles
    result["cheat_count"] = len(titles)
    return result


def _parse_xml_trainer(text, fmt="xml"):
    result = {"game": "", "title_id": "", "version": "", "cheat_count": 0, "cheat_titles": [], "format": fmt}
    try:
        root = ET.fromstring(text)
        result["game"] = (root.attrib.get("Game") or root.attrib.get("Name") or "").strip()
        result["title_id"] = (root.attrib.get("Cusa") or root.attrib.get("TitleID") or root.attrib.get("Id") or "").strip().upper()
        result["version"] = (root.attrib.get("Version") or "").strip()
        titles = []
        for ch in root.findall(".//Cheat"):
            t = (ch.attrib.get("Text") or ch.attrib.get("Name") or ch.attrib.get("Description") or "").strip()
            if t:
                titles.append(t)
        result["cheat_titles"] = titles
        result["cheat_count"] = len(titles)
        return result
    except Exception:
        m_game = re.search(r'<Trainer[^>]+(?:Game|Name)=["\']([^"\']+)["\']', text, re.IGNORECASE)
        if m_game:
            result["game"] = html_lib.unescape(m_game.group(1)).strip()
        m_id = re.search(r'<Trainer[^>]+(?:Cusa|TitleID|Id)=["\']([^"\']+)["\']', text, re.IGNORECASE)
        if m_id:
            result["title_id"] = m_id.group(1).strip().upper()
        m_ver = re.search(r'<Trainer[^>]+Version=["\']([^"\']+)["\']', text, re.IGNORECASE)
        if m_ver:
            result["version"] = m_ver.group(1).strip()
        titles = [
            html_lib.unescape(m).strip()
            for m in re.findall(r'<Cheat[^>]+(?:Text|Name)=["\']([^"\']+)["\']', text, re.IGNORECASE)
        ]
        result["cheat_titles"] = titles
        result["cheat_count"] = len(titles)
        return result


def parse_trainer_bytes(raw_bytes, filename=""):
    """
    .mc4 / .shn / .json / .xml 바이트를 자동 판별해 파싱합니다.
    """
    ext = os.path.splitext(filename or "")[1].lower().lstrip(".") or "mc4"
    empty = {
        "game": "",
        "title_id": "",
        "version": "",
        "cheat_count": 0,
        "cheat_titles": [],
        "format": ext,
    }
    try:
        text = decode_trainer_to_text(raw_bytes)
    except Exception:
        return empty

    if text.startswith("{"):
        try:
            return _parse_json_trainer(text)
        except Exception:
            return empty
    if "<" in text:
        return _parse_xml_trainer(text, fmt=ext)
    return empty


def parse_trainer_file(filepath):
    with open(filepath, "rb") as f:
        return parse_trainer_bytes(f.read(), filename=os.path.basename(filepath))


# 하위 호환 별칭
parse_mc4_bytes = parse_trainer_bytes
parse_mc4_file = parse_trainer_file
