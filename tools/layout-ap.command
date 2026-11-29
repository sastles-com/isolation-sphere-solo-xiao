#!/bin/bash
# Mac: 球体の AP に接続してからダブルクリック。LED レイアウト CSV を Wi-Fi で差し替える。
# 既定はリングが上下逆の基板用 (data/led_layouts-5strip-rot-y180.csv)。
# 球体側は config の layout パス (/led_layouts-5strip.csv) に保存し、前のファイルを .bak に残して再起動する。
# 動画は消えない。引数: [CSV] [宛先 IP]
set -euo pipefail
cd "$(dirname "$0")/.."

finish() {
    result=$?
    if [ "$result" -ne 0 ]; then
        echo "差し替えに失敗しました。AP 接続と電源を確認してください。"
    fi
    if [ -t 0 ]; then
        read -r -p "Enter で終了します。" reply || true
    fi
}
trap finish EXIT

csv="${1:-data/led_layouts-5strip-rot-y180.csv}"
target="${2:-192.168.4.1}"

if [ ! -f "$csv" ]; then
    echo "CSV がありません: $csv"
    exit 1
fi

echo "対象: $target / CSV: $csv"
echo "Mac を対象の球体の AP に接続してください (パスワードは config.json の solo.ap.password)。"
if [ -t 0 ]; then
    read -r -p "接続したら Enter を押してください。" reply
fi

echo "接続先の状態を確認しています…"
curl --noproxy '*' -fsS --connect-timeout 3 --max-time 5 "http://$target/api/status" |
    python3 -c 'import json,sys; s=json.load(sys.stdin); print("機器: %s / SSID: %s" % (s["device"], s["ap"]["ssid"]))'

current=$(mktemp)
trap 'rm -f "$current"; finish' EXIT
curl --noproxy '*' -fsS --connect-timeout 3 --max-time 10 "http://$target/api/layout" -o "$current"
if cmp -s "$current" "$csv"; then
    echo "球体のレイアウトはすでに $csv と同じです。差し替えません。"
    exit 0
fi

echo "差し替えています…"
curl --noproxy '*' -fsS --connect-timeout 3 --max-time 30 \
    -X POST -H 'Content-Type: text/csv' --data-binary "@$csv" \
    "http://$target/api/layout"
echo
echo "差し替えました。球体が再起動します (SSID は変わりません)。"
