#!/bin/bash
set -e
cd "$(dirname "$0")"

echo "===================================================="
echo "  GDJ PS5 Trainer Downloader (macOS)"
echo "===================================================="

# Tkinter가 정상 동작하는 Python 3 탐색 (python.org -> Homebrew -> PATH 순서)
PY_BIN=""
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

if [ -z "$PY_BIN" ]; then
    echo ""
    echo "[안내] Tkinter GUI 모듈이 포함된 Python 3를 찾지 못했습니다."
    echo "아래 두 가지 방법 중 하나를 설치하신 뒤 다시 실행해 주세요:"
    echo "  1) 공식 Python 설치 (권장): https://www.python.org/downloads/macos/"
    echo "  2) Homebrew 사용자: brew install python-tk"
    echo ""
    read -r -p "엔터 키를 누르면 창이 닫힙니다..." _
    exit 1
fi

# PEP 668(Homebrew 등 외부 관리 환경) 충돌 방지를 위해 로컬 가상환경(.venv_mac) 자동 구성
VENV_DIR=".venv_mac"
if [ ! -x "$VENV_DIR/bin/python3" ]; then
    echo "[준비] 최초 1회 실행 환경(.venv_mac)을 구성하는 중..."
    "$PY_BIN" -m venv "$VENV_DIR"
fi

if ! "$VENV_DIR/bin/python3" -c "import PIL, certifi" >/dev/null 2>&1; then
    echo "[준비] 게임 아이콘 및 SSL 인증서 패키지(Pillow, certifi) 설치 중..."
    "$VENV_DIR/bin/python3" -m pip install --upgrade pip --quiet
    "$VENV_DIR/bin/python3" -m pip install pillow certifi --quiet
fi

echo "[실행] GDJ PS5 Trainer 다운로더를 시작합니다..."
nohup "$VENV_DIR/bin/python3" "$(pwd)/gdj_trainer_downloader_mac.py" >/dev/null 2>&1 &
sleep 1
exit 0
