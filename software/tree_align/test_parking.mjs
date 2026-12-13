import {approach,stoppingDistance} from './parking.mjs';
import assert from 'node:assert/strict';
const c={calibrated:true,spacing:110,lag:0.35,brake:100,margin:5,workTarget:115,
         tolerance:5,diameter:32,maxSpeed:50,timeout:10000};
assert.equal(stoppingDistance(50,.35,100,5),35);
assert.throws(()=>approach({...c,calibrated:false}));
const obs=(at,travel=105,v=0)=>({at,travel,wheels:Array(4).fill(v),healthy:true,
  pathClear:true,armOpen:true,pumpOff:true,low:true,encodersOK:true,sameTarget:true,
  sideClear:true,frontMedian:191.31,work:115,centered:travel>=105,exact:true,frameAt:at,rangeAt:at});
function replay(){
 const check=approach(c);
 for(let i=0;i<15;i++)assert.equal(check(obs(i*100,i*5,50)).phase,'approach');
 assert.equal(check(obs(1500,75,50)).phase,'braking');
 for(let i=1;i<=8;i++){
   const t=i*.1,tc=Math.max(t-.35,0);
   assert.equal(check(obs(1500+100*i,75+50*t-50*tc*tc,50-100*tc)).cap,0);
 }
 for(let i=24;i<28;i++)assert.equal(check(obs(i*100)).phase,'braking');
 assert.equal(check(obs(2800)).phase,'verify');
 return check;
}
const good=replay();
assert.equal(good({...obs(2900),frameAt:2800}).phase,'verify');
assert.equal(good(obs(3000)).phase,'verify');
assert.equal(good(obs(3100)).phase,'parked');
assert.equal(good(obs(3200,105,4)).phase,'locked');
for(const bad of [{sideClear:false},{work:150},{work:null},{frameAt:2300},{at:3400},{wheels:[0,0,null,0]},
    {healthy:false},{armOpen:false},{pathClear:false},{sameTarget:false},{exact:false},{centered:false}]){
  const check=replay();
  assert.equal(check({...obs(2900),...bad}).phase,'locked');
  assert.equal(check(obs(3000)).phase,'locked');
}
for(const frontMedian of [155,220,NaN])assert.equal(approach(c)({...obs(0,0,20),frontMedian}).phase,'locked');
console.log('PASS approach, brake, stationary dwell, independent fresh samples, faults, drift and no auto-resume');
