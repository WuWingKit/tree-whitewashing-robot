"use strict";
const cloud=document.documentElement.dataset.cloud==="true";
const el=id=>document.getElementById(id);
const op={enter:1,beat:2,exit:3,jog:5,rate:13,hold:14,reset:22};
let token=0,seq=0,generation=0,status={},online=false,pending=null,next=null,held=null,initializing=0;
const idle=()=>status.state===1 || status.state===8;
const fresh=()=>online && status.limits?.available;
const tell=text=>{el("notice").textContent=text;};
const idleControls=()=>fresh() && token && idle() && !(status.flags&512) && !(status.flags&4096) && !pending && !next && !initializing;
const blocked=up=>!fresh() || Boolean(status.limits.flags&(up?32:16));
async function request(fields=null,stop=false) {
  const endpoint=cloud?(stop?"/api/v1/spray/stop":"/api/v1/spray"):(stop?"/api/stop":"/api/spray");
  if(cloud && fields?.op===op.beat) fields={...fields,arg:0};
  const response=await fetch(endpoint,{method:fields?"POST":"GET",cache:"no-store",
    headers:fields?(cloud?{"Content-Type":"application/json"}:{"X-Tree-Bench":"1"}):{},
    body:fields?(cloud?JSON.stringify(fields):new URLSearchParams(fields)):null,
    signal:AbortSignal.timeout(cloud?3000:1100)});
  if(cloud && response.status===401) {window.location.replace("/");throw new Error("请重新登录");}
  const data=await response.json();
  if(!response.ok) {const error=new Error(data.error||"连接失效");error.expired=data.session_expired;throw error;}
  return data;
}
function render() {
  const ready=fresh(),f=ready?status.limits.flags:0;
  for(const [id,raw,stable,block] of [["lowState",1,4,16],["highState",2,8,32]]) {
    const pressed=Boolean(f&block);
    el(id).textContent=!ready?"状态未就绪，禁止移动":pressed?
      (f&stable?"已触发／线路断开 · 此方向已禁止":"触发或释放消抖中 · 此方向已禁止"):
      "已释放 · 低电平";
    el(id).className=pressed?"limit-active":"";
  }
  el("enter").disabled=!(ready && !token && !status.owner && !pending && !next &&
    [0,1,8,9].includes(status.state) && (status.config&32));
  el("exit").disabled=!(token && idle() && !pending && !held && !initializing);
  el("rate").disabled=!idleControls() || Boolean(held);
  el("rate").value=String(status.jog_hz || 400);
  for(const [id,up] of [["up",true],["down",false]])
    el(id).disabled=blocked(up) || (held?.id!==id && (!idleControls() || Boolean(held)));
  el("readout").textContent=!online?"车端暂时不可达，等待重新连接":(f&3)===3?
    "上下限位同时断开：两个方向均禁止，请检查接线。":
    initializing?"正在准备手动测试，尚未移动滑台":token?
    "测试已启用 · 相对已发脉冲 "+status.position+" · B 上升 / A 下降":"测试未启用。可先按压开关观察状态。";
}
function release() {if(held) clearTimeout(held.timer);held=null;if(next?.held) next=null;}
function queue(operation,arg=0) {if(!next && !pending && online) next={operation,arg};}
function wire(id,up) {
  const button=el(id),dir=up?1:-1;
  button.onpointerdown=event=>{
    if(event.button!==0 || button.disabled || !idleControls() || blocked(up)) return;
    const press={id,pointer:event.pointerId,dir,long:false};held=press;
    button.setPointerCapture(event.pointerId);
    press.timer=setTimeout(()=>{
      if(held!==press || blocked(up)) return;
      press.long=true;
      if(!cloud) {queue(op.hold,dir*256);if(next) next.held=true;}
    },230);
  };
  button.onpointerup=event=>{
    if(held?.pointer!==event.pointerId) return;
    const single=!held.long;release();
    if(single && idleControls() && !blocked(up)) queue(op.jog,dir*Number(el("steps").value));
  };
  button.onclick=event=>{if(event.detail===0 && idleControls() && !blocked(up)) queue(op.jog,dir*Number(el("steps").value));};
}
wire("up",true);wire("down",false);
el("enter").onclick=()=>{seq=0;initializing=1;tell("");queue(op.enter);};
el("exit").onclick=()=>queue(op.exit);
el("rate").onchange=()=>queue(op.rate,Number(el("rate").value));
el("stop").onclick=async()=>{
  ++generation;token=0;next=pending=null;initializing=0;release();render();
  try {await request({},true);tell("已发送停止，请查看滑台是否停稳。");}
  catch {tell("停止尚未确认，请使用现场急停。");}
};
async function poll() {
  const at=generation;
  try {
    if(document.hidden) return;
    if(held?.long && blocked(held.dir>0)) release();
    if(cloud && held?.long && idleControls()) next={operation:op.jog,arg:held.dir*Number(el("steps").value),held:true};
    if(next) {
      const sent=next;next=null;
      const reply=await request({op:sent.operation,arg:sent.arg,token,seq:++seq});
      if(at!==generation) return;
      if(sent.operation===op.enter) token=reply.token;
      pending={seq:reply.seq,operation:sent.operation,deadline:performance.now()+(cloud?3600:2400)};
    }
    const sample=await request(token && pending?.operation!==op.enter && pending?.operation!==op.exit?
      {op:op.beat,arg:held?.long?1:0,token,seq:++seq}:null);
    if(at!==generation) return;
    status=sample;online=Boolean(sample.available && !sample.estop);
    if(status.state===9 && pending?.operation!==op.enter) {
      token=0;pending=next=null;initializing=0;release();tell("滑台已停止，请检查状态后重新启用测试。");
    }
    else if(pending?.operation===op.enter && pending.seq===status.enter_failed_seq) {
      token=0;pending=next=null;initializing=0;release();tell("STM32 未确认进入台架，请核对车端状态后重试。");
    }
    else if(pending?.seq===status.ack) {
      const done=pending;pending=null;
      if(status.result!==1) {initializing=0;release();tell("车端拒绝指令，请检查限位与会话状态。");}
      else if(done.operation===op.enter && initializing===1) {initializing=2;queue(op.reset);}
      else if(done.operation===op.reset && initializing===2) {initializing=3;queue(op.rate,400);}
      else if(done.operation===op.rate && initializing===3) {initializing=0;tell("测试就绪。先手按开关验证方向禁止，再点动滑台。");}
      else if(done.operation===op.exit) token=0;
    }
    if(pending && performance.now()>pending.deadline) {token=0;pending=next=null;initializing=0;release();tell("未收到确认，请检查车端。");}
    if(token && online && !status.owner && !pending) {token=0;initializing=0;release();}
    if(held && blocked(held.dir>0)) release();
    render();
  } catch(error) {
    if(at!==generation) return;
    online=false;release();next=null;
    if(error.expired) {token=0;pending=null;initializing=0;}
    tell(error.message);render();
  } finally {setTimeout(poll,held?90:token || pending?125:280);}
}
for(const name of ["blur","pagehide","pointercancel","lostpointercapture"]) window.addEventListener(name,release);
document.addEventListener("visibilitychange",()=>{if(document.hidden) release();});
poll();
