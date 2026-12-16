'use strict';
const cloud=document.documentElement.dataset.cloud==='true';
const $=id=>document.getElementById(id),wait=n=>new Promise(resolve=>setTimeout(resolve,n));
$('link').textContent=cloud?'云端':'车载热点';
let busy=false,cancel=false,lease=0,log,boot,photoUrl,req;
function line(label,text,result=''){
 const row=document.createElement('div'),name=document.createElement('b');
 name.textContent=label;row.append(name,document.createTextNode(text));row.dataset.result=result;
 $('checks').append(row);log.items.push({label,text,result});
}
function guard(){if(cancel||document.hidden)throw Error('检查已中止')}
async function get(path,body,frame=false){
 guard();req=new AbortController();const timer=setTimeout(()=>req.abort(),frame?1550:2400);
 try{
  const res=await fetch(path,{cache:'no-store',signal:req.signal,...(body===undefined?{}:{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)})});
  if(res.status===401)throw Error('请返回控制台重新登录');
  if(res.status===409||res.status===423)throw Error('相机或车端已占用，请退出遥控、台架或其他预览后重试');
  if(res.status===204)return null;
  if(frame&&res.status===503)return null;
  if(!res.ok)throw Error('设备请求失败 HTTP '+res.status);
  if(!frame)return await res.json();
  const seq=res.headers.get(cloud?'X-Robot-Frame-Id':'X-Frame-Seq');
  const h=res.headers.get(cloud?'X-Robot-Frame-Age-Ms':'X-Frame-Age-Ms');
  if(!seq||!h||!Number.isFinite(+h)||+h<0)throw Error('帧号或帧龄无效');
  return {seq,age:+h,data:await res.blob()};
 }finally{clearTimeout(timer);req=null}
}
async function status(){
 const s=await get(cloud?'/api/v1/state':'/api/status');
 const t=cloud?s.telemetry:s;
 if(cloud&&(!s.device_online||!Number.isFinite(s.telemetry_age_ms)||s.telemetry_age_ms>=1500||s.command_age_ms==null||s.command_age_ms>=2500))throw Error('云端未收到新的车端状态或轮询');
 if(!t||!(cloud?t.stm32_online:t.online))throw Error('STM32 无应答，请检查板间通信');
 if(t.armed!==false||t.estop!==false||t.maintenance||t.owner||t.lan_control||s.lease_busy||s.lease_owned||t.spray_owns_control)throw Error('车辆未锁定、急停或已被占用');
 if(boot!=null&&t.boot_id!==boot)throw Error('检查期间主控重启，请检查供电与复位记录');
 boot=t.boot_id;
 const b=cloud?t.spray:await get('/api/spray');
 if(!b?.available||b.estop||b.owner||(b.flags&768)||![0,8,9].includes(b.state)||b.wheel_left!==0||b.wheel_right!==0)throw Error('台架未退出、车轮输出非零或状态缺失');
 const sensors=cloud?t:await get('/api/sensors/status');
 log.snapshots.push({at:new Date(),version:t.version||t.firmware,boot,reset:t.reset_reason,health:t.network_health,rssi:t.rssi_dbm,limits:b.limits,config:b.config,cameras:sensors.cameras,tof:sensors.tof,center:sensors.visual_center,vision:t.brown_detection,pid:t.encoders});
 return {s,t,b,sensors};
}
async function select(id){
 if(cloud)return get('/api/v1/camera',{port:id+1,check:true});
 const r=await get('/api/camera/select?preview=1&check=1&format=0&id='+id+(lease?'&lease='+lease:''),{});
 if(!Number.isInteger(r?.lease)||r.lease<=0)throw Error('热点预览会话无效');
 lease=r.lease;
 $('photo').className=r.rotate_degrees===180?'inverted':'';
 $('photo').dataset.swap=r.swap_rb===true?'yes':'no';
}
async function sample(id,title){
 $('summary').textContent='检查'+title+'，等待三张不同的新画面…';
 $('photo').hidden=true;$('caption').textContent='';
 await select(id);
 const start=performance.now(),ids=new Set(),ages=[];let last='',renew=start,failures=0,reason='';
 while(performance.now()-start<8500&&ids.size<3){
  guard();
  if(cloud&&performance.now()-renew>1600){await select(id);renew=performance.now()}
  const then=performance.now();
  let f;
  try{f=await get(cloud?'/api/v1/frame/'+(id+1)+'?after='+encodeURIComponent(last):
       'http://'+location.hostname+':81/camera.jpg?id='+id+'&lease='+lease,undefined,true)}
  catch(ex){if(!['AbortError','TypeError'].includes(ex.name))throw ex;failures++;reason='网络超时'}
  if(f&&!ids.has(f.seq)){
   const url=URL.createObjectURL(f.data),pic=new Image();pic.src=url;
   try{
    await Promise.race([pic.decode(),wait(650).then(()=>{throw Error('解码超时')})]);
    const age=Math.ceil(performance.now()-then+f.age);
    if(age<1300&&!cancel&&!document.hidden){
     ids.add(f.seq);ages.push(age);last=f.seq;
     if(photoUrl)URL.revokeObjectURL(photoUrl);photoUrl=url;
     $('photo').src=url;if(cloud)$('photo').className=id?'inverted':'';$('photo').hidden=false;
     $('caption').textContent=title+' · 采样快照（非直播） · '+pic.naturalWidth+' × '+pic.naturalHeight;
    }else reason='画面已过期';
   }catch{reason='JPEG 解码失败';failures++}
   finally{if(url!==photoUrl)URL.revokeObjectURL(url)}
  }
  await wait(240);
 }
 guard();const ok=ids.size>=3;
 line(title,ids.size+' 张新帧'+(ages.length?'，最大估计帧龄 '+Math.max(...ages)+' ms':'')+(failures?'，异常 '+failures+' 次':'')+(ok?'':'，'+(reason||'等待超时，检查 Hub、SPI 和图像上行')),ok&&!failures?'pass':'warn');
 log.runs.push({id,title,ages,failures,seq:[...ids]});
 let sample=await status();
 if(id===1){
  let recent=false,v;
  for(let k=0;k<5&&ok;k++){
   if(k){await wait(210);sample=await status()}
   v=sample.sensors.visual_center;
   if(!cloud&&!v){
    const r=await get('/api/vision/status');
    v={...r,sample_age_ms:r.age_ms,true_center_known:r.exact,
       fresh:r.fresh&&r.local_preview&&r.local_camera===1&&r.camera===2&&!r.ambiguous};
    log.snapshots.at(-1).center=v;
   }
   const delay=cloud?sample.s.telemetry_age_ms:0;
   const maxAge=cloud?(v?.required_frames===2?500:350):2000;
   recent=v?.fresh===true&&Number.isFinite(delay)&&Number.isFinite(v.sample_age_ms)&&delay+v.sample_age_ms<maxAge;
   if(recent&&v.true_center_known)break;
  }
  line('作业识别',!recent?'尚无新鲜中心读数，请检查棕色目标、光照和遮挡':v.centered&&v.true_center_known?'车端报告连续 '+(v.required_frames||3)+' 帧居中，仅供观察':v.true_center_known?'检测到目标，未连续居中':'仅可判断方向，请检查目标边缘',recent&&v.true_center_known?'pass':'warn');
 }
}
async function run(){
 if(busy)return;busy=true;cancel=false;boot=null;lease=0;
 log={mode:cloud?'cloud':'lan',at:new Date(),items:[],runs:[],snapshots:[]};
 $('checks').replaceChildren();$('photo').hidden=true;$('caption').textContent='';
 $('export').disabled=$('start').disabled=true;$('cancel').disabled=false;
 $('summary').textContent='读取双板状态…';
 try{
  const {t,b,sensors,s:state}=await status();
  line('主控通信',(t.version||t.firmware||'ESP32')+' · STM32 在线','pass');
  line('限位输入',b.limits?.available?'开关状态 '+(b.limits.flags&3)+'（0 释放，1 下限，2 上限，3 冲突）':'无有效输入',b.limits?.available&&(b.limits.flags&3)!==3?'pass':'warn');
  line('行程记录',(b.config&64)?'已保存，工作行程 '+b.work_percent+'%'+((b.config&4)?'，需确认底部基准':''):'需要标定滑台',(b.config&64)&&!(b.config&4)?'pass':'warn');
  line('夹爪标定',(b.config&2)?'有保存记录，需核对开合位置':'未确认保存，请进入单株作业复核',(b.config&2)?'pass':'warn');
  const cps=t.encoders?.cps;
  line('编码器',Array.isArray(cps)?cps.map(x=>x??'—').join(' / ')+' 计数/秒':'无反馈',t.encoders?.reported===true&&cps?.length===4&&cps.every(x=>x===0)&&t.encoders.fault_mask===0?'pass':'warn');
  for(let j=0;j<3;j++){
    const d=sensors.tof?.[j],ok=d?.valid&&Number.isFinite(d.mm)&&Number.isFinite(d.age_ms)&&d.age_ms+(cloud?state.telemetry_age_ms:0)<1000;
    line('ToF '+j,ok?d.mm+' mm':'无有效回波，请放置目标复查',''+(ok?'pass':'warn'));
  }
  for(const [id,name] of [[0,'前相机'],[1,'作业相机'],[0,'切回前相机']])await sample(id,name);
  guard();$('summary').textContent=log.items.some(x=>x.result==='warn')?'检查结束，有项目需复核':'静态检查通过，运动与喷涂需单独验证';
 }catch(ex){$('summary').textContent=cancel?'检查已中止':'自检中断';line('检查提示',cancel?'已停止取图':ex.name==='AbortError'?'状态请求超时':ex.message,'warn')}
 finally{
  if(lease){
   const end=new AbortController(),timer=setTimeout(()=>end.abort(),1500);
   await fetch('/api/camera/stop?preview=1&lease='+lease,{method:'POST',signal:end.signal}).catch(()=>{});
   clearTimeout(timer);
  }
  log.result=$('summary').textContent;busy=false;$('start').disabled=$('export').disabled=false;$('cancel').disabled=true;
 }
}
$('start').onclick=run;
function stop(){cancel=true;req?.abort()}
$('cancel').onclick=stop;document.addEventListener('visibilitychange',()=>{if(document.hidden)stop()});
$('export').onclick=()=>{const a=document.createElement('a');a.href=URL.createObjectURL(new Blob([JSON.stringify(log,null,2)],{type:'application/json'}));a.download='field-'+Date.now()+'.json';a.click();setTimeout(()=>URL.revokeObjectURL(a.href),1000)};
if(location.hash==='#check'){history.replaceState(null,'',location.pathname);run()}
