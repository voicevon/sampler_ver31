#pragma once

static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>WST Camera V3.1 配置</title>
<style>
body{font-family:system-ui,sans-serif;max-width:520px;margin:16px auto;padding:0 12px;background:#f5f7fa;color:#222}
.card{background:#fff;border-radius:10px;padding:14px 16px;margin-bottom:12px;box-shadow:0 1px 4px rgba(0,0,0,.08)}
h2{margin:0 0 10px;font-size:16px}
label{display:block;font-size:13px;margin:8px 0 3px;color:#555}
input,select{width:100%;box-sizing:border-box;padding:7px 9px;border:1px solid #ccc;border-radius:6px;font-size:14px}
button{margin-top:10px;padding:9px 14px;border:0;border-radius:6px;background:#1677ff;color:#fff;font-size:14px;cursor:pointer}
.row{display:flex;gap:8px}
.row>div{flex:1}
.muted{font-size:12px;color:#666}
</style>
</head>
<body>
<div class="card">
  <h2>WST Camera V3.1 状态</h2>
  <div id="st" class="muted">加载中...</div>
</div>
<div class="card">
  <h2>角色与网络配置</h2>
  <div class="row">
    <div><label>角色 (role)</label>
      <select id="role"><option value="master">master (网关+TF)</option><option value="slave">slave (纯拍照)</option></select>
    </div>
    <div><label>镜头 ID (cam_id)</label><input id="cam_id"></div>
  </div>
  <div class="row">
    <div><label>站点 ID (station)</label><input id="station"></div>
    <div><label>Master 地址（留空自动发现）</label><input id="master_addr" placeholder="留空即 UDP 自动发现"></div>
  </div>
  <label>局域网 API Token（留空免密）</label><input id="api_token">
  <div class="row">
    <div><label>WiFi SSID</label><input id="ssid"></div>
    <div><label>WiFi 密码</label><input id="pass" type="password"></div>
  </div>
  <div class="row">
    <div><label>MQTT Broker (master用)</label><input id="broker"></div>
    <div><label>MQTT Port</label><input id="port" type="number"></div>
  </div>
  <div class="row">
    <div><label>MQTT 用户名</label><input id="muser"></div>
    <div><label>MQTT 密码</label><input id="mpass" type="password"></div>
  </div>
  <button onclick="saveSys()">保存系统配置</button>
</div>
<div class="card">
  <h2>相机参数</h2>
  <div class="row">
    <div><label>闪光灯预热 (秒)</label><input id="warmup" type="number" step="0.1"></div>
    <div><label>补光亮度阈值 (0-255)</label><input id="bright" type="number"></div>
  </div>
  <button onclick="saveCam()">保存相机参数</button>
</div>
<script>
async function load(){
  const s = await (await fetch('/api/status')).json();
  document.getElementById('st').innerText =
    `Role: ${s.role} | CamID: ${s.cam_id} | WiFi: ${s.wifi_connected?s.ip:'离线'} | MQTT: ${s.mqtt_connected?'在线':'离线'} | TF: ${s.tf_mounted?(s.tf_free_mb+'MB可用'):'未挂载'}`;
  const c = await (await fetch('/api/sysconfig')).json();
  ['role','cam_id','station','master_addr','api_token','ssid','pass','broker','port','muser','mpass'].forEach(k=>{
    if(document.getElementById(k)) document.getElementById(k).value = c[k] ?? '';
  });
  const w = await (await fetch('/api/warmup')).json();
  document.getElementById('warmup').value = w.warmup;
  document.getElementById('bright').value = w.bright_thresh;
}
async function saveSys(){
  const p = new URLSearchParams();
  ['role','cam_id','station','master_addr','api_token','ssid','pass','broker','port','muser','mpass'].forEach(k=>{
    p.append(k, document.getElementById(k).value);
  });
  await fetch('/api/sysconfig',{method:'POST',body:p});
  alert('已保存，若修改了角色/MQTT请重启生效');
}
async function saveCam(){
  const p = new URLSearchParams();
  p.append('warmup', document.getElementById('warmup').value);
  p.append('bright_thresh', document.getElementById('bright').value);
  await fetch('/api/warmup',{method:'POST',body:p});
  alert('相机参数已保存');
}
load();
</script>
</body>
</html>
)rawliteral";
