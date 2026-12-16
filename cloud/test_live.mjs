import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const source = readFileSync(new URL('../reports/云端联调设计/live.js', import.meta.url), 'utf8');
const tasks = new Map(), messages = [], commands = [], frameRequests=[], deliveredPorts=[];
let clock = 100, nextGrant = 100, frameSeq=0, emptyFrame=false;
let currentState = {operator:'operator', control_ready:true, lease_owned:true, vehicle_confirmed:false};
const context = vm.createContext({
  setTimeout,clearTimeout,document:{addEventListener(){},documentElement:{dataset:{live:'true'}},hidden:false},
  performance:{now:()=>clock}, AbortSignal, Blob,
  URL:{createObjectURL:()=> 'blob:camera',revokeObjectURL(){}},
  Image:class {async decode(){}},
  setInterval:(callback, interval)=>tasks.set(interval,callback),
  fetch:async (url, options) => {
    if (url.endsWith('/state')) return {ok:true,json:async()=>currentState};
    if (url.endsWith('/operator/arm')) return {ok:true,json:async()=>({grant:++nextGrant})};
    if (url.endsWith('/operator/command')) {
      const command=JSON.parse(options.body);
      commands.push(command);
      if (command.job) return {ok:true,json:async()=>({jog_id:command.seq})};
    }
    if (url.includes('/frame/')) {
      frameRequests.push(url);
      if (emptyFrame) return {ok:true,status:204};
      const id=String(++frameSeq);
      return {ok:true,status:200,blob:async()=>new Blob(),
        headers:{get:name=>name==='X-Robot-Frame-Id'?id:'0'}};
    }
    return {ok:true};
  },
});
vm.runInContext(source, context);
const live=vm.runInContext('robotLive',context);
const settle=()=>new Promise(resolve=>setImmediate(resolve));
const zero={left:0,right:0,mixer:0,pump:0};
live.callbacks({onState(){},onFrame(url,port){if(url)deliveredPorts.push(port);},onLock:message=>messages.push(message),
  onPause:message=>messages.push(message),onJob:message=>messages.push(message),onUnauthorized(){}});
assert.equal(await live.resume(),'operator');
live.camera(1);
await tasks.get(150)();
assert.equal(frameRequests.length,0,'resume and camera selection leave playback paused');
live.playVideo(true);
await settle();
assert.equal(deliveredPorts.at(-1),1,'decoded frames carry the requested camera port');
await live.arm(); await settle();
await tasks.get(260)();
assert.equal(live.vehicleConfirmed,false);
clock+=2600;
await tasks.get(260)();
await tasks.get(150)();
await tasks.get(65)();
assert.equal(live.granted,false);
assert.match(messages.at(-1),/未收到车端启用确认/);

await live.arm(); await settle();
currentState={...currentState,vehicle_confirmed:true};
await tasks.get(260)();
assert.equal(live.vehicleConfirmed,true);
live.controls(zero,{mode:4,value:1});
await settle();
const jogId=commands.at(-1).seq;
currentState={...currentState,jog:{id:jogId,phase:'confirmed'}};
await tasks.get(260)();
assert.match(messages.at(-1),/STM32 已确认/);
live.controls(zero,undefined,{mode:5,value:1500});
await settle();
assert.deepEqual(commands.at(-1).hold,{mode:5,value:1500});
live.controls(zero);
await settle();
assert.equal(commands.at(-1).hold,undefined);
live.controls(zero,undefined,{mode:3,value:-1});
await settle();
assert.deepEqual(commands.at(-1).hold,{mode:3,value:-1});
emptyFrame=true;
await tasks.get(150)();
assert.match(frameRequests.at(-1),/after=\d+$/);
assert.equal(live.hasVideo,true,'a single empty response does not erase a fresh frame');
clock+=1400;
assert.equal(live.hasVideo,false);
assert.equal(live.hasPicture,true,'retain decoded image without calling it live');
await tasks.get(260)();
await tasks.get(65)();
assert.equal(live.granted,true);
assert.equal(live.paused,false);
assert.equal(commands.at(-1).cancel_job,false);
assert.deepEqual(commands.at(-1).hold,{mode:3,value:-1});
live.playVideo(false);
assert.equal(live.hasPicture,false,'explicit pause clears the frame');
live.camera(2);
assert.equal(live.granted,true);
live.controls(zero);
await settle();
emptyFrame=false;
live.playVideo(true);
await tasks.get(150)();
await tasks.get(65)();
assert.equal(live.paused,false);
assert.equal(commands.at(-1).hold,undefined);
clock+=950;
await tasks.get(150)();
await tasks.get(65)();
assert.equal(live.paused,true);
assert.match(messages.at(-1),/状态更新延迟/);
await tasks.get(260)();
await tasks.get(65)();
assert.equal(live.paused,false);
currentState={...currentState,lease_owned:false,vehicle_confirmed:false};
await tasks.get(260)();
assert.equal(live.granted,false);
assert.match(messages.at(-1),/车端已退出操控/);
live.playVideo(false);
const frameCount=frameRequests.length;
await tasks.get(150)();
assert.equal(frameRequests.length,frameCount);
console.log('PASS cloud browser: session resume, explicit playback, temporary neutral pause, hold release and vehicle lockout');

// Delay acknowledgements without delaying the outbound key-up or the next heartbeat.
let wire;
const packets = [];
context.location = {host:'example.test'};
context.WebSocket = class {
  constructor(url) {
    assert.equal(url, 'wss://example.test/api/v1/ws/operator');
    wire=this;
    this.readyState=1;
    this.bufferedAmount=0;
  }
  send(text) { if (text !== 'ping') packets.push(JSON.parse(text)); }
  close() { this.readyState=3; this.onclose(); }
  receive(data) { this.onmessage({data:JSON.stringify(data)}); }
};
currentState = {...currentState, ws_available:true, lease_owned:true, vehicle_confirmed:true};
await tasks.get(260)();
await tasks.get(1600)();
assert.equal(live.playingVideo,false);
wire.receive({link:'test-link'});
await tasks.get(150)();
await live.arm();
await tasks.get(260)();
const commandCount=commands.length;
const ack = (command) => wire.receive({grant:command.grant,seq:command.seq,code:204,stamp:1234});
ack(packets.at(-1));
live.controls({...zero,left:60,right:60});
for(let i=0;i<3;i++){
  clock+=65;
  await tasks.get(65)();
}
assert.equal(packets.length,5);
live.controls(zero);
assert.equal(packets.at(-1).left,0);
assert.equal(packets.at(-1).stamp,1234);
assert.equal(commands.length,commandCount);
assert.equal(live.granted,true);
ack(packets.at(-1));
live.controls(zero,undefined,{mode:3,value:1});
wire.close();
assert.equal(live.granted,false);
clock+=3200;
await tasks.get(1600)();
wire.receive({link:'second-link'});
const count=packets.length;
await tasks.get(65)();
assert.equal(packets.length,count,'reconnecting never replays a servo command');
await tasks.get(260)();
await tasks.get(150)();
await live.arm();
assert.equal(packets.at(-1).hold,undefined);
for(let n=0;n<7;n++) { clock+=65; await tasks.get(65)(); }
assert.equal(live.granted,true,'a delayed first neutral ACK can recover');
assert.equal(live.vehicleConfirmed,false,'motion stays unavailable until ACK');
ack(packets.at(-1));
wire.bufferedAmount=1024;
await tasks.get(65)();
assert.equal(live.granted,false);
console.log('PASS cloud WSS: delayed ACK, immediate release, exclusive transport, reconnect and congestion');
