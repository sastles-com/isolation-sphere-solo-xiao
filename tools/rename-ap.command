#!/bin/bash
# Mac: 球体の AP に接続してからダブルクリック。球体の MAC / ID / IP を表示し、ID と固定 IP を
# data/config.json の spheres[] (ID の数字 = 192.168.49.x の末尾) にそろえる。
#  1. 球体のファームが古い (/api/config が無い) ときは、先に AP 経由で OTA する。
#  2. MAC が spheres[] に無ければ番号を聞いて data/config.json に追記する。
#  3. 球体の config.json を取得し、spheres[] だけを差し替えて書き戻す (他の設定はそのまま。
#     元のファイルは球体側に /config.json.bak として残る)。球体は再起動する。
# 引数: [宛先 IP] (家庭 LAN でつながっている球体なら、その IP を渡せば AP に切り替えなくてよい)
set -euo pipefail
cd "$(dirname "$0")/.."

target="${1:-192.168.4.1}"
repo_config="data/config.json"
work=$(mktemp -d)

finish() {
    result=$?
    rm -rf "$work"
    if [ "$result" -ne 0 ]; then
        echo "失敗しました。AP 接続と電源を確認してください。"
    fi
    if [ -t 0 ]; then
        read -r -p "Enter で終了します。" reply || true
    fi
}
trap finish EXIT

get() { curl --noproxy '*' -fsS --connect-timeout 3 --max-time 10 "http://$target$1"; }

wait_status() {
    for _ in $(seq 1 60); do
        if get /api/status >"$work/status.json" 2>/dev/null; then
            return 0
        fi
        sleep 2
    done
    echo "球体が応答しません (2 分待ちました)。Mac が球体の AP に戻っているか確認してください。"
    return 1
}

field() { python3 -c 'import json,sys; s=json.load(open(sys.argv[1])); print(eval(sys.argv[2], {}, {"s": s}))' "$work/status.json" "$1"; }

show() {
    echo "  ID      : $(field 's["device"]')"
    echo "  MAC     : $(field 's.get("mac", "(古いファームのため不明)")')"
    echo "  AP SSID : $(field 's["ap"]["ssid"]')"
    echo "  P2P IP  : $(field 's["sta"]["ip"] or "(未接続)"') (SSID $(field 's["sta"]["ssid"] or "-"'))"
}

echo "対象: $target"
echo "Mac を対象の球体の AP に接続してください (パスワードは config.json の solo.ap.password)。"
if [ -t 0 ]; then
    read -r -p "接続したら Enter を押してください。" reply
fi

echo "接続先の状態を確認しています…"
wait_status
show

if [ "$(field '"mac" in s')" != "True" ]; then
    echo
    echo "球体のファームに設定の差し替え機能がないので、先に OTA で更新します (1〜2 分)。"
    # AP 接続中はインターネットに出られない。ツールの追加ダウンロードが要らない PlatformIO 本体
    # (~/.platformio/penv) を優先する (pyenv などの古い pio は部品を取りに行って失敗する)
    pio="$HOME/.platformio/penv/bin/pio"
    [ -x "$pio" ] || pio=$(command -v pio || true)
    if [ -z "$pio" ]; then
        echo "pio (PlatformIO) が見つかりません。"
        exit 1
    fi
    "$pio" run -e xiao_esp32s3_ota -t upload --upload-port "$target"
    echo "再起動を待っています…"
    sleep 8
    wait_status
    show
fi

mac=$(field 's["mac"]')
entry=$(python3 - "$repo_config" "$mac" <<'EOF'
import json, sys
cfg = json.load(open(sys.argv[1]))
for s in cfg["spheres"]:
    if s.get("mac", "").upper() == sys.argv[2].upper():
        print(s["id"], s["static_ip"])
EOF
)

if [ -z "$entry" ]; then
    echo
    echo "MAC $mac は $repo_config の spheres[] にありません。"
    suggest=$(python3 - "$repo_config" <<'EOF'
import json, sys
cfg = json.load(open(sys.argv[1]))
used = [int(s["static_ip"].rsplit(".", 1)[1]) for s in cfg["spheres"] if s.get("static_ip")]
print(max(used + [100]) + 1)
EOF
)
    read -r -p "番号を入力してください (例 $suggest → sphere$suggest / 192.168.49.$suggest) [$suggest]: " num
    num="${num:-$suggest}"
    if ! [[ "$num" =~ ^[0-9]+$ ]] || [ "$num" -lt 2 ] || [ "$num" -gt 254 ]; then
        echo "番号は 2〜254 の数字にしてください: $num"
        exit 1
    fi
    python3 - "$repo_config" "$mac" "$num" <<'EOF'
import json, sys
path, mac, num = sys.argv[1], sys.argv[2].upper(), sys.argv[3]
cfg = json.load(open(path))
sid, ip = "sphere%s" % num, "192.168.49.%s" % num
for s in cfg["spheres"]:
    if s["id"] == sid or s.get("static_ip") == ip:
        sys.exit("%s / %s はすでに MAC %s が使っています" % (sid, ip, s.get("mac")))
cfg["spheres"].append({"id": sid, "mac": mac, "static_ip": ip,
                       "features": {"LED": True, "IMU": "BNO055", "ui": True}})
with open(path, "w") as f:
    json.dump(cfg, f, indent=2, ensure_ascii=False)
    f.write("\n")
print("%s に追記しました: %s / %s / %s" % (path, sid, mac, ip))
EOF
    entry="sphere$num 192.168.49.$num"
fi

want_id=${entry% *}
want_ip=${entry#* }
echo
echo "この球体の設定: $want_id / $want_ip"

get /api/config >"$work/device.json"
python3 - "$work/device.json" "$repo_config" "$work/new.json" <<'EOF'
import json, sys
dev = json.load(open(sys.argv[1]))
repo = json.load(open(sys.argv[2]))
dev["spheres"] = repo["spheres"]
with open(sys.argv[3], "w") as f:
    json.dump(dev, f, indent=2, ensure_ascii=False)
    f.write("\n")
EOF

if [ "$(field 's["device"]')" = "$want_id" ] &&
    python3 -c 'import json,sys; sys.exit(0 if json.load(open(sys.argv[1]))["spheres"]==json.load(open(sys.argv[2]))["spheres"] else 1)' \
        "$work/device.json" "$work/new.json"; then
    echo "球体の設定はすでにそろっています。差し替えません。"
    exit 0
fi

echo "球体の config.json の spheres[] を差し替えています…"
curl --noproxy '*' -fsS --connect-timeout 3 --max-time 30 \
    -X POST -H 'Content-Type: application/json' --data-binary "@$work/new.json" \
    "http://$target/api/config"
echo
echo "再起動を待っています…"
sleep 8
wait_status
show
if [ "$(field 's["device"]')" != "$want_id" ]; then
    echo "ID が $want_id になっていません。"
    exit 1
fi
echo "$want_id になりました。P2P 網では $want_ip を使います。"
