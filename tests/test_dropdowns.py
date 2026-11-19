#!/usr/bin/env python3
"""Exercise the deployed viewer menus against a frozen frame, using Firefox headless."""
import json
import os
from pathlib import Path
import subprocess
import signal
import tempfile
import threading
import time
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

base = os.environ.get('FARGO_VIEWER_URL', 'http://127.0.0.1:8088')
meta = json.load(urllib.request.urlopen(base + '/meta'))
assert meta['index_last'] is not None, 'viewer has no frames'
idx = meta['index_last']
meta['index_first'] = meta['index_last'] = idx
frame = urllib.request.urlopen(base + '/frame?at=' + str(idx)).read()
result = []
script = r'''<img src="/delay" style="display:none"><script>
const errors=[]; window.addEventListener('error',e=>errors.push(String(e.error||e.message)));
function menu(i){return document.querySelectorAll('details')[i]}
function open(i){menu(i).querySelector('summary').click()}
function choose(i,text){let b=[...menu(i).querySelectorAll('button')].find(x=>x.textContent.trim()===text);if(!b)throw Error('missing '+text);b.click()}
function bar(){return [...document.querySelectorAll('canvas')].find(c=>c.height===38).toDataURL()}
let gas,dust,profile,checks={};
setTimeout(()=>{try{gas=bar();profile=document.querySelector('svg').innerHTML;open(3);checks.opened=menu(3).open}catch(e){errors.push(String(e))}},1500);
setTimeout(()=>{try{checks.survivedUpdates=menu(3).open;choose(3,'dust 1 density · St 0.1')}catch(e){errors.push(String(e))}},2400);
setTimeout(()=>{try{dust=bar();checks.dustLabel=menu(3).querySelector('summary').textContent.includes('dust 1');checks.profileChanged=profile!==document.querySelector('svg').innerHTML;open(3);choose(3,'gas density')}catch(e){errors.push(String(e))}},3300);
setTimeout(()=>{try{checks.dustChanged=dust!==gas;checks.gasRestored=bar()===gas;open(2);choose(2,'frame: inertial');open(1);choose(1,'colour: linear');open(0);choose(0,'20 fps')}catch(e){errors.push(String(e))}},4200);
setTimeout(()=>{try{checks.remaining=[0,1,2].map(i=>menu(i).querySelector('summary').textContent);open(3);document.body.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true}));checks.outsideCloses=!menu(3).open;fetch('/report?'+encodeURIComponent(JSON.stringify({checks,errors})))}catch(e){fetch('/report?'+encodeURIComponent(JSON.stringify({checks,errors:[...errors,String(e)]}))) }},5100);
</script>'''.encode()
class Handler(BaseHTTPRequestHandler):
    def log_message(self,*args): pass
    def do_GET(self):
        from urllib.parse import unquote
        if self.path == '/delay': time.sleep(7); self.send_response(204); self.end_headers(); return
        if self.path.startswith('/report?'):
            result.append(json.loads(unquote(self.path.partition('?')[2]))); self.send_response(204); self.end_headers(); return
        if self.path.startswith('/meta'): data=json.dumps(meta).encode(); content='application/json'
        elif self.path.startswith('/frame'): data=frame; content='application/octet-stream'
        else:
            with urllib.request.urlopen(base+self.path) as r: data=r.read(); content=r.headers.get('Content-Type','application/octet-stream')
        if self.path=='/': data=data.replace(b'</body>',script+b'</body>')
        self.send_response(200); self.send_header('Content-Type',content); self.end_headers(); self.wfile.write(data)
server=ThreadingHTTPServer(('127.0.0.1',0),Handler)
threading.Thread(target=server.serve_forever,daemon=True).start()
with tempfile.TemporaryDirectory(prefix='fargo-dropdown-') as tmp:
    url=f'http://127.0.0.1:{server.server_port}/'
    browser=os.environ.get('FARGO_TEST_BROWSER', 'firefox')
    if browser.endswith('vivaldi'):
        cmd=[browser,'--headless','--no-sandbox','--disable-gpu',f'--user-data-dir={tmp}',url]
    else:
        cmd=[browser,'--headless','--no-remote','--profile',tmp,'--screenshot',str(Path(tmp)/'test.png'),url]
    proc=subprocess.Popen(cmd,env={**os.environ,'MOZ_HEADLESS':'1'},stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,start_new_session=True)
    try:
        for _ in range(200):
            if result or proc.poll() is not None: break
            time.sleep(.1)
    finally:
        if proc.poll() is None: os.killpg(proc.pid,signal.SIGTERM)
        proc.wait(timeout=10)
server.shutdown()
assert result, 'browser did not report results'
r=result[0]; assert not r['errors'], r
for name in ('opened','survivedUpdates','dustLabel','profileChanged','dustChanged','gasRestored','outsideCloses'): assert r['checks'].get(name), r
assert all(want in actual for want,actual in zip(('20 fps','colour: linear','frame: inertial'),r['checks']['remaining'])),r
print('PASS: menus open and stay open through updates; all selections, linked views and outside dismissal')
