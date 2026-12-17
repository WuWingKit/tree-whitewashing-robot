// One LAN stream. The recorder only receives images already decoded by the preview.
(() => {
 const status=document.getElementById('filmStatus'),list=document.getElementById('filmList');
 const origin='https://robot.qianban.cloud';
 let active=null,locked=false,peer=null,pending=null;
 const say=t=>{status.textContent=t};
 const database=new Promise((resolve,reject)=>{
   const req=indexedDB.open('tree-film',1);
   req.onupgradeneeded=()=>req.result.createObjectStore('runs',{keyPath:'id'});
   req.onsuccess=()=>resolve(req.result);
   req.onerror=()=>reject(req.error);
 });
 async function db(method,arg){
   const conn=await database;
   return new Promise((resolve,reject)=>{
     const tx=conn.transaction('runs',method.startsWith('get')?'readonly':'readwrite');
     const req=tx.objectStore('runs')[method](arg);
     tx.oncomplete=()=>resolve(req.result);
     tx.onabort=()=>reject(tx.error);
   });
 }
 function download(blob,name){
   const a=document.createElement('a');
   a.href=URL.createObjectURL(blob);a.download=name;a.click();
   setTimeout(()=>URL.revokeObjectURL(a.href),60000);
 }
 window.addEventListener('message',async e=>{
   if(locked||e.origin!==origin||!peer||e.source!==peer||!pending||e.data!=='tree-film-ready')return;
   const id=pending;pending=null;
   const run=await db('get',id);
   if(run&&!locked&&e.source===peer)peer.postMessage({type:'tree-film',run},origin);
 });
 function row(id,backup){
   const box=document.createElement('div');
   box.textContent=new Date(id).toLocaleString()+' ';
   function button(label,action){
     const b=document.createElement('button');b.textContent=label;
     b.onclick=async()=>{if(!locked)try{await action()}catch{say('读取失败，请检查本地存储')}};
     box.append(b);
   }
   const load=()=>backup||db('get',id);
   button('视频',async()=>{const r=await load();if(r.video.size)download(r.video,id+'.'+r.ext);else say('未收到有效图像，请下载数据检查')});
   button('数据',async()=>download((await load()).log,id+'.jsonl'));
   if(!backup)button('存至云端',()=>{
     pending=id;peer=window.open(origin+'/films/','treeFilmUpload');
     say(peer?'请在云端确认保存。离线时可先下载视频和数据。':'请允许弹窗或手动导入两个文件');
   });
   button('移除',async()=>{
     if(!confirm('删除此条本地录像和数据？'))return;
     if(!backup)await db('delete',id);
     box.remove();
   });
   list.prepend(box);
 }
 db('getAllKeys').then(keys=>keys.forEach(k=>row(k))).catch(()=>say('无法使用本地存储，拍摄后请立即下载'));
 function line(r,kind,data){
   r.lines.push(JSON.stringify({ms:Math.round(performance.now()-r.start),kind,...data})+'\n');
 }
 function sample(state){
   if(!active)return;
   active.slot=state.sight?.[0];
   line(active,'state',{state});
 }
 const format=()=>['video/mp4;codecs=avc1.42E01E','video/webm;codecs=vp8','video/webm','video/mp4']
     .find(m=>globalThis.MediaRecorder?.isTypeSupported(m));
 function begin(settings,state){
   if(active)throw Error('正在录像');
   const mime=format();
   if(!mime)throw Error('当前浏览器不支持录像，请使用新版 Chrome 或 Edge');
   const r={id:Date.now(),start:performance.now(),lines:[],chunks:[],count:[0,0],ext:mime.includes('mp4')?'mp4':'webm'};
   const canvas=document.createElement('canvas');
   canvas.width=160;canvas.height=120;r.ctx=canvas.getContext('2d',{willReadFrequently:true});
   const stream=canvas.captureStream(15);
   try{
     r.rec=new MediaRecorder(stream,{mimeType:mime,videoBitsPerSecond:600000});
     r.rec.ondataavailable=e=>{if(e.data.size)r.chunks.push(e.data)};
     r.rec.onerror=()=>{r.failed=true;say('编码中断，仍在记录状态')};
     r.rec.onstop=()=>{stream.getTracks().forEach(track=>track.stop());r.stopped=true;if(r.done)save(r)};
     line(r,'start',{id:r.id,settings});
     active=r;sample(state);say('等待首帧 · 不含倒车准备');
   }catch(e){stream.getTracks().forEach(track=>track.stop());throw e}
 }
 function frame(image,slot,seq,age,rotate,swap){
   const r=active;
   if(!r||r.slot!==slot||r.failed||r.stopped)return;
   const c=r.ctx;
   try{
     c.setTransform(rotate?-1:1,0,0,rotate?-1:1,rotate?160:0,rotate?120:0);
     c.drawImage(image,0,0,160,120);
     if(swap){
       const pic=c.getImageData(0,0,160,120),p=pic.data;
       for(let i=0;i<p.length;i+=4){const v=p[i];p[i]=p[i+2];p[i+2]=v}
       c.putImageData(pic,0,0);
     }
     if(!r.started){
       r.rec.start(1000);r.started=true;r.videoStart=Math.round(performance.now()-r.start);
     }
     r.count[slot]++;
     line(r,'frame',{slot,seq,age});
     say('录像中 · 前摄 '+r.count[0]+' 帧 · 右摄 '+r.count[1]+' 帧');
   }catch{r.failed=true;say('录像失败，保留遥测')}
 }
 async function save(r){
   if(r.saved)return;
   r.saved=true;
   const run={id:r.id,ext:r.ext,video:new Blob(r.chunks,{type:'video/'+r.ext}),log:new Blob(r.lines,{type:'application/x-ndjson'})};
   try{
     await db('put',run);row(r.id);
     say('本地已保存 · 前摄 '+r.count[0]+' 帧 · 右摄 '+r.count[1]+' 帧'+(r.failed||r.count.includes(0)?' · 录像不完整':''));
   }catch{row(r.id,run);say('本地空间不足，请在退出前下载视频和数据')}
 }
 function finish(result){
   const r=active;if(!r)return;
   active=null;
   line(r,'end',{result,frames:r.count,video_start_ms:r.videoStart??null,failed:!!r.failed});
   r.done=true;
   if(!r.started||r.stopped){r.rec.stream.getTracks().forEach(track=>track.stop());save(r)}
   else if(r.rec.state!=='inactive')r.rec.stop();
 }
 globalThis.treeFilm={supported:()=>!!format()&&!!HTMLCanvasElement.prototype.captureStream,begin,sample,frame,finish,lock(value){locked=value;list.hidden=value;if(value)pending=null}};
})();
