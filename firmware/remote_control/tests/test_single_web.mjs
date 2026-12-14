import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
const html=fs.readFileSync(new URL('../../../software/spray_bench/single.html',import.meta.url),'utf8');
const js=html.match(/<script>([\s\S]+)<\/script>/)[1];
async function test(mode) {
 const front=mode.startsWith('front');
 const calls=[],el={},get=id=>el[id]??={};
 const state={state:0,available:true,estop:false,owner:false,tree:[1,0,0,0,80],
  flags:0,config:2,limits:{available:true,flags:21},encoders:{mode:2,fault_mask:0}};
 let t=0;
 const document={hidden:false,getElementById:get};
 const ctx=vm.createContext({document,window:{},localStorage:{},AbortController,URLSearchParams,
  performance:{now:()=>t},setTimeout(fn,ms){if(ms!==450&&ms!==850){t+=ms;fn()}},clearTimeout(){},
  async fetch(path,options){
   let value=state;const op=Number(options.body?.get('op'));calls.push(op||path);
   if(path.startsWith('/api/camera/select')){
    assert(path.includes('id='+(front?0:1)+'&'));value={lease:14}
   }
   if(path==='/api/vision/status')value=front?{local_camera:0,camera:mode==='frontWrong'?2:1,
    detected:true,candidates:1,ambiguous:mode==='frontMulti',center_x:mode==='frontLeft'?54:115,width:160}:{local_camera:1,exact:mode!=='missing',fresh:true,error_px:mode==='behind'?20:-28,width:160};
   if(op===1){Object.assign(state,{owner:true,state:1,result:1,ack:11});value={seq:11,token:789}}
   if(op===23||op===24){
    assert.equal(options.body.get('token'),'789');assert.equal(options.body.get('arg'),mode==='dry'?'6344':front?'8392':'200');
    Object.assign(state,{state:2,ack:12,result:mode==='reject'?2:1});value={seq:12};
   }
   if(op===2&&mode==='hidden'){document.hidden=true;document.onvisibilitychange()}
   if(op===2&&mode!=='reject')Object.assign(state,{owner:false,state:0,tree:[1,9,0,158,600]});
   return {ok:true,json:async()=>value};
  }});
 vm.runInContext(js,ctx);await new Promise(setImmediate);
 assert.equal(get('start').disabled,false);
 get('route').value=front?'front':'work';get('route').onchange();
 get('safe').checked=mode!=='unchecked';get('ticks').value='200';get('speed').value=mode==='dry'?'7200':'3600';get('wet').checked=mode==='wet';
 const click=get('start').onclick;await Promise.all([click(),click()]);
 if(['frontLeft','frontWrong','frontMulti','missing','behind','unchecked'].includes(mode))assert(!calls.includes(1));
 else{
  assert.deepEqual(calls.filter(x=>typeof x==='number'),[1,mode==='wet'?24:23,2]);
  assert.equal(calls.includes('/api/stop'),mode==='reject'||mode==='hidden');
  assert.equal(get('wet').checked,false);
 }
 if(mode!=='unchecked')assert(calls.at(-1).startsWith('/api/camera/stop?'));
}
for(const m of ['dry','wet','missing','behind','unchecked','reject','hidden','front','frontLeft','frontMulti','frontWrong'])await test(m);
console.log('single-tree UI: 11 scenarios passed');
