#!/bin/bash
cd "$(dirname "$0")"
chmod +x ./build_macos_bundle.sh
./build_macos_bundle.sh
echo ""
read -r -p "빌드가 완료되었습니다. 엔터 키를 누르면 창이 닫힙니다..." _
