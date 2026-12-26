#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"

OUTPUT_SUFFIX="${1:-}"
APP_NAME="GDJ_PS5_Trainer_Downloader"
BUNDLE_ID="com.gdj.ps5trainer.downloader"
PAYLOAD_FALLBACK_URL="https://github.com/GDJ-Kor/PS5-Trainer-Database-by-GDJ/releases/download/ps5-trainer-v2.0/PS5_Trainer.elf"

echo "===================================================="
echo "  GDJ PS5 Trainer Downloader macOS .app / .dmg Builder"
echo "===================================================="

# Tkinter 지원 Python 3 탐색
PY_BIN="${PYTHON_BIN:-}"
if [ -z "$PY_BIN" ]; then
    for cand in \
        "/Library/Frameworks/Python.framework/Versions/3.13/bin/python3" \
        "/Library/Frameworks/Python.framework/Versions/3.12/bin/python3" \
        "/Library/Frameworks/Python.framework/Versions/3.11/bin/python3" \
        "/Library/Frameworks/Python.framework/Versions/Current/bin/python3" \
        "/opt/homebrew/bin/python3" \
        "/usr/local/bin/python3" \
        "$(command -v python3 2>/dev/null || true)"; do
        if [ -n "$cand" ] && [ -x "$cand" ]; then
            if "$cand" -c "import tkinter" >/dev/null 2>&1; then
                PY_BIN="$cand"
                break
            fi
        fi
    done
fi

if [ -z "$PY_BIN" ]; then
    echo "[ERROR] Tkinter가 포함된 Python 3를 찾을 수 없습니다."
    echo "        https://www.python.org/downloads/macos/ 에서 Python 3를 설치하거나 'brew install python-tk'를 실행해 주세요."
    exit 1
fi

echo "[Python] Using: $PY_BIN ($("$PY_BIN" --version))"

BUILD_VENV=".venv_build_mac"
"$PY_BIN" -m venv "$BUILD_VENV"
VPY="$BUILD_VENV/bin/python3"

echo "[1/6] 필수 빌드 패키지(Pillow, certifi, PyInstaller) 설치 중..."
"$VPY" -m pip install --upgrade pip --quiet
"$VPY" -m pip install pillow certifi pyinstaller --quiet

echo "[2/6] macOS Retina 아이콘(.icns / .png) 생성 중..."
"$VPY" generate_mac_icon.py

echo "[3/6] 내장 페이로드(PS5_Trainer.elf) 확인 중..."
ELF_PATH=""
if [ -f "PS5_Trainer.elf" ]; then
    ELF_PATH="PS5_Trainer.elf"
elif [ -f "../PS5_Trainer.elf" ]; then
    cp "../PS5_Trainer.elf" "PS5_Trainer.elf"
    ELF_PATH="PS5_Trainer.elf"
else
    echo "      로컬 PS5_Trainer.elf가 없어 GitHub Releases에서 다운로드합니다..."
    if curl -fL --retry 3 -o "PS5_Trainer.elf" "$PAYLOAD_FALLBACK_URL"; then
        ELF_PATH="PS5_Trainer.elf"
        echo "      PS5_Trainer.elf 다운로드 완료 ($(wc -c < PS5_Trainer.elf) bytes)"
    else
        echo "[WARN] PS5_Trainer.elf 다운로드 실패 — 런타임 온라인 다운로드 폴백 모드로 빌드합니다."
        rm -f "PS5_Trainer.elf"
    fi
fi

echo "[4/6] PyInstaller로 ${APP_NAME}.app 번들 생성 중..."
rm -rf build dist "${APP_NAME}.spec"

ADD_DATA_ARGS=(
    --add-data "downloader_icon.png:."
    --add-data "mc4_parser.py:."
)
if [ -n "$ELF_PATH" ] && [ -f "$ELF_PATH" ]; then
    ADD_DATA_ARGS+=(--add-data "${ELF_PATH}:.")
fi

ICON_ARGS=()
if [ -f "downloader_icon.icns" ]; then
    ICON_ARGS=(--icon "downloader_icon.icns")
fi

# macOS .app 번들은 --onedir + --windowed 조합이 PyInstaller 표준이자 실행 속도와 서명 호환성이 가장 우수함
"$VPY" -m PyInstaller \
    --noconfirm \
    --clean \
    --onedir \
    --windowed \
    --osx-bundle-identifier "$BUNDLE_ID" \
    "${ICON_ARGS[@]}" \
    "${ADD_DATA_ARGS[@]}" \
    --collect-data certifi \
    --name "$APP_NAME" \
    "gdj_trainer_downloader_mac.py"

APP_BUNDLE="dist/${APP_NAME}.app"
if [ ! -d "$APP_BUNDLE" ]; then
    echo "[ERROR] ${APP_BUNDLE} 생성에 실패했습니다."
    exit 1
fi

# Retina 고해상도 렌더링 및 한국어 로케일 Info.plist 보강
PLIST_PATH="${APP_BUNDLE}/Contents/Info.plist"
if [ -f "$PLIST_PATH" ] && command -v /usr/libexec/PlistBuddy >/dev/null 2>&1; then
    APP_VER=$("$VPY" -c "import re; t=open('gdj_trainer_downloader_mac.py',encoding='utf-8').read(); m=re.search(r'^APP_VERSION\s*=\s*[\"\x27]([^\"\x27]+)',t,re.M); print(m.group(1) if m else '1.0')")
    /usr/libexec/PlistBuddy -c "Delete :NSHighResolutionCapable" "$PLIST_PATH" >/dev/null 2>&1 || true
    /usr/libexec/PlistBuddy -c "Add :NSHighResolutionCapable bool true" "$PLIST_PATH"
    /usr/libexec/PlistBuddy -c "Set :CFBundleShortVersionString $APP_VER" "$PLIST_PATH" >/dev/null 2>&1 || \
        /usr/libexec/PlistBuddy -c "Add :CFBundleShortVersionString string $APP_VER" "$PLIST_PATH"
    /usr/libexec/PlistBuddy -c "Set :CFBundleVersion $APP_VER" "$PLIST_PATH" >/dev/null 2>&1 || \
        /usr/libexec/PlistBuddy -c "Add :CFBundleVersion string $APP_VER" "$PLIST_PATH"
    /usr/libexec/PlistBuddy -c "Delete :CFBundleDisplayName" "$PLIST_PATH" >/dev/null 2>&1 || true
    /usr/libexec/PlistBuddy -c "Add :CFBundleDisplayName string GDJ PS5 Trainer Downloader" "$PLIST_PATH"
fi

echo "[5/6] Apple Silicon / Gatekeeper 호환 Ad-hoc 코드 서명 적용 중..."
xattr -cr "$APP_BUNDLE" >/dev/null 2>&1 || true
codesign --force --deep --sign - "$APP_BUNDLE"

DMG_NAME="GDJ_PS5_Trainer_Downloader_Mac${OUTPUT_SUFFIX}.dmg"
ZIP_NAME="GDJ_PS5_Trainer_Downloader_Mac${OUTPUT_SUFFIX}.zip"
rm -f "$DMG_NAME" "$ZIP_NAME"

echo "[6/6] 배포용 DMG(${DMG_NAME}) 및 자동 업데이트용 ZIP(${ZIP_NAME}) 패키징 중..."
# 자동 업데이트 및 직접 실행용 ZIP 생성 (macOS 번들 메타데이터 유지)
ditto -c -k --sequesterRsrc --keepParent "$APP_BUNDLE" "$ZIP_NAME"

# DMG 스테이징 폴더 구성 (/Applications 드래그 바로가기 + Gatekeeper 차단 해제 도우미 포함)
DMG_STAGE="build/dmg_stage"
rm -rf "$DMG_STAGE"
mkdir -p "$DMG_STAGE"
cp -R "$APP_BUNDLE" "$DMG_STAGE/"
ln -s /Applications "$DMG_STAGE/Applications"
if [ -f "3_맥_실행차단_해제(최초1회).command" ]; then
    cp "3_맥_실행차단_해제(최초1회).command" "$DMG_STAGE/"
    chmod +x "$DMG_STAGE/3_맥_실행차단_해제(최초1회).command"
fi

cat > "$DMG_STAGE/설치_및_실행_안내.txt" <<'EOF'
[GDJ PS5 Trainer Downloader for macOS 설치 방법]

1. 'GDJ_PS5_Trainer_Downloader.app' 아이콘을 'Applications'(응용 프로그램) 폴더로 드래그해 복사하세요.
2. 최초 실행 시 macOS 보안 경고("확인되지 않은 개발자" 또는 "손상된 앱")가 뜨면:
   - 동봉된 '3_맥_실행차단_해제(최초1회).command'를 우클릭 -> [열기] 하시거나,
   - 터미널(Terminal)에서 아래 명령어를 한 줄 실행하시면 즉시 정상 실행됩니다:
     xattr -cr /Applications/GDJ_PS5_Trainer_Downloader.app
EOF

hdiutil create \
    -volname "GDJ PS5 Trainer Downloader" \
    -srcfolder "$DMG_STAGE" \
    -ov \
    -format UDZO \
    "$DMG_NAME"

# 루트 폴더에도 .app 복사 후 임시 빌드 디렉터리 정리
rm -rf "./${APP_NAME}.app"
cp -R "$APP_BUNDLE" "./${APP_NAME}.app"
rm -rf build dist "${APP_NAME}.spec" "$BUILD_VENV"

echo ""
echo "===================================================="
echo "  빌드 완료!"
echo "  - 앱 번들 : $(pwd)/${APP_NAME}.app"
echo "  - DMG 파일: $(pwd)/${DMG_NAME}"
echo "  - ZIP 파일: $(pwd)/${ZIP_NAME}"
echo "===================================================="
