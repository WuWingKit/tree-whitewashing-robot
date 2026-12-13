import fs from 'node:fs';
import vm from 'node:vm';
import assert from 'node:assert/strict';
const root=new URL('../../../software/spray_bench/',import.meta.url);
function page(name,cloud=false,deferEntry=false) {
  const elements=new Map(),events={},requests=[],timers=[];
  const element=id=>{
    if(!elements.has(id)) elements.set(id,{disabled:false,value:id==='steps'?'8':'400',textContent:'',hidden:false,
      className:'',setPointerCapture(){},reportValidity(){return true;}});
    return elements.get(id);
  };
  let status={available:true,estop:false,state:0,owner:false,flags:0,config:49,ack:0,result:1,
    position:0,high:1000,work_percent:100,work_end:1000,limits:{available:true,flags:0},jog_hz:400};
  let sequence=10;
  const context=vm.createContext({document:{documentElement:{dataset:cloud?{cloud:'true'}:{}},
    getElementById:element,querySelectorAll:()=>[],hidden:false,addEventListener:(k,v)=>events[k]=v},
    window:{addEventListener:(k,v)=>events[k]=v,location:{replace(){}}},
    URLSearchParams,AbortSignal,performance,console,confirm:()=>true,renderWheelPID(){},
    setTimeout:(fn,delay)=>{timers.push({fn,delay});return timers.length;},clearTimeout(){},
    fetch:async(path,options={})=>{
      const body=options.body?(cloud?JSON.parse(options.body):Object.fromEntries(options.body)):null;
      requests.push({path,body});
      if(body && body.op!==undefined) {
        const op=Number(body.op),arg=Number(body.arg);
        if(op===2) return {ok:true,json:async()=>status};
        ++sequence;
        if(op===1 && deferEntry) {
          status={...status,owner:true};
          return {ok:true,json:async()=>({token:123,seq:sequence})};
        }
        status={...status,ack:sequence,result:1};
        if(op===1) status={...status,state:1,owner:true};
        if(op===3) status={...status,state:0,owner:false};
        if(op===13) status={...status,jog_hz:arg};
        if(op===20) status={...status,state:10,flags:0};
        if(op===21) status={...status,work_percent:arg,work_end:status.high*arg/100};
        return {ok:true,json:async()=>({token:123,seq:sequence})};
      }
      return {ok:true,json:async()=>status};
    }});
  vm.runInContext(fs.readFileSync(new URL(name,root),'utf8'),context);
  return {element,events,requests,timers,run:code=>vm.runInContext(code,context),
    status:patch=>{status={...status,...patch};},settle:()=>new Promise(r=>setImmediate(r))};
}
for(const cloud of [false,true]) {
  const p=page('limits.js',cloud);await p.settle();
  assert.equal(p.element('up').disabled,true);
  assert.equal(p.requests.filter(r=>r.body).length,0,'opening page never moves or arms');
  p.element('enter').onclick();
  for(let n=0;n<3;++n) await p.run('poll()');
  assert.equal(p.run('initializing'),0);
  assert.deepEqual(p.requests.filter(r=>r.body && Number(r.body.op)!==2).map(r=>Number(r.body.op)),[1,22,13]);
  assert.equal(p.element('up').disabled,false);assert.equal(p.element('down').disabled,false);
  p.status({limits:{available:true,flags:21}});await p.run('poll()');
  assert.equal(p.element('down').disabled,true);assert.equal(p.element('up').disabled,false);
  assert.match(p.element('lowState').textContent,/已触发/);
  p.status({limits:{available:true,flags:42}});await p.run('poll()');
  assert.equal(p.element('down').disabled,false);assert.equal(p.element('up').disabled,true);
  p.status({limits:{available:false,flags:0}});await p.run('poll()');
  assert.equal(p.element('up').disabled,true);assert.equal(p.element('down').disabled,true);
  p.status({limits:{available:true,flags:63}});await p.run('poll()');
  assert.equal(p.element('up').disabled,true);assert.equal(p.element('down').disabled,true);
  p.status({limits:{available:true,flags:0}});await p.run('poll()');
  p.element('up').onclick({detail:0});await p.run('poll()');
  const jog=p.requests.filter(r=>Number(r.body?.op)===5).at(-1);
  assert.equal(Number(jog.body.arg),8);
  p.element('down').onclick({detail:0});await p.run('poll()');
  assert.equal(Number(p.requests.filter(r=>Number(r.body?.op)===5).at(-1).body.arg),-8);
  assert(p.requests.every(r=>![8,9,10,18,19,20].includes(Number(r.body?.op))),'test page cannot operate claw, pump or auto calibration');
}
const main=page('bench.js');await main.settle();
main.run('token=123;status={...status,state:1,owner:true,config:49,flags:0,limits:{available:true,flags:21}};render()');
assert.equal(main.element('up').disabled,false);assert.equal(main.element('down').disabled,true);
assert.equal(main.element('direction').disabled,true);
assert.equal(main.element('autoLimits').disabled,false);
main.element('autoLimits').onclick();assert.equal(main.run('next.operation'),20);
main.run('next=null;status={...status,state:12};render()');
assert.equal(main.element('up').disabled,true);assert.equal(main.element('workPercent').disabled,true);
assert.match(main.element('readout').textContent,/测量至上限位/);
main.run('status={...status,state:1,work_percent:75,work_end:750};render()');
assert.match(main.element('workRange').textContent,/750/);
main.element('reset').onclick();assert.equal(main.run('next.operation'),22);

for(const cloud of [false,true]) {
  const p=page('bench.js',cloud,true);await p.settle();
  p.status({state:9,reason:1});await p.run('poll()');
  assert.equal(p.element('autoLimits').disabled,false);
  assert.equal(p.element('workPercent').disabled,true);
  p.element('autoLimits').onclick();await p.run('poll()');await p.run('poll()');
  const motionOps=()=>p.requests.filter(r=>r.body && Number(r.body.op)!==2).map(r=>Number(r.body.op));
  assert.deepEqual(motionOps(),[1],'one click first takes the session without asking the slide to move');
  p.status({state:1,owner:true,ack:11,config:33,reason:0});await p.run('poll()');await p.run('poll()');
  assert.deepEqual(motionOps(),[1,20],'matching STM32 acknowledgment starts homing without claw calibration');
  assert.match(p.element('readout').textContent,/寻找下限位/);
  assert.equal(p.element('workPercent').disabled,true);
  p.status({state:1,owner:true,flags:48,config:97,position:0,high:1000,result:1});await p.run('poll()');
  assert.match(p.element('notice').textContent,/已写入 STM32/);
  assert.equal(p.element('workPercent').disabled,false);
  for(const ratio of [50,75,100]) {
    p.element('workPercent').value=String(ratio);
    p.element('workPercent').onchange();await p.run('poll()');
    assert.match(p.element('workRange').textContent,new RegExp(String(10*ratio)));
  }
  assert.deepEqual(motionOps(),[1,20,21,21,21]);

  const rejected=page('bench.js',cloud,true);await rejected.settle();
  rejected.element('autoLimits').onclick();await rejected.run('poll()');
  rejected.status({enter_failed_seq:11,owner:false});await rejected.run('poll()');
  assert.match(rejected.element('notice').textContent,/未确认进入台架/);
  assert.equal(rejected.element('autoLimits').disabled,false);
  assert(rejected.requests.every(r=>Number(r.body?.op)!==20),'entry failure never moves the slide');

  const stale=page('bench.js',cloud,true);await stale.settle();
  stale.element('autoLimits').onclick();await stale.run('poll()');
  stale.status({state:1,owner:true,ack:11,limits:{available:true,flags:3}});await stale.run('poll()');
  assert.equal(stale.element('autoLimits').disabled,true);
  await stale.run('poll()');
  assert(stale.requests.every(r=>Number(r.body?.op)!==20),'conflicting limits after entry prevent motion');
}
console.log('Slide pages: entry ACK and failure, one-click homing, saved travel ratios, stale limits and manual direction interlocks passed.');
