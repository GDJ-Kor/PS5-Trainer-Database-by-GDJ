#!/bin/bash
cd "$(dirname "$0")"

echo "===================================================="
echo "  GDJ PS5 Trainer Downloader — macOS 실행 차단(Gatekeeper) 해제"
echo "===================================================="

TARGET_APP=""
if [ -d "/Applications/GDJ_PS5_Trainer_Downloader.app" ]; then
    TARGET_APP="/Applications/GDJ_PS5_Trainer_Downloader.app"
elif [ -d "$(pwd)/GDJ_PS5_Trainer_Downloader.app" ]; then
    TARGET_APP="$(pwd)/GDJ_PS5_Trainer_Downloader.app"
elif [ -d "$HOME/Downloads/GDJ_PS5_Trainer_Downloader.app" ]; then
    TARGET_APP="$HOME/Downloads/GDJ_PS5_Trainer_Downloader.app"
fi

if [ -z "$TARGET_APP" ]; then
    echo "[안내] GDJ_PS5_Trainer_Downloader.app을 먼저 Applications(응용 프로그램) 폴더로 복사한 뒤 다시 실행해 주세요."
    read -r -p "엔터 키를 누르면 창이 닫힙니다..." _
    exit 1
fi

echo "[처리 중] 격리 속성(com.apple.quarantine) 제거 대상: $TARGET_APP"
xattr -cr "$TARGET_APP" 2>/dev/null || sudo xattr -cr "$TARGET_APP"
echo "[완료] 실행 차단이 해제되었습니다! 앱을 실행합니다..."
open "$TARGET_APP"
sleep 1
exit 0
