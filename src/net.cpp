#include <WiFi.h>
#include <WebServer.h>
#include <time.h>
#include "gfx.h"
#include "web_assets.h"

// The SD card belongs to photos.cpp (SdFat). The web page must never mount it a second time:
// a second mount resets the card and the slideshow then shows a black screen.
bool photosBegin();
bool photosUploadBegin(const char *dir, const char *name, String &err);
bool photosUploadWrite(const uint8_t *data, size_t len);
bool photosUploadFinish(String &err);
void photosUploadAbort();
long photosFileSize(const char *rel);  // -1 not there, -2 no card
int photosReadText(const char *rel, String &out, size_t maxBytes);  // 0 ok, 1 missing, 2 too big, 3 error

enum { NS_IDLE, NS_SCAN, NS_CONNECT, NS_TIME };
static uint8_t ns = NS_IDLE;
static uint32_t nsStart = 0, lastTry = 0, lastSync = 0;
static bool synced = false;
static String lastIp;
static const char *status = "no WiFi set (Settings > WiFi setup)";

bool timeValid() {
  return time(nullptr) > 1700000000L;
}

bool netBusy() {
  return ns != NS_IDLE;
}

const char *netStatusText() {
  return status;
}

String getLocalIPStr() {
  if (WiFi.status() == WL_CONNECTED) {
    lastIp = WiFi.localIP().toString();
    return lastIp;
  }
  return "";
}

String netLastIp() {
  return lastIp;
}

void wifiOff() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  ns = NS_IDLE;
}

// Credentials used for ONE connection attempt.
// settings.ssid / settings.pass (the network the user chose in ui.cpp or the web page)
// are never overwritten here. The old code copied the strongest saved network into
// settings, so the chosen network silently changed and its password got lost.
static char useSsid[33] = "", usePass[64] = "";

// true only for a saved network that really has a password
// (a forgotten network is stored with an empty password, ui.cpp uses the same rule)
static bool savedPw(const char *ssid, char *pw) {
  pw[0] = 0;
  return wifiSavedFind(ssid, pw) && pw[0] && strcmp(pw, "\"\"") != 0;
}

static void useSettingsCreds() {
  strncpy(useSsid, settings.ssid, sizeof(useSsid) - 1);
  useSsid[sizeof(useSsid) - 1] = 0;
  strncpy(usePass, settings.pass, sizeof(usePass) - 1);
  usePass[sizeof(usePass) - 1] = 0;
}

// Looks at the scan results held by the WiFi driver. The user's chosen network wins
// whenever it is in range; only when it is not visible do we fall back to the strongest
// other saved network.
static void chooseFromScan(int n) {
  useSettingsCreds();
  if (n <= 0) return;
  for (int i = 0; i < n; i++)
    if (WiFi.SSID(i) == settings.ssid) return;
  int bestRssi = -1000;
  char pw[64];
  for (int i = 0; i < n; i++) {
    const String s = WiFi.SSID(i);
    if (s.length() < sizeof(useSsid) && savedPw(s.c_str(), pw) && WiFi.RSSI(i) > bestRssi) {
      bestRssi = WiFi.RSSI(i);
      strncpy(useSsid, s.c_str(), sizeof(useSsid) - 1);
      useSsid[sizeof(useSsid) - 1] = 0;
      strncpy(usePass, pw, sizeof(usePass) - 1);
      usePass[sizeof(usePass) - 1] = 0;
    }
  }
  Serial.printf("WiFi: using %s (%d dBm)\n", useSsid, bestRssi);
}

// Blocking version, kept because other files may call it.
void netPickBest() {
  useSettingsCreds();
  if (wifiSavedCount() <= 1) return;
  WiFi.mode(WIFI_STA);
  const int n = WiFi.scanNetworks();
  chooseFromScan(n);
  WiFi.scanDelete();
}

// Removes a network everywhere: the saved list, the current settings, and the copy the
// WiFi driver keeps in flash (otherwise the chip reconnects to it by itself after
// "Forget"). Shared by ui.cpp and the web page.
void netForgetWifi(const char *ssidIn) {
  char ssid[33] = "";
  if (ssidIn) strncpy(ssid, ssidIn, sizeof(ssid) - 1);
  if (ssid[0]) wifiSavedAdd(ssid, "");
  if (ssid[0] && strcmp(ssid, settings.ssid) == 0) {
    settings.ssid[0] = '\0';
    settings.pass[0] = '\0';
  }
  if (strcmp(ssid, useSsid) == 0) {
    useSsid[0] = 0;
    usePass[0] = 0;
  }
  settingsSave();
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true, true);  // true, true = switch off + erase the driver's stored network
  WiFi.mode(WIFI_OFF);
  ns = NS_IDLE;
}

static void beginConnect(uint32_t now) {
  WiFi.persistent(false);  // we keep the credentials ourselves, do not rewrite flash on every connect
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setTxPower(WIFI_POWER_11dBm);
  WiFi.begin(useSsid, usePass);
  ns = NS_CONNECT;
  nsStart = lastTry = now;
  status = "connecting...";
}

static void start(uint32_t now) {
  useSettingsCreds();
  if (wifiSavedCount() > 1) {
    // asynchronous scan: the old blocking scan froze the screen and touch for seconds
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.scanDelete();
    if (WiFi.scanNetworks(true) != WIFI_SCAN_FAILED) {
      ns = NS_SCAN;
      nsStart = lastTry = now;
      status = "looking for WiFi...";
      return;
    }
  }
  beginConnect(now);
}

void netBegin() {
  WiFi.persistent(false);
  applyTimezone();
  lastTry = millis() - 91000UL;
  if (settings.ssid[0] == 0) status = "no WiFi set (Settings > WiFi setup)";
}

void netLoop() {
  const uint32_t now = millis();
  switch (ns) {
    case NS_IDLE:
      if (settings.ssid[0] == 0) return;
      if (synced ? now - lastSync > 6UL * 3600UL * 1000UL : now - lastTry > 90000UL) start(now);
      break;
    case NS_SCAN: {
      const int n = WiFi.scanComplete();
      if (n == WIFI_SCAN_RUNNING && now - nsStart < 8000) break;
      if (n >= 0) chooseFromScan(n);
      WiFi.scanDelete();
      beginConnect(now);
      break;
    }
    case NS_CONNECT:
      if (WiFi.status() == WL_CONNECTED) {
        lastIp = WiFi.localIP().toString();
        configTzTime(settings.tz, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
        ns = NS_TIME;
        nsStart = now;
        status = "getting the time...";
      } else if (now - nsStart > 20000) {
        status = "WiFi not reachable (will retry)";
        wifiOff();
      }
      break;
    case NS_TIME:
      if (timeValid()) {
        synced = true;
        lastSync = now;
        status = "clock set";
        Serial.println("Clock set from the network");
        wifiOff();
      } else if (now - nsStart > 15000) {
        status = "no answer from the time server (will retry)";
        wifiOff();
      }
      break;
  }
}

// ================================================================ Web Server & UI Portal
static WebServer server(80);
static bool saved = false;
static bool routesReady = false;
static String gSsids;  // <option> list of scanned networks
static String gScan[16];  // names of the scanned networks (used by "forget WiFi")
static int gScanN = 0;

// Quote files on the SD card (paths are relative to the root folder)
static const char QUOTE_DIR[] = "quotes";
static const char QUOTE_FNT_NAME[] = "quotes.fnt";
static const char QUOTE_TXT_NAME[] = "quotes.txt";
static const char QUOTE_FNT_PATH[] = "quotes/quotes.fnt";
static const char QUOTE_TXT_PATH[] = "quotes/quotes.txt";
static const size_t QUOTE_EDIT_MAX = 65536;  // largest quotes.txt the browser editor will load
static bool photoUploaded = false;           // a photo was added: the photo list is read again when the portal closes

static String esc(const String &s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    const char c = s[i];
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else if (c == '\'') o += "&#39;";
    else o += c;
  }
  return o;
}

static String jsonString(const char *text) {
  String out = "\"";
  for (const uint8_t *p = (const uint8_t *)text; *p; p++) {
    if (*p == '"' || *p == '\\') { out += '\\'; out += (char)*p; }
    else if (*p == '\n') out += "\\n";
    else if (*p == '\r') out += "\\r";
    else if (*p == '\t') out += "\\t";
    else if (*p >= 0x20) out += (char)*p;
  }
  out += '"';
  return out;
}

static String option(const String &value, const String &label, const String &current) {
  return "<option value=\"" + esc(value) + "\"" + (value == current ? " selected" : "") + ">" + esc(label) + "</option>";
}

static String hourOptions(int cur) {
  String o;
  for (int h = 0; h < 24; h++) o += option(String(h), (h < 10 ? "0" : "") + String(h) + ":00", String(cur));
  return o;
}

// ---------------------------------------------------------------- page: static parts (flash)
// Part 1: styles, header, upload card (top), quote card, start of the settings form
static const char PAGE_1[] PROGMEM = R"rawliteral(<!doctype html><html lang='en'><head>
<meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>
<title>PhotoFrame Control Center</title>
<style>
:root{--bg:#14161a;--card:#1e2128;--fg:#e8eaed;--mut:#9aa0a6;--acc:#4caf50;--acc2:#3d8b40;--line:#2d313a;--warn:#e5534b}
*{box-sizing:border-box}
body{margin:0;font:15px/1.45 system-ui,Segoe UI,Roboto,sans-serif;background:var(--bg);color:var(--fg)}
header{padding:14px 16px;background:#0e1013;border-bottom:1px solid var(--line);display:flex;justify-content:space-between;align-items:baseline;flex-wrap:wrap;gap:6px}
h1{margin:0;font-size:20px}h1 small,h2 small{color:var(--mut);font-weight:400;font-size:12px}
h2{margin:0 0 10px;font-size:16px;display:flex;align-items:baseline;justify-content:space-between;gap:8px;flex-wrap:wrap}
main{max-width:900px;margin:0 auto;padding:12px;display:grid;gap:12px}
.card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:14px}
.row{display:flex;flex-wrap:wrap;gap:8px;justify-content:center;margin-top:8px}
button,.btn{background:var(--acc);color:#fff;border:0;border-radius:8px;padding:9px 16px;font:inherit;cursor:pointer;text-decoration:none;display:inline-block;text-align:center}
button:hover,.btn:hover{background:var(--acc2)}
button.alt,.btn.alt{background:#363b46}button.alt:hover,.btn.alt:hover{background:#444a57}
button.warn,.btn.warn{background:var(--warn)}
#drop{border:2px dashed #3b414d;border-radius:10px;padding:22px 14px;text-align:center;color:var(--mut);background:#181a20}
#drop.over{border-color:var(--acc);background:#1b2a1d}
.opt{margin-top:10px;font-size:13px}
select,input[type=number],input[type=text],input[type=password],textarea{width:100%;padding:7px;border-radius:6px;border:1px solid #3b414d;background:#14161a;color:var(--fg);font:inherit}
.opt select{width:auto}
#uplist{list-style:none;margin:8px 0 0;padding:0;font-size:13px}
#uplist li{display:flex;gap:8px;justify-content:space-between;padding:4px 0;border-bottom:1px solid var(--line)}
#currentphoto{display:block;width:100%;max-width:320px;aspect-ratio:4/3;object-fit:contain;background:#08090b;margin:0 auto;border-radius:6px}
#photolist{list-style:none;padding:0;margin:8px 0}
#photolist li{display:flex;align-items:center;justify-content:space-between;gap:8px;padding:6px 0;border-bottom:1px solid var(--line);font-size:13px}
#photolist .pname{overflow-wrap:anywhere;min-width:0}#photolist .psize{color:var(--mut);white-space:nowrap}
#uploadmodes{display:flex;flex-wrap:wrap;justify-content:center;gap:12px;margin-top:8px}
#uploadmodes label{display:flex;align-items:center;gap:5px;color:var(--fg)}
#photopreview{margin-top:12px;padding-top:10px;border-top:1px solid var(--line)}
#photopreview[hidden]{display:none}
#photopreview img{display:block;width:100%;max-width:320px;max-height:240px;object-fit:contain;background:#08090b;margin:8px auto;border-radius:6px}
#uplist .err{color:var(--warn)}#uplist .ok{color:var(--acc)}
.qstatus{display:block;color:var(--acc);font-size:12px;text-align:center;min-height:1.4em}
dl{display:grid;grid-template-columns:auto 1fr;gap:4px 14px;margin:0 0 8px}dt{color:var(--mut)}dd{margin:0;text-align:right}
.qgrid{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:8px}
.qgrid .btn{width:100%}
textarea{min-height:180px;font:13px/1.4 ui-monospace,Consolas,monospace;resize:vertical;margin-top:8px}
details{border-top:1px solid var(--line);padding:8px 0}
details:first-of-type{border-top:0}
summary{cursor:pointer;font-weight:600;padding:4px 0}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:12px;padding-top:10px}
.grid label{display:block;color:var(--mut);font-size:13px;margin-bottom:3px}
.bar{position:sticky;bottom:0;background:linear-gradient(transparent,var(--bg) 35%);padding:14px 0 6px;display:flex;gap:8px}
.bar button{flex:1}
#msg{position:fixed;left:50%;bottom:70px;transform:translateX(-50%);background:#000c;padding:8px 16px;border-radius:20px;display:none;max-width:90%;z-index:9999}
#cm{position:fixed;inset:0;background:#000d;z-index:9998;display:flex;align-items:center;justify-content:center;padding:12px}
#cm[hidden]{display:none}
.cbox{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:12px;max-width:100%;text-align:center}
#cc{touch-action:none;background:#000;border-radius:6px;cursor:grab;display:block;margin:8px auto}
#ct{font-size:13px;color:var(--mut);word-break:break-all}
.cbox input[type=range]{width:100%;padding:0}
.hint{font-size:12px;color:var(--mut);margin-top:8px}
</style></head><body>
<header><h1>CYD Frame <small>Control Center</small></h1><div id='stat' style='color:var(--mut)'>Connected</div></header>
<main>

<section class='card'>
<h2>Upload photos <small>Multi-select · original JPG preserves EXIF</small></h2>
<div id='drop'>
Drag &amp; drop photos here, or
<label class='btn' style='margin:0 4px'>Select images<input type='file' id='files' multiple accept='image/*' hidden></label>
<fieldset id='uploadmodes'><legend>Before upload</legend>
<label><input type='radio' name='mode' value='resize'> Resize</label>
<label><input type='radio' name='mode' value='crop'> Crop</label>
<label><input type='radio' name='mode' value='raw' checked> Original</label>
</fieldset>
</div>
<div id='upstatus' class='hint'></div>
<progress id='upbar' max='100' value='0'></progress>
<div class='row'><button type='button' class='warn' id='upabort' disabled>Abort upload</button></div>
<ul id='uplist'></ul>
</section>

<section class='card'>
<h2>Currently displayed photo</h2>
<img id='currentphoto' alt='Current frame photo'>
<div id='currentname' class='hint' style='text-align:center'></div>
</section>

<section class='card'>
<details id='photosdetails'>
<summary>Photos on SD card</summary>
<div id='photoliststatus' class='hint'>Loading photo list…</div>
<ul id='photolist'></ul>
<div class='row'><button type='button' class='alt' id='photoprev' disabled>Previous</button><button type='button' id='photonext' disabled>Next</button></div>
<div id='photopreview' hidden><div class='row'><button type='button' class='alt' id='previewclose'>Close preview</button></div><img id='photopreviewimg' alt='Selected SD photo preview'><div id='photopreviewname' class='hint' style='text-align:center'></div></div>
</details>
</section>

<section class='card'>
<h2>Quote files <small>SD card: /quotes</small></h2>
<dl id='qinfo'></dl>
<div class='qgrid'>
<div><label class='btn alt'>Upload quotes.fnt<input type='file' id='qfnt' accept='.fnt' hidden></label><span class='qstatus' id='qfntstatus'></span></div>
<div><label class='btn alt'>Upload quotes.txt<input type='file' id='qtxtf' accept='.txt,text/plain' hidden></label><span class='qstatus' id='qtxtstatus'></span></div>
</div>
<details id='qed' style='margin-top:10px'>
<summary>Edit quotes.txt in the browser</summary>
<textarea id='qtxt' spellcheck='false' placeholder='quotes.txt is empty or not loaded yet'></textarea>
<div class='row'><button type='button' class='alt' id='qload'>Reload</button><button type='button' id='qsave'>Save quotes.txt</button></div>
</details>
</section>

<form id='sf' method='post' action='/save'>
<section class='card'>
<h2>Frame settings <small>Saving restarts the frame</small></h2>
)rawliteral";

// Part 2: end of the settings form, crop dialog
static const char PAGE_2[] PROGMEM = R"rawliteral(
</form>
</main>
<div id='msg'></div>

<div id='cm' hidden><div class='cbox'>
<div id='ct'></div>
<canvas id='cc'></canvas>
<input type='range' id='cz' min='0' max='100' value='0'>
<div class='row'>
<button type='button' class='alt' id='crot'>Rotate 90&deg;</button>
<button type='button' class='alt' id='cfill'>Fill</button>
<button type='button' class='alt' id='cfit'>Fit whole</button>
</div>
<div class='row'>
<button type='button' class='alt' id='cskip'>Skip</button>
<button type='button' class='warn' id='ccancel'>Cancel all</button>
<button type='button' id='cdone'>Crop &amp; upload</button>
</div>
<div class='hint'>Drag to move &middot; pinch or scroll to zoom</div>
</div></div>
)rawliteral";

// Part 3: script (SW / SH are defined just before it)
static const char PAGE_3[] PROGMEM = R"rawliteral(
<script>
const $=s=>document.querySelector(s);
let busyUp=false,abortRequested=false,activeUpload=null,uploadSessionTimer=0;
const toast=t=>{const m=$('#msg');m.textContent=t;m.style.display='block';clearTimeout(toast.t);toast.t=setTimeout(()=>m.style.display='none',2500)};
const base=n=>n.replace(/\.[^.]*$/,'');

function sendFile(url,blob,name,onp){return new Promise((res,rej)=>{
  const x=new XMLHttpRequest();x.open('POST',url);activeUpload=x;
  x.upload.onprogress=e=>e.lengthComputable&&onp&&onp(Math.round(e.loaded*100/e.total));
  x.onload=()=>{activeUpload=null;let r;try{r=JSON.parse(x.responseText)}catch(e){return rej(new Error('HTTP '+x.status))}r.ok?res(r):rej(new Error(r.error||'failed'))};
  x.onerror=()=>{activeUpload=null;rej(new Error('network error'))};
  x.onabort=()=>{activeUpload=null;rej(new Error('aborted'))};
  const fd=new FormData();fd.append('file',blob,name);x.send(fd);
})}

const formatSize=n=>n>=1048576?(n/1048576).toFixed(1)+' MB':(n/1024).toFixed(0)+' KB';
const formatTime=n=>{n=Math.max(0,Math.floor(n));return String(Math.floor(n/60)).padStart(2,'0')+':'+String(n%60).padStart(2,'0')};
async function fileHasExif(file){
  if(!/\.jpe?g$/i.test(file.name))return false;
  const b=new Uint8Array(await file.slice(0,256*1024).arrayBuffer());
  if(b.length<4||b[0]!==0xff||b[1]!==0xd8)return false;
  for(let p=2;p+4<=b.length&&b[p]===0xff;){
    const marker=b[p+1];if(marker===0xda||marker===0xd9)break;
    if(marker===0x01||(marker>=0xd0&&marker<=0xd8)){p+=2;continue}
    const len=(b[p+2]<<8)|b[p+3],end=p+2+len;if(len<2||end>b.length)break;
    if(marker===0xe1&&len>=8&&b[p+4]===0x45&&b[p+5]===0x78&&b[p+6]===0x69&&b[p+7]===0x66&&b[p+8]===0&&b[p+9]===0)return true;
    p=end;
  }
  return false;
}
function uploadSession(active){
  return fetch('/api/upload/session',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'active='+(active?'1':'0')}).catch(()=>{});
}

// ---------------------------------------------------------- resize only
async function prep(f,mode){
  if(mode==='raw'){
    if(!/\.jpe?g$/i.test(f.name))throw new Error('JPG only');
    return{blob:f,name:f.name};
  }
  const bm=await createImageBitmap(f);
  const land=SW>=SH;
  const s=Math.min(1,land?SH/bm.height:SW/bm.width);
  const w=Math.max(1,Math.round(bm.width*s)),h=Math.max(1,Math.round(bm.height*s));
  const c=document.createElement('canvas');c.width=w;c.height=h;
  const x=c.getContext('2d');x.imageSmoothingQuality='high';x.drawImage(bm,0,0,w,h);
  const blob=await new Promise(r=>c.toBlob(r,'image/jpeg',0.9));
  return{blob,name:base(f.name)+'.jpg'};
}

async function preserveExif(source,output){
  if(!output)throw new Error('JPEG encoding failed');
  if(!/\.jpe?g$/i.test(source.name))return output;
  const input=new Uint8Array(await source.arrayBuffer()),exif=[];
  if(input.length<4||input[0]!==0xff||input[1]!==0xd8)return output;
  for(let p=2;p+4<=input.length&&input[p]===0xff;){
    const marker=input[p+1];
    if(marker===0xda||marker===0xd9)break;
    if(marker===0x01||(marker>=0xd0&&marker<=0xd8)){p+=2;continue}
    const len=(input[p+2]<<8)|input[p+3],end=p+2+len;
    if(len<2||end>input.length)break;
    if(marker===0xe1&&len>=8&&input[p+4]===0x45&&input[p+5]===0x78&&input[p+6]===0x69&&input[p+7]===0x66&&input[p+8]===0&&input[p+9]===0)
      exif.push(input.slice(p,end));
    p=end;
  }
  if(!exif.length)return output;
  const jpeg=new Uint8Array(await output.arrayBuffer());let at=2;
  if(jpeg.length>4&&jpeg[0]===0xff&&jpeg[1]===0xd8&&jpeg[2]===0xff&&jpeg[3]===0xe0){
    const len=(jpeg[4]<<8)|jpeg[5];if(len>=2&&6+len<=jpeg.length)at=4+len;
  }
  return new Blob([jpeg.slice(0,at),...exif,jpeg.slice(at)],{type:'image/jpeg'});
}

// ---------------------------------------------------------- built-in cropper (works offline in setup-AP mode)
const cm=$('#cm'),cv=$('#cc'),cx=cv.getContext('2d');
let src=null,sc=1,ox=0,oy=0,minS=1,maxS=1,cover=1,cw=0,ch=0,dpr=1,job=null;
const pts=new Map();let pd=0;

function setSrc(img){
  const m=Math.max(img.width,img.height),f=m>2400?2400/m:1;
  const c=document.createElement('canvas');c.width=Math.max(1,Math.round(img.width*f));c.height=Math.max(1,Math.round(img.height*f));
  const g=c.getContext('2d');g.imageSmoothingQuality='high';g.drawImage(img,0,0,c.width,c.height);src=c;
}
function layout(){
  const maxW=Math.min(innerWidth-48,560),maxH=Math.max(120,innerHeight-260);
  let w=maxW;if(w*SH/SW>maxH)w=maxH*SW/SH;
  cw=Math.round(w);ch=Math.round(w*SH/SW);dpr=devicePixelRatio||1;
  cv.width=cw*dpr;cv.height=ch*dpr;cv.style.width=cw+'px';cv.style.height=ch+'px';
}
function bounds(){const a=cw/src.width,b=ch/src.height;minS=Math.min(a,b);cover=Math.max(a,b);maxS=Math.max(cover*4,minS)}
function clampPos(){
  const iw=src.width*sc,ih=src.height*sc;
  ox=iw<=cw?(cw-iw)/2:Math.min(0,Math.max(cw-iw,ox));
  oy=ih<=ch?(ch-ih)/2:Math.min(0,Math.max(ch-ih,oy));
}
function draw(){
  cx.setTransform(dpr,0,0,dpr,0,0);cx.fillStyle='#000';cx.fillRect(0,0,cw,ch);
  cx.imageSmoothingQuality='high';cx.drawImage(src,ox,oy,src.width*sc,src.height*sc);
  cx.strokeStyle='rgba(255,255,255,.25)';cx.lineWidth=1;cx.beginPath();
  for(let i=1;i<3;i++){cx.moveTo(cw*i/3,0);cx.lineTo(cw*i/3,ch);cx.moveTo(0,ch*i/3);cx.lineTo(cw,ch*i/3)}
  cx.stroke();
  $('#cz').value=maxS>minS?Math.round((sc-minS)/(maxS-minS)*100):0;
}
function reset(m){bounds();sc=m==='fit'?minS:cover;ox=(cw-src.width*sc)/2;oy=(ch-src.height*sc)/2;clampPos();draw()}
function setScale(ns,px,py){
  ns=Math.min(maxS,Math.max(minS,ns));
  ox=px-(px-ox)*ns/sc;oy=py-(py-oy)*ns/sc;sc=ns;clampPos();draw();
}
const dist=()=>{const a=[...pts.values()];return Math.hypot(a[0][0]-a[1][0],a[0][1]-a[1][1])};
const mid=()=>{const a=[...pts.values()];return[(a[0][0]+a[1][0])/2,(a[0][1]+a[1][1])/2]};
cv.onpointerdown=e=>{cv.setPointerCapture(e.pointerId);pts.set(e.pointerId,[e.clientX,e.clientY]);if(pts.size===2)pd=dist()};
cv.onpointermove=e=>{
  if(!pts.has(e.pointerId))return;
  const p=pts.get(e.pointerId);
  if(pts.size===1){ox+=e.clientX-p[0];oy+=e.clientY-p[1];pts.set(e.pointerId,[e.clientX,e.clientY]);clampPos();draw()}
  else{
    pts.set(e.pointerId,[e.clientX,e.clientY]);
    if(pts.size===2){const d=dist();if(pd){const r=cv.getBoundingClientRect(),m=mid();setScale(sc*d/pd,m[0]-r.left,m[1]-r.top)}pd=d}
  }
};
cv.onpointerup=cv.onpointercancel=e=>{pts.delete(e.pointerId);pd=0};
cv.addEventListener('wheel',e=>{e.preventDefault();const r=cv.getBoundingClientRect();setScale(sc*(e.deltaY<0?1.1:1/1.1),e.clientX-r.left,e.clientY-r.top)},{passive:false});
$('#cz').oninput=e=>setScale(minS+(maxS-minS)*e.target.value/100,cw/2,ch/2);
$('#cfill').onclick=()=>reset('fill');
$('#cfit').onclick=()=>reset('fit');
$('#crot').onclick=()=>{
  const n=document.createElement('canvas');n.width=src.height;n.height=src.width;
  const c=n.getContext('2d');c.translate(n.width,0);c.rotate(Math.PI/2);c.drawImage(src,0,0);src=n;reset('fill');
};
addEventListener('resize',()=>{
  if(cm.hidden||!src)return;
  const o=cw;layout();const r=cw/o;ox*=r;oy*=r;sc*=r;bounds();sc=Math.min(maxS,Math.max(minS,sc));clampPos();draw();
});
function closeCrop(kind,blob){
  cm.hidden=true;document.body.style.overflow='';const j=job;job=null;src=null;
  if(!j)return;
  if(kind==='ok')j.res(blob);else if(kind==='skip')j.res(null);else j.rej(new Error('cancelled'));
}
$('#cskip').onclick=()=>closeCrop('skip');
$('#ccancel').onclick=()=>{abortRequested=true;closeCrop('cancel')};
$('#cdone').onclick=()=>{
  const k=SW/cw;
  const m=document.createElement('canvas');m.width=SW*2;m.height=SH*2;      // two-step downscale keeps it sharp
  const mc=m.getContext('2d');mc.fillStyle='#000';mc.fillRect(0,0,m.width,m.height);mc.imageSmoothingQuality='high';
  mc.drawImage(src,ox*k*2,oy*k*2,src.width*sc*k*2,src.height*sc*k*2);
  const o=document.createElement('canvas');o.width=SW;o.height=SH;
  const oc=o.getContext('2d');oc.imageSmoothingQuality='high';oc.drawImage(m,0,0,SW,SH);
  o.toBlob(b=>closeCrop('ok',b),'image/jpeg',0.9);
};
function cropFile(f,i,n){return new Promise(async(res,rej)=>{
  let bm;try{bm=await createImageBitmap(f)}catch(e){return rej(new Error('cannot read image'))}
  setSrc(bm);if(bm.close)bm.close();
  $('#ct').textContent=f.name+'  ('+(i+1)+'/'+n+')';
  cm.hidden=false;document.body.style.overflow='hidden';
  layout();reset('fill');job={res,rej};
})}

// ---------------------------------------------------------- upload queue
async function upload(files){
  if(busyUp)return toast('Upload already running');
  files=files.filter(f=>f.type.startsWith('image/')||/\.jpe?g$/i.test(f.name));
  if(!files.length)return toast('No images selected');
  busyUp=true;abortRequested=false;$('#upabort').disabled=false;const mode=$('input[name="mode"]:checked').value;let done=0,failed=0,skipped=0,completedBytes=0;
  const sizes=files.map(f=>Math.max(1,f.size)),totalBytes=sizes.reduce((a,b)=>a+b,0),started=Date.now();
  await uploadSession(true);uploadSessionTimer=setInterval(()=>uploadSession(true),15000);
  $('#upstatus').textContent='Queued '+files.length+' photos';
  try{
    for(let i=0;i<files.length;i++){
      if(abortRequested)break;
      const f=files[i];
      const li=document.createElement('li'),left=document.createElement('span'),a=document.createElement('span'),meta=document.createElement('small'),st=document.createElement('span');
      a.textContent=f.name;meta.textContent=formatSize(f.size)+' · checking EXIF…';left.append(a,meta);st.textContent='queued';li.append(left,st);$('#uplist').prepend(li);
      fileHasExif(f).then(has=>meta.textContent=formatSize(f.size)+' · '+(has?'EXIF':'no EXIF')).catch(()=>meta.textContent=formatSize(f.size)+' · EXIF unknown');
      const showProgress=pc=>{
        const pct=Math.min(100,Math.round((completedBytes+sizes[i]*pc/100)*100/totalBytes));
        $('#upbar').value=pct;
        const elapsed=(Date.now()-started)/1000,eta=pct>0?elapsed*(100-pct)/pct:0;
        $('#upstatus').textContent='Photo '+(i+1)+' of '+files.length+' · '+done+' done · '+failed+' failed · '+pct+'% · elapsed '+formatTime(elapsed)+' · ETA '+(pct?formatTime(eta):'calculating');
      };
      st.textContent=(i+1)+'/'+files.length+' preparing';showProgress(0);
      try{
        let p;
        if(mode==='crop'){
          const b=await cropFile(f,i,files.length);
          if(!b){st.textContent=abortRequested?'aborted':'skipped';if(!abortRequested)skipped++;break}
          p={blob:b,name:base(f.name)+'.jpg'};
        }else p=await prep(f,mode);
        if(abortRequested){st.textContent='aborted';break}
        if(mode!=='raw')p.blob=await preserveExif(f,p.blob);
        if(abortRequested){st.textContent='aborted';break}
        st.textContent=(i+1)+'/'+files.length+' · 0%';
        await sendFile('/api/upload',p.blob,p.name,pc=>{st.textContent=(i+1)+'/'+files.length+' · '+pc+'%';showProgress(pc)});
        st.textContent='done';st.className='ok';done++;
      }catch(e){
        if(abortRequested||e.message==='aborted'){st.textContent='aborted';st.className='err';break}
        st.textContent=e.message;st.className='err';failed++;
        if(e.message==='cancelled')break;
      }
      completedBytes+=sizes[i];showProgress(100);
    }
  }finally{
    clearInterval(uploadSessionTimer);uploadSessionTimer=0;await uploadSession(false);busyUp=false;$('#upabort').disabled=true;
    $('#upstatus').textContent=(abortRequested?'Upload aborted · ':'Upload finished · ')+done+' done · '+failed+' failed'+(skipped?' · '+skipped+' skipped':'');
    toast(abortRequested?'Upload aborted':'Upload finished: '+done+' done, '+failed+' failed');
  }
}
$('#upabort').onclick=()=>{if(!busyUp)return;abortRequested=true;if(activeUpload)activeUpload.abort();else if(job)closeCrop('cancel')};
$('#files').onchange=e=>{if(e.target.files.length)upload([...e.target.files]);e.target.value=''};
const dz=$('#drop');
['dragenter','dragover'].forEach(n=>dz.addEventListener(n,e=>{e.preventDefault();dz.classList.add('over')}));
['dragleave','drop'].forEach(n=>dz.addEventListener(n,e=>{e.preventDefault();dz.classList.remove('over')}));
dz.addEventListener('drop',e=>{if(e.dataTransfer.files.length)upload([...e.dataTransfer.files])});
['dragover','drop'].forEach(n=>addEventListener(n,e=>e.preventDefault()));

let photoPageStart=0,photoNextStart=-1,photoPrevStack=[],currentName='';
const safeText=(tag,text,cls)=>{const e=document.createElement(tag);e.textContent=text;if(cls)e.className=cls;return e};
async function loadPhotoList(start=0){
  const status=$('#photoliststatus'),list=$('#photolist');status.textContent='Reading SD card…';list.replaceChildren();
  try{
    const r=await fetch('/api/photos?start='+start,{cache:'no-store'}),d=await r.json();
    if(!r.ok||!d.ok)throw new Error(d.error||('HTTP '+r.status));
    photoPageStart=start;photoNextStart=d.next;$('#photoprev').disabled=photoPrevStack.length===0;$('#photonext').disabled=d.next<0;
    status.textContent=d.items.length+' photos shown · delete acts immediately';
    for(const photo of d.items){
      const li=document.createElement('li'),left=document.createElement('span'),name=document.createElement('button'),del=document.createElement('button');
      left.className='pname';name.type='button';name.className='alt';name.textContent=photo.name;name.onclick=()=>previewPhoto(photo);
      left.append(name,safeText('small',' · '+formatSize(photo.size),'psize'));
      del.type='button';del.className='warn';del.textContent='Delete';del.onclick=()=>deletePhoto(photo,li);
      li.append(left,del);list.append(li);
    }
  }catch(e){status.textContent='Could not read SD photo list: '+e.message}
}
function previewPhoto(photo){
  $('#photopreview').hidden=false;
  $('#photopreviewname').textContent=photo.name+' · '+formatSize(photo.size);
  $('#photopreviewimg').src='/api/photos/preview?slot='+photo.slot+'&t='+Date.now();
}
async function deletePhoto(photo,row){
  if(!confirm('Permanently delete '+photo.name+' from the SD card?'))return;
  const button=row.querySelector('button');button.disabled=true;
  try{
    const body=new URLSearchParams({slot:String(photo.slot),name:photo.name});
    const r=await fetch('/api/photos/delete',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body});
    if(!r.ok)throw new Error(await r.text());
    toast(photo.name+' deleted');loadPhotoList(photoPageStart);
  }catch(e){button.disabled=false;toast('Delete failed: '+e.message)}
}
$('#photoprev').onclick=()=>{if(photoPrevStack.length)loadPhotoList(photoPrevStack.pop())};
$('#photonext').onclick=()=>{if(photoNextStart>=0){photoPrevStack.push(photoPageStart);loadPhotoList(photoNextStart)}};
$('#previewclose').onclick=()=>{$('#photopreview').hidden=true;$('#photopreviewimg').removeAttribute('src')};
$('#photosdetails').addEventListener('toggle',()=>{if($('#photosdetails').open)loadPhotoList(photoPageStart)});
async function currentPhotoTick(){
  try{
    const r=await fetch('/api/current/info',{cache:'no-store'}),d=await r.json();
    $('#currentname').textContent=d.name||'No photo displayed';
    if(d.name&&d.name!==currentName){currentName=d.name;$('#currentphoto').src='/api/current.jpg?t='+Date.now()}
  }catch(e){$('#currentname').textContent='Current photo unavailable'}
}
currentPhotoTick();setInterval(currentPhotoTick,2000);

let qLoaded=false;
const fmtSz=n=>n<0?'not found':n>=1024?(n/1024).toFixed(1)+' KB':n+' B';
async function qInfo(){
  try{const d=await(await fetch('/api/quote/info')).json();
    if(d.sd===false){$('#stat').textContent='SD card not mounted';$('#stat').style.color='#e5534b'}
    $('#qinfo').innerHTML='<dt>quotes.fnt</dt><dd>'+fmtSz(d.fnt)+'</dd><dt>quotes.txt</dt><dd>'+fmtSz(d.txt)+'</dd>';
  }catch(e){$('#qinfo').textContent='SD card not readable'}
}
async function qLoad(){
  $('#qload').disabled=true;$('#qload').textContent='Loading…';
  try{
    const r=await fetch('/api/quote/text');const t=await r.text();
    if(!r.ok)throw new Error(t||('HTTP '+r.status));
    $('#qtxt').value=t;qLoaded=true;toast(t.length?'quotes.txt reloaded':'quotes.txt is empty');
  }catch(e){toast(e.message)}finally{$('#qload').disabled=false;$('#qload').textContent='Reload'}
}
$('#qed').addEventListener('toggle',()=>{if($('#qed').open&&!qLoaded)qLoad()});
$('#qload').onclick=()=>{qLoaded=false;qLoad()};
$('#qsave').onclick=async()=>{
  const v=$('#qtxt').value;
  if(!v.trim())return toast('quotes.txt is empty - nothing saved');
  try{toast('Saving…');await sendFile('/api/quote/txt',new Blob([v],{type:'text/plain'}),'quotes.txt');toast('quotes.txt saved');qLoaded=true;qInfo()}
  catch(e){toast(e.message)}
};
async function qUp(inp,ext,url,name,statusId){
  const f=inp.files[0];inp.value='';if(!f)return;
  if(!f.name.toLowerCase().endsWith(ext))return toast('Please choose a '+ext+' file');
  if(!confirm('Replace '+name+' on the SD card with "'+f.name+'"?'))return;
  $(statusId).textContent='Uploading…';
  try{
    await sendFile(url,f,name,pc=>$(statusId).textContent='Uploading '+pc+'%');
    $(statusId).textContent='done';toast(name+' uploaded');qInfo();
    if(name==='quotes.txt'&&$('#qed').open){qLoaded=false;qLoad()}else if(name==='quotes.txt')qLoaded=false;
  }catch(e){$(statusId).textContent='failed';toast(e.message)}
}
$('#qfnt').onchange=()=>qUp($('#qfnt'),'.fnt','/api/quote/fnt','quotes.fnt','#qfntstatus');
$('#qtxtf').onchange=()=>qUp($('#qtxtf'),'.txt','/api/quote/txt','quotes.txt','#qtxtstatus');
$('#netpick').onchange=()=>{if($('#netpick').value)$('#ssid').value=$('#netpick').value};
$('#wxcheck').onclick=async()=>{
  const b=$('#wxcheck'),out=$('#wxresult');b.disabled=true;out.textContent='Saving location and checking weather…';
  try{
    const body=new URLSearchParams({city:$('#wxcity').value,lat:$('#wxlat').value,lon:$('#wxlon').value});
    const r=await fetch('/api/weather/test',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body});
    if(!r.ok)throw new Error(await r.text());
    const w=await r.json();out.textContent='Received: '+w.temp.toFixed(1)+'°C · High '+w.high.toFixed(1)+'°C · Low '+w.low.toFixed(1)+'°C';
  }catch(e){out.textContent='Weather check failed: '+e.message}
  finally{b.disabled=false}
};
qInfo();
</script></body></html>
)rawliteral";

// ---------------------------------------------------------------- page: dynamic part (settings)
static String ob;  // small output buffer so we send few, larger chunks

static void flushOut() {
  if (ob.length()) {
    server.sendContent(ob);
    ob = "";
  }
}

static void put(const String &s) {
  ob += s;
  if (ob.length() > 1200) flushOut();
}

static void selOpen(const char *label, const char *name) {
  put(String("<div><label>") + label + "</label><select name='" + name + "'>");
}

static void selClose() {
  put("</select></div>");
}

static void opt(int v, const char *label, int cur) {
  put("<option value='" + String(v) + "'" + (v == cur ? " selected" : "") + ">" + label + "</option>");
}

static void numField(const char *label, const char *name, int lo, int hi, int val) {
  put(String("<div><label>") + label + "</label><input name='" + name + "' type='number' min='" + lo + "' max='" + hi + "' value='" + val + "'></div>");
}

static void textField(const char *label, const char *name, const String &val, const char *type = "text") {
  put(String("<div><label>") + label + "</label><input id='" + name + "' name='" + name + "' type='" + type + "' value='" + esc(val) + "'></div>");
}

static void sendPage() {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html", "");
  server.sendContent_P(PAGE_1);
  ob = "";

  // ---- Slideshow
  put("<details open><summary>Slideshow</summary><div class='grid'>");
  numField("Seconds per photo", "speed", 2, 3600, settings.speedSec);
  selOpen("Transition effect", "trans");
  static const char *const en[] = {"Cut", "Dissolve", "Blinds", "Wipe", "Mix"};
  for (int i = 0; i <= TR_MIX; i++) opt(i, en[i], settings.transition);
  selClose();
  selOpen("Photo fit", "fit");
  opt(0, "Fill screen height", settings.fit);
  opt(1, "Whole photo (black bars)", settings.fit);
  selClose();
  selOpen("Date taken overlay", "taken");
  opt(1, "On", settings.showDateTaken);
  opt(0, "Off", settings.showDateTaken);
  selClose();
  put("</div></details>");

  // ---- Clock
  put("<details><summary>Clock &amp; time zone</summary><div class='grid'>");
  selOpen("Clock on photos", "clock");
  opt(1, "On", settings.clock);
  opt(0, "Off", settings.clock);
  selClose();
  selOpen("Clock position", "cpos");
  opt(0, "Bottom left", settings.clockPos);
  opt(1, "Bottom right", settings.clockPos);
  opt(2, "Top left", settings.clockPos);
  opt(3, "Top right", settings.clockPos);
  selClose();
  selOpen("Time format", "c24");
  opt(1, "24 hour", settings.clock24);
  opt(0, "12 hour", settings.clock24);
  selClose();
  put("<div><label>Time zone</label><select name='tz'>");
  static const char *const tzv[] = {"MDT6", "MST7MDT,M3.2.0,M11.1.0", "PST8PDT,M3.2.0,M11.1.0", "CST6CDT,M3.2.0,M11.1.0", "EST5EDT,M3.2.0,M11.1.0",
                                    "AKST9AKDT,M3.2.0,M11.1.0", "MST7", "HST10", "GMT0BST,M3.5.0/1,M10.5.0", "CET-1CEST,M3.5.0,M10.5.0",
                                    "EET-2EEST,M3.5.0/3,M10.5.0/4", "IST-5:30", "CST-8", "KST-9", "JST-9", "AEST-10AEDT,M10.1.0,M4.1.0/3", "UTC0"};
  static const char *const tzn[] = {"Alberta (UTC-6 all year)", "Canada / US Mountain", "US Pacific", "US Central", "US Eastern", "US Alaska", "US Arizona", "US Hawaii",
                                    "UK / Ireland", "Central Europe", "Eastern Europe", "India", "China", "Korea", "Japan", "Australia East", "UTC"};
  bool known = false;
  for (size_t i = 0; i < sizeof(tzv) / sizeof(tzv[0]); i++) {
    put(option(tzv[i], tzn[i], settings.tz));
    if (String(tzv[i]) == settings.tz) known = true;
  }
  if (!known) put(option(settings.tz, settings.tz, settings.tz));
  put("</select></div></div></details>");

  // ---- Display
  put("<details><summary>Display</summary><div class='grid'>");
  selOpen("Screen rotation", "rot");
  opt(0, "0 degrees", settings.rotation);
  opt(1, "90 degrees", settings.rotation);
  opt(2, "180 degrees", settings.rotation);
  opt(3, "270 degrees", settings.rotation);
  selClose();
  selOpen("Swap red and blue", "swap");
  opt(0, "Normal", settings.swapRB);
  opt(1, "Swap R &amp; B", settings.swapRB);
  selClose();
  selOpen("Invert colours", "invert");
  opt(0, "Normal", settings.invert);
  opt(1, "Inverted", settings.invert);
  selClose();
  numField("Maximum brightness (%)", "bright", 10, 100, settings.bright);
  put("</div></details>");

  // ---- Night mode
  put("<details><summary>Night mode</summary><div class='grid'>");
  selOpen("Night mode action", "night");
  opt(0, "Keep showing photos", settings.night);
  opt(1, "Dim clock only", settings.night);
  opt(2, "Screen off", settings.night);
  selClose();
  put("<div><label>Night starts</label><select name='ns'>" + hourOptions(settings.nightStart) + "</select></div>");
  put("<div><label>Night ends</label><select name='ne'>" + hourOptions(settings.nightEnd) + "</select></div>");
  put("</div></details>");

  // ---- Weather
  put("<details><summary>Weather</summary><div class='grid'>");
  textField("City", "wxcity", settings.wxCity);
  textField("Latitude", "wxlat", settings.wxLat != 0 ? String(settings.wxLat, 4) : String(""));
  textField("Longitude", "wxlon", settings.wxLon != 0 ? String(settings.wxLon, 4) : String(""));
  put("<div class='row'><button type='button' id='wxcheck'>Save &amp; check weather</button></div><div class='hint' id='wxresult' aria-live='polite'></div>");
  put("</div></details>");

  // ---- WiFi
  put("<details><summary>WiFi</summary><div class='grid'>");
  if (WiFi.status() == WL_CONNECTED) {
    put("<div><label>Currently connected</label><div class='hint'>" + esc(WiFi.SSID()) + " · " + esc(WiFi.localIP().toString()) +
        " · " + String((int)WiFi.RSSI()) + " dBm · channel " + String(WiFi.channel()) + "</div></div>");
  } else {
    put("<div><label>Currently connected</label><div class='hint'>Not connected</div></div>");
  }
  put("<div><label>Nearby WiFi networks</label><select id='netpick'><option value=''>Select a network…</option>" + gSsids + "</select></div>");
  put("<div><label>Network name (SSID)</label><input id='ssid' name='ssid' value='" + esc(settings.ssid) + "' autocomplete='off'></div>");
  textField("Password", "pass", settings.pass, "password");
  put("</div><div class='row'><a class='btn warn' href='/forget' onclick=\"return confirm('Forget all saved WiFi networks in range and restart?')\">Forget saved WiFi &amp; restart</a></div></details>");

  put("<div class='bar'><button type='submit'>Save all settings</button></div></section>");
  flushOut();
  server.sendContent_P(PAGE_2);
  server.sendContent("<script>const SW=" + String(tft.width()) + ",SH=" + String(tft.height()) + ";</script>");
  server.sendContent_P(PAGE_3);
  server.sendContent("");  // end of chunked response
}

// ---------------------------------------------------------------- settings save
static void handleSave() {
  auto num = [&](const char *k, long lo, long hi, long def) -> long { return server.hasArg(k) ? constrain(server.arg(k).toInt(), lo, hi) : def; };
  if (server.hasArg("ssid")) {
    const String s = server.arg("ssid");
    String p = server.arg("pass");
    char oldPw[64];
    if (!p.length() && savedPw(s.c_str(), oldPw)) p = oldPw;  // an empty password field must not wipe a saved password
    if (s.length() < sizeof(settings.ssid) && p.length() < sizeof(settings.pass)) {
      s.toCharArray(settings.ssid, sizeof(settings.ssid));
      p.toCharArray(settings.pass, sizeof(settings.pass));
      if (settings.ssid[0]) wifiSavedAdd(settings.ssid, settings.pass);
    }
  }
  if (server.hasArg("tz") && server.arg("tz").length() < sizeof(settings.tz)) server.arg("tz").toCharArray(settings.tz, sizeof(settings.tz));
  settings.speedSec = num("speed", 2, 3600, settings.speedSec);
  settings.transition = num("trans", 0, TR_MIX, settings.transition);
  settings.fit = num("fit", 0, 1, settings.fit);
  settings.showDateTaken = num("taken", 0, 1, settings.showDateTaken);
  settings.clock = num("clock", 0, 1, settings.clock);
  settings.clockPos = num("cpos", 0, 3, settings.clockPos);
  settings.clock24 = num("c24", 0, 1, settings.clock24);
  settings.rotation = num("rot", 0, 3, settings.rotation);
  settings.invert = num("invert", 0, 1, settings.invert);
  settings.swapRB = num("swap", 0, 1, settings.swapRB);
  settings.bright = num("bright", 10, 100, settings.bright);
  settings.night = num("night", 0, NIGHT_SCREEN_OFF, settings.night);
  settings.nightStart = num("ns", 0, 23, settings.nightStart);
  settings.nightEnd = num("ne", 0, 23, settings.nightEnd);
  if (server.hasArg("wxcity")) {
    String c = server.arg("wxcity");
    c.trim();
    if (c.length() < sizeof(settings.wxCity)) {
      c.toCharArray(settings.wxCity, sizeof(settings.wxCity));
    }
  }
  if (server.hasArg("wxlat") && server.hasArg("wxlon")) {
    settings.wxLat = server.arg("wxlat").toFloat();
    settings.wxLon = server.arg("wxlon").toFloat();
  }
  settingsSave();
  saved = true;
  server.send(200, "text/html", "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
                                "<body style='font:18px system-ui;background:#111;color:#eee;padding:24px'><h2>Saved</h2><p>The frame restarts now.</p>");
}

// ---------------------------------------------------------------- SD uploads (photos + quote files)
static bool upOk = false, upActive = false;
static bool uploadQueueActive = false;
static uint32_t uploadQueueSeen = 0;
static String upErr;

static String safeName(String n) {
  int s = max(n.lastIndexOf('/'), n.lastIndexOf('\\'));
  if (s >= 0) n = n.substring(s + 1);
  String o;
  for (size_t i = 0; i < n.length(); i++) {
    const char c = n[i];
    if (isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_' || c == ' ' || (unsigned char)c >= 0x80) o += c;
    else o += '_';
  }
  o.trim();
  while (o.startsWith(".") || o.startsWith("_")) o.remove(0, 1);  // the slideshow skips names that start with . or _
  if (o.length() > 80) o = o.substring(o.length() - 80);
  String low = o;
  low.toLowerCase();
  if (low == "logo.jpg") o = "logo_photo.jpg";                    // logo.jpg is not shown as a photo
  return o;
}

static bool isJpg(String n) {
  n.toLowerCase();
  return n.endsWith(".jpg") || n.endsWith(".jpeg");
}

// fixedName == nullptr: a photo, stored in the SD root under its own (cleaned) name.
// Otherwise the file is stored as quote/<fixedName>. All SD access goes through photos.cpp.
static void handleUpload(const char *fixedName) {
  HTTPUpload &u = server.upload();
  if (u.status == UPLOAD_FILE_START) {
    upOk = false;
    upActive = false;
    upErr = "";
    photosUploadAbort();
    if (fixedName) {
      upActive = photosUploadBegin(QUOTE_DIR, fixedName, upErr);
    } else {
      const String n = safeName(u.filename);
      if (!n.length() || !isJpg(n)) {
        upErr = "Only JPG photos are supported";
        return;
      }
      upActive = photosUploadBegin(nullptr, n.c_str(), upErr);
    }
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (upActive && !photosUploadWrite(u.buf, u.currentSize)) {
      upErr = "SD write failed (card full?)";
      photosUploadAbort();
      upActive = false;
    }
  } else if (u.status == UPLOAD_FILE_END) {
    if (upActive) {
      upOk = photosUploadFinish(upErr);
      upActive = false;
      if (upOk && !fixedName) photoUploaded = true;
    }
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    photosUploadAbort();
    upActive = false;
    upOk = false;
    upErr = "Upload aborted";
  }
}

static void uploadDone() {
  if (upOk) {
    server.send(200, "application/json", "{\"ok\":true}");
  } else {
    server.send(400, "application/json", String("{\"ok\":false,\"error\":\"") + (upErr.length() ? upErr : String("No file received")) + "\"}");
  }
  upOk = false;
  upErr = "";
}

static void setupRoutes() {
  server.on("/", HTTP_GET, sendPage);
  server.on("/save", HTTP_POST, handleSave);

  server.on("/forget", HTTP_GET, []() {
    // The old code called wifiSavedAdd("", "") which removed nothing, so every saved
    // network stayed and the frame kept connecting to them. Forget every saved network
    // that is in range, plus the current one.
    char pw[64];
    for (int i = 0; i < gScanN; i++)
      if (savedPw(gScan[i].c_str(), pw)) wifiSavedAdd(gScan[i].c_str(), "");
    // answer first: netForgetWifi() switches the radio off, after that nothing can be sent
    server.send(200, "text/html", "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
                                  "<body style='font:18px system-ui;background:#111;color:#eee;padding:24px'><h2>WiFi Cleared</h2><p>Saved credentials forgotten. Restarting...</p>");
    delay(300);
    netForgetWifi(settings.ssid);
    delay(1200);
    ESP.restart();
  });

  // photos
  server.on("/api/upload", HTTP_POST, uploadDone, []() { handleUpload(nullptr); });
  server.on("/api/upload/session", HTTP_POST, []() {
    uploadQueueActive = server.arg("active") == "1";
    uploadQueueSeen = millis();
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/current/info", HTTP_GET, []() {
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", String("{\"name\":") + jsonString(photosLastName()) + "}");
  });
  server.on("/api/current.jpg", HTTP_GET, []() {
    SdBaseFile file;
    if (!photosOpenCurrent(file)) { server.send(404, "text/plain", "No current photo"); return; }
    const uint32_t size = file.fileSize();
    server.sendHeader("Cache-Control", "no-store");
    server.setContentLength(size);
    server.send(200, "image/jpeg", "");
    uint8_t buffer[1024];
    int n;
    while ((n = file.read(buffer, sizeof(buffer))) > 0) server.sendContent((const char *)buffer, (size_t)n);
    file.close();
  });
  server.on("/api/photos/preview", HTTP_GET, []() {
    const long slot = server.arg("slot").toInt();
    if (slot < 0 || slot > UINT16_MAX) { server.send(400, "text/plain", "Invalid photo slot"); return; }
    PhotoRef photo;
    photo.pos = (uint32_t)slot * 32UL;
    SdBaseFile file;
    if (!photosOpen(photo, file)) { server.send(404, "text/plain", "Photo not found"); return; }
    const uint32_t size = file.fileSize();
    server.sendHeader("Cache-Control", "no-store");
    server.setContentLength(size);
    server.send(200, "image/jpeg", "");
    uint8_t buffer[1024];
    int n;
    while ((n = file.read(buffer, sizeof(buffer))) > 0) server.sendContent((const char *)buffer, (size_t)n);
    file.close();
  });
  server.on("/api/photos", HTTP_GET, []() {
    const long rawStart = server.arg("start").toInt();
    if (rawStart < 0 || rawStart > UINT16_MAX) { server.send(400, "application/json", "{\"ok\":false,\"error\":\"Invalid page cursor\"}"); return; }
    PhotoListItem items[40];
    size_t count = 0;
    uint32_t nextSlot = (uint32_t)rawStart;
    if (!photosListPage((uint32_t)rawStart, items, 40, count, nextSlot)) {
      server.send(503, "application/json", "{\"ok\":false,\"error\":\"SD card unavailable\"}");
      return;
    }
    String json = "{\"ok\":true,\"items\":[";
    for (size_t i = 0; i < count; i++) {
      if (i) json += ',';
      json += "{\"slot\":" + String(items[i].slot) + ",\"size\":" + String(items[i].size) + ",\"name\":" + jsonString(items[i].name) + "}";
    }
    json += "],\"next\":" + String(count == 40 && nextSlot > (uint32_t)rawStart ? (long)nextSlot : -1L) + "}";
    server.send(200, "application/json; charset=utf-8", json);
  });
  server.on("/api/photos/delete", HTTP_POST, []() {
    const long slot = server.arg("slot").toInt();
    const String name = server.arg("name");
    if (slot < 0 || slot > UINT16_MAX || !photosDeleteAt((uint32_t)slot, name.c_str())) {
      server.send(400, "text/plain; charset=utf-8", "Photo not found or could not be deleted");
      return;
    }
    photoUploaded = true;
    server.send(200, "application/json", "{\"ok\":true}");
  });

  // quote files: /quotes/quotes.fnt and /quotes/quotes.txt
  server.on("/api/quote/fnt", HTTP_POST, uploadDone, []() { handleUpload(QUOTE_FNT_NAME); });
  server.on("/api/quote/txt", HTTP_POST, uploadDone, []() { handleUpload(QUOTE_TXT_NAME); });

  server.on("/api/quote/info", HTTP_GET, []() {
    server.sendHeader("Cache-Control", "no-store");
    const long fnt = photosFileSize(QUOTE_FNT_PATH), txt = photosFileSize(QUOTE_TXT_PATH);
    const bool sd = fnt != -2 && txt != -2;
    server.send(200, "application/json", String("{\"sd\":") + (sd ? "true" : "false") + ",\"fnt\":" + String(fnt < 0 ? -1L : fnt) + ",\"txt\":" + String(txt < 0 ? -1L : txt) + "}");
  });

  server.on("/api/quote/text", HTTP_GET, []() {
    server.sendHeader("Cache-Control", "no-store");
    const long size = photosFileSize(QUOTE_TXT_PATH);
    if (size == -2) { server.send(500, "text/plain; charset=utf-8", "SD card not readable"); return; }
    if (size < 0) { server.send(404, "text/plain; charset=utf-8", "quotes.txt not found in /quotes"); return; }
    String text;
    switch (photosReadText(QUOTE_TXT_PATH, text, QUOTE_EDIT_MAX)) {
      case 0: server.send(200, "text/plain; charset=utf-8", text); break;
      case 1: server.send(404, "text/plain; charset=utf-8", "quotes.txt not found in /quotes"); break;
      case 2: server.send(413, "application/json", "{\"ok\":false,\"error\":\"quotes.txt is over 64 KB - too large to edit here, upload a new file instead\"}"); break;
      default: server.send(500, "application/json", "{\"ok\":false,\"error\":\"SD card not readable - check the card\"}"); break;
    }
  });

  server.on("/api/weather/test", HTTP_POST, []() {
    String city = server.arg("city");
    city.trim();
    if (city.length() >= sizeof(settings.wxCity)) { server.send(400, "text/plain", "City name is too long"); return; }
    settings.wxCity[0] = 0;
    if (city.length()) city.toCharArray(settings.wxCity, sizeof(settings.wxCity));
    settings.wxLat = server.arg("lat").toFloat();
    settings.wxLon = server.arg("lon").toFloat();
    if (settings.wxLat < -90 || settings.wxLat > 90 || settings.wxLon < -180 || settings.wxLon > 180) {
      server.send(400, "text/plain", "Latitude must be -90..90 and longitude -180..180");
      return;
    }
    if (!settings.wxCity[0] && settings.wxLat == 0 && settings.wxLon == 0) {
      server.send(400, "text/plain", "Enter a city or coordinates");
      return;
    }
    settingsSave();
    if (!weatherPreviewFetch()) { server.send(502, "text/plain; charset=utf-8", weatherStatus()); return; }
    const WxData &w = weatherGet();
    server.send(200, "application/json", String("{\"temp\":") + String(w.temp, 1) + ",\"high\":" + String(w.hi, 1) + ",\"low\":" + String(w.lo, 1) + "}");
  });

  server.onNotFound([]() {
    server.sendHeader("Location", "http://192.168.4.1/", true);
    server.send(302, "text/plain", "");
  });
}

void portalRun() {
  saved = false;
  wifiOff();
  gfxMessage("Web setup", "Starting...", nullptr, TFT_CYAN);
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);  // modem sleep is what makes the page drop its connection
  WiFi.setAutoReconnect(true);
  WiFi.setTxPower(WIFI_POWER_19_5dBm);  // the 11 dBm used for the background clock sync is too weak for a web page
  gSsids = "";
  gScanN = 0;
  const int n = WiFi.scanNetworks();  // scan BEFORE connecting: scanning hops channels and would cut the link
  for (int i = 0; i < n && i < 32; i++) {
    const String ssid = WiFi.SSID(i);
    if (!ssid.length()) continue;
    gSsids += "<option value=\"" + esc(ssid) + "\">" + esc(ssid) + " (" + String((int)WiFi.RSSI(i)) + " dBm)</option>";
    if (gScanN < 16) gScan[gScanN++] = ssid;
  }
  WiFi.scanDelete();

  String staIp;
  if (settings.ssid[0]) {
    gfxMessage("Web setup", "Connecting to your WiFi...", nullptr, TFT_CYAN);
    WiFi.begin(settings.ssid, settings.pass);
    for (uint32_t t = millis(); millis() - t < 15000 && WiFi.status() != WL_CONNECTED;) {
      delay(100);
      yield();
    }
    if (WiFi.status() == WL_CONNECTED) {
      staIp = WiFi.localIP().toString();
      lastIp = staIp;
    }
  }
  // Start the setup access point on the SAME channel as the router. On a different channel
  // the radio keeps hopping between the two and the link to the router drops.
  WiFi.softAP("CYD-Frame-Setup", nullptr, staIp.length() ? WiFi.channel() : 1);

  if (!routesReady) {  // register the handlers only once, even if the portal is opened again
    setupRoutes();
    routesReady = true;
  }
  server.begin();

  auto showAddr = [&]() {
    String l1 = staIp.length() ? "Same WiFi:  http://" + staIp : "Home WiFi not connected";
    gfxMessage("Web setup", l1.c_str(), "or WiFi CYD-Frame-Setup:  192.168.4.1", TFT_CYAN);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(0x7BEF, TFT_BLACK);
    tft.drawString("Open the address in a phone browser", tft.width() / 2, 168, 2);
    tft.drawString("Touch the screen to leave", tft.width() / 2, 190, 2);
  };
  showAddr();

  const uint32_t t0 = millis();
  uint32_t lastChk = millis();
  while (!saved && (millis() - t0 < 600000UL || upActive || (uploadQueueActive && millis() - uploadQueueSeen < 45000UL))) {
    server.handleClient();
    if (uploadQueueActive && millis() - uploadQueueSeen >= 45000UL && !upActive) uploadQueueActive = false;
    if (settings.ssid[0] && millis() - lastChk > 8000) {  // keep the home WiFi link alive
      lastChk = millis();
      if (WiFi.status() != WL_CONNECTED) {
        staIp = "";
        WiFi.reconnect();
      } else if (!staIp.length()) {
        staIp = WiFi.localIP().toString();
        lastIp = staIp;
        showAddr();
      }
    }
    int x, y;
    if (!upActive && !uploadQueueActive && millis() - t0 > 2500 && touchPoll(x, y) == G_TAP) break;
    delay(2);
  }
  server.stop();
  WiFi.softAPdisconnect(true);
  wifiOff();
  if (photoUploaded && !saved) {
    // new photos were added: read the folder again so the slideshow sees them (also for a card that was empty before)
    gfxMessage("Web setup", "Reading the photos...", nullptr, TFT_CYAN);
    photosBegin();
    photoUploaded = false;
  }
  if (saved) {
    gfxMessage("Saved", "Restarting...", nullptr, TFT_GREEN);
    delay(900);
    ESP.restart();
  }
}
