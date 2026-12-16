import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import vm from 'node:vm';
const source=readFileSync(new URL('field.js',import.meta.url),'utf8');
async function simulate(cloud,fault=''){
 let now=1,frames=0,uploads=[],ports=[],reads=0,released=false;
 const elements={},node=()=>({append(){},dataset:{},replaceChildren(){}});
 const telemetry={
   stm32_online:true,online:true,boot_id:1,estop:false,armed:fault==='occupied',
   spray:{available:true,owner:false,state:0,flags:0,wheel_left:0,wheel_right:0,config:66,limits:{available:true,flags:0}},
   encoders:{reported:true,cps:[0,0,0,0],fault_mask:0},
   tof:[0,1,2].map(id=>({valid:true,age_ms:20,id,mm:145})),
   visual_center:{fresh:true,sample_age_ms:fault==='oldVision'?350:44,centered:true,true_center_known:true}
 };
 const context=vm.createContext({
   AbortController,location:{hash:'',hostname:'192.168.4.1'},URL,performance:{now:()=>now},
   setTimeout(fn,n){if(n<600){now+=n;queueMicrotask(fn)}},clearTimeout(){},
   document:{documentElement:{dataset:{cloud:String(cloud)}},getElementById:id=>elements[id]??=node(),
     createElement:node,createTextNode:x=>x,addEventListener(){}},
   Image:class {async decode(){if(fault==='corrupt')throw Error()}},
   fetch:async(url,opts={})=>{
     if(opts.method==='POST') {
       uploads.push(url);
       if(url.includes('camera/stop'))released=true;
       else ports.push(cloud?JSON.parse(opts.body).port:1+Number(new URL(url,'http://local').searchParams.get('id')));
       return {status:cloud?204:202,ok:true,json:async()=>({lease:123})};
     }
     if(url.includes('/frame/')||url.includes('camera.jpg')){
       frames++;
       if(fault==='cancel')elements.cancel.onclick();
       if(fault==='noJPEG')return {status:204};
       return {ok:true,status:200,headers:{get:h=>String(h.includes('Age')?(fault==='old'?1600:25):fault==='repeat'?5:frames)},blob:async()=>new Blob(['test'])};
     }
     if(fault==='reboot'&&reads++>0)telemetry.boot_id++;
     if(url==='/api/vision/status') return {ok:true,status:200,json:async()=>({
       camera:2,local_preview:true,local_camera:1,exact:true,fresh:true,age_ms:fault==='oldVision'?2000:1276,
       centered:true,required_frames:2,ambiguous:fault==='ambiguous'
     })};
     const body=url==='/api/sensors/status'?{...telemetry,visual_center:undefined}:url.endsWith('/state')?{telemetry,command_age_ms:30,telemetry_age_ms:30,device_online:fault!=='offline'}:
        url==='/api/spray'?telemetry.spray:telemetry;
     return {ok:true,status:200,json:async()=>body};
   }
 });
 vm.runInContext(source,context);
 await elements.start.onclick();
 const log=vm.runInContext('log',context);
 assert.ok(uploads.every(x=>/^\/api\/(v1\/camera$|camera\/(select|stop)\?)/.test(x)),'self check sent non-camera control');
 if(!cloud&&ports.length)assert.ok(released);
 if(!fault){
   assert.deepEqual(ports,[1,2,1]);assert.equal(frames,9);
   assert.match(log.result,/静态检查通过/);
 } else {
   assert.doesNotMatch(log.result,/静态检查通过/);
   if(['occupied','offline'].includes(fault))assert.equal(uploads.length,0);
   if(fault==='cancel'||fault==='reboot')assert.equal(ports.length,1);
 }
}
for(const cloud of [false,true])
 for(const fault of ['','repeat','noJPEG','corrupt','old','occupied','cancel','reboot','oldVision',...(cloud?['offline']:['ambiguous'])])
   await simulate(cloud,fault);
console.log('PASS 20 LAN/cloud camera checks, fault injection, camera-only POST and cleanup');
