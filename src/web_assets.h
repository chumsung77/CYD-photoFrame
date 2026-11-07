// Single-page web UI, served from flash.
#pragma once

static const char INDEX_HTML[] PROGMEM = R"rawliteral(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>PhotoFrame</title>
<link rel="icon" href="data:,">
<style>
:root{--bg:#14161a;--card:#1e2128;--fg:#e8eaed;--mut:#9aa0a6;--acc:#4caf50;--acc2:#3d8b40;--line:#2d313a}
*{box-sizing:border-box}
body{margin:0;font:15px/1.45 system-ui,Segoe UI,Roboto,sans-serif;background:var(--bg);color:var(--fg)}
header{padding:14px 16px;background:#0e1013;border-bottom:1px solid var(--line);display:flex;justify-content:space-between;align-items:baseline;flex-wrap:wrap;gap:6px}
h1{margin:0;font-size:20px}h1 small{color:var(--mut);font-weight:400;font-size:13px}
h2{margin:0 0 10px;font-size:16px}
main{max-width:900px;margin:0 auto;padding:12px;display:grid;gap:12px}
.card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:14px}
.screen{background:#000;border-radius:8px;aspect-ratio:4/3;max-width:420px;margin:0 auto;overflow:hidden}
.screen img{width:100%;height:100%;object-fit:contain;display:block}
#curname{text-align:center;color:var(--mut);margin:8px 0;word-break:break-all;min-height:1.4em}
.row{display:flex;flex-wrap:wrap;gap:8px;justify-content:center;margin-top:8px}
button,.btn{background:var(--acc);color:#fff;border:0;border-radius:8px;padding:9px 16px;font:inherit;cursor:pointer;text-decoration:none;display:inline-block}
button:hover,.btn:hover{background:var(--acc2)}
button.alt,.btn.alt{background:#363b46}button.alt:hover{background:#444a57}
#drop{border:2px dashed #3b414d;border-radius:10px;padding:16px;text-align:center;color:var(--mut)}
#drop.over{border-color:var(--acc);background:#1b2a1d}
#uplist{list-style:none;margin:8px 0 0;padding:0;font-size:13px}
#uplist li{display:flex;gap:8px;justify-content:space-between;padding:3px 0;border-bottom:1px solid var(--line)}
#uplist .err{color:#e5534b}#uplist .ok{color:var(--acc)}
form.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(230px,1fr));gap:12px}
form.grid label{display:block;color:var(--mut);font-size:13px}
form.grid input[type=number],form.grid select{width:100%;padding:7px;border-radius:6px;border:1px solid #3b414d;background:#14161a;color:var(--fg);font:inherit}
form.grid input[type=range]{width:100%}
.chk{display:flex!important;gap:8px;align-items:center;color:var(--fg)!important;font-size:15px!important}
dl{display:grid;grid-template-columns:auto 1fr;gap:4px 14px;margin:0}dt{color:var(--mut)}dd{margin:0;text-align:right}
#msg{position:fixed;left:50%;bottom:16px;transform:translateX(-50%);background:#000c;padding:8px 16px;border-radius:20px;display:none;max-width:90%}
</style>
</head>
<body>
<header><h1>PhotoFrame <small id="ver"></small></h1><div id="stat" style="color:var(--mut)"></div></header>
<main>
</main>
<div id="msg"></div>
</body>
</html>
)rawliteral";