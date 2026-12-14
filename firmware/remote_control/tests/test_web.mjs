// Executes the actual page script in Node with a small browser-environment stub.
import fs from 'node:fs';
import vm from 'node:vm';
import assert from 'node:assert/strict';
const html=fs.readFileSync(new URL('../esp32/RemoteControl/index.html',import.meta.url),'utf8');
const script=html.match(/<script>([\s\S]*?)<\/script>/)[1];
const elements=new Map(),events={},docEvents={},requests=[],beacons=[];
const element=id=>{
 if(!elements.has(id))elements.set(id,{value:'20',textContent:'',disabled:false,
 classList:{add(){},remove(){}},matches(){return false;}});
 return elements.get(id);
};
const buttons=[...'qweasd'].map(key=>({...element('key-'+key),dataset:{key},setPointerCapture(){}}));
let status={online:true,armed:false,estop:false,owner:false,left:0,right:0,
 upper:{available:true,mixer_output:false,pump_output:false}};
let rejectDrive=false,rejectStatus=false,delayedArm=null,delayedStatus=null,delayedDrive=null;
let confirmArm=true,driveAbort=null,actuatorError=null;
const timers=new Map();
let timerCount=0;
const context=vm.createContext({
 document:{getElementById:element,querySelectorAll:()=>buttons,hidden:false,
 addEventListener:(type,fn)=>docEvents[type]=fn},
 window:{addEventListener:(type,fn)=>events[type]=fn},
 navigator:{sendBeacon:(path)=>{beacons.push(path);return true;}},
 AbortController,AbortSignal,URLSearchParams,performance,setInterval:()=>1,
 renderWheelPID(){}, // wheel widget has a separate script; these tests exercise remote-control buttons
 setTimeout:(fn,delay)=>{timers.set(++timerCount,{fn,delay});return timerCount;},
 clearTimeout:id=>timers.delete(id),console,
 fetch:async(path,options={})=>{
  const body=Object.fromEntries(options.body||[]);requests.push({path,body});
  if(path==='/api/status'){
   if(rejectStatus)throw Error('status polling timeout');
   const sampled=status;
   if(delayedStatus)await delayedStatus;
   return{ok:true,json:async()=>sampled};
  }
  if(path==='/api/arm'){
   if(delayedArm)await delayedArm.promise;
   status={...status,armed:confirmArm,owner:true};return{ok:true,json:async()=>({token:1234})};
  }
  if(path==='/api/drive'){
   if(rejectDrive)throw Error('network');
   if(driveAbort)await new Promise((_,reject)=>options.signal.addEventListener('abort',()=>reject(driveAbort)));
   if(delayedDrive)await delayedDrive;
   if(body.mode && actuatorError)return{ok:true,json:async()=>({accepted:false,actuator_error:actuatorError,status})};
  }
  return{ok:true,json:async()=>({accepted:true,status:body.status==='1'?status:undefined})};
 }
});
vm.runInContext(script,context);
const settle=()=>new Promise(resolve=>setImmediate(resolve));
const key=(name,repeat=false)=>({key:name,code:name===' '?'Space':'',repeat,
 target:element('body'),preventDefault(){}});
const run=code=>vm.runInContext(code,context);
const refresh=()=>run('lastStatusAt=-Infinity; token ? tick() : poll()');
await settle();
events.keydown(key('w'));assert.equal(run('held'),''); // cannot move before arm
rejectStatus=true;await run('poll()');
assert.match(element('status').textContent,/正在自动重试/);
rejectStatus=false;
const stopCount=beacons.length;
events.blur();assert.equal(beacons.length,stopCount,'inactive tab must not stop the active operator');
confirmArm=false;
await element('arm').onclick();assert.equal(run('token'),1234);
assert.equal(requests.filter(r=>r.path==='/api/drive').at(-1).body.left,'0');
events.keydown(key('w'));assert.equal(run('held'),''); // wait for STM32 armed status
confirmArm=true;status={...status,armed:true};
await refresh();
assert.equal(element('mixer').disabled,false);
element('mixer').onclick();await settle();
assert.equal(requests.at(-1).body.mixer,'1');assert.equal(requests.at(-1).body.pump,'0');
element('pump').onclick();await settle();
assert.equal(requests.at(-1).body.mixer,'1');assert.equal(requests.at(-1).body.pump,'1');
status={...status,upper:{available:true,mixer_output:true,pump_output:true,gpio_available:true,gpio_latch_mask:3,gpio_pin_mask:3}};
await refresh();
assert.match(element('upperStatus').textContent,/PG12 高／高/);
assert.match(element('upperStatus').textContent,/不代表泵已获得 12V/);
element('mixer').onclick();await settle();
assert.equal(requests.at(-1).body.mixer,'0');assert.equal(requests.at(-1).body.pump,'1');
status={...status,upper:{available:false}};await refresh();
assert.equal(run('token'),0);assert.equal(run('wantPump'),false);assert.equal(element('pump').disabled,true);
status={...status,upper:{available:true,mixer_output:false,pump_output:false}};
await element('arm').onclick();await refresh();
const requestCount=requests.length;
await run('poll()');
assert.equal(requests.length,requestCount,'active heartbeat carries status without parallel polling');
assert.equal(run('token'),1234);assert.equal(run('ready'),true);
let resolveDrive;
delayedDrive=new Promise(resolve=>resolveDrive=resolve);
events.keydown(key('w'));await settle();
assert.equal(requests.at(-1).body.left,'200');assert.equal(requests.at(-1).body.right,'200');
events.keyup(key('w'));
assert.equal(requests.at(-1).body.left,'200','wait for the in-flight heartbeat');
const firstDriveResponse=resolveDrive;
delayedDrive=new Promise(resolve=>resolveDrive=resolve);
firstDriveResponse();await settle();
assert.equal(requests.at(-1).body.left,'0','send release as soon as the previous heartbeat completes');
assert.deepEqual([...timers.values()].map(timer=>timer.delay),[800],'release has the shared response deadline');
delayedDrive=null;resolveDrive();await settle();
status={...status,maintenance:true};await refresh();
assert.equal(run('token'),0);assert.equal(element('arm').disabled,true);
events.keydown(key('w'));assert.equal(run('held'),'');
status={...status,maintenance:false};await refresh();
assert.equal(element('arm').disabled,false);
await element('arm').onclick();await refresh();
events.keydown(key('a'));await settle();assert.equal(requests.at(-1).body.left,'-200');
assert.equal(requests.at(-1).body.right,'200');
events.keydown(key(' '));assert.equal(run('token'),0);assert.ok(beacons.length);
await element('arm').onclick();events.blur();assert.equal(run('token'),0);
await element('arm').onclick();await refresh();rejectDrive=true;events.keydown(key('w'));await settle();
assert.equal(run('token'),0);rejectDrive=false;
await element('arm').onclick();
delayedDrive=new Promise(resolve=>resolveDrive=resolve);
const idleHeartbeat=run('tick()');
assert.deepEqual([...timers.values()].map(timer=>timer.delay),[800],'idle heartbeat has the shared response deadline');
delayedDrive=null;resolveDrive();await idleHeartbeat;
assert.equal(run('token'),1234);
driveAbort=Error('Signal is aborted without reason');
events.keydown(key('w'));
assert.deepEqual([...timers.values()].map(timer=>timer.delay),[800],'driving has the shared response deadline');
[...timers.values()][0].fn();
await settle();driveAbort=null;
assert.equal(run('token'),0);
assert.match(element('status').textContent,/800 毫秒内未收到 ESP32 应答/);
// Cancelling while an arm HTTP request is outstanding must not resurrect the token.
let resolveArm;
delayedArm={promise:new Promise(r=>resolveArm=r)};
const pending=element('arm').onclick();await settle();events.blur();resolveArm();await pending;
assert.equal(run('token'),0);
assert.ok(buttons.every(b=>b.onpointercancel&&b.onlostpointercapture));
// A status request started while locked can resolve after re-arming.
status={...status,owner:false,armed:false};
delayedArm={promise:new Promise(r=>resolveArm=r)};
let resolveStatus;
delayedStatus=new Promise(r=>resolveStatus=r);
const stalePoll=run('poll()');await settle();
const restart=element('arm').onclick();await settle();
resolveArm();await restart;
delayedArm=null;
resolveStatus();await stalePoll;
delayedStatus=null;
assert.equal(run('token'),1234,'stale pre-arm status must not lock the new session');
await refresh();
for(const pump of ['1','0','1']){
 element('pump').onclick();await settle();
 assert.equal(requests.at(-1).body.pump,pump);
 assert.equal(run('ready'),true);
}
element('stop').onclick();
assert.equal(element('pump').disabled,true);
assert.equal(run('wantPump'),false);
status={...status,upper:{available:true,reported_mask:0},actuator_test:{
 available:true,servo:true,slide:true,slide_hold:true,mode:0,protocol:'zp10s-finite-v1'}};
element('slidePpr').value='';element('slideLead').value='';
await element('arm').onclick();
await refresh();
assert.equal(element('slideA').disabled,false);
assert.equal(element('servoCW').disabled,true);
element('servoConfirmed').checked=true;
element('servoConfirmed').onchange();
assert.equal(element('servoCW').disabled,false);
const pointer={button:0,pointerId:1,preventDefault(){}};
element('servoCW').setPointerCapture=element('slideA').setPointerCapture=()=>{};
assert.equal(run('slideFrequency()'),200);
element('slidePpr').value='3600';element('slideLead').value='5';
assert.equal(run('slideFrequency()'),3600);
element('slidePpr').value='800';element('slideLead').value='5';
assert.equal(run('slideFrequency()'),1600);
element('slideA').onpointerdown(pointer);await settle();
const jog=requests.at(-1);
assert.equal(jog.path,'/api/drive');
assert.equal(jog.body.mode,'5');
assert.equal(jog.body.value,'1600');
await run('tick()');
assert.equal(requests.at(-1).body.mode,'5','a held slide renews with each command');
element('slideA').onpointerup();await settle();
assert.equal(requests.at(-1).body.mode,'0','release sends an explicit stop');
await refresh();
actuatorError='点动指令已过期，请松手后再按。';
const beforeDecline=beacons.length;
element('servoCW').onpointerdown(pointer);await settle();
assert.equal(run('token'),1234,'an actuator interlock must not lock the whole control page');
assert.equal(beacons.length,beforeDecline);
assert.equal(run('actuatorHeld'),null);
assert.match(element('testStatus').textContent,/请松手后再按/);
actuatorError=null;
element('servoCW').onpointerdown(pointer);await settle();
const serialJog=requests.at(-1).body;
assert.equal(serialJog.mode,'3');assert.equal(serialJog.value,'-1');assert.equal(serialJog.servo_confirmed,'1');
events.blur();assert.equal(element('slideA').disabled,true);assert.equal(run('token'),0);
console.log('PASS actuator page: continuous slide calibration and release, shared control route, non-fatal interlocks, hold, release and blur');
console.log('PASS browser: unarmed inhibition, hold/release, OTA maintenance lock, turns, space, blur, network failure, cancelled arm');
console.log('PASS heartbeat: serialized status, prompt release, quiet idle tabs, stale reports and the shared 800 ms response deadline');
console.log('PASS upper page: independent requests, on/off/on, re-arm with stale status, and global stop');
// Independent CH1 can be toggled from the locked LAN page without rearming.
status={...status,online:true,armed:false,owner:false,estop:false,maintenance:false,
 upper:{available:true,mixer_rev:1,mixer_output:true,reported_mask:0}};
await refresh();
assert.equal(element('mixer').disabled,false);
assert.match(element('mixer').textContent,/关闭/);
await element('mixer').onclick();
assert.equal(requests.at(-1).path,'/api/mixer?on=0&rev=1');
status.upper={...status.upper,mixer_rev:2,mixer_output:false};
await refresh();
assert.match(element('mixer').textContent,/开启/);
await element('mixer').onclick();
assert.equal(requests.at(-1).path,'/api/mixer?on=1&rev=2');
status.estop=true;
await refresh();
assert.equal(element('mixer').disabled,true);
console.log('PASS independent CH1: off/on while locked, revision check and stop inhibition');
const sensorHTML=fs.readFileSync(new URL('../../sensor_test/esp32/main/index.html',import.meta.url),'utf8');
new vm.Script(sensorHTML.match(/<script>([\s\S]*?)<\/script>/)[1]);
console.log('PASS camera/TOF page JavaScript syntax');
const otaHTML=fs.readFileSync(new URL('../esp32/RemoteControl/ota.html',import.meta.url),'utf8');
new vm.Script(otaHTML.match(/<script>([\s\S]*?)<\/script>/)[1]);
console.log('PASS OTA page JavaScript syntax');
