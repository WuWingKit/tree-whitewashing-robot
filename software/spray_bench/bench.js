"use strict";
const cloud=document.documentElement.dataset.cloud==="true";
const el=id=>document.getElementById(id);
const states=["台架未启用","手动标定","张开环臂","下降到最低点","合拢环臂",
  "正在上升","顶部停泵，张开环臂","返回最低点","完成，环臂保持张开","流程已停止",
  "自动标定：寻找下限位","自动标定：释放下限位","自动标定：测量至上限位","自动标定：返回下限位"];
const reasons=["","手动停止","旧版控制心跳超时","急停触发","滑台脉冲输出异常",
  "舵机指令超时或发送失败","主控串口异常","滑台计步超出标定范围","标定写入失败","单次周期超过执行时限",
  "运动中提前触发限位","查找限位超出时间或脉冲范围","上下限位同时断开，请检查接线"];
const op={enter:1,heartbeat:2,exit:3,dir:4,jog:5,low:6,high:7,trim:8,
  open:9,close:10,rate:13,holdSlide:14,holdServo:15,reset:22,save:17,dry:18,wet:19,autoLimits:20,percent:21};
const flags={low:16,high:32,open:64,close:128,pump:256,busy:512,upA:1024,paused:4096};
const cfg={autonomous:1,saved:2,needsLow:4,holding:8,ready:16,limits:32,slideSaved:64};
const buttons=[...document.querySelectorAll("[data-trim]")];
let token=0,sequence=0,generation=0,status={},online=false;
let next=null,pending=null,held=null,afterEnter=null,stopping=false,stopAccepted=false,homingRun=false;
const has=key=>Boolean(status.flags&flags[key]);
const set=key=>Boolean(status.config&cfg[key]);
const idle=()=>status.state===1 || status.state===8;
const active=()=>status.state>=2 && status.state<=7;
const homing=()=>status.state>=10 && status.state<=13;
const startOp=value=>value===op.dry || value===op.wet;
const tell=message=>{el("notice").textContent=message;};
let transient=false;

async function request(path,fields=null) {
  const endpoint=cloud?(path==="/api/stop"?"/api/v1/spray/stop":"/api/v1/spray"):path;
  if(cloud && fields?.op===op.heartbeat) fields={...fields,arg:0};
  const response=await fetch(endpoint,{method:fields?"POST":"GET",cache:"no-store",
    headers:fields?(cloud?{"Content-Type":"application/json"}:{"X-Tree-Bench":"1"}):{},
    body:fields?(cloud?JSON.stringify(fields):new URLSearchParams(fields)):null,
    signal:AbortSignal.timeout(cloud?3000:1100)});
  if(cloud && response.status===401) {window.location.replace("/");throw new Error("请重新登录");}
  const data=await response.json();
  if(!response.ok) {
    const error=new Error(data.error||"车端连接失效");
    error.expired=Boolean(data.session_expired);
    throw error;
  }
  return data;
}
function command(operation,arg) {return request("/api/spray",{op:operation,arg,token,seq:++sequence});}
function queue(operation,arg=0) {
  if(online && !document.hidden && !next && !pending && !stopping) next={operation,arg};
}
function calibrating() {
  return online && set("autonomous") && token && status.owner && idle() && !has("busy") &&
    !set("holding") && !has("paused") && !next && !pending && !held && !stopping;
}
function canClaimBench() {
  return online && set("autonomous") && !token && !status.owner && !pending && !next && !stopping &&
    (idle() || status.state===0 || status.state===9);
}
function limitsReady() {
  return set("limits") && status.limits?.available && (status.limits.flags&3)!==3;
}
function enterFor(operation,arg=0) {
  if(!canClaimBench()) return;
  tell("");
  afterEnter={operation,arg};
  sequence=0;
  queue(op.enter);
}
let finished=false;
const embedded=!cloud && window.parent && window.parent!==window && window.location.hash==="#single" && window.frameElement && window.parent.singleBench;
if(embedded){
  window.stopBench=stop;
  window.canLeaveBench=()=>!token&&!held&&!next&&!pending&&!stopping&&!homing()&&!active();
  document.querySelectorAll("header p:not([data-hotspot-only]),h1,main>.summary:last-child,#start,#workPercent").forEach(e=>{
    (e.closest(".row")||e).style.display="none";
  });
  el("workRange").nextElementSibling.hidden=true;
  el("workRange").parentElement.querySelector("h2").textContent="标定记录";
  el("autoLimits").textContent="一键自动开始标定滑台";
  el("exit").textContent="完成标定";
  el("autoLimits").closest("section").querySelector("p.muted").textContent="自动寻限 3600 Hz，回底后下限触发正常。标定时请断开底盘动力，保持本页前台。";
  const frame=window.frameElement,main=document.querySelector("main");
  new ResizeObserver(()=>frame.style.height=main.offsetHeight+16+"px").observe(main);
}
function render() {
  if(embedded)embedded(window,status,window.canLeaveBench(),finished);
  renderWheelPID(online ? status.encoders : null);
  const calibration=calibrating();
  const claim=canClaimBench();
  el("enter").disabled=!claim;
  el("enter").textContent=idle()?"继续标定":"进入台架标定";
  el("exit").disabled=!(online && token && idle() && !pending && !held && !stopping);
  el("direction").disabled=!calibration || has("low") || has("high") || set("limits");
  el("direction").value=has("upA")?"1":"0";
  el("jogRate").disabled=!calibration;
  el("jogRate").value=String(status.jog_hz || 800);
  el("coarse").disabled=Number(status.jog_hz)<400;
  if(el("coarse").disabled && Number(el("steps").value)>128) el("steps").value="128";
  const low=has("low");
  const limitReady=Boolean(status.limits?.available);
  const lf=limitReady?status.limits.flags:0;
  const upBlocked=Boolean((lf&32) || set("limits") && !limitReady || low && has("high") && status.position>=status.high);
  const downBlocked=Boolean((lf&16) || set("limits") && !limitReady || low && status.position<=0);
  el("limits").textContent=!limitReady?"限位状态未就绪":"下限位 PB7："+((lf&16)?"触发／线路断开":"释放")+
    " · 上限位 PB4："+((lf&32)?"触发／线路断开":"释放")+((lf&3)===3?" · 请检查两个开关接线":"");
  el("autoLimits").disabled=!(calibration || claim) || !limitsReady();
  el("workPercent").disabled=!calibration || !set("limits") || !low || !has("high") ||
    !(set("slideSaved") || set("saved")) || status.reason===8;
  el("workPercent").value=String(status.work_percent || 100);
  el("workRange").textContent="完整行程 "+(status.high || 0)+" 脉冲 · 工作行程 "+(status.work_end || 0)+
    " 脉冲（"+(status.work_percent || 100)+"%，从下限位向上）";
  if(held?.button==="up" && upBlocked || held?.button==="down" && downBlocked) release();
  el("up").disabled=upBlocked || held?.button!=="up" && !calibration;
  el("down").disabled=downBlocked || held?.button!=="down" && !calibration;
  el("low").disabled=!calibration || low || set("limits") && (!limitReady || !(lf&4));
  el("low").textContent=set("needsLow") && has("high")?"确认已对准最低点":"记录最低点";
  el("high").disabled=!calibration || !low || has("high") || status.position<16;
  el("open").disabled=!calibration || !status.servo;
  el("close").disabled=!calibration || !status.servo;
  el("reset").disabled=!calibration;
  el("save").hidden=status.reason!==8;
  el("save").disabled=!calibration;
  buttons.forEach(button=>{button.disabled=held?.button!==button && !calibration;});
  el("start").disabled=!(online && set("autonomous") && set("ready") && idle() &&
    !stopping && !pending && !next && !held && !has("busy") && !set("holding") &&
    (token ? !has("paused") : !status.owner));
  el("slideCalibration").textContent="最低点 "+(low?"已定位":"待定位")+
    " · 最高点 "+(has("high")?"已记录":"待记录")+(status.high>0?"（行程 "+status.high+" 脉冲）":"");
  el("servoCalibration").textContent="张开 "+(has("open")?"已记录":"待记录")+" · 合拢 "+
    (has("close")?"已记录":"待记录")+(status.servo?" · 最近下发 "+status.servo:"");
  el("saved").textContent=status.reason===8?"本次写入失败，已保存的参数仍保留。":
    set("saved")?(set("needsLow")?"标定已保存。恢复作业前请重新对准最低点。":"标定已写入 STM32"):
    set("slideSaved")?"滑台行程已保存。环臂开合仍需标定。":"等待保存滑台标定";
  if(cloud && status.device_online && !status.supported)
    el("readout").textContent="车辆已上线，等待支持云端台架的 ESP32 固件。";
  else if(cloud && status.device_online && !status.available)
    el("readout").textContent="等待 STM32 台架状态，请检查双板通信。";
  else if(!online) el("readout").textContent="车端暂时不可达，等待重新连接。";
  else if(!set("autonomous")) el("readout").textContent="等待支持独立运行的双板固件。";
  else el("readout").textContent=states[status.state]+" · "+status.position+" 脉冲 · 水泵指令"+
    (has("pump")?"开启":"关闭")+" · 底盘 "+status.wheel_left+" / "+status.wheel_right;
}
function release() {
  if(!held) return;
  clearTimeout(held.timer);
  const released=held;held=null;
  if(next?.held) next=null;
  return released;
}
function wirePress(element,single,holdOperation,getArgument,identify) {
  element.onpointerdown=event=>{
    if(element.disabled || event.button!==0 || !calibrating()) return;
    const arg=getArgument();
    if(!arg) return;
    const press={id:event.pointerId,button:identify,arg,long:false,single,getArgument};
    held=press;element.setPointerCapture(event.pointerId);
    press.timer=setTimeout(()=>{
      if(held!==press) return;
      if(cloud) {press.long=true;return;}
      queue(holdOperation,arg);
      if(next?.operation===holdOperation) {next.held=true;press.long=true;}
    },230);
  };
  element.onpointerup=event=>{
    if(held?.id!==event.pointerId) return;
    const press=release();
    if(!press.long) queue(single,press.arg);
  };
  element.onclick=event=>{
    if(event.detail===0 && !element.disabled) {
      const arg=getArgument();
      if(arg) queue(single,arg);
    }
  };
}

async function poll() {
  const at=generation;
  try {
    if(document.hidden) return;
    if(cloud && online && held?.long && !next && !pending && !stopping &&
      token && idle() && !has("busy") && !has("paused") && !set("holding")) {
      const arg=held.getArgument();
      if(arg) next={operation:held.single,arg,held:true};
    }
    if(next) {
      const sent=next;next=null;
      if(sent.held && !held) return;
      const reply=await command(sent.operation,sent.arg);
      if(at!==generation) return;
      if(sent.operation===op.enter) token=reply.token;
      pending={seq:reply.seq,operation:sent.operation,deadline:performance.now()+(cloud?3600:2400)};
    }
    const passive=!token || active() || pending?.operation===op.enter ||
      pending?.operation===op.exit || startOp(pending?.operation);
    const sample=await (passive?request("/api/spray"):command(op.heartbeat,held?.long?1:0));
    if(at!==generation) return;
    status=sample;online=sample.available && !sample.estop;
    if(active() || (token && online && !status.owner && !pending)) { token=0; release(); }
    if(status.state===9 && pending?.operation!==op.enter) {
      token=0;pending=next=afterEnter=null;release();stopping=false;
      homingRun=false;
      tell((reasons[status.reason]||"车端已停机")+"。已保存的标定仍可使用，请先对准最低点。");
    } else if(pending?.operation===op.enter && pending.seq===status.enter_failed_seq) {
      token=0;pending=next=afterEnter=null;release();
      transient=false;
      tell("STM32 未确认进入台架。请检查急停、驱动和台架状态后重试。");
    } else if(pending && pending.seq===status.ack) {
      const completed=pending;pending=null;
      if(embedded && completed.operation===op.exit && status.result===1)finished=true;
      if(completed.operation===op.exit || startOp(completed.operation) && status.result===1) token=0;
      if(status.result!==1) {
        afterEnter=null;release();tell(status.reason===8?"标定保存失败，请点击「重试保存」。":"车端拒绝指令，请核对当前状态。");
      } else if(completed.operation===op.enter && afterEnter) {
        const wanted=afterEnter;afterEnter=null;
        const ready=wanted.operation===op.autoLimits?limitsReady():set("ready");
        if(status.owner && idle() && ready) queue(wanted.operation,wanted.arg);
        else tell("已进入台架，启动条件已变化，请核对车端状态。");
      }
    }
    if(homing()) homingRun=true;
    if(homingRun && idle() && status.reason===8) {
      homingRun=false;
      transient=false;
      tell("滑台已回到底部，行程写入失败。请点击「重试保存」。");
    } else if(homingRun && idle() && has("low") && has("high") &&
              (set("slideSaved") || set("saved")) && status.result===1) {
      homingRun=false;
      transient=false;
      tell("滑台已回到底部，上下限已写入 STM32。");
    }
    if(stopping && stopAccepted && online && (status.state===0 || status.state===9) &&
      !has("busy") && !set("holding")) {stopping=false;tell("车端已停止。");}
    if(pending && performance.now()>pending.deadline) {
      if(pending.operation===op.enter || pending.operation===op.exit) token=0;
      pending=next=afterEnter=null;release();
      tell("未收到指令确认，请查看车端状态。");
    } else if(online && transient) {transient=false;if(status.state!==9) tell("");}
    render();
  } catch(error) {
    if(at!==generation) return;
    online=false;release();next=afterEnter=null;
    if(error.expired) {token=0;pending=null;}
    transient=true;
    tell(active()?"监视连接中断，STM32 可继续执行。需要立即停止时使用现场急停。":
      error.message==="Failed to fetch"?"暂时无法读取车端，正在重新连接。":error.message);
    render();
  } finally {
    setTimeout(poll,held?90:pending || token?125:280);
  }
}
async function stop() {
  const at=++generation;
  token=0;next=pending=afterEnter=null;release();
  homingRun=false;
  stopping=true;stopAccepted=false;render();
  tell("正在发送停止指令。");
  try {
    await request("/api/stop",{});
    if(at===generation) stopAccepted=true;
  }
  catch {
    if(at===generation) {stopping=false;tell("未确认车端收到停止，请使用现场急停。");render();}
  }
}
el("enter").onclick=()=>{tell("");sequence=0;queue(op.enter);};
el("exit").onclick=()=>queue(op.exit);
el("stop").onclick=stop;
el("direction").onchange=()=>queue(op.dir,Number(el("direction").value));
el("jogRate").onchange=()=>queue(op.rate,Number(el("jogRate").value));
el("autoLimits").onclick=()=>{
  if(!limitsReady()) return;
  if(calibrating()) {tell("");queue(op.autoLimits);}
  else enterFor(op.autoLimits);
};
el("workPercent").onchange=()=>queue(op.percent,Number(el("workPercent").value));
for(const [id,dir] of [["up",1],["down",-1]]) {
  wirePress(el(id),op.jog,op.holdSlide,()=>{
    let count=Number(el("steps").value);
    if(dir<0 && has("low")) count=Math.min(count,status.position);
    if(dir>0 && has("low") && has("high")) count=Math.min(count,status.high-status.position);
    return count>0?dir*count:0;
  },id);
}
buttons.forEach(button=>wirePress(button,op.trim,op.holdServo,()=>Number(button.dataset.trim),button));
for(const name of ["low","high","open","close","save"]) el(name).onclick=()=>queue(op[name]);
el("reset").onclick=()=>{
  if(confirm("重新标定滑台？夹爪开合参数保留，原完整行程在新标定完成后才会被替换。")) queue(op.reset);
};
el("wet").checked=false;
el("wet").onchange=()=>{el("start").textContent=el("wet").checked?"带液运行一次":"空跑一次";};
el("start").onclick=()=>{
  const hz=el("hz");
  if(!hz.reportValidity()) return;
  if(el("wet").checked && !confirm("启用水泵并运行一次？启动后由 STM32 执行，掉线也会继续。")) return;
  const operation=el("wet").checked?op.wet:op.dry;
  el("wet").checked=false;
  el("start").textContent="空跑一次";
  if(token) queue(operation,Number(hz.value));
  else enterFor(operation,Number(hz.value));
};
for(const type of ["pointercancel","lostpointercapture","blur","pagehide"])
  window.addEventListener(type,release);
document.addEventListener("visibilitychange",()=>{if(document.hidden) release();});
poll();
