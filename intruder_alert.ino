
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <EEPROM.h>
#include <DNSServer.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>

#define IR_PIN     4    
#define BUZZER     14   

#define BOT_COOLDOWN_MS    30000   
#define BUZZER_DURATION_MS  3000   

#define AP_SSID         "ESP8266_Setup"
#define AP_PASSWORD     ""
#define CONNECT_TIMEOUT 15

#define EEPROM_SIZE    192
#define SSID_ADDR        0
#define PASS_ADDR       32
#define TOKEN_ADDR      96
#define CHATID_ADDR    160

ESP8266WebServer  server(80);
DNSServer         dnsServer;
WiFiClientSecure  client;
UniversalTelegramBot* bot = nullptr;

const byte DNS_PORT = 53;

String savedSSID  = "";
String savedPass  = "";
String savedToken = "";
String savedChatID= "";
bool   connected  = false;

bool     messageSent     = false;
bool     buzzerActive    = false;
uint32_t lastAlertTime   = 0;
uint32_t buzzerStartTime = 0;




void writeString(int addr, int maxLen, String val) {
  for (int i = 0; i < maxLen; i++)
    EEPROM.write(addr + i, (i < (int)val.length()) ? val[i] : 0);
}

String readString(int addr, int maxLen) {
  char buf[maxLen + 1];
  memset(buf, 0, sizeof(buf));
  for (int i = 0; i < maxLen; i++) buf[i] = EEPROM.read(addr + i);
  String s = String(buf);
  s.trim();
  return s;
}

void saveTelegramCredentials(String token, String chatid) {
  EEPROM.begin(EEPROM_SIZE);
  writeString(TOKEN_ADDR,  64, token);
  writeString(CHATID_ADDR, 32, chatid);
  EEPROM.commit();
  EEPROM.end();
  Serial.println("[EEPROM] Telegram credentials saved.");
}

void loadCredentials() {
  EEPROM.begin(EEPROM_SIZE);
  savedSSID   = readString(SSID_ADDR,   32);
  savedPass   = readString(PASS_ADDR,   64);
  savedToken  = readString(TOKEN_ADDR,  64);
  savedChatID = readString(CHATID_ADDR, 32);
  EEPROM.end();
  Serial.println("[EEPROM] Loaded Credentials from EEPROM.");
}

void clearCredentials() {
  EEPROM.begin(EEPROM_SIZE);
  for (int i = 0; i < EEPROM_SIZE; i++) EEPROM.write(i, 0);
  EEPROM.commit();
  EEPROM.end();
  Serial.println("[EEPROM] All credentials cleared.");
}




bool tryConnect(String ssid, String pass) {
  Serial.println("\n[WiFi] Connecting to: " + ssid);
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());

  int tries = 0;
  while (WiFi.status() != WL_CONNECTED && tries < CONNECT_TIMEOUT * 2) {
    delay(500);
    Serial.print(".");
    tries++;
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("[WiFi] Connected! IP: " + WiFi.localIP().toString());
    return true;
  }
  Serial.println("[WiFi] Connection failed.");
  return false;
}

void reconnectWiFi() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println(F("[WiFi] Connection lost. Reconnecting..."));
    WiFi.disconnect();
    delay(500);
    if(tryConnect(savedSSID, savedPass)) {
      client.setInsecure(); // Secure handshake restore
    }
  }
}




String buildNetworkList() {
  int n = WiFi.scanNetworks();
  String json = "[";
  for (int i = 0; i < n; i++) {
    if (i > 0) json += ",";
    int rssi = WiFi.RSSI(i);
    int sig  = (rssi >= -60) ? 4 : (rssi >= -70) ? 3 : (rssi >= -80) ? 2 : 1;
    String ssidEscaped = WiFi.SSID(i);
    ssidEscaped.replace("\"", "\\\"");
    json += "{\"ssid\":\"" + ssidEscaped + "\","
          + "\"signal\":" + String(sig) + ","
          + "\"enc\":"    + String(WiFi.encryptionType(i) != ENC_TYPE_NONE ? 1 : 0) + "}";
  }
  json += "]";
  return json;
}




String buildPage() {
  String tokenDisplay  = savedToken.length()  > 8 ? savedToken.substring(0,8)  + "..." : savedToken;
  String chatidDisplay = savedChatID.length() > 0 ? savedChatID : "";

  String html = R"rawhtml(
<!DOCTYPE html><html lang="hi">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>ESP8266 Setup</title>
<style>
  *{box-sizing:border-box;margin:0;padding:0}
  body{font-family:'Courier New',monospace;background:#0a0a0a;color:#e0e0e0;min-height:100vh;display:flex;align-items:center;justify-content:center;padding:1rem}
  .card{background:#131313;border:1px solid #222;border-radius:14px;padding:1.5rem;width:100%;max-width:420px;box-shadow:0 0 40px rgba(0,0,0,0.6)}
  .header{display:flex;align-items:center;gap:10px;margin-bottom:1.25rem;padding-bottom:1rem;border-bottom:1px solid #222}
  .led{width:10px;height:10px;border-radius:50%;background:#22c55e;box-shadow:0 0 6px #22c55e;flex-shrink:0;animation:pulse 2s infinite}
  @keyframes pulse{0%,100%{opacity:1}50%{opacity:0.5}}
  .title{font-size:14px;font-weight:bold;color:#fff;letter-spacing:0.5px}
  .subtitle{font-size:11px;color:#555;margin-top:2px}
  .tabs{display:flex;border:1px solid #222;border-radius:8px;overflow:hidden;margin-bottom:1.25rem}
  .tab{flex:1;padding:9px;text-align:center;font-size:12px;cursor:pointer;background:#131313;color:#555;border:none;font-family:inherit;transition:all 0.15s;letter-spacing:0.3px}
  .tab.active{background:#1e1e1e;color:#fff;border-bottom:2px solid #22c55e}
  .panel{display:none}.panel.active{display:block}
  .subtabs{display:flex;border:1px solid #1e1e1e;border-radius:6px;overflow:hidden;margin-bottom:10px}
  .subtab{flex:1;padding:7px;text-align:center;font-size:11px;cursor:pointer;background:#0f0f0f;color:#555;border:none;font-family:inherit;transition:all 0.15s}
  .subtab.active{background:#1a1a1a;color:#ccc}
  .subpanel{display:none}.subpanel.active{display:block}
  .net-item{display:flex;align-items:center;gap:8px;padding:9px 12px;border:1px solid #222;border-radius:8px;margin-bottom:6px;cursor:pointer;transition:background 0.1s}
  .net-item:hover,.net-item.sel{background:#1e1e1e}
  .net-name{flex:1;font-size:13px}
  .bars{font-size:11px;color:#22c55e}
  .lock{font-size:10px;color:#444}
  label{display:block;font-size:11px;color:#555;margin-bottom:4px;margin-top:8px}
  input[type=text],input[type=password]{width:100%;padding:8px 10px;background:#0d0d0d;border:1px solid #222;border-radius:8px;color:#e0e0e0;font-family:inherit;font-size:13px;margin-bottom:2px}
  input:focus{outline:none;border-color:#333}
  .hint{font-size:10px;color:#3a3a3a;margin-bottom:8px}
  .btn{width:100%;padding:10px;background:#e0e0e0;color:#000;border:none;border-radius:8px;font-family:inherit;font-size:13px;font-weight:bold;cursor:pointer;margin-top:8px;transition:opacity 0.15s;letter-spacing:0.3px}
  .btn:hover{opacity:0.85}
  .btn.sec{background:#1e1e1e;color:#aaa;border:1px solid #2a2a2a}
  .btn.tg{background:linear-gradient(135deg,#2196F3,#0d47a1);color:#fff}
  .status{padding:9px 12px;border-radius:8px;font-size:12px;margin-bottom:10px}
  .ok {background:rgba(34,197,94,0.08);border:1px solid rgba(34,197,94,0.25);color:#4ade80}
  .err{background:rgba(239,68,68,0.08);border:1px solid rgba(239,68,68,0.25);color:#f87171}
  .info{background:rgba(255,255,255,0.03);border:1px solid #1e1e1e;color:#555}
  .warn{background:rgba(234,179,8,0.08);border:1px solid rgba(234,179,8,0.25);color:#fbbf24}
  .loading{display:none;text-align:center;color:#555;font-size:11px;margin:6px 0}
  .scan-label{font-size:10px;color:#444;margin-bottom:8px;text-transform:uppercase;letter-spacing:0.5px}
  .tg-header{display:flex;align-items:center;gap:8px;margin-bottom:12px}
  .tg-icon{width:32px;height:32px;background:linear-gradient(135deg,#2196F3,#0d47a1);border-radius:50%;display:flex;align-items:center;justify-content:center;font-size:16px;flex-shrink:0}
  .tg-title{font-size:13px;color:#fff;font-weight:bold}
  .tg-sub{font-size:10px;color:#444;margin-top:2px}
  .saved-badge{display:inline-block;padding:2px 8px;background:rgba(34,197,94,0.1);border:1px solid rgba(34,197,94,0.2);border-radius:20px;font-size:10px;color:#4ade80;margin-left:6px}
  .step{display:flex;align-items:flex-start;gap:8px;padding:8px;background:#0d0d0d;border-radius:6px;margin-bottom:6px}
  .step-num{width:18px;height:18px;border-radius:50%;background:#1e1e1e;border:1px solid #333;display:flex;align-items:center;justify-content:center;font-size:10px;color:#888;flex-shrink:0;margin-top:1px}
  .step-text{font-size:11px;color:#555;line-height:1.5}
  .step-text a{color:#2196F3;text-decoration:none}
  .divider{height:1px;background:#1a1a1a;margin:12px 0}
</style>
</head>
<body>
<div class="card">
  <div class="header">
    <div class="led" id="led"></div>
    <div>
      <div class="title">&#9889; ESP8266 Setup Portal</div>
      <div class="subtitle" id="devStatus">Access Point Mode — Configure Device</div>
    </div>
  </div>

  <div class="tabs">
    <button class="tab active" onclick="mainTab('wifi')">&#128246; WiFi</button>
    <button class="tab"        onclick="mainTab('telegram')">&#128172; Telegram</button>
  </div>

  <div id="panel-wifi" class="panel active">
    <div class="subtabs">
      <button class="subtab active" onclick="subTab('scan')">Scan</button>
      <button class="subtab"        onclick="subTab('manual')">Manual</button>
    </div>

    <div id="subpanel-scan" class="subpanel active">
      <div class="scan-label">Nearby Networks</div>
      <div id="netList"><div class="status info">Scanning...</div></div>
      <div id="scanForm" style="display:none;margin-top:10px">
        <label>SSID</label>
        <input type="text" id="selSSID" readonly>
        <label>Password</label>
        <input type="password" id="selPass" placeholder="Password enter karo">
        <div class="loading" id="scanLoad">Connecting...</div>
        <button class="btn" onclick="doConnect('selSSID','selPass','scanLoad')">Connect</button>
      </div>
    </div>

    <div id="subpanel-manual" class="subpanel">
      <label>SSID (Network Name)</label>
      <input type="text" id="manSSID" placeholder="Apna WiFi naam">
      <label>Password</label>
      <input type="password" id="manPass" placeholder="Password">
      <div class="loading" id="manLoad">Connecting...</div>
      <button class="btn" onclick="doConnect('manSSID','manPass','manLoad')">Connect</button>
      <div class="divider"></div>
      <button class="btn sec" onclick="clearCreds()">&#128465; Clear All & Reset</button>
    </div>
  </div>

  <div id="panel-telegram" class="panel">
    <div class="tg-header">
      <div class="tg-icon">&#9992;</div>
      <div>
        <div class="tg-title">Telegram Bot Config)rawhtml";

  if (savedToken.length() > 5)
    html += "<span class='saved-badge'>&#10003; Saved</span>";

  html += R"rawhtml(</div>
        <div class="tg-sub">Bot Token aur Chat ID yahan set karo</div>
      </div>
    </div>

    <div id="tgStatus"></div>

    <div class="step">
      <div class="step-num">1</div>
      <div class="step-text">Telegram mein <a href="https://t.me/BotFather" target="_blank">@BotFather</a> open karo → <code>/newbot</code> → Token copy karo</div>
    </div>
    <div class="step">
      <div class="step-num">2</div>
      <div class="step-text"><a href="https://t.me/userinfobot" target="_blank">@userinfobot</a> se apna Chat ID pao</div>
    </div>

    <div class="divider"></div>

    <label>Bot Token)rawhtml";

  if (savedToken.length() > 5)
    html += " <span style='color:#4ade80;font-size:10px'>(saved: " + tokenDisplay + ")</span>";

  html += R"rawhtml(</label>
    <input type="text" id="tgToken" placeholder="e.g. 1234567890:ABCdef...">

    <label>Chat ID)rawhtml";

  if (savedChatID.length() > 0)
    html += " <span style='color:#4ade80;font-size:10px'>(saved: " + chatidDisplay + ")</span>";

  html += R"rawhtml(</label>
    <input type="text" id="tgChatID" placeholder="e.g. 123456789">

    <div class="loading" id="tgLoad">Saving...</div>
    <button class="btn tg" onclick="saveTelegram()">&#128190; Save Telegram Config</button>
    <div class="divider"></div>
    <button class="btn sec" onclick="testTelegram()">&#9889; Test — Send Test Message</button>
  </div>
</div>

<script>
function mainTab(n){
  document.querySelectorAll('.tab').forEach((t,i)=>t.classList.toggle('active',['wifi','telegram'][i]===n));
  ['wifi','telegram'].forEach(p=>{
    document.getElementById('panel-'+p).classList.toggle('active',p===n);
  });
}

function subTab(n){
  document.querySelectorAll('.subtab').forEach((t,i)=>t.classList.toggle('active',['scan','manual'][i]===n));
  ['scan','manual'].forEach(p=>{
    document.getElementById('subpanel-'+p).classList.toggle('active',p===n);
  });
}

fetch('/scan').then(r=>r.json()).then(nets=>{
  const div=document.getElementById('netList');
  if(!nets.length){div.innerHTML='<div class="status info">No networks found.</div>';return;}
  div.innerHTML=nets.map((n,i)=>`
    <div class="net-item" onclick="sel(${i},'${n.ssid.replace(/\\/g,'\\\\').replace(/'/g,"\\'")}',${n.enc})" id="ni${i}">
      <span class="bars">${'|'.repeat(n.signal)}</span>
      <span class="net-name">${n.ssid}</span>
      <span class="lock">${n.enc?'[L]':''}</span>
    </div>`).join('');
}).catch(()=>{
  document.getElementById('netList').innerHTML='<div class="status err">Scan failed. Reload karo.</div>';
});

function sel(i,ssid,enc){
  document.querySelectorAll('.net-item').forEach(e=>e.classList.remove('sel'));
  document.getElementById('ni'+i).classList.add('sel');
  document.getElementById('selSSID').value=ssid;
  document.getElementById('selPass').value='';
  document.getElementById('scanForm').style.display='block';
}

function doConnect(ssidId,passId,loadId){
  const ssid=document.getElementById(ssidId).value.trim();
  const pass=document.getElementById(passId).value;
  if(!ssid){alert('SSID khali hai!');return;}
  document.getElementById(loadId).style.display='block';
  const fd=new FormData();
  fd.append('ssid',ssid);fd.append('pass',pass);
  fetch('/connect',{method:'POST',body:fd})
    .then(r=>r.json())
    .then(d=>{
      document.getElementById(loadId).style.display='none';
      document.getElementById('devStatus').textContent=d.ok?'Connected! Re-starting...':'Failed — retry karo';
    })
    .catch(()=>{document.getElementById(loadId).style.display='none';});
}

function saveTelegram(){
  const token=document.getElementById('tgToken').value.trim();
  const chatid=document.getElementById('tgChatID').value.trim();
  if(!token||!chatid){alert('Fields khali hain!');return;}
  document.getElementById('tgLoad').style.display='block';
  const fd=new FormData();
  fd.append('token',token);fd.append('chatid',chatid);
  fetch('/telegram',{method:'POST',body:fd})
    .then(r=>r.json())
    .then(d=>{
      document.getElementById('tgLoad').style.display='none';
      if(d.ok) showTgStatus('ok','Saved! System resetting...');
    });
}

function testTelegram(){
  const token=document.getElementById('tgToken').value.trim();
  const chatid=document.getElementById('tgChatID').value.trim();
  if(!token||!chatid){showTgStatus('warn','Dono fields enter karo.');return;}
  showTgStatus('info','Sending test trigger...');
  const fd=new FormData();
  fd.append('token',token);fd.append('chatid',chatid);
  fetch('/telegram_test',{method:'POST',body:fd})
    .then(r=>r.json())
    .then(d=>{
      if(d.ok) showTgStatus('ok','Success! Check Telegram.');
      else showTgStatus('err','Failed! Config galat hai.');
    });
}

function showTgStatus(type, msg){
  const el=document.getElementById('tgStatus');
  el.className='status '+type;el.innerHTML=msg;el.style.display='block';
}

function clearCreds(){
  if(confirm('Everything clear?')) fetch('/clear').then(()=>window.location.reload());
}
</script>
</body></html>
)rawhtml";
  return html;
}




void handleRoot()    { server.send(200, "text/html", buildPage()); }
void handleScan()    { server.send(200, "application/json", buildNetworkList()); }

void handleConnect() {
  if (!server.hasArg("ssid")) {
    server.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  String ssid = server.arg("ssid");
  String pass = server.arg("pass");

  server.send(200, "application/json", "{\"ok\":true}");
  delay(1000);

  EEPROM.begin(EEPROM_SIZE);
  writeString(SSID_ADDR, 32, ssid);
  writeString(PASS_ADDR, 64, pass);
  EEPROM.commit();
  EEPROM.end();

  ESP.restart();
}

void handleTelegram() {
  if (!server.hasArg("token") || !server.hasArg("chatid")) {
    server.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  saveTelegramCredentials(server.arg("token"), server.arg("chatid"));
  server.send(200, "application/json", "{\"ok\":true}");
  delay(1000);
  ESP.restart();
}

void handleTelegramTest() {
  if (!server.hasArg("token") || !server.hasArg("chatid")) {
    server.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  WiFiClientSecure testClient;
  testClient.setInsecure();
  UniversalTelegramBot testBot(server.arg("token"), testClient);
  
  if (testBot.sendMessage(server.arg("chatid"), "ESP8266 Portal: Test successful! 👍", "")) {
    server.send(200, "application/json", "{\"ok\":true}");
  } else {
    server.send(200, "application/json", "{\"ok\":false}");
  }
}

void handleClear() {
  clearCredentials();
  server.send(200, "text/plain", "Cleared");
  delay(500);
  ESP.restart();
}

void handleNotFound() {
  String host = server.hostHeader();
  if (host != "192.168.4.1") {
    server.sendHeader("Location", "http://192.168.4.1/", true);
    server.send(302, "text/plain", "");
  } else {
    server.send(404, "text/plain", "Not Found");
  }
}




void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println(F("\n[ESP8266] Initializing..."));

  pinMode(IR_PIN, INPUT);
  pinMode(BUZZER, OUTPUT);
  digitalWrite(BUZZER, LOW);

  loadCredentials();

  if (savedSSID.length() > 0) {
    connected = tryConnect(savedSSID, savedPass);
  }

  if (!connected) {
    Serial.println(F("[AP] Launching Captive Portal..."));
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(AP_SSID, AP_PASSWORD);

    IPAddress apIP = WiFi.softAPIP();
    dnsServer.start(DNS_PORT, "*", apIP);

    server.on("/",             HTTP_GET,  handleRoot);
    server.on("/scan",         HTTP_GET,  handleScan);
    server.on("/connect",      HTTP_POST, handleConnect);
    server.on("/telegram",     HTTP_POST, handleTelegram);
    server.on("/telegram_test",HTTP_POST, handleTelegramTest);
    server.on("/clear",        HTTP_GET,  handleClear);
    server.onNotFound(handleNotFound);
    server.begin();
  } else {
    Serial.println(F("[System] Booted in Station Mode. Connecting secure socket..."));
    client.setInsecure();

    if (savedToken.length() > 5 && savedChatID.length() > 0) {
      bot = new UniversalTelegramBot(savedToken, client);
      yield();
      bot->sendMessage(savedChatID, "🔒 Guard Active: System Boot Successful!", "");
    }
  }
}




void loop() {
  if (!connected) {
    dnsServer.processNextRequest();
    server.handleClient();
  } else {
    reconnectWiFi();

    int sensorValue = digitalRead(IR_PIN);
    uint32_t now = millis();

    if (sensorValue == LOW) { 
      if (!buzzerActive) {
        digitalWrite(BUZZER, HIGH);
        buzzerStartTime = now;
        buzzerActive    = true;
      }

      if (bot && (!messageSent || (now - lastAlertTime >= BOT_COOLDOWN_MS))) {
        Serial.println(F("[ALERT] Intruder Detected! Sending text..."));
        if (bot->sendMessage(savedChatID, "⚠️ ALERT: Intruder detected in the room!", "")) {
          messageSent   = true;
          lastAlertTime = now;
        }
      }
    } else {

      messageSent = false;
    }

    if (buzzerActive && (now - buzzerStartTime >= BUZZER_DURATION_MS)) {
      digitalWrite(BUZZER, LOW);
      buzzerActive = false;
    }

    delay(200); 
  }
}