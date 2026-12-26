#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
GDJ PS5 Trainer 다운로더 macOS 전용 고해상도 아이콘 생성기
- downloader_icon.png (1024x1024, Tkinter iconphoto 및 프리뷰용)
- downloader_icon.icns (macOS .app 번들 아이콘, iconutil 또는 Pillow ICNS 저장)
"""

import os
import shutil
import subprocess
import sys
import tempfile
from PIL import Image, ImageDraw, ImageFilter

BASE_DIR = os.path.dirname(os.path.abspath(__file__))


def render_downloader_icon_image(size=1024):
    """macOS Big Sur+ 스쿼클(라운드 사각형) 스타일의 에메랄드 다크 다운로더 아이콘을 렌더링합니다."""
    scale = size / 512.0

    def sc(v):
        return int(round(v * scale))

    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)

    pad = sc(32)
    radius = sc(108)
    bg_dark = (13, 17, 23, 255)          # #0d1117
    bg_inner = (22, 27, 34, 255)         # #161b22
    accent = (35, 134, 54, 255)          # #238636 (Emerald Green)
    accent_bright = (63, 185, 80, 255)   # #3fb950
    glow_col = (46, 160, 67, 115)

    draw.rounded_rectangle(
        [pad, pad, size - pad, size - pad],
        radius=radius,
        fill=bg_dark,
        outline=accent,
        width=sc(16),
    )
    draw.rounded_rectangle(
        [pad + sc(20), pad + sc(20), size - pad - sc(20), size - pad - sc(20)],
        radius=radius - sc(16),
        fill=bg_inner,
    )

    # 은은한 네온 글로우
    glow = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    gdraw = ImageDraw.Draw(glow)
    gdraw.ellipse([sc(116), sc(96), sc(396), sc(376)], fill=glow_col)
    glow = glow.filter(ImageFilter.GaussianBlur(sc(36)))
    img = Image.alpha_composite(img, glow)
    draw = ImageDraw.Draw(img)

    # 상단 PS5 LED 라이트바 포인트
    draw.rounded_rectangle([sc(168), sc(68), sc(344), sc(84)], radius=sc(8), fill=accent_bright)

    cx = size // 2
    white = (240, 246, 252, 255)
    arrow_pts = [
        (cx - sc(42), sc(126)),
        (cx + sc(42), sc(126)),
        (cx + sc(42), sc(238)),
        (cx + sc(106), sc(238)),
        (cx, sc(350)),
        (cx - sc(106), sc(238)),
        (cx - sc(42), sc(238)),
    ]
    draw.polygon(arrow_pts, fill=white)

    # 하단 트레이 바
    draw.rounded_rectangle([sc(118), sc(376), sc(394), sc(412)], radius=sc(18), fill=accent_bright)
    draw.rounded_rectangle([sc(118), sc(340), sc(152), sc(412)], radius=sc(14), fill=accent_bright)
    draw.rounded_rectangle([sc(360), sc(340), sc(394), sc(412)], radius=sc(14), fill=accent_bright)
    return img


def ensure_mac_icons(target_dir=None):
    out_dir = target_dir or BASE_DIR
    os.makedirs(out_dir, exist_ok=True)
    png_path = os.path.join(out_dir, "downloader_icon.png")
    icns_path = os.path.join(out_dir, "downloader_icon.icns")

    img_1024 = render_downloader_icon_image(1024)
    img_256 = img_1024.resize((256, 256), Image.Resampling.LANCZOS)
    img_256.save(png_path, format="PNG")

    created_icns = False
    # macOS 환경에서는 Apple 공식 iconutil로 Retina 멀티사이즈 .icns 생성
    if sys.platform == "darwin" and shutil.which("iconutil"):
        tmp_dir = tempfile.mkdtemp(prefix="gdj_iconset_")
        try:
            iconset_dir = os.path.join(tmp_dir, "downloader_icon.iconset")
            os.makedirs(iconset_dir, exist_ok=True)
            spec = [
                ("icon_16x16.png", 16),
                ("icon_16x16@2x.png", 32),
                ("icon_32x32.png", 32),
                ("icon_32x32@2x.png", 64),
                ("icon_128x128.png", 128),
                ("icon_128x128@2x.png", 256),
                ("icon_256x256.png", 256),
                ("icon_256x256@2x.png", 512),
                ("icon_512x512.png", 512),
                ("icon_512x512@2x.png", 1024),
            ]
            for fname, px in spec:
                resized = img_1024 if px == 1024 else img_1024.resize((px, px), Image.Resampling.LANCZOS)
                resized.save(os.path.join(iconset_dir, fname), format="PNG")
            res = subprocess.run(
                ["iconutil", "-c", "icns", iconset_dir, "-o", icns_path],
                capture_output=True,
                text=True,
            )
            if res.returncode == 0 and os.path.isfile(icns_path):
                created_icns = True
        except Exception:
            pass
        finally:
            shutil.rmtree(tmp_dir, ignore_errors=True)

    # Pillow 내장 ICNS 포맷 폴백 (Windows/Linux에서도 .icns 생성 가능)
    if not created_icns:
        try:
            img_1024.save(icns_path, format="ICNS")
        except Exception:
            pass

    return png_path, icns_path


if __name__ == "__main__":
    p_png, p_icns = ensure_mac_icons()
    print(f"[OK] PNG Created : {p_png}")
    print(f"[OK] ICNS Created: {p_icns}")
