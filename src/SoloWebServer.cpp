/**
 * @file SoloWebServer.cpp
 * @brief SoloWebServer実装
 */

#include "SoloWebServer.h"

#include <ArduinoJson.h>

#include "ConvertPage.h"
#include "Settings.h"
#include <Wire.h>
#include <LittleFS.h>
#include <string.h>

namespace sastle {

namespace {

constexpr size_t kRxBufSize = 4096;
/// LittleFS のメタデータ/ウェアレベリング余裕。空き容量からこれを引いた分だけ受け付ける。
constexpr size_t kFsMargin = 64 * 1024;
constexpr const char* kTmpPath = "/video.tmp";
constexpr int kRecvTimeoutRetries = 5;

// ---------------------------------------------------------------------------
// 埋め込み Web UI (iPhone Safari 向け最小構成。外部リソース依存なし)
// NOTE: <input type=file> に accept を付けない。iOS は未知の拡張子 (.mjpg) を accept に含めると
//       「ファイル」アプリで該当ファイルがグレーアウトして選べなくなる。形式検証はサーバ側で行う。
// ---------------------------------------------------------------------------
const char kIndexHtml[] PROGMEM = R"HTML(<!doctype html><html lang="ja"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>Isolation Sphere solo</title>
<style>
:root{color-scheme:dark}
body{font-family:-apple-system,system-ui,sans-serif;margin:0 auto;padding:16px;max-width:520px;background:#111;color:#eee}
h1{font-size:20px;margin:8px 0 16px}h1 small{color:#888;font-weight:normal}
.card{background:#1d1d1f;border-radius:12px;padding:14px;margin-bottom:14px}
.tabs{position:sticky;top:0;z-index:5;display:flex;gap:6px;margin:0 -16px 14px;padding:8px 16px;background:#111;border-bottom:1px solid #2a2a2a}
.tabs button{flex:1;padding:10px 4px;font-size:15px;background:#2a2a2a;color:#bbb}.tabs button.on{background:#2c7be5;color:#fff}
.card[data-tab]{display:none}body[data-tab=play] .card[data-tab=play],body[data-tab=pwr] .card[data-tab=pwr],body[data-tab=disp] .card[data-tab=disp],body[data-tab=net] .card[data-tab=net]{display:block}
h1{display:flex;justify-content:space-between;align-items:center;gap:8px}#hbat{font-size:14px;font-weight:normal;color:#aaa;white-space:nowrap}
.row{display:flex;justify-content:space-between;align-items:center;gap:8px;margin:6px 0}
.k{color:#999;font-size:13px}.v{font-variant-numeric:tabular-nums;text-align:right}
button{font-size:16px;padding:12px 16px;border:0;border-radius:10px;background:#2c7be5;color:#fff;flex:1}
button.warn{background:#c0392b}button.gray{background:#444}button:disabled{opacity:.4}
a.btnlink{display:block;flex:1;text-align:center;text-decoration:none;font-size:16px;font-weight:bold;padding:14px 16px;border-radius:10px;background:#2c7be5;color:#fff}
input[type=range]{width:100%}
/* ファイル選択: iOS 既定の「ファイルを選択」は小さく見づらいので、擬似要素で
   ネイティブボタンを大きくする。DOM 構造は変えない (透明な要素を重ねると
   端末によってタップが通らなくなるため)。::file-selector-button は標準名、
   ::-webkit-file-upload-button は Safari の旧名で、両方指定しておく。 */
input[type=file]{width:100%;font-size:16px;padding:10px;border:1px dashed #555;border-radius:10px;background:#111;color:#aaa;box-sizing:border-box}
input[type=file]::file-selector-button{font-size:17px;font-weight:bold;padding:14px 18px;margin-right:12px;border:0;border-radius:10px;background:#2c7be5;color:#fff}
input[type=file]::-webkit-file-upload-button{font-size:17px;font-weight:bold;padding:14px 18px;margin-right:12px;border:0;border-radius:10px;background:#2c7be5;color:#fff}
input[type=text],input[type=password],input[type=number]{width:100%;font-size:16px;padding:10px;margin:4px 0;border-radius:8px;border:1px solid #444;background:#111;color:#eee;box-sizing:border-box}
select{font-size:16px;padding:8px;border-radius:8px;border:1px solid #444;background:#111;color:#eee}
progress{width:100%;height:14px}
.st{display:inline-block;padding:2px 10px;border-radius:999px;font-size:13px;background:#333}
.st.playing{background:#1e8449}.st.paused{background:#7d6608}.st.error{background:#c0392b}.st.uploading{background:#d68910}
small{color:#888}#msg{min-height:1.2em;color:#f5b041;font-size:14px;word-break:break-all}
</style></head><body>
<h1><span id="deviceName">Isolation Sphere <small>solo</small></span><span id="hbat"></span></h1>
<nav class="tabs"><button data-t="play">再生</button><button data-t="pwr">電源</button><button data-t="disp">表示</button><button data-t="net">通信</button></nav>
<div id="msg"></div>
<div id="cna" class="card" hidden style="background:#3b2f00"><b>接続できました。</b><br><small>この「ログイン」画面ではファイル選択ができない場合があります。動画をアップロードするときは、この画面を閉じてから Safari で <b id="cnaUrl">http://192.168.4.1/</b> を開いてください。再生・停止・明るさはここから操作できます。</small></div>
<div class="card" data-tab="play">
 <div class="row"><span class="k">状態</span><span id="state" class="st">-</span></div>
 <div class="row"><span class="k">動画</span><span id="video" class="v">-</span></div>
 <div class="row"><span class="k">再生</span><span id="stats" class="v">-</span></div>
 <div class="row"><span class="k">空き容量</span><span id="fs" class="v">-</span></div>
  <div class="row"><button id="play">再生</button><button id="pause" class="gray">一時停止</button><button id="stop" class="gray">停止</button></div>
 <small>一時停止は現在のフレームを表示したまま止まり、停止は消灯します。どちらも再生で続きから再開します。</small>
</div>
<div class="card" data-tab="play">
 <div class="row"><span class="k">明るさ</span><span id="bval" class="v">-</span></div>
 <input id="bri" type="range" min="0" max="100" step="1">
 <div class="row"><label class="k" style="font-size:16px;color:#eee"><input id="lpw" type="checkbox" style="width:22px;height:22px;vertical-align:middle"> LED 電源 (LED_EN)</label><span id="lpw_st" class="v">-</span></div>
 <small>OFF にすると黒を送ってからストリップ 1〜5 の電源を切ります (データ線は Low のまま)。再起動で ON に戻ります。</small>
</div>
<div class="card" data-tab="pwr">
 <div class="k">電池 (BQ28Z620)</div>
 <div class="row"><span class="k">残量</span><span id="b_soc" class="v">-</span></div>
 <progress id="b_bar" max="100" value="0"></progress>
 <div class="row"><span class="k">電圧 / 電流</span><span id="b_vi" class="v">-</span></div>
 <div class="row"><span class="k">容量</span><span id="b_cap" class="v">-</span></div>
 <div class="row"><span class="k">温度 / 状態</span><span id="b_t" class="v">-</span></div>
 <div class="row"><span class="k">読み出し</span><span id="b_rd" class="v">-</span></div>
 <div class="row"><button id="i2c" class="gray">I2C を再スキャン</button></div>
 <div class="row"><span class="k">I2C</span><span id="i2c_r" class="v">-</span></div>
 <small>5 秒ごとに読みます。電流は + が充電、- が放電。残量は残量計の学習前は正しくないことがあります。失敗の種類: 2 = アドレスに応答なし (線が切れている / 寝ている)、3 = データに応答なし、5 = タイムアウト (線が Low に張り付き)、10 = アドレスは応答したが読み出しが失敗 (接触が不安定)。I2C の再スキャンで 0x28 = IMU、0x55 = 残量計、0x6B = 充電 IC が見えるか確かめます。</small>
</div>
<div class="card" data-tab="play">
 <div class="k">動画の入れ替え</div>
 <p><small>下のボタンから専用ページを開きます。iPhone で撮った動画をその場で 320×160 / 10fps に変換して、そのまま投入できます (変換済みの .mjpg もそのページから入れられます)。ファイルを選ぶのは 1 回だけです。</small></p>
 <p><small>アップロード中は再生が止まり、成功すると新しい動画を先頭から再生します。空き容量が足りない場合は現在の動画を先に削除してから受信します (失敗すると「動画なし」になり再アップロードできます)。</small></p>
 <div class="row"><a id="conv" class="btnlink" href="/convert">動画を選ぶ (変換してアップロード)</a></div>
 <div class="row"><button id="del" class="warn">保存済み動画を削除</button></div>
</div>
<div class="card" data-tab="disp">
 <div class="k">IMU (姿勢センサー)</div>
 <div class="row"><span class="k">状態</span><span id="i_st" class="v">-</span></div>
 <div class="row"><span class="k">quaternion</span><span id="i_q" class="v">-</span></div>
 <div class="row"><span class="k">読み出し</span><span id="i_rd" class="v">-</span></div>
 <div class="row"><span class="k">平滑 (フレーム)</span><span id="i_smv" class="v">-</span></div>
 <input id="i_sm" type="range" min="1" max="50" step="1">
 <div class="row"><button id="i_reset" class="gray">IMU を再初期化</button></div>
 <p><small>cal は BNO055 のキャリブレーション (sys/gyro/accel/mag、各 0-3)。fail = I2C 失敗、disc = 化け値の破棄、partial = 上位バイト欠落を検出して読み直した回数、straddle = 融合更新をまたいだ読みを検出した回数。これらが増えるのは<b>正常に検出できている</b>証拠で、姿勢に出なければ問題ありません。平滑は移動平均のフレーム数 (1 = なし。大きいほど滑らかだが遅れる)。</small></p>
</div>
<div class="card" data-tab="disp">
 <div class="k">表示パターン (配線・向きの確認用)</div>
 <div class="row"><button id="m_sphere">映像</button><button id="m_test" class="gray">テストパターン</button></div>
 <div class="row"><button id="p_strip" class="gray">ストリップ識別色</button><button id="p_chase" class="gray">チェイス</button></div>
 <div class="row"><span class="k">チェイス幅</span><span id="wval" class="v">-</span></div>
 <input id="w" type="range" min="1" max="20" step="1">
 <div class="row"><button id="axis" class="gray">XYZ軸を重ねる</button></div>
 <div class="row"><span class="k">レイアウト CSV</span><a class="btnlink" style="flex:0 0 auto;padding:8px 14px;font-size:14px;background:#444" href="/api/layout">ダウンロード</a></div>
 <input id="lay_f" type="file">
 <div class="row"><button id="lay_up" class="gray">レイアウトを差し替えて再起動</button></div>
 <small>LED の座標 (FaceID,strip,strip_num,x,y,z、800 行。極 LED を映像に使うなら 801 行目 = 北極、802 行目 = 南極を strip 5 で) を差し替えます。形式と行数を確かめてから保存し、前のファイルは .bak に残します。動画は消えません。</small>
 <div class="row"><span class="k">ブザー</span><button id="beep" class="gray">鳴らす (起動音)</button></div>
 <div class="row"><span class="k">極 LED (北・南)</span><button id="n_sp" class="gray">映像</button><button id="n_rb" class="gray">虹色</button><button id="n_off" class="gray">消灯</button></div>
 <p><small>ストリップ識別色は 5 本の配線の同定と全点灯確認、チェイスは LED の並び順と向きの確認に使います。XYZ軸は映像に重ねて表示し、IMU が有効なら球体を回しても軸は空間に固定されて見えます (±X=赤 / ±Y=緑 / ±Z=青、マイナス側は暗色)。</small></p>
</div>
<div class="card" data-tab="net">
 <div class="k">本体名と P2P 接続先</div>
 <div class="row"><span class="k">本体</span><span id="idv" class="v">-</span></div>
 <div class="row"><span class="k">P2P</span><span id="p2pv" class="v">-</span></div>
 <div class="row"><span class="k">番号</span><input id="id_num" type="number" min="1" max="254" inputmode="numeric" placeholder="例 105"></div>
 <input id="p2p_ssid" type="text" placeholder="P2P の SSID (空欄は変えない)" autocapitalize="off" autocorrect="off" spellcheck="false">
 <input id="p2p_pass" type="password" placeholder="P2P のパスワード (空欄は変えない)" autocapitalize="off" autocorrect="off" spellcheck="false">
 <input id="p2p_broker" type="text" placeholder="ブローカー IP (空欄は変えない)" inputmode="decimal" autocapitalize="off" autocorrect="off" spellcheck="false">
 <div class="row"><button id="ident">保存して再起動</button></div>
 <p><small>番号 NNN で本体名が sphereNNN、P2P 網での固定 IP がブローカー IP の上 3 桁 + NNN になります (例 105 → sphere105 / 192.168.49.105)。他の球と同じ番号は使えません。P2P に接続するかどうかは下の「サーバ接続」で切り替えます。</small></p>
</div>
<div class="card" data-tab="net">
 <div class="k">LAN 接続 (開発用 / 任意)</div>
 <p><small>普段の Wi-Fi にも同時接続します。PC の Wi-Fi を切り替えずに OTA 書き込みができるようになります。SSID を空で保存すると無効化します。反映は再起動後です。</small></p>
 <input id="ssid" type="text" placeholder="SSID" autocapitalize="off" autocorrect="off" spellcheck="false">
 <input id="pass" type="password" placeholder="パスワード" autocapitalize="off" autocorrect="off" spellcheck="false">
 <div class="row"><button id="wifi">保存</button></div>
</div>
<div class="card" data-tab="net">
 <div class="k">映像ソース</div>
 <div class="row"><span class="k">表示中</span><span id="src" class="v">-</span></div>
 <div class="row"><button id="s_auto">自動</button><button id="s_local" class="gray">本体のみ</button><button id="s_net" class="gray">配信のみ</button></div>
 <p><small>自動: 配信 (UDP) が届いていればそれを表示し、途切れると本体の動画に戻ります。本体のみ: 配信を無視します。配信のみ: 本体の動画を再生しません。再起動で「自動」に戻ります。</small></p>
</div>
<div class="card" data-tab="net">
 <div class="k">サーバ接続 (映像配信サーバがある環境向け)</div>
 <div class="row"><span class="k">状態</span><span id="srv" class="v">-</span></div>
 <p><small>ON にすると起動時に配信サーバの Wi-Fi (P2P 網) にも接続し、UDP で届く映像を優先して表示、MQTT で操作を受けます。映像が届かない間は本体の動画を再生します。OFF は本体だけで動作します。切り替えは保存して再起動します (この AP と本体の動画はどちらでも使えます)。</small></p>
 <div class="row"><button id="srv_on">ON にして再起動</button><button id="srv_off" class="gray">OFF にして再起動</button></div>
</div>
<div class="card" data-tab="pwr">
 <div class="k">省電力</div>
 <div class="row"><span class="k">AP 自動停止</span>
  <select id="ap_idle"><option value="0">しない</option><option value="5">5 分</option><option value="10">10 分</option><option value="30">30 分</option><option value="60">60 分</option></select></div>
 <div class="row"><span class="k">AP (Wi-Fi)</span><span id="ap_st" class="v">-</span><button id="ap_off" class="gray">今すぐ停止</button></div>
 <div class="row"><span class="k">モデム省電力</span><button id="ms_on" class="gray">ON</button><button id="ms_off">OFF</button></div>
 <p><small>AP は接続端末が 0 台のまま設定時間が経つと止まり、LAN 接続が無ければ無線ごと停止して電力を大きく減らします。再開はシェイク操作 (トリプルシェイク → Z 軸で −側に回す)、電源の入れ直し、シリアル/MQTT です。映像の再生は AP が止まっても続きます。モデム省電力は LAN (STA) 接続中のみ効き、ON だと応答が鈍り UDP 映像を取りこぼすことがあります。</small></p>
</div>
<div class="card" data-tab="pwr">
 <div class="k">電源</div>
 <div class="row"><button id="poff" class="warn">電源を切る</button></div>
 <small>LED を消して設定を保存し、終了音を鳴らしてから電源を切ります (PWR_KILL → MCU_EN OFF)。再び入れるには北極に磁石を約 2 秒当てます。USB 給電中は切れません。</small>
</div>
<div class="card" data-tab="net">
 <div class="row"><span class="k">デバイス</span><span id="dev" class="v">-</span></div>
 <div class="row"><span class="k">LAN (STA)</span><span id="sta" class="v">-</span></div>
 <div class="row"><button id="reboot" class="gray">再起動</button></div>
</div>
<script>
const $=id=>document.getElementById(id);
const fmt=n=>n>=1048576?(n/1048576).toFixed(2)+' MB':n>=1024?(n/1024).toFixed(1)+' KB':n+' B';
let busy=false,briTimer=null,wTimer=null,smTimer=null,ledAxis=false;
async function api(p,body){const r=await fetch(p,{method:'POST',headers:{'Content-Type':'application/json'},body:body?JSON.stringify(body):'{}'});const j=await r.json().catch(()=>({}));if(!r.ok)throw new Error(j.error||('HTTP '+r.status));return j}
const say=t=>{$('msg').textContent=t};
async function refresh(){if(busy)return;try{const r=await fetch('/api/status',{cache:'no-store'});const s=await r.json();
 const st=$('state');st.textContent=s.state+(s.error?' - '+s.error:'');st.className='st '+s.state;
 $('video').textContent=s.video.present?`${s.video.frames}f / ${s.video.duration_s.toFixed(1)}s / ${fmt(s.video.bytes)}`:'なし';
 $('stats').textContent=`${s.stats.fps.toFixed(1)} fps / miss ${s.stats.deadline_misses} / err ${s.stats.decode_errors}`;
 $('fs').textContent=`${fmt(s.fs.free)} (最大 ${fmt(s.fs.max_upload)})`;
 if(document.activeElement!==$('bri')){$('bri').value=s.brightness;$('bval').textContent=s.brightness+'%'}
 $('dev').textContent=`${s.device} / AP ${s.ap.ssid} (${s.ap.clients}) / up ${s.uptime_s}s`;
 $('deviceName').textContent=s.ap.ssid;document.title=s.ap.ssid;
 if(s.imu){const I=s.imu;
  $('i_st').textContent=I.ok?`OK mode=${I.mode} cal=${I.cal}`:'無効 (未検出)';
  $('i_q').textContent=I.quat.map(x=>x.toFixed(3)).join(' ');
  $('i_rd').textContent=`${I.reads} / fail ${I.fails} / disc ${I.discards} / partial ${I.partial} / straddle ${I.straddle}`;
  if(document.activeElement!==$('i_sm')){$('i_sm').value=I.smooth;$('i_smv').textContent=I.smooth}}
 if(s.led){const L=s.led;ledAxis=L.axis;
  if(document.activeElement!==$('lpw'))$('lpw').checked=L.power;$('lpw_st').textContent=L.power?'ON':'OFF';
  const sel=(id,on)=>$(id).className=on?'':'gray';
  sel('m_sphere',L.mode==='sphere');sel('m_test',L.mode==='test');
  sel('p_strip',L.pattern==='strip');sel('p_chase',L.pattern==='chase');
  sel('axis',L.axis);sel('n_sp',L.north==='sphere');sel('n_rb',L.north==='rainbow');sel('n_off',L.north==='off');$('axis').textContent=L.axis?'XYZ軸を重ねる (ON)':'XYZ軸を重ねる';
  if(document.activeElement!==$('w')){$('w').value=L.width;$('wval').textContent=L.width}}
 if(s.battery){const B=s.battery;
  const en={0:'',2:'2 アドレス応答なし',3:'3 データ応答なし',4:'4 その他',5:'5 タイムアウト',10:'10 読み出し失敗'}[B.err]??String(B.err);
  $('b_rd').textContent=`成功 ${B.ok_n} / 失敗 ${B.fail_n}`+(B.fail_n?` (直近 ${en})`:'');
  $('hbat').textContent=B.present?`電池 ${B.soc}% ${(B.mv/1000).toFixed(2)}V ${B.ma}mA`:'電池 -';
  if(!B.present){$('b_soc').textContent='応答なし';$('b_bar').value=0;$('b_vi').textContent=$('b_cap').textContent=$('b_t').textContent='-'}
  else{$('b_soc').textContent=B.soc+' %';$('b_bar').value=B.soc;
   $('b_vi').textContent=`${(B.mv/1000).toFixed(2)} V / ${B.ma} mA`;
   $('b_cap').textContent=`${B.rem_mah} / ${B.full_mah} mAh`;
   $('b_t').textContent=`${B.temp_c.toFixed(1)} °C / 0x${B.status.toString(16).padStart(4,'0')}`}}
 if(s.power){const P=s.power;
  if(P.off_failed){say('電源が切れませんでした (USB 給電中、または PWR_KILL の配線を確認)');$('poff').disabled=false}
  const sel=(id,on)=>$(id).className=on?'':'gray';
  sel('ms_on',P.modem_sleep);sel('ms_off',!P.modem_sleep);
  $('ap_st').textContent=P.ap_running?'動作中':'停止中';
  if(document.activeElement!==$('ap_idle')){if(![...$('ap_idle').options].some(o=>+o.value===P.ap_idle_min))$('ap_idle').add(new Option(P.ap_idle_min+' 分',P.ap_idle_min));$('ap_idle').value=P.ap_idle_min}}
 if(s.sta){$('sta').textContent=!s.sta.enabled?'未設定':(s.sta.connected?`${s.sta.ssid} ${s.sta.ip} (${s.sta.origin})`:`${s.sta.ssid} 接続中… (${s.sta.origin})`);
  if(document.activeElement!==$('ssid')&&!$('ssid').value&&s.sta.origin==='nvs'&&s.sta.ssid)$('ssid').placeholder=s.sta.ssid}
 if(s.source){const R=s.source;const an={local:'本体の動画',network:'配信 (UDP)',none:'なし'}[R.active]||R.active;
  $('src').textContent=`${an} / ${R.net_fps.toFixed(1)} fps 受信 (${R.net_frames} 枚, 欠落 ${R.reasm_drop})`;
  const sel=(id,on)=>$(id).className=on?'':'gray';sel('s_auto',R.mode==='auto');sel('s_local',R.mode==='local');sel('s_net',R.mode==='network')}
 $('idv').textContent=`${s.device} (MAC ${s.mac})`;
 if(s.server){$('p2pv').textContent=`${s.server.ssid||'-'} / 固定 IP ${s.server.static_ip||'DHCP'} / ブローカー ${s.server.broker||'-'}`;
  for(const[id,v]of[['p2p_ssid',s.server.ssid],['p2p_broker',s.server.broker]])if(v)$(id).placeholder=v+' (空欄は変えない)'}
 if(s.server){const S=s.server;$('srv').textContent=S.enabled&&S.ssid?`ON: ${S.ssid} / ${S.broker} (MQTT ${S.mqtt?'接続中':'未接続'})`:'OFF (本体のみ)';
  $('srv_on').className=S.enabled?'':'gray';$('srv_off').className=S.enabled?'gray':''}
 $('play').disabled=!(s.state==='stopped'||s.state==='paused');$('pause').disabled=s.state!=='playing';$('stop').disabled=!(s.state==='playing'||s.state==='paused');
 $('del').disabled=!s.video.present||s.state==='uploading';
 $('conv').style.opacity=s.state==='uploading'?.4:1;
}catch(e){$('state').textContent='接続エラー';$('state').className='st error'}}
$('play').onclick=()=>api('/api/play').then(refresh).catch(e=>say(e.message));
$('stop').onclick=()=>api('/api/stop').then(refresh).catch(e=>say(e.message));
$('pause').onclick=()=>api('/api/pause').then(refresh).catch(e=>say(e.message));
$('bri').oninput=e=>{$('bval').textContent=e.target.value+'%';clearTimeout(briTimer);briTimer=setTimeout(()=>api('/api/brightness',{value:+e.target.value}).catch(e=>say(e.message)),150)};
const led=b=>api('/api/led',b).then(refresh).catch(e=>say(e.message));
$('m_sphere').onclick=()=>led({mode:'sphere'});
$('m_test').onclick=()=>led({mode:'test'});
$('p_strip').onclick=()=>led({pattern:'strip'});
$('p_chase').onclick=()=>led({pattern:'chase'});
$('axis').onclick=()=>led({axis:!ledAxis});
$('lay_up').onclick=()=>{const f=$('lay_f').files[0];if(!f)return say('CSV ファイルを選んでください');
 if(!confirm(`レイアウトを ${f.name} に差し替えて再起動しますか？`))return;
 fetch('/api/layout',{method:'POST',headers:{'Content-Type':'text/csv'},body:f}).then(r=>r.json().then(j=>{if(!r.ok)throw new Error(j.error||('HTTP '+r.status));say(`差し替えました (${j.bytes} B)。再起動中…`)})).catch(e=>say('差し替え失敗: '+e.message))};
$('beep').onclick=()=>api('/api/diag',{beep:true}).then(j=>say(j.ok?'ブザーを鳴らしました':'ブザーが初期化されていません')).catch(e=>say(e.message));
$('i2c').onclick=()=>{$('i2c_r').textContent='スキャン中…';api('/api/diag',{i2c_scan:true}).then(j=>{$('i2c_r').textContent=j.count?`${j.found} (${j.ms} ms)`:`応答なし (${j.ms} ms)`}).catch(e=>{$('i2c_r').textContent='-';say(e.message)})};
$('n_sp').onclick=()=>led({north:'sphere'});$('n_rb').onclick=()=>led({north:'rainbow'});$('n_off').onclick=()=>led({north:'off'});
$('poff').onclick=()=>{if(confirm('電源を切りますか？\n再び入れるには北極に磁石を約 2 秒当てます。'))api('/api/power',{off:true}).then(()=>{say('電源を切ります… 再び入れるには北極に磁石を約 2 秒当ててください');$('poff').disabled=true}).catch(e=>say(e.message))};
$('lpw').onchange=e=>{const on=e.target.checked;if(!on&&!confirm('LED 電源 (LED_EN) を OFF にしますか？'))return void(e.target.checked=true);led({power:on})};
$('w').oninput=e=>{$('wval').textContent=e.target.value;clearTimeout(wTimer);wTimer=setTimeout(()=>led({width:+e.target.value}),250)};
$('del').onclick=()=>{if(confirm('保存済み動画を削除しますか？'))api('/api/video/delete').then(refresh).catch(e=>say(e.message))};
$('reboot').onclick=()=>{if(confirm('再起動しますか？'))api('/api/reboot').then(()=>say('再起動中…')).catch(e=>say(e.message))};
const srv=on=>{if(confirm(`サーバ接続を ${on?'ON':'OFF'} にして再起動しますか？`))api('/api/server',{enabled:on}).then(()=>say('保存しました。再起動中…')).catch(e=>say(e.message))};
$('ident').onclick=()=>{const b={},n=$('id_num').value.trim(),sd=$('p2p_ssid').value.trim(),pw=$('p2p_pass').value,br=$('p2p_broker').value.trim();
 if(n)b.num=+n;if(sd)b.ssid=sd;if(pw)b.password=pw;if(br)b.broker=br;
 if(!Object.keys(b).length)return say('変更する項目を入力してください');
 if(!confirm('保存して再起動しますか？'))return;
 api('/api/identity',b).then(j=>{$('p2p_pass').value='';say(`保存しました (${j.id} / ${j.static_ip||'DHCP'})。再起動中…`)}).catch(e=>say(e.message))};
$('srv_on').onclick=()=>srv(true);$('srv_off').onclick=()=>srv(false);
const pwr=b=>api('/api/power',b).then(refresh).catch(e=>say(e.message));
$('ms_on').onclick=()=>pwr({modem_sleep:true});$('ms_off').onclick=()=>pwr({modem_sleep:false});
$('ap_idle').onchange=e=>pwr({ap_idle_min:+e.target.value});
$('ap_off').onclick=()=>{if(confirm('AP を停止します。この画面との接続も切れます。再開はシェイク操作 (トリプルシェイク → Z−) か電源の入れ直しです。'))api('/api/power',{ap:false}).then(()=>say('AP を停止します…')).catch(e=>say(e.message))};
const src=m=>api('/api/source',{mode:m}).then(refresh).catch(e=>say(e.message));
$('s_auto').onclick=()=>src('auto');$('s_local').onclick=()=>src('local');$('s_net').onclick=()=>src('network');
$('i_sm').oninput=e=>{$('i_smv').textContent=e.target.value;clearTimeout(smTimer);smTimer=setTimeout(()=>api('/api/imu',{smooth_frames:+e.target.value}).then(refresh).catch(e=>say(e.message)),250)};
$('i_reset').onclick=()=>{if(confirm('IMU (BNO055) を再初期化しますか？'))api('/api/imu',{reset:true}).then(()=>say('IMU を再初期化しました')).catch(e=>say(e.message))};
$('wifi').onclick=()=>{const sd=$('ssid').value.trim();
 if(!sd&&!confirm('SSID が空です。LAN 接続を無効にしますか？'))return;
 api('/api/wifi',{ssid:sd,password:$('pass').value}).then(j=>{$('pass').value='';say(sd?`保存しました (${j.ssid})。再起動後に接続します`:'LAN 接続を無効にしました')}).catch(e=>say(e.message))};

const tab=t=>{document.body.dataset.tab=t;document.querySelectorAll('.tabs button').forEach(b=>b.className=b.dataset.t===t?'on':'')};
document.querySelectorAll('.tabs button').forEach(b=>b.onclick=()=>tab(b.dataset.t));
tab('play');   // 開いたときは常に「再生」
if(/[?&]cna=1/.test(location.search)){$('cna').hidden=false;$('cnaUrl').textContent=location.origin+'/'}
refresh();setInterval(refresh,2000);
</script></body></html>)HTML";

}  // namespace

// ---------------------------------------------------------------------------

SoloWebServer::SoloWebServer()
    : _server(nullptr),
      _ctl(nullptr),
      _config(nullptr),
      _player(nullptr),
      _led(nullptr),
      _net(nullptr),
      _imu(nullptr),
      _rxBuf(nullptr),
      _uploads(0),
      _uploadFailures(0) {
    _jsonBuf[0] = '\0';
}

SoloWebServer::~SoloWebServer() {
    end();
    if (_rxBuf) {
        free(_rxBuf);
        _rxBuf = nullptr;
    }
}

bool SoloWebServer::begin(DeviceController& ctl, ConfigManager& config, SoloPlayer& player,
                          LEDManager& led, NetworkManager& net, IMUManager& imu, uint16_t port,
                          UdpReceiver* udp) {
    if (_server) {
        return true;
    }
    _ctl = &ctl;
    _udp = udp;
    _config = &config;
    _player = &player;
    _led = &led;
    _net = &net;
    _imu = &imu;

    if (!_rxBuf) {
        _rxBuf = (uint8_t*)malloc(kRxBufSize);
        if (!_rxBuf) {
            Serial.println("[SoloWeb] ERROR: rx buffer allocation failed");
            return false;
        }
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = port;
    cfg.core_id = 0;               // WiFi/lwIP・再生タスクと同じ Core0。描画(Core1)を汚さない
    cfg.task_priority = 1;         // 既定(5)は高すぎる。デコード (frame_pump, prio 2) より下に置き、
                                   // 状態表示やアップロード受信が再生の締切を奪わないようにする
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 24;
    cfg.max_open_sockets = 4;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 30;
    cfg.send_wait_timeout = 30;

    if (httpd_start(&_server, &cfg) != ESP_OK) {
        Serial.println("[SoloWeb] ERROR: httpd_start failed");
        _server = nullptr;
        return false;
    }

    const httpd_uri_t routes[] = {
        {"/",                 HTTP_GET,  onRoot,       this, false, false, nullptr},
        {"/convert",          HTTP_GET,  onConvert,    this, false, false, nullptr},
        {"/api/status",       HTTP_GET,  onStatus,     this, false, false, nullptr},
        {"/api/play",         HTTP_POST, onPlay,       this, false, false, nullptr},
        {"/api/stop",         HTTP_POST, onStop,       this, false, false, nullptr},
        {"/api/pause",        HTTP_POST, onPause,      this, false, false, nullptr},
        {"/api/wifi",         HTTP_POST, onWifi,       this, false, false, nullptr},
        {"/api/led",          HTTP_POST, onLed,        this, false, false, nullptr},
        {"/api/imu",          HTTP_GET,  onImuGet,     this, false, false, nullptr},
        {"/api/imu",          HTTP_POST, onImuPost,    this, false, false, nullptr},
        {"/api/server",       HTTP_POST, onServer,     this, false, false, nullptr},
        {"/api/identity",     HTTP_POST, onIdentity,   this, false, false, nullptr},
        {"/api/power",        HTTP_POST, onPower,      this, false, false, nullptr},
        {"/api/diag",         HTTP_POST, onDiag,       this, false, false, nullptr},
        {"/api/layout",       HTTP_GET,  onLayoutGet,  this, false, false, nullptr},
        {"/api/layout",       HTTP_POST, onLayoutPost, this, false, false, nullptr},
        {"/api/config",       HTTP_GET,  onConfigGet,  this, false, false, nullptr},
        {"/api/config",       HTTP_POST, onConfigPost, this, false, false, nullptr},
        {"/api/source",       HTTP_POST, onSource,     this, false, false, nullptr},
        {"/api/brightness",   HTTP_POST, onBrightness, this, false, false, nullptr},
        {"/api/video",        HTTP_POST, onUpload,     this, false, false, nullptr},
        {"/api/video/delete", HTTP_POST, onDelete,     this, false, false, nullptr},
        {"/api/reboot",       HTTP_POST, onReboot,     this, false, false, nullptr},
    };
    for (const auto& r : routes) {
        if (httpd_register_uri_handler(_server, &r) != ESP_OK) {
            Serial.printf("[SoloWeb] ERROR: failed to register %s\n", r.uri);
        }
    }
    httpd_register_err_handler(_server, HTTPD_404_NOT_FOUND, onNotFound);
    refreshFsUsage();

    // キャプティブポータル用 DNS (全ホスト名 → AP の IP)
    _dns.setTTL(60);
    _dns.setErrorReplyCode(DNSReplyCode::NoError);
    _dnsStarted = _dns.start(53, "*", WiFi.softAPIP());
    if (!_dnsStarted) {
        Serial.println("[SoloWeb] WARN: captive DNS failed to start (UI still reachable by IP)");
    }

    Serial.printf("[SoloWeb] HTTP server listening on port %u (captive portal %s)\n",
                  (unsigned)port, _dnsStarted ? "on" : "off");
    return true;
}

void SoloWebServer::end() {
    if (_dnsStarted) {
        _dns.stop();
        _dnsStarted = false;
    }
    if (_server) {
        httpd_stop(_server);
        _server = nullptr;
    }
}

void SoloWebServer::loop() {
    if (_dnsStarted) {
        _dns.processNextRequest();
    }
}

// ---------------------------------------------------------------------------
// 共通ヘルパ
// ---------------------------------------------------------------------------

esp_err_t SoloWebServer::sendJson(httpd_req_t* req, const char* status, const char* json) {
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

esp_err_t SoloWebServer::sendError(httpd_req_t* req, const char* status, const char* message) {
    snprintf(_jsonBuf, sizeof(_jsonBuf), "{\"ok\":false,\"error\":\"%s\"}", message ? message : "error");
    return sendJson(req, status, _jsonBuf);
}

bool SoloWebServer::readBody(httpd_req_t* req, char* out, size_t cap, size_t& len) {
    len = 0;
    if (req->content_len >= cap) {
        return false;
    }
    while (len < req->content_len) {
        int r = httpd_req_recv(req, out + len, req->content_len - len);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            return false;
        }
        len += (size_t)r;
    }
    out[len] = '\0';
    return true;
}

void SoloWebServer::refreshFsUsage() {
    _fsTotal = LittleFS.totalBytes();
    _fsUsed = LittleFS.usedBytes();
}

size_t SoloWebServer::maxUploadBytes(size_t& freeOut, size_t& existingOut) const {
    freeOut = (_fsTotal > _fsUsed) ? _fsTotal - _fsUsed : 0;
    // 既存動画のサイズは player が open 時に把握している (ファイルを開き直さない)
    existingOut = _player ? _player->videoBytes() : 0;
    // 既存動画は置換時に先に消せるので上限に含める
    const size_t avail = freeOut + existingOut;
    return (avail > kFsMargin) ? avail - kFsMargin : 0;
}

// ---------------------------------------------------------------------------
// ハンドラ
// ---------------------------------------------------------------------------

esp_err_t SoloWebServer::onRoot(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, kIndexHtml, sizeof(kIndexHtml) - 1);
}

esp_err_t SoloWebServer::onConvert(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, kConvertHtml, strlen(kConvertHtml));
}

esp_err_t SoloWebServer::onStatus(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    SoloPlayer& p = *self->_player;
    const SoloPlayer::Stats st = p.stats();

    size_t fsFree = 0, existing = 0;
    const size_t maxUpload = self->maxUploadBytes(fsFree, existing);
    const char* err = p.lastError();

    // IMU 診断: 姿勢追従が止まる/化ける問題の切り分け用。シリアルが使えない
    // (組み立て後は USB 給電で再生すると電源が落ちる) ため UI から見えるようにする。
    bool imuOk = false;
    uint8_t imuMode = 0, calSys = 0, calGyro = 0, calAccel = 0, calMag = 0;
    float iqw = 0.0f, iqx = 0.0f, iqy = 0.0f, iqz = 0.0f;
    if (self->_imu && self->_imu->isInitialized()) {
        imuOk = self->_imu->getQuaternion(iqw, iqx, iqy, iqz);
        imuMode = self->_imu->getOperationMode();
        self->_imu->getCalibration(calSys, calGyro, calAccel, calMag);
    }

    // 描画 (LED) とデコードの統計。カクつきの切り分け用: out_us が LED 出力 1 回の所要時間で、
    // その間はフラッシュ操作ロックが握られ LittleFS 読み出しが待たされる
    const LEDStats ls = self->_led->getStats();
    ImageStats is = {};
    if (self->_ctl->image()) {
        is = self->_ctl->image()->getStats();
    }
    // 映像ソース (FramePump) の統計。pump が無ければゼロ
    FramePump::Stats ps = {};
    uint32_t udpRx = 0, udpDrop = 0;
    bool udpListening = false;
    if (FramePump* pump = self->_ctl->pump()) {
        ps = pump->stats();
    }
    if (self->_udp) {
        udpRx = self->_udp->received();
        udpDrop = self->_udp->dropped();
        udpListening = self->_udp->listening();
    }

    // error は静的ASCII文字列のみ (エスケープ不要)
    char batJson[192] = "null";
    if (self->_ctl->battery()) {
        self->_ctl->battery()->toJson(batJson, sizeof(batJson));
    }
    int n = snprintf(self->_jsonBuf, sizeof(self->_jsonBuf),
        "{\"device\":\"%s\",\"mac\":\"%s\",\"state\":\"%s\",\"error\":%s%s%s,"
        "\"video\":{\"present\":%s,\"path\":\"%s\",\"bytes\":%u,\"frames\":%u,\"duration_s\":%.1f,"
        "\"width\":%u,\"height\":%u,\"max_frame_bytes\":%u,\"in_psram\":%s,\"load_ms\":%u},"
        "\"brightness\":%u,\"fps_target\":%u,"
        "\"stats\":{\"fps\":%.2f,\"frames\":%u,\"loops\":%u,\"deadline_misses\":%u,\"decode_errors\":%u,"
        "\"last_frame_bytes\":%u,\"read_us\":%u,\"tick_us\":%u},"
        "\"fs\":{\"total\":%u,\"used\":%u,\"free\":%u,\"max_upload\":%u},"
        "\"ap\":{\"ssid\":\"%s\",\"ip\":\"%s\",\"clients\":%u},"
        "\"sta\":{\"enabled\":%s,\"connected\":%s,\"ssid\":\"%s\",\"ip\":\"%s\",\"origin\":\"%s\"},"
        "\"server\":{\"configured\":%s,\"enabled\":%s,\"ssid\":\"%s\",\"broker\":\"%s\",\"static_ip\":\"%s\",\"mqtt\":%s},"
        "\"source\":{\"mode\":\"%s\",\"active\":\"%s\",\"net_frames\":%u,\"net_fps\":%.1f,\"net_errors\":%u,"
        "\"udp_rx\":%u,\"udp_drop\":%u,\"reasm_drop\":%u,\"last_net_ms\":%u,\"udp_listening\":%s},"
        "\"led\":{\"mode\":\"%s\",\"pattern\":\"%s\",\"width\":%u,\"axis\":%s,\"power\":%s,\"north\":\"%s\"},"
        "\"battery\":%s,"
        "\"power\":{\"ap_running\":%s,\"ap_idle_min\":%u,\"modem_sleep\":%s,\"off_pending\":%s,\"off_failed\":%s,\"battery_guard\":\"%s\"},"
        "\"imu\":{\"ok\":%s,\"mode\":%u,\"cal\":\"%u%u%u%u\","
        "\"quat\":[%.3f,%.3f,%.3f,%.3f],\"reads\":%u,\"fails\":%u,\"discards\":%u,\"partial\":%u,\"straddle\":%u,\"seq\":%u,\"smooth\":%u},"
        "\"render\":{\"fps\":%.1f,\"frames\":%u,\"map_us\":%u,\"out_us\":%u,\"stale\":%u,\"show_timeouts\":%u},"
        "\"img\":{\"fps\":%.1f,\"decoded\":%u,\"decode_us\":%u,\"dropped\":%u,\"errors\":%u},"
        "\"uploads\":%u,\"upload_failures\":%u,"
        "\"uptime_s\":%lu,\"heap_free\":%u,\"psram_free\":%u}",
        self->_config->getSphereID().c_str(), self->_config->getSelfMac().c_str(), p.stateName(),
        err ? "\"" : "null", err ? err : "", err ? "\"" : "",
        p.hasVideo() ? "true" : "false", p.videoPath().c_str(), (unsigned)p.videoBytes(),
        (unsigned)p.videoFrames(), (float)p.videoFrames() / (float)kSoloFps,
        (unsigned)p.width(), (unsigned)p.height(), (unsigned)p.maxFrameBytes(),
        p.playsFromMemory() ? "true" : "false", (unsigned)p.loadMs(),
        (unsigned)self->_ctl->brightnessPct(), (unsigned)kSoloFps,
        st.fps, (unsigned)st.frames, (unsigned)st.loops, (unsigned)st.deadlineMisses,
        (unsigned)st.decodeErrors, (unsigned)st.lastFrameBytes, (unsigned)st.lastReadUs,
        (unsigned)st.lastTickUs,
        (unsigned)self->_fsTotal, (unsigned)self->_fsUsed, (unsigned)fsFree,
        (unsigned)maxUpload,
        WiFi.softAPSSID().c_str(), WiFi.softAPIP().toString().c_str(),
        (unsigned)WiFi.softAPgetStationNum(),
        self->_net && self->_net->staEnabled() ? "true" : "false",
        self->_net && self->_net->staConnected() ? "true" : "false",
        self->_net ? self->_net->staSsid().c_str() : "",
        self->_net && self->_net->staConnected() ? WiFi.localIP().toString().c_str() : "",
        self->_net ? self->_net->staOriginName() : "none",
        self->_ctl->serverConfigured() ? "true" : "false",
        self->_config->getWiFiConfig().enabled ? "true" : "false",
        self->_config->getWiFiSSID().c_str(), self->_config->getMQTTBroker().c_str(),
        self->_config->getSphereIP().c_str(),
        self->_ctl->mqttConnected() ? "true" : "false",
        self->_ctl->sourceModeName(), self->_ctl->activeSourceName(),
        (unsigned)ps.netFrames, ps.netFps, (unsigned)ps.netDecodeErrors,
        (unsigned)udpRx, (unsigned)udpDrop, (unsigned)ps.reasmDropped,
        (unsigned)(ps.lastNetMs ? (millis() - ps.lastNetMs) : 0), udpListening ? "true" : "false",
        self->_ctl->ledModeName(), self->_ctl->testPatternName(), (unsigned)self->_ctl->testWidth(),
        self->_ctl->axisIndicator() ? "true" : "false",
        self->_ctl->ledPower() ? "true" : "false", self->_ctl->northModeName(), batJson,
        self->_ctl->apRunning() ? "true" : "false", (unsigned)self->_ctl->apIdleMinutes(),
        self->_ctl->modemSleep() ? "true" : "false",
        self->_ctl->powerOffPending() ? "true" : "false", self->_ctl->powerOffFailed() ? "true" : "false",
        self->_ctl->batteryGuardLevel(),
        imuOk ? "true" : "false", (unsigned)imuMode,
        (unsigned)calSys, (unsigned)calGyro, (unsigned)calAccel, (unsigned)calMag,
        iqw, iqx, iqy, iqz,
        (unsigned)(self->_imu ? self->_imu->debugReadTotal() : 0),
        (unsigned)(self->_imu ? self->_imu->debugReadFails() : 0),
        (unsigned)(self->_imu ? self->_imu->debugDiscards() : 0),
        (unsigned)(self->_imu ? self->_imu->debugPartialReads() : 0),
        (unsigned)(self->_imu ? self->_imu->debugStraddles() : 0),
        (unsigned)(self->_imu ? self->_imu->quatSeq() : 0),
        (unsigned)(self->_imu ? self->_imu->smoothFrames() : 0),
        ls.fps, (unsigned)ls.frames_rendered, (unsigned)ls.mapping_time_us, (unsigned)ls.output_time_us,
        (unsigned)ls.imu_stale_frames, (unsigned)ls.show_timeouts,
        is.fps, (unsigned)is.frames_decoded, (unsigned)is.decode_time_us, (unsigned)is.frames_dropped,
        (unsigned)is.decode_errors,
        (unsigned)self->_uploads, (unsigned)self->_uploadFailures,
        (unsigned long)(millis() / 1000), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
    if (n < 0 || (size_t)n >= sizeof(self->_jsonBuf)) {
        return self->sendError(req, "500 Internal Server Error", "status too large");
    }
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

// 再生系 3 本の共通応答: 409 は「アップロード中」「動画なし」
static esp_err_t replyPlayResult(SoloWebServer* self, httpd_req_t* req, DeviceController::PlayResult r,
                                 char* buf, size_t cap, const char* stateName,
                                 esp_err_t (SoloWebServer::*sendJsonFn)(httpd_req_t*, const char*, const char*),
                                 esp_err_t (SoloWebServer::*sendErrorFn)(httpd_req_t*, const char*, const char*)) {
    if (r != DeviceController::PlayResult::Ok) {
        return (self->*sendErrorFn)(req, "409 Conflict", DeviceController::playResultMessage(r));
    }
    snprintf(buf, cap, "{\"ok\":true,\"state\":\"%s\"}", stateName);
    return (self->*sendJsonFn)(req, "200 OK", buf);
}

esp_err_t SoloWebServer::onPlay(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    return replyPlayResult(self, req, self->_ctl->play(), self->_jsonBuf, sizeof(self->_jsonBuf),
                           self->_player->stateName(), &SoloWebServer::sendJson, &SoloWebServer::sendError);
}

esp_err_t SoloWebServer::onStop(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    return replyPlayResult(self, req, self->_ctl->stop(), self->_jsonBuf, sizeof(self->_jsonBuf),
                           self->_player->stateName(), &SoloWebServer::sendJson, &SoloWebServer::sendError);
}

esp_err_t SoloWebServer::onPause(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    return replyPlayResult(self, req, self->_ctl->pause(), self->_jsonBuf, sizeof(self->_jsonBuf),
                           self->_player->stateName(), &SoloWebServer::sendJson, &SoloWebServer::sendError);
}

// 映像ソースの調停モード: {"mode":"auto|local|network"} (再起動不要、config には保存しない)
esp_err_t SoloWebServer::onSource(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    char body[96];
    size_t len = 0;
    if (!self->readBody(req, body, sizeof(body), len)) {
        return self->sendError(req, "400 Bad Request", "invalid body");
    }
    StaticJsonDocument<128> doc;
    if (deserializeJson(doc, body, len) != DeserializationError::Ok || !doc.containsKey("mode")) {
        return self->sendError(req, "400 Bad Request", "expected {\\\"mode\\\":\\\"auto|local|network\\\"}");
    }
    if (!self->_ctl->setSourceMode(doc["mode"] | "")) {
        return self->sendError(req, "400 Bad Request", "mode must be auto, local or network");
    }
    snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"mode\":\"%s\",\"active\":\"%s\"}",
             self->_ctl->sourceModeName(), self->_ctl->activeSourceName());
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

// server 接続 (config.json wifi.enabled) の切り替え: {"enabled":bool}。保存後に再起動して反映。
// config.json は LittleFS 上にあり OTA では更新できないため、球体側で書き換える経路。
esp_err_t SoloWebServer::onServer(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    char body[96];
    size_t len = 0;
    if (!self->readBody(req, body, sizeof(body), len)) {
        return self->sendError(req, "400 Bad Request", "invalid body");
    }
    StaticJsonDocument<128> doc;
    if (deserializeJson(doc, body, len) != DeserializationError::Ok || !doc.containsKey("enabled")) {
        return self->sendError(req, "400 Bad Request", "expected {\\\"enabled\\\":bool}");
    }
    const bool on = doc["enabled"] | false;
    if (!self->_ctl->setServerEnabled(on)) {
        return self->sendError(req, "500 Internal Server Error", "failed to save config.json");
    }
    const bool reboot = doc["reboot"] | true;
    if (reboot) {
        self->_ctl->stop();
        self->_ctl->scheduleReboot(800);
    }
    snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"enabled\":%s,\"reboot_in_ms\":%d}",
             on ? "true" : "false", reboot ? 800 : 0);
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

// 本体名と P2P 接続先: {"num":1..254, "ssid", "password", "broker"} (指定したキーだけ反映、空文字は変えない)。
// num → id "sphereNNN" / static_ip = broker の上 3 桁 + NNN (ID の数字 = IP の末尾)。保存後に再起動して反映。
esp_err_t SoloWebServer::onIdentity(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    char body[256];
    size_t len = 0;
    if (!self->readBody(req, body, sizeof(body), len)) {
        return self->sendError(req, "400 Bad Request", "invalid body");
    }
    StaticJsonDocument<384> doc;
    if (deserializeJson(doc, (const char*)body, len) != DeserializationError::Ok) {
        return self->sendError(req, "400 Bad Request", "invalid json");
    }
    String why;
    if (!self->_config->setIdentity(doc["num"] | 0, doc["ssid"] | "", doc["password"] | "", doc["broker"] | "", why)) {
        // 失敗時は doc を途中まで書き換えている可能性があるので保存せず、読み直して元に戻す
        self->_config->loadConfig();
        return self->sendError(req, "400 Bad Request", why.c_str());
    }
    if (!self->_config->saveConfig()) {
        return self->sendError(req, "500 Internal Server Error", "failed to save config.json");
    }
    const String id = self->_config->getSphereID();
    const String ip = self->_config->getSphereIP();
    Serial.printf("[SoloWeb] identity saved: %s / %s, P2P %s. rebooting\n", id.c_str(), ip.c_str(),
                  self->_config->getWiFiSSID().c_str());
    self->_ctl->stop();
    self->_ctl->scheduleReboot(1000);
    snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"id\":\"%s\",\"static_ip\":\"%s\",\"reboot\":true}",
             id.c_str(), ip.c_str());
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

// 省電力: {"ap":bool, "ap_idle_min":0..1440, "modem_sleep":bool} (指定したキーだけ反映)。
// "ap":false は応答を返してから AP を止める (この UI の接続も切れる。再開は本体ボタン)。
esp_err_t SoloWebServer::onPower(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    char body[128];
    size_t len = 0;
    if (!self->readBody(req, body, sizeof(body), len)) {
        return self->sendError(req, "400 Bad Request", "invalid body");
    }
    StaticJsonDocument<192> doc;
    if (deserializeJson(doc, body, len) != DeserializationError::Ok) {
        return self->sendError(req, "400 Bad Request", "invalid json");
    }
    if (doc.containsKey("ap_idle_min")) {
        const int m = doc["ap_idle_min"] | 0;
        if (m < 0 || m > 1440) {
            return self->sendError(req, "400 Bad Request", "ap_idle_min must be 0..1440");
        }
        self->_ctl->setApIdleMinutes((uint16_t)m);
    }
    if (doc.containsKey("modem_sleep")) {
        self->_ctl->setModemSleep(doc["modem_sleep"] | false);
    }
    if (doc.containsKey("ap")) {
        self->_ctl->requestAp(doc["ap"] | true);
    }
    if (doc["off"] | false) {
        self->_ctl->requestPowerOff();   // 応答を返してから loop で FW-3 の手順を実行
    }
    snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true}");
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

// 診断: {"beep":true} = ブザーで起動音、{"i2c_scan":true} = I2C の全アドレスを調べる
esp_err_t SoloWebServer::onDiag(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    char body[96];
    size_t len = 0;
    if (!self->readBody(req, body, sizeof(body), len)) {
        return self->sendError(req, "400 Bad Request", "invalid body");
    }
    StaticJsonDocument<128> doc;
    if (deserializeJson(doc, body, len) != DeserializationError::Ok) {
        return self->sendError(req, "400 Bad Request", "invalid json");
    }
    if (doc["beep"] | false) {
        const bool ok = self->_ctl->testBuzzer();
        snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":%s}", ok ? "true" : "false");
        return self->sendJson(req, "200 OK", self->_jsonBuf);
    }
    if (doc["i2c_scan"] | false) {
        if (!self->_ctl->battery()) return self->sendError(req, "503 Service Unavailable", "no gauge");
        char found[96];
        const uint32_t t0 = millis();
        const int n = self->_ctl->battery()->scanBus(found, sizeof(found));
        snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"count\":%d,\"found\":\"%s\",\"ms\":%lu}",
                 n, found, (unsigned long)(millis() - t0));
        return self->sendJson(req, "200 OK", self->_jsonBuf);
    }
    if (doc["charger"] | false) {
        // 充電 IC BQ25792 (0x6B) のレジスタ 0x00〜0x48 を 16 進でそのまま返す (解読は PC 側)。
        // 0x22〜0x27 (フラグ) は読むと消える。"adc":true なら先に ADC を連続変換で有効にする (REG2E = 0x80)
        if (!self->_ctl->battery()) return self->sendError(req, "503 Service Unavailable", "no i2c");
        constexpr uint8_t kChgAddr = 0x6B;
        constexpr size_t kChgRegs = 0x49;
        if (doc["adc"] | false) {
            if (!self->_ctl->battery()->writeReg(kChgAddr, 0x2E, 0x80)) {
                return self->sendError(req, "502 Bad Gateway", "charger adc write failed");
            }
            delay(300);   // 1 巡の変換を待つ
        }
        uint8_t regs[kChgRegs];
        if (!self->_ctl->battery()->readRegs(kChgAddr, 0x00, regs, kChgRegs)) {
            return self->sendError(req, "502 Bad Gateway", "charger read failed");
        }
        int n = snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"regs\":\"");
        for (size_t k = 0; k < kChgRegs; k++) n += snprintf(self->_jsonBuf + n, sizeof(self->_jsonBuf) - n, "%02X", regs[k]);
        snprintf(self->_jsonBuf + n, sizeof(self->_jsonBuf) - n, "\"}");
        return self->sendJson(req, "200 OK", self->_jsonBuf);
    }
    if (doc["gauge"] | false) {
        // 残量計 BQ28Z620 の MAC (保護・FET・充電の状態、セル電圧) を 16 進でそのまま返す (解読は PC 側)。
        // 0x50 SafetyAlert / 0x51 SafetyStatus / 0x53 PFStatus / 0x54 OperationStatus / 0x55 ChargingStatus /
        // 0x56 GaugingStatus / 0x57 ManufacturingStatus / 0x71 DAStatus1。読めなかったものは ""
        if (!self->_ctl->battery()) return self->sendError(req, "503 Service Unavailable", "no gauge");
        static const uint16_t kSubs[] = {0x0050, 0x0051, 0x0053, 0x0054, 0x0055, 0x0056, 0x0057, 0x0071};
        int n = snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true");
        for (uint16_t sub : kSubs) {
            uint8_t d[32];
            const int len = self->_ctl->battery()->macRead(sub, d);
            n += snprintf(self->_jsonBuf + n, sizeof(self->_jsonBuf) - n, ",\"%04X\":\"", sub);
            for (int k = 0; k < len; k++) n += snprintf(self->_jsonBuf + n, sizeof(self->_jsonBuf) - n, "%02X", d[k]);
            n += snprintf(self->_jsonBuf + n, sizeof(self->_jsonBuf) - n, "\"");
        }
        snprintf(self->_jsonBuf + n, sizeof(self->_jsonBuf) - n, "}");
        return self->sendJson(req, "200 OK", self->_jsonBuf);
    }
    if (doc.containsKey("chg_write")) {
        // {"chg_write":"14","data":"36"} = 充電 IC (0x6B) のレジスタに 1 バイト書く (診断用。電源を入れ直すと初期値に戻る)
        if (!self->_ctl->battery()) return self->sendError(req, "503 Service Unavailable", "no i2c");
        const uint8_t reg = (uint8_t)strtoul(doc["chg_write"] | "", nullptr, 16);
        const uint8_t val = (uint8_t)strtoul(doc["data"] | "", nullptr, 16);
        if (reg > 0x48) return self->sendError(req, "400 Bad Request", "bad reg");
        uint8_t back = 0;
        if (!self->_ctl->battery()->writeReg(0x6B, reg, val) || !self->_ctl->battery()->readRegs(0x6B, reg, &back, 1)) {
            return self->sendError(req, "502 Bad Gateway", "charger write failed");
        }
        snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"reg\":\"%02X\",\"value\":\"%02X\"}", reg, back);
        return self->sendJson(req, "200 OK", self->_jsonBuf);
    }
    if (doc.containsKey("mac_cmd")) {
        // {"mac_cmd":"0021"} = データのない MAC コマンドを残量計に送る (0x0021 Gauging = 残量計算の ON/OFF など)
        if (!self->_ctl->battery()) return self->sendError(req, "503 Service Unavailable", "no gauge");
        const uint16_t sub = (uint16_t)strtoul(doc["mac_cmd"] | "", nullptr, 16);
        if (!self->_ctl->battery()->macCommand(sub)) return self->sendError(req, "502 Bad Gateway", "mac command failed");
        snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"sub\":\"%04X\"}", sub);
        return self->sendJson(req, "200 OK", self->_jsonBuf);
    }
    if (doc.containsKey("mac") || doc.containsKey("df_write")) {
        // {"mac":"4006"} = MAC サブコマンド / データフラッシュ番地を読んで 16 進で返す。
        // {"df_write":"4006","data":"<16 進>"} = データフラッシュに書き、同じ番地を読み直して返す (校正用)
        if (!self->_ctl->battery()) return self->sendError(req, "503 Service Unavailable", "no gauge");
        BatteryGauge* g = self->_ctl->battery();
        const bool write = doc.containsKey("df_write");
        const uint16_t sub = (uint16_t)strtoul(doc[write ? "df_write" : "mac"] | "", nullptr, 16);
        if (write) {
            const char* hex = doc["data"] | "";
            const size_t hl = strlen(hex);
            uint8_t data[32];
            if (hl == 0 || hl % 2 || hl / 2 > sizeof(data)) return self->sendError(req, "400 Bad Request", "bad data");
            for (size_t k = 0; k < hl / 2; k++) {
                char b[3] = {hex[2 * k], hex[2 * k + 1], 0};
                data[k] = (uint8_t)strtoul(b, nullptr, 16);
            }
            if (!g->dfWrite(sub, data, hl / 2)) return self->sendError(req, "502 Bad Gateway", "df write failed");
            delay(100);   // 書き込みの完了を待つ
        }
        uint8_t d[32];
        const int len = g->macRead(sub, d);
        if (len < 0) return self->sendError(req, "502 Bad Gateway", "mac read failed");
        int n = snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"sub\":\"%04X\",\"data\":\"", sub);
        for (int k = 0; k < len; k++) n += snprintf(self->_jsonBuf + n, sizeof(self->_jsonBuf) - n, "%02X", d[k]);
        snprintf(self->_jsonBuf + n, sizeof(self->_jsonBuf) - n, "\"}");
        return self->sendJson(req, "200 OK", self->_jsonBuf);
    }
    return self->sendError(req, "400 Bad Request", "expected beep, i2c_scan, charger, gauge, mac or df_write");
}

// ---------------------------------------------------------------------------
// LED レイアウト CSV (config.json の paths.layout)。GET = ダウンロード、POST = 差し替え。
// POST は本文 (CSV そのもの) を検証してから一時ファイルに書き、元のファイルを .bak に退避して
// 置き換え、再起動して反映する。検証: ヘッダ FaceID,strip,strip_num,x,y,z、行数 = kMaxLeds
// 〜 kMaxLayoutLeds (極 LED を含めるとき。801 行目 = 北極、802 行目 = 南極、strip kNorthStrip / strip_num 0, 1)、
// 各ストリップ kLedsPerStrip 個 (行順)、座標が単位球上 (|r| = 0.9〜1.1)。
// ---------------------------------------------------------------------------
esp_err_t SoloWebServer::onLayoutGet(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    const String path = self->_config->getLayoutPath();
    fs::File f = LittleFS.open(path.c_str(), "r");
    if (!f) return self->sendError(req, "404 Not Found", "layout file not found");
    httpd_resp_set_type(req, "text/csv");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"layout.csv\"");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char buf[1024];
    size_t n;
    while ((n = f.read((uint8_t*)buf, sizeof(buf))) > 0) {
        if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) { f.close(); return ESP_FAIL; }
    }
    f.close();
    return httpd_resp_send_chunk(req, nullptr, 0);
}

static bool validateLayoutCsv(char* text, size_t len, char* why, size_t whyCap) {
    (void)len;
    char* save = nullptr;
    char* line = strtok_r(text, "\n", &save);
    if (!line || strncmp(line, "FaceID,strip,strip_num,x,y,z", 28) != 0) {
        snprintf(why, whyCap, "header must be FaceID,strip,strip_num,x,y,z");
        return false;
    }
    int rows = 0;
    while ((line = strtok_r(nullptr, "\n", &save)) != nullptr) {
        size_t l = strlen(line);
        if (l && line[l - 1] == '\r') line[--l] = '\0';
        if (l == 0) continue;
        int face, strip, num;
        float x, y, z;
        if (sscanf(line, "%d,%d,%d,%f,%f,%f", &face, &strip, &num, &x, &y, &z) != 6) {
            snprintf(why, whyCap, "row %d: expected 6 values", rows + 1);
            return false;
        }
        const bool poleRow = (rows >= (int)kNorthLedIndex);
        const int wantStrip = poleRow ? kNorthStrip : rows / kLedsPerStrip;
        const int wantNum = poleRow ? rows - (int)kNorthLedIndex : rows % kLedsPerStrip;
        if (strip != wantStrip || num != wantNum) {
            snprintf(why, whyCap, "row %d: strip/strip_num must be %d/%d (got %d/%d)", rows + 1, wantStrip,
                     wantNum, strip, num);
            return false;
        }
        const float r2 = x * x + y * y + z * z;
        if (r2 < 0.81f || r2 > 1.21f) {
            snprintf(why, whyCap, "row %d: |xyz| must be about 1", rows + 1);
            return false;
        }
        rows++;
        if (rows > (int)kMaxLayoutLeds) break;
    }
    if (rows < (int)kMaxLeds || rows > (int)kMaxLayoutLeds) {
        snprintf(why, whyCap, "need %u to %u rows (got %d)", (unsigned)kMaxLeds, (unsigned)kMaxLayoutLeds, rows);
        return false;
    }
    return true;
}

esp_err_t SoloWebServer::onLayoutPost(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    constexpr size_t kMaxCsv = 96 * 1024;
    const size_t len = req->content_len;
    if (len == 0 || len > kMaxCsv) return self->sendError(req, "400 Bad Request", "csv size must be 1..96KB");
    char* buf = (char*)ps_malloc(len + 1);
    char* work = (char*)ps_malloc(len + 1);
    if (!buf || !work) {
        free(buf); free(work);
        return self->sendError(req, "500 Internal Server Error", "out of memory");
    }
    size_t got = 0;
    while (got < len) {
        const int r = httpd_req_recv(req, buf + got, len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (r <= 0) { free(buf); free(work); return self->sendError(req, "400 Bad Request", "receive failed"); }
        got += (size_t)r;
    }
    buf[len] = '\0';
    memcpy(work, buf, len + 1);   // strtok_r が壊すので検証は複製で行う
    char why[96];
    if (!validateLayoutCsv(work, len, why, sizeof(why))) {
        free(buf); free(work);
        return self->sendError(req, "400 Bad Request", why);
    }
    free(work);

    const String path = self->_config->getLayoutPath();
    const String tmp = path + ".tmp";
    const String bak = path + ".bak";
    fs::File f = LittleFS.open(tmp.c_str(), "w");
    const size_t wrote = f ? f.write((const uint8_t*)buf, len) : 0;
    if (f) f.close();
    free(buf);
    if (wrote != len) {
        LittleFS.remove(tmp.c_str());
        return self->sendError(req, "507 Insufficient Storage", "write failed");
    }
    if (LittleFS.exists(bak.c_str())) LittleFS.remove(bak.c_str());
    if (LittleFS.exists(path.c_str())) LittleFS.rename(path.c_str(), bak.c_str());
    if (!LittleFS.rename(tmp.c_str(), path.c_str())) {
        LittleFS.rename(bak.c_str(), path.c_str());   // 元に戻す
        return self->sendError(req, "500 Internal Server Error", "rename failed");
    }
    self->refreshFsUsage();
    Serial.printf("[SoloWeb] layout replaced: %s (%u bytes, backup %s). rebooting\n", path.c_str(), (unsigned)len,
                  bak.c_str());
    self->_ctl->scheduleReboot(1000);
    snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"bytes\":%u,\"path\":\"%s\",\"reboot\":true}",
             (unsigned)len, path.c_str());
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

// ---------------------------------------------------------------------------
// config.json (LittleFS)。GET = ダウンロード、POST = 差し替え。OTA では LittleFS を更新できないため、
// 組み立て済みの球体で ID / 固定 IP (spheres[]) などを変える経路。POST は JSON として読めて、
// system・spheres[] (配列) を持ち、ConfigManager の 8 KB に収まることを確かめてから一時ファイルに書き、
// 元のファイルを .bak に退避して置き換え、再起動して反映する。
// ---------------------------------------------------------------------------
esp_err_t SoloWebServer::onConfigGet(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    // ?bak=1 で直前の差し替えで退避した /config.json.bak を返す (戻すときは POST し直す)
    char q[16] = "";
    bool bak = false;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        char v[4];
        bak = httpd_query_key_value(q, "bak", v, sizeof(v)) == ESP_OK && v[0] == '1';
    }
    fs::File f = LittleFS.open(bak ? "/config.json.bak" : "/config.json", "r");
    if (!f) return self->sendError(req, "404 Not Found", bak ? "config.json.bak not found" : "config.json not found");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char buf[1024];
    size_t n;
    while ((n = f.read((uint8_t*)buf, sizeof(buf))) > 0) {
        if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) { f.close(); return ESP_FAIL; }
    }
    f.close();
    return httpd_resp_send_chunk(req, nullptr, 0);
}

esp_err_t SoloWebServer::onConfigPost(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    constexpr size_t kMaxConfig = 16 * 1024;
    const size_t len = req->content_len;
    if (len == 0 || len > kMaxConfig) return self->sendError(req, "400 Bad Request", "config size must be 1..16KB");
    char* buf = (char*)ps_malloc(len + 1);
    if (!buf) return self->sendError(req, "500 Internal Server Error", "out of memory");
    size_t got = 0;
    while (got < len) {
        const int r = httpd_req_recv(req, buf + got, len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (r <= 0) { free(buf); return self->sendError(req, "400 Bad Request", "receive failed"); }
        got += (size_t)r;
    }
    buf[len] = '\0';
    {
        DynamicJsonDocument check(8192);   // ConfigManager::doc と同じ容量で読めること
        // const char* で渡して ArduinoJson にコピーさせる (char* だと buf をその場で書き換えるため、
        // そのまま保存すると引用符や数値が消えた壊れたファイルになる)
        const DeserializationError e = deserializeJson(check, (const char*)buf, len);
        if (e != DeserializationError::Ok) {
            free(buf);
            char why[64];
            snprintf(why, sizeof(why), "invalid json: %s", e.c_str());
            return self->sendError(req, "400 Bad Request", why);
        }
        if (!check["system"].is<JsonObject>() || !check["spheres"].is<JsonArray>()) {
            free(buf);
            return self->sendError(req, "400 Bad Request", "config must have system{} and spheres[]");
        }
    }

    const char* path = "/config.json";
    const char* tmp = "/config.json.tmp";
    const char* bak = "/config.json.bak";
    fs::File f = LittleFS.open(tmp, "w");
    const size_t wrote = f ? f.write((const uint8_t*)buf, len) : 0;
    if (f) f.close();
    free(buf);
    if (wrote != len) {
        LittleFS.remove(tmp);
        return self->sendError(req, "507 Insufficient Storage", "write failed");
    }
    if (LittleFS.exists(bak)) LittleFS.remove(bak);
    if (LittleFS.exists(path)) LittleFS.rename(path, bak);
    if (!LittleFS.rename(tmp, path)) {
        LittleFS.rename(bak, path);   // 元に戻す
        return self->sendError(req, "500 Internal Server Error", "rename failed");
    }
    self->refreshFsUsage();
    Serial.printf("[SoloWeb] config replaced (%u bytes, backup %s). rebooting\n", (unsigned)len, bak);
    self->_ctl->stop();
    self->_ctl->scheduleReboot(1000);
    snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"bytes\":%u,\"reboot\":true}", (unsigned)len);
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

esp_err_t SoloWebServer::onWifi(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    char body[192];
    size_t len = 0;
    if (!self->readBody(req, body, sizeof(body), len)) {
        return self->sendError(req, "400 Bad Request", "invalid body");
    }
    StaticJsonDocument<256> doc;
    if (deserializeJson(doc, body, len) != DeserializationError::Ok) {
        return self->sendError(req, "400 Bad Request", "expected json {ssid, password}");
    }
    const char* ssid = doc["ssid"] | "";
    const char* pass = doc["password"] | "";
    if (strlen(ssid) > 32 || strlen(pass) > 63) {
        return self->sendError(req, "400 Bad Request", "ssid/password too long");
    }
    // 空 SSID = 無効化。反映は次回起動から (稼働中に mode を変えると AP が落ちるため)
    if (!NetworkManager::saveStaCredentials(String(ssid), String(pass))) {
        return self->sendError(req, "500 Internal Server Error", "failed to save credentials");
    }
    snprintf(self->_jsonBuf, sizeof(self->_jsonBuf),
             "{\"ok\":true,\"ssid\":\"%s\",\"note\":\"reboot to apply\"}", ssid);
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

esp_err_t SoloWebServer::onLed(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    char body[160];
    size_t len = 0;
    if (!self->readBody(req, body, sizeof(body), len)) {
        return self->sendError(req, "400 Bad Request", "invalid body");
    }
    StaticJsonDocument<192> doc;
    if (deserializeJson(doc, body, len) != DeserializationError::Ok) {
        return self->sendError(req, "400 Bad Request", "invalid json");
    }

    // 指定されたキーだけを反映する (mode / pattern / width / axis はそれぞれ独立)。
    // 実際の適用は DeviceController (MQTT の led コマンドと同じ経路)。
    DeviceController& ctl = *self->_ctl;
    if (doc.containsKey("pattern") || doc.containsKey("width")) {
        const char* pat = doc["pattern"] | ctl.testPatternName();
        const int w = doc["width"] | (int)ctl.testWidth();
        if (w < 1 || w > 60) {
            return self->sendError(req, "400 Bad Request", "width out of range (1-60)");
        }
        if (!ctl.setTestPattern(pat, w)) {
            return self->sendError(req, "400 Bad Request", "pattern must be strip or chase");
        }
    }
    if (doc.containsKey("mode")) {
        DeviceController::LedMode m;
        if (!DeviceController::parseLedMode(doc["mode"] | "", m)) {
            return self->sendError(req, "400 Bad Request", "mode must be sphere, test, off or pixels");
        }
        ctl.setLedMode(m);
    }
    if (doc.containsKey("axis")) {
        ctl.setAxisIndicator(doc["axis"] | false);
    }
    if (doc.containsKey("power")) {
        ctl.setLedPower(doc["power"] | true);
    }
    if (doc.containsKey("north")) {
        if (!ctl.setNorthMode(doc["north"] | "")) {
            return self->sendError(req, "400 Bad Request", "north must be sphere, rainbow or off");
        }
    }

    snprintf(self->_jsonBuf, sizeof(self->_jsonBuf),
             "{\"ok\":true,\"mode\":\"%s\",\"pattern\":\"%s\",\"width\":%u,\"axis\":%s}",
             ctl.ledModeName(), ctl.testPatternName(), (unsigned)ctl.testWidth(),
             ctl.axisIndicator() ? "true" : "false");
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

// IMU 診断 (GET): カウンタ・キャリブレーション・設定。?dump=1 で imu_dump の生サンプル
// (12B/サンプル hex、8 サンプル/行) を溜まっている分だけ返す。
esp_err_t SoloWebServer::onImuGet(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (!self->_imu || !self->_imu->isInitialized()) {
        return httpd_resp_send(req, "{\"ok\":false,\"error\":\"imu not initialized\"}", HTTPD_RESP_USE_STRLEN);
    }
    IMUManager& imu = *self->_imu;
    uint8_t cs = 0, cg = 0, ca = 0, cm = 0;
    imu.getCalibration(cs, cg, ca, cm);
    float w = 0, x = 0, y = 0, z = 0;
    imu.getQuaternion(w, x, y, z);
    int len = snprintf(self->_jsonBuf, sizeof(self->_jsonBuf),
        "{\"ok\":true,\"now\":%lu,\"i2c_khz\":%lu,\"word_read\":%s,\"aux\":%s,\"smooth\":%u,\"mode\":%u,"
        "\"cal\":\"%u%u%u%u\",\"quat\":[%.4f,%.4f,%.4f,%.4f],\"seq\":%lu,"
        "\"reads\":%u,\"fails\":%u,\"discards\":%u,\"zero\":%u,\"partial\":%u,\"straddle\":%u,"
        "\"upd_us\":%u,\"upd_us_max\":%u,\"cycle_us\":%u,\"quat_us\":%u,\"timing_samples\":%u,\"task_running\":%s",
        (unsigned long)millis(), (unsigned long)(imu.i2cClock() / 1000), imu.wordRead() ? "true" : "false",
        imu.auxReads() ? "true" : "false", (unsigned)imu.smoothFrames(), (unsigned)imu.getOperationMode(),
        cs, cg, ca, cm, w, x, y, z, (unsigned long)imu.quatSeq(),
        (unsigned)imu.debugReadTotal(), (unsigned)imu.debugReadFails(), (unsigned)imu.debugDiscards(),
        (unsigned)imu.debugZeroReads(), (unsigned)imu.debugPartialReads(), (unsigned)imu.debugStraddles(),
        (unsigned)imu.debugUpdateUsAvg(), (unsigned)imu.debugUpdateUsMax(),
        (unsigned)imu.debugCycleUsAvg(), (unsigned)imu.debugQuatUsAvg(),
        (unsigned)imu.debugTimingSamples(), imu.debugTaskRunning() ? "true" : "false");
    httpd_resp_send_chunk(req, self->_jsonBuf, len);
    char q[16];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK && strstr(q, "dump=1")) {
        httpd_resp_send_chunk(req, ",\"dump\":[", HTTPD_RESP_USE_STRLEN);
        static char hex[200];
        uint16_t idx0 = 0;
        for (int k = 0; k < 250 && imu.takeRawDumpLine(hex, sizeof(hex), idx0); k++) {
            len = snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "%s[%u,\"%s\"]", k ? "," : "", (unsigned)idx0, hex);
            httpd_resp_send_chunk(req, self->_jsonBuf, len);
        }
        httpd_resp_send_chunk(req, "]", 1);
    }
    httpd_resp_send_chunk(req, "}", 1);
    return httpd_resp_send_chunk(req, nullptr, 0);
}

// IMU 操作 (POST): {"smooth_frames":1..50} {"reset":true} {"i2c_khz":50..400}
//                  {"aux":bool} {"word_read":bool} {"dump":N (<=2000 サンプルを PSRAM に記録)}
esp_err_t SoloWebServer::onImuPost(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    if (!self->_imu || !self->_imu->isInitialized()) {
        return self->sendError(req, "409 Conflict", "imu not initialized");
    }
    char body[160];
    size_t len = 0;
    if (!self->readBody(req, body, sizeof(body), len)) {
        return self->sendError(req, "400 Bad Request", "invalid body");
    }
    StaticJsonDocument<192> doc;
    if (deserializeJson(doc, body, len) != DeserializationError::Ok) {
        return self->sendError(req, "400 Bad Request", "invalid json");
    }
    IMUManager& imu = *self->_imu;
    DeviceController& ctl = *self->_ctl;
    if (doc.containsKey("smooth_frames") && !ctl.setImuSmooth(doc["smooth_frames"] | 1)) {
        return self->sendError(req, "400 Bad Request", "smooth_frames out of range");
    }
    if (doc.containsKey("i2c_khz") && !ctl.setImuI2cKhz(doc["i2c_khz"] | 100)) {
        return self->sendError(req, "400 Bad Request", "i2c_khz out of range (50-400)");
    }
    if (doc.containsKey("aux")) ctl.setImuAux(doc["aux"] | true);
    if (doc.containsKey("word_read")) ctl.setImuWordRead(doc["word_read"] | true);
    if (doc.containsKey("reset") && (doc["reset"] | false)) ctl.imuReset();
    if (doc.containsKey("reset_timing") && (doc["reset_timing"] | false)) ctl.imuResetTiming();
    if (doc.containsKey("dump") && !ctl.imuDump(doc["dump"] | 0)) {
        return self->sendError(req, "400 Bad Request", "dump must be 1-2000 (or PSRAM alloc failed)");
    }
    snprintf(self->_jsonBuf, sizeof(self->_jsonBuf),
             "{\"ok\":true,\"smooth\":%u,\"i2c_khz\":%lu,\"aux\":%s,\"word_read\":%s}",
             (unsigned)imu.smoothFrames(), (unsigned long)(imu.i2cClock() / 1000),
             imu.auxReads() ? "true" : "false", imu.wordRead() ? "true" : "false");
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

esp_err_t SoloWebServer::onBrightness(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    char body[128];
    size_t len = 0;
    if (!self->readBody(req, body, sizeof(body), len)) {
        return self->sendError(req, "400 Bad Request", "invalid body");
    }
    StaticJsonDocument<128> doc;
    if (deserializeJson(doc, body, len) != DeserializationError::Ok || !doc.containsKey("value")) {
        return self->sendError(req, "400 Bad Request", "expected {\\\"value\\\":0-100}");
    }
    int v = doc["value"] | -1;
    if (v < 0 || v > 100) {
        return self->sendError(req, "400 Bad Request", "value out of range (0-100)");
    }
    self->_ctl->setBrightnessPct((uint8_t)v);
    snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"brightness\":%d}", v);
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

esp_err_t SoloWebServer::onUpload(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    return self->doUpload(req);
}

esp_err_t SoloWebServer::doUpload(httpd_req_t* req) {
    const size_t len = req->content_len;
    if (len == 0) {
        return sendError(req, "400 Bad Request", "empty body");
    }

    size_t fsFree = 0, existing = 0;
    refreshFsUsage();   // ここは実値が要る (書き込む直前)
    const size_t maxUpload = maxUploadBytes(fsFree, existing);
    if (len > maxUpload) {
        snprintf(_jsonBuf, sizeof(_jsonBuf),
                 "{\"ok\":false,\"error\":\"insufficient storage\",\"content_length\":%u,\"max_upload\":%u,\"free\":%u}",
                 (unsigned)len, (unsigned)maxUpload, (unsigned)fsFree);
        return sendJson(req, "507 Insufficient Storage", _jsonBuf);
    }
    // 一時ファイル + 既存動画 の二重保持ができない場合だけ、先に既存動画を消す
    const bool deleteFirst = (len + kFsMargin > fsFree);

    if (!_player->beginUpload()) {
        return sendError(req, "409 Conflict", "upload already in progress");
    }

    const String videoPath = _player->videoPath();
    if (deleteFirst && LittleFS.exists(videoPath.c_str())) {
        Serial.println("[SoloWeb] Removing current video to make room for upload");
        LittleFS.remove(videoPath.c_str());
    }
    if (LittleFS.exists(kTmpPath)) {
        LittleFS.remove(kTmpPath);
    }

    const char* err = nullptr;
    size_t received = 0;
    {
        fs::File f = LittleFS.open(kTmpPath, "w");
        if (!f) {
            err = "failed to create temp file";
        } else {
            size_t remaining = len;
            int timeouts = 0;
            while (remaining > 0) {
                const size_t want = remaining < kRxBufSize ? remaining : kRxBufSize;
                const int r = httpd_req_recv(req, (char*)_rxBuf, want);
                if (r == HTTPD_SOCK_ERR_TIMEOUT) {
                    if (++timeouts > kRecvTimeoutRetries) {
                        err = "receive timeout";
                        break;
                    }
                    continue;
                }
                if (r <= 0) {
                    err = "connection lost during upload";
                    break;
                }
                timeouts = 0;
                if (f.write(_rxBuf, (size_t)r) != (size_t)r) {
                    err = "write failed (storage full?)";
                    break;
                }
                remaining -= (size_t)r;
                received += (size_t)r;
            }
            f.close();
        }
    }

    MjpegInfo info;
    if (!err) {
        const char* verr = nullptr;
        if (!_player->validateFile(kTmpPath, info, &verr)) {
            err = verr ? verr : "invalid video";
        }
    }
    if (!err) {
        if (LittleFS.exists(videoPath.c_str())) {
            LittleFS.remove(videoPath.c_str());
        }
        if (!LittleFS.rename(kTmpPath, videoPath.c_str())) {
            err = "failed to install video";
        }
    }

    if (err) {
        LittleFS.remove(kTmpPath);
        _uploadFailures++;
        _player->endUpload();  // 旧動画が残っていればそれを再生、無ければ no_video
        refreshFsUsage();
        Serial.printf("[SoloWeb] Upload failed: %s (received %u/%u bytes)\n", err, (unsigned)received, (unsigned)len);
        snprintf(_jsonBuf, sizeof(_jsonBuf),
                 "{\"ok\":false,\"error\":\"%s\",\"received\":%u,\"expected\":%u,\"replaced_before_upload\":%s,"
                 "\"got_width\":%u,\"got_height\":%u,\"state\":\"%s\"}",
                 err, (unsigned)received, (unsigned)len, deleteFirst ? "true" : "false",
                 (unsigned)info.width, (unsigned)info.height, _player->stateName());
        sendJson(req, "400 Bad Request", _jsonBuf);
        // 受信途中で切れた場合は本文が残っているので接続を閉じさせる
        return (received == len) ? ESP_OK : ESP_FAIL;
    }

    _uploads++;
    _player->endUpload();  // 新しい動画を先頭から再生 (PSRAM への読み込み込みで数秒かかる)
    refreshFsUsage();
    Serial.printf("[SoloWeb] Upload ok: %u frames, %u bytes, max frame %u\n",
                  (unsigned)info.frames, (unsigned)info.fileBytes, (unsigned)info.maxFrameBytes);
    snprintf(_jsonBuf, sizeof(_jsonBuf),
             "{\"ok\":true,\"frames\":%u,\"bytes\":%u,\"max_frame_bytes\":%u,\"duration_s\":%.1f,"
             "\"replaced_before_upload\":%s,\"state\":\"%s\"}",
             (unsigned)info.frames, (unsigned)info.fileBytes, (unsigned)info.maxFrameBytes,
             (float)info.frames / (float)kSoloFps, deleteFirst ? "true" : "false", _player->stateName());
    return sendJson(req, "200 OK", _jsonBuf);
}

esp_err_t SoloWebServer::onDelete(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    if (!self->_player->beginUpload()) {
        return self->sendError(req, "409 Conflict", "upload in progress");
    }
    const String path = self->_player->videoPath();
    bool removed = false;
    if (LittleFS.exists(path.c_str())) {
        removed = LittleFS.remove(path.c_str());
    }
    self->_player->endUpload();
    self->refreshFsUsage();
    snprintf(self->_jsonBuf, sizeof(self->_jsonBuf), "{\"ok\":true,\"removed\":%s,\"state\":\"%s\"}",
             removed ? "true" : "false", self->_player->stateName());
    return self->sendJson(req, "200 OK", self->_jsonBuf);
}

esp_err_t SoloWebServer::onReboot(httpd_req_t* req) {
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    self->_ctl->stop();
    self->_ctl->scheduleReboot(500);
    return self->sendJson(req, "200 OK", "{\"ok\":true,\"reboot_in_ms\":500}");
}

esp_err_t SoloWebServer::onNotFound(httpd_req_t* req, httpd_err_code_t) {
    if (strncmp(req->uri, "/api/", 5) == 0) {
        httpd_resp_set_status(req, "404 Not Found");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_send(req, "{\"ok\":false,\"error\":\"not found\"}", HTTPD_RESP_USE_STRLEN);
    }
    // キャプティブポータル検出プローブ (iOS/macOS: /hotspot-detect.html,
    // Android: /generate_204, Windows: /connecttest.txt など)。
    //   captive_portal = false (既定): 期待どおりの応答を返し「ログイン」画面を開かせない。
    //     iOS の CNA はファイル選択ダイアログが出ず動画をアップロードできないため、
    //     最初から Safari で開いてもらう (利用者が URL を自分で開く)。
    //   captive_portal = true: 応答せずリダイレクトし、接続と同時に UI を自動表示する。
    auto* self = static_cast<SoloWebServer*>(req->user_ctx);
    const bool captive = (self && self->_config) ? self->_config->getSoloCaptivePortal() : false;
    if (!captive) {
        const char* uri = req->uri;
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        if (strcmp(uri, "/generate_204") == 0 || strcmp(uri, "/gen_204") == 0) {
            httpd_resp_set_status(req, "204 No Content");
            return httpd_resp_send(req, nullptr, 0);
        }
        if (strcmp(uri, "/hotspot-detect.html") == 0 ||
            strcmp(uri, "/library/test/success.html") == 0) {
            httpd_resp_set_type(req, "text/html");
            return httpd_resp_send(req,
                "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>",
                HTTPD_RESP_USE_STRLEN);
        }
        if (strcmp(uri, "/success.txt") == 0) {
            httpd_resp_set_type(req, "text/plain");
            return httpd_resp_send(req, "success", HTTPD_RESP_USE_STRLEN);
        }
        if (strcmp(uri, "/connecttest.txt") == 0) {
            httpd_resp_set_type(req, "text/plain");
            return httpd_resp_send(req, "Microsoft Connect Test", HTTPD_RESP_USE_STRLEN);
        }
        if (strcmp(uri, "/ncsi.txt") == 0) {
            httpd_resp_set_type(req, "text/plain");
            return httpd_resp_send(req, "Microsoft NCSI", HTTPD_RESP_USE_STRLEN);
        }
    }
    // プローブ以外の未知パス (ユーザーが何か入力した等) は UI へ誘導する
    char location[64];
    snprintf(location, sizeof(location), "http://%s/?cna=1", WiFi.softAPIP().toString().c_str());
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", location);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_send(req, "redirect", HTTPD_RESP_USE_STRLEN);
}

}  // namespace sastle
