// Offline browser integration. Requires playwright-core and a Chromium installation.
const {chromium}=require('playwright-core');
const path=require('node:path'),fs=require('node:fs'),assert=require('node:assert/strict');
const root=path.resolve(__dirname,'../../..');
const folder=path.join(root,'software/spray_bench');
async function smoke(browser){
 const ctx=await browser.newContext({acceptDownloads:true});
 const p=await ctx.newPage(),errors=[];
 ctx.on('page',page=>page.on('pageerror',e=>errors.push(e.message)));
 p.on('pageerror',e=>errors.push(e.message));
 const state={state:0,available:true,estop:false,owner:false,tree:[1,0,0,0,80],dual_demo:true,
  profile:[1,1700,2000,0],high:9000,flags:0,config:2,limits:{available:true,flags:21},
  encoders:{mode:2,fault_mask:0},tof:[[129,0,2,15],null,null],servo:1700,mixer_output:1};
 let go=false,beats=0,seq=0,selected=0,upload=false;
 await p.goto('about:blank');
 const bars=await p.evaluate(()=>['#f00','#00f'].map(color=>{
   const c=document.createElement('canvas');c.width=160;c.height=120;
   const g=c.getContext('2d');g.fillStyle=color;g.fillRect(0,0,160,120);
   return c.toDataURL('image/jpeg').split(',')[1];
 }));
 await ctx.route('**/*',async route=>{
   const req=route.request(),url=new URL(req.url()),u=url.pathname;
   const respond=json=>route.fulfill({json});
   if(url.hostname==='robot.qianban.cloud'){
     if(u==='/api/v1/films'){
       if(req.method()==='POST'){upload=req.postDataBuffer().includes(Buffer.from('.jsonl'));return respond({})}
       return respond([]);
     }
     return route.fulfill({path:path.join(root,'reports/云端联调设计',u==='/films/'?'films.html':path.basename(u))});
   }
   if(u==='/single/'||u==='/film.js')return route.fulfill({path:path.join(folder,u==='/single/'?'single.html':'film.js')});
   if(u.endsWith('.js'))return route.fulfill({path:path.join(root,'firmware/remote_control/esp32/RemoteControl',path.basename(u))});
   if(u==='/api/camera/select'){selected++;return respond({lease:14,rotate_degrees:180,swap_rb:true})}
   if(u==='/camera.jpg'){
     const id=+url.searchParams.get('id');
     return route.fulfill({body:Buffer.from(bars[id],'base64'),contentType:'image/jpeg',
       headers:{'Access-Control-Allow-Origin':'*','Access-Control-Expose-Headers':'X-Frame-Seq, X-Frame-Age-Ms',
       'X-Frame-Seq':String(++seq),'X-Frame-Age-Ms':'70'}});
   }
   if(u==='/api/vision/status')return respond({available:true,local_preview:true,local_camera:1,camera:2,source_age_ms:70,
     width:160,detected:true,candidates:1,ambiguous:false,exact:true,fresh:true,error_px:0,center_x:80,reference_x:80,band_permille:50});
   if(u==='/api/demo/go'){go=true;return respond({seq:13})}
   if(u!=='/api/spray')return route.fulfill({status:404});
   const body=new URLSearchParams(req.postData()),op=Number(body.get('op'));
   if(op===1){Object.assign(state,{owner:true,state:1,result:1,ack:11});return respond({token:789,seq:11})}
   if(op===23){
     assert.equal(body.get('dual'),'1');assert.equal(body.get('prepare'),'1');
     Object.assign(state,{state:2,ack:12});return respond({seq:12});
   }
   if(op===2){
     if(go)beats++;
     const phase=!go?16:beats<4?20:beats<7?21:beats<10?17:beats<13?5:beats<16?6:9;
     state.sight=go&&beats>=7?[1,0]:[0,2200];
     state.tree[1]=phase;state.state=phase===9?0:phase===5?7:3;state.owner=phase!==9;
   }
   return respond(state);
 });
 await p.goto('http://192.168.4.1/single/');
 await p.check('#dual');await p.click('#prepareDemo');
 await p.waitForFunction(()=>document.querySelector('#start').textContent.includes('②'));
 await p.click('#start');
 await p.waitForSelector('#filmList button',{timeout:10000}).catch(async e=>{console.log(errors,await p.locator('body').innerText());throw e});
 assert.equal(selected,1);
 const downloads=[];
 for(const name of ['视频','数据']){
   const download=p.waitForEvent('download');await p.getByText(name,{exact:true}).click();
   const d=await download;downloads.push(fs.readFileSync(await d.path()));
   if(process.env.FILM_TEST_OUT)await d.saveAs(path.join(process.env.FILM_TEST_OUT,d.suggestedFilename()));
 }
 assert(downloads[0].length>100);
 const log=downloads[1].toString().trim().split('\n').map(JSON.parse);
 assert.equal(log.at(-1).result,'complete');
 const slots=log.filter(e=>e.kind==='frame').map(e=>e.slot);
 assert.deepEqual([...new Set(slots)],[0,1]);assert.deepEqual(slots,slots.slice().sort());
 assert(log.some(e=>e.kind==='state'&&e.state.mixer_output===1&&e.state.tof[0][0]===129));
 const page=ctx.waitForEvent('page');await p.getByText('存至云端',{exact:true}).click();
 const cloud=await page;await cloud.click('#save',{timeout:5000});
 await cloud.waitForFunction(()=>document.querySelector('#notice').textContent.includes('已保存'));
 assert(upload);assert.deepEqual(errors,[]);
 console.log(log.at(-1),downloads[0].length,'bytes. Dual film and cloud handoff OK');
}
(async()=>{
 const browser=await chromium.launch({executablePath:process.env.CHROME_BIN,headless:true});
 try{await smoke(browser)}finally{await browser.close()}
})().catch(e=>{console.error(e);process.exitCode=1});
