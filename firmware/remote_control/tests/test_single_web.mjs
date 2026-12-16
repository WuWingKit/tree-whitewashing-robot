import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import {gunzipSync} from 'node:zlib';
const packed=process.argv.includes('--packed');
function asset(header,symbol){
 const source=fs.readFileSync(new URL('../esp32/RemoteControl/'+header,import.meta.url),'utf8');
 const line=source.split('\n').find(l=>l.includes(' '+symbol+'[] PROGMEM='));
 assert(line,'Run tools/build_integrated.py first');
 return gunzipSync(Buffer.from(line.match(/\{([\d,]+)\}/)[1].split(',').map(Number))).toString('utf8');
}
const html=packed?asset('bench_ui.h','SINGLE_TREE_HTML'):fs.readFileSync(new URL('../../../software/spray_bench/single.html',import.meta.url),'utf8');
const js=html.match(/<script>([\s\S]+)<\/script>/)[1];
const scripts=['camera-preview.js','vision-preview.js'].map(name=>{
 assert(html.includes('src="/'+name+'"'));
 return packed?asset('web_ui.h',name.startsWith('camera')?'CAMERA_PREVIEW_JS':'VISION_PREVIEW_JS'):fs.readFileSync(new URL('../esp32/RemoteControl/'+name,import.meta.url),'utf8');
});
assert.match(html,/id="cameraChannelSwap"/);
assert.match(html,/data-channel-order="swap-rb"/);
assert.match(html,/data-rotation="180"/);
assert.doesNotMatch(js,/camera\.jpg|createObjectURL/);
assert.doesNotMatch(html,/直推|id="(?:zero|read|safe|odometry)"/);
async function test(mode) {
 const front=mode.startsWith('front');
 const calls=[],el={},get=id=>id==='cameraFront'?null:el[id]??={
  hidden:id==='cameraImage',setAttribute(k,v){this[k]=v},getAttribute(k){return this[k]},removeAttribute(k){delete this[k]}
 };
 const video=['preview','frontSwitch','front409'].includes(mode);
 const frames=[];let reads=0,beats=0,refresh,late,continued=false;
 class TestURL extends URL {static createObjectURL(){return 'blob:test'}static revokeObjectURL(){}}
 class Image {naturalWidth=160;naturalHeight=120;async decode(){}}
 const state={state:0,available:true,estop:false,owner:false,tree:[1,0,0,0,80],
  profile:[1,1700,2000,0],high:9000,flags:0,config:2,limits:{available:true,flags:21},encoders:{mode:2,fault_mask:0}};
 let t=0;
 const document={hidden:false,getElementById:get,addEventListener(){}};
 const ctx=vm.createContext({document,window:{addEventListener(){}},localStorage:{},AbortController,AbortSignal,
  URLSearchParams,URL:TestURL,Image,location:{href:'http://192.168.4.1/single/'},
  setInterval(fn){refresh=fn},
  performance:{now:()=>t},setTimeout(fn,ms){if([100,150,180,200,300].includes(ms)&&!(ms===300&&video)){if(mode==='staged'&&ms===180&&state.tree[1]===16&&!continued){get('start').onclick();get('start').onclick()}t+=ms;fn()}},clearTimeout(){},
  async fetch(path,options){
   if(path instanceof URL){
    const id=Number(path.searchParams.get('id'));frames.push(id);
    assert.equal(path.port,'81');assert.equal(path.searchParams.get('lease'),'14');
    if(mode==='front409'&&id===0)return new Promise(resolve=>{late=resolve});
    return {ok:true,headers:new Headers({'X-Frame-Seq':'91','X-Frame-Age-Ms':'240'}),blob:async()=>({})};
   }
   let value=state;const op=Number(options.body?.get('op'));calls.push(op||path);
   if(path==='/api/wheel/reset'){
    assert.equal(options.method,'POST');
    if(mode==='resetReject')return {ok:false,status:409,json:async()=>({error:'busy'})};
    value={seq:44};state.encoders.fault_mask=0;
    state.encoders.reset_seq=mode==='resetOldAck'?43:44;
   }
   if(path.startsWith('/api/camera/select')){
    assert(path.endsWith('id='+(front?0:1)));value={lease:14,rotate_degrees:180,swap_rb:true}
   }
   if(path.startsWith('/api/vision/status')){
    assert.equal(path,'/api/vision/status?id='+(front?0:1)+'&lease=14');
    reads++;
    if(mode==='network'||(mode==='retry'&&reads<=2))throw TypeError('network');
    if(mode==='expired')return {ok:false,status:409};
    if(mode==='slow')t+=520;
    value={available:true,local_preview:true,local_camera:front?0:1,camera:front&&mode!=='frontWrong'?1:2,
     source_age_ms:mode==='stale'||(mode==='gap'&&t<2100)?2000:mode==='slow'?1276:80,frame:reads,detected:!(mode==='warm'&&t<5100),
     candidates:mode==='multi'?2:1,ambiguous:mode==='frontMulti',
     center_x:mode==='frontLeft'?54:115,width:160,reference_x:80,exact:mode!=='missing',
     fresh:mode!=='lostAfterEnter'||!state.owner,error_px:mode==='behind'?20:mode==='null'?null:-28};
   }
   if(op===1){Object.assign(state,{owner:true,state:1,result:1,ack:11});value={seq:11,token:789}}
   if(op===23||op===24){
    assert.equal(options.body.get('demo'),mode==='demo'||mode==='staged'?'1':'0');
    if(mode==='demo'||mode==='staged'){
     if(mode==='demo'){
      for(const key of ['ms0','ms1'])assert.equal(options.body.get(key),'0');
     }else{
     assert.equal(options.body.get('ms0'),'1000');assert.equal(options.body.get('pwm0'),'200');
     assert.equal(options.body.get('ms1'),'1000');assert.equal(options.body.get('pwm1'),'200');
     assert.equal(options.body.get('ms2'),'3000');assert.equal(options.body.get('pwm2'),'200');}
     assert.equal(options.body.get('prepare'),mode==='staged'?'1':'0');
    }
    assert.equal(options.body.get('pct'),'75');assert.equal(options.body.get('hz'),mode==='dry'?'7200':'3600');
    assert.equal(options.body.get('preview_key'),'14');assert.equal(options.body.get('token'),'789');assert.equal(options.body.get('arg'),mode==='dry'?'6344':front?'8392':mode==='demo'||mode==='staged'?'0':'200');
    if(mode==='staleOnArrival' && calls.filter(x=>x===23).length===1)
     return {ok:false,status:409,json:async()=>({await_frame:true,error:'等待新识别帧'})};
    if(['lostAfterEnter','frontLeft','missing','behind','null'].includes(mode))
     return {ok:false,status:409,json:async()=>({error:'invalid target'})};
    if(mode==='noAck')throw TypeError('network');
    Object.assign(state,{state:2,ack:12,result:mode==='reject'?2:1});value={seq:12};
   }
   if(mode==='readGap'&&!op&&path==='/api/spray'&&state.state===1&&!beats++)throw TypeError('read gap');
   if(op===2&&mode==='oldTerminal'&&!beats++)
    return {ok:true,json:async()=>({...state,state:0,ack:11,tree:[1,9,0,80,6]})};
   if(op===2&&(mode==='timeout2'||(mode==='timeout1'&&!beats++)))throw Object.assign(Error('signal is aborted without reason'),{name:'AbortError'});
   if(op===2&&mode==='fault')return {ok:true,json:async()=>({...state,state:9,reason:10,tree:[1,10,8,0,80]})};
   if(op===2&&mode==='estop')state.estop=true;
   if(op===2&&mode==='hidden'){document.hidden=true;document.onvisibilitychange()}
   if(op===2&&mode==='heartbeat'&&!beats++)throw TypeError('lost reply');
   if(op===2&&late){late({ok:false,status:409});await new Promise(setImmediate)}
   if(op===2&&video)state.sight=[1,0];
   if(path==='/api/demo/go'){
    assert.equal(options.body.get('token'),'789');continued=true;value={seq:15};
   }
   if(op===2&&mode==='staged'&&!continued){
    Object.assign(state,{state:3,tree:[1,16,0,0,80]});
    /* The next heartbeat timer simulates the two user clicks. */
   }
   if(op===2&&mode!=='reject'&&!(mode==='staged'&&!continued))Object.assign(state,{owner:false,state:0,tree:[1,9,0,158,600]});
   return {ok:true,json:async()=>value};
  }});
 for(const src of scripts)vm.runInContext(src,ctx);
 vm.runInContext(js,ctx);await new Promise(setImmediate);
 if(mode==='demo'||mode==='staged')get('demo').checked=true;
 if(mode.startsWith('reset')){
  Object.assign(state.encoders,{reported:true,cps:[0,0,0,0],fault_mask:15});
  if(mode==='resetMoving')state.encoders.cps[0]=20;
  vm.runInContext('show(snapshot)',ctx);
  assert(get('start').disabled);
  if(mode==='resetMoving'){assert(get('resetWheel').disabled);return}
  assert(!get('resetWheel').disabled);
  await Promise.all([get('resetWheel').onclick(),get('resetWheel').onclick()]);
  assert.equal(calls.filter(x=>x==='/api/wheel/reset').length,1);
  assert(!calls.some(x=>typeof x==='number'||x==='/api/arm'||x==='/api/drive'));
  if(mode==='resetOK'){
   assert.match(get('note').textContent,/故障已复位/);assert(!get('start').disabled);
  }else assert.doesNotMatch(get('note').textContent,/故障已复位/);
  return;
 }
 if(mode==='limits'){
  state.tree=[1,10,12,0,80];state.state=0;state.reason=0;
  vm.runInContext('show(snapshot)',ctx);
  assert.match(get('phase').textContent,/上次任务/);
  assert.match(get('profile').textContent,/下限已触发/);
  for(const lf of [0,1,17,21,42,63]){
   state.limits.flags=lf; vm.runInContext('show(snapshot)',ctx);
   assert.equal(get('start').disabled,lf!==21);
  }
  return;
 }
 if(mode==='oldBoard'){
  state.profile=undefined;vm.runInContext('show(snapshot)',ctx);assert(get('start').disabled);return;
 }
 assert.equal(get('start').disabled,false);
 get('route').value=front?'front':'work';await get('route').onchange();
 if(video){
  get('video').checked=true;await get('video').onchange();await new Promise(setImmediate);
  assert.deepEqual(frames,[front?0:1]);assert(!calls.includes(1));
  if(mode!=='front409'){
   await refresh();
   assert.equal(get('cameraImage')['data-rotation'],'180');
   assert.equal(get('cameraImage')['data-channel-order'],'swap-rb');
   assert.equal(get('cameraImage').hidden,false);
  }
 }
 get('pct').value='75';get('ticks').value=['noScale','demo','staged'].includes(mode)?'':'200';get('speed').value=mode==='dry'?'7200':'3600';get('wet').checked=mode==='wet';
 if(mode==='invalidHz')get('speed').value='7201';
 if(mode==='invalidPct')get('pct').value='65';
 const click=get(mode==='staged'?'prepareDemo':'start').onclick;await Promise.all([click(),click()]);
 if(!video)assert.equal(frames.length,0);
 if(video&&mode!=='front409')assert.equal(calls.filter(x=>String(x).includes('/select?')).length,1);
 if(mode==='staged'){
  assert.equal(calls.filter(x=>x==='/api/demo/go').length,1);
  assert.equal(calls.filter(x=>x===23).length,1);assert(continued);return;
 }
 if(mode==='fault'){assert.match(get('note').textContent,/限位异常/);return}
 if(mode==='timeout2'){
  assert.match(get('note').textContent,/局域网应答超时/);
  assert.deepEqual(calls.filter(x=>typeof x==='number'),[1,23,2,2]);
  assert(calls.includes('/api/stop'));return;
 }
 if(mode==='gap')assert(t>2100);
 if(mode==='staleOnArrival'){assert.deepEqual(calls.filter(x=>typeof x==='number'),[1,23,23,2]);return}
 if(mode==='invalidPct'||mode==='invalidHz'){assert(!calls.includes(1));return}
 if(mode==='warm')assert(t>5000);
 if(mode==='network')assert.equal(reads,3);
 if(mode==='retry')assert.equal(reads,3);
 if(['slow','dry','front','wet'].includes(mode))assert.equal(reads,1);
 if(['lostAfterEnter','frontLeft','missing','behind','null','noAck'].includes(mode)){
  assert.deepEqual(calls.filter(x=>typeof x==='number'),[1,23]);
  assert(calls.includes('/api/stop'));return;
 }
 if(mode==='timeout1'||mode==='heartbeat'||mode==='oldTerminal'){assert.deepEqual(calls.filter(x=>typeof x==='number'),[1,23,2,2]);return}
 if(['multi','stale','expired','network','frontWrong','frontMulti','noScale'].includes(mode))assert(!calls.includes(1));
 else{
  assert.deepEqual(calls.filter(x=>typeof x==='number'),[1,mode==='wet'?24:23,2]);
  assert.equal(calls.includes('/api/stop'),mode==='reject'||mode==='hidden'||mode==='estop');
  assert.equal(get('wet').checked,mode==='wet');
 }
 if(video){
  assert(!calls.some(x=>String(x).includes('camera/stop')));
  await new Promise(setImmediate);
  assert.equal(get('cameraImage').hidden,false);
  assert.equal(get('cameraImage')['data-preview-id'],'1');
  get('video').checked=false;await get('video').onchange();
 }
 if(mode==='frontSwitch'||mode==='front409')assert(frames.includes(1));
 if(mode!=='noScale')assert(calls.at(-1).startsWith('/api/camera/stop?'));
}
const modes=['demo','staged','timeout1','timeout2','fault','resetOK','resetReject','resetOldAck','resetMoving','oldTerminal','readGap','estop','limits','oldBoard','invalidPct','invalidHz','gap','staleOnArrival','dry','wet','missing','behind','noScale','reject','hidden','front','frontLeft','frontMulti','frontWrong',
 'multi','stale','expired','slow','null','warm','network','retry','heartbeat','lostAfterEnter','noAck','preview','frontSwitch','front409'];
for(const m of modes)try{await test(m)}catch(e){console.error(m);throw e}
console.log(packed?'packed single-tree UI:':'single-tree UI:',modes.length,'scenarios passed');
