// Live LAN browser regression. Only selects/stops cameras; never arms or drives.
import fs from 'node:fs';
import path from 'node:path';
import {spawn} from 'node:child_process';
import {setTimeout as delay} from 'node:timers/promises';
const out=process.env.ROBOT_TEST_OUTPUT || path.resolve('output/lan-camera-browser-check');
const base=process.env.ROBOT_URL || 'http://192.168.4.1/';
fs.mkdirSync(out,{recursive:true});
const profile=path.join(out,'isolated-browser-'+Date.now());fs.mkdirSync(profile,{recursive:true});
const browser=spawn(process.env.CHROME_PATH || 'C:/Program Files/Google/Chrome/Application/chrome.exe',[
 '--headless=new','--disable-gpu','--no-first-run','--no-default-browser-check',
 '--remote-debugging-port=0','--user-data-dir='+profile,'about:blank'
],{windowsHide:true,stdio:['ignore','ignore','pipe']});
let stderr='';browser.stderr.on('data',b=>{stderr+=b.toString();});
const result={network:[],errors:[],samples:[],runs:[],responses:[]};
let socket,serial=0;const waiting=new Map();
function send(method,params={}) {
 const id=++serial;
 return new Promise((resolve,reject)=>{
  const timer=setTimeout(()=>{waiting.delete(id);reject(new Error(method+' timeout'));},12000);
  waiting.set(id,{resolve,reject,timer});socket.send(JSON.stringify({id,method,params}));
 });
}
async function evaluate(expression){return (await send('Runtime.evaluate',{expression,returnByValue:true,awaitPromise:true})).result?.value;}
try {
 let port;
 for(let i=0;i<60;i++) {
  const file=path.join(profile,'DevToolsActivePort');
  if(fs.existsSync(file)){port=fs.readFileSync(file,'utf8').split('\n')[0];break;}
  await delay(250);
 }
 if(!port)throw new Error('Headless Chrome did not start');
 const tabs=await (await fetch('http://127.0.0.1:'+port+'/json/list')).json();
 const target=tabs.find(t=>t.type==='page');socket=new WebSocket(target.webSocketDebuggerUrl);
 await new Promise((resolve,reject)=>{socket.addEventListener('open',resolve,{once:true});socket.addEventListener('error',reject,{once:true});});
 socket.addEventListener('message',event=>{
  const m=JSON.parse(event.data);
  if(m.id){const p=waiting.get(m.id);if(p){clearTimeout(p.timer);waiting.delete(m.id);m.error?p.reject(new Error(m.error.message)):p.resolve(m.result);}return;}
  if(m.method==='Network.requestWillBeSent' && /camera|:81/.test(m.params.request.url))result.network.push({event:'request',id:m.params.requestId,url:m.params.request.url});
  if(m.method==='Network.responseReceivedExtraInfo' && result.network.some(r=>r.id===m.params.requestId && r.url.includes(':81/'))) result.responses.push(m.params);
  if(m.method==='Network.loadingFailed')result.errors.push({event:'loadingFailed',...m.params});
  if(m.method==='Log.entryAdded' && ['error','warning'].includes(m.params.entry.level))result.errors.push({event:'browserLog',...m.params.entry});
  if(m.method==='Runtime.exceptionThrown')result.errors.push({event:'exception',details:m.params.exceptionDetails});
 });
 await send('Page.enable');await send('Runtime.enable');await send('Network.enable');await send('Log.enable');
 await send('Page.navigate',{url:base});
 let ready=false;
 for(let i=0;i<50;i++){ready=await evaluate('!!document.getElementById("cameraWork") && typeof document.getElementById("cameraWork").onclick === "function"');if(ready)break;await delay(300);}
 if(!ready)throw new Error('Camera homepage did not initialize');
 result.origin=await evaluate('location.href');
 for(const camera of ['cameraFront','cameraWork','cameraFront']) {
  await evaluate('document.getElementById('+JSON.stringify(camera)+').click()');
  const run={camera,samples:[]};result.runs.push(run);
  for(let i=0;i<9;i++) {
   await delay(1000);
   const sample=await evaluate('({message:document.getElementById("cameraMessage").textContent,hidden:document.getElementById("cameraImage").hidden,width:document.getElementById("cameraImage").naturalWidth,source:document.getElementById("cameraImage").src})');
   result.samples.push(sample);run.samples.push(sample);
  }
  run.displayed=run.samples.some(s=>!s.hidden && s.width>0);
  run.distinctImages=new Set(run.samples.filter(s=>!s.hidden && s.width>0).map(s=>s.source)).size;
  console.log(JSON.stringify({camera,displayed:run.displayed,distinctImages:run.distinctImages,messages:[...new Set(run.samples.map(s=>s.message))]}));
 }
 await evaluate('document.getElementById("cameraPause").click()');await delay(500);
 result.displayed=result.runs.every(r=>r.displayed && r.distinctImages>=3);
 result.duplicateCors=result.responses.some(r=>Object.entries(r.headers).some(([k,v])=>k.toLowerCase()==="access-control-allow-origin" && v.trim()!=="*"));
 result.passed=result.displayed && !result.duplicateCors && !result.errors.some(e=>e.corsErrorStatus || e.category==="cors");
 if(!result.passed)process.exitCode=1;
 console.log(JSON.stringify({origin:result.origin,passed:result.passed,displayed:result.displayed,duplicateCors:result.duplicateCors,messages:[...new Set(result.samples.map(s=>s.message))],errors:result.errors.slice(0,8)},null,2));
} catch(e){process.exitCode=1;result.error=String(e);console.log(JSON.stringify({error:String(e),stderr:stderr.slice(-1500)}));}
finally {
 fs.writeFileSync(path.join(out,'browser-verification-'+Date.now()+'.json'),JSON.stringify(result,null,2));
 if(socket?.readyState===1){try{await send('Browser.close');}catch{ }socket.close();}
 if(browser.exitCode===null)browser.kill();
}
