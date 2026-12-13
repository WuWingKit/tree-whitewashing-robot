// Offline replay only. No HTTP, GPIO, serial, PWM, remote grant or automatic restart.
export function stoppingDistance(v,lag,brake,margin){
  if(![v,lag,brake,margin].every(Number.isFinite)||v<0||lag<0||brake<=0||margin<0)
    throw new RangeError('Invalid stopping model');
  return v*lag+v*v/(2*brake)+margin;
}
// Start AFTER a confirmed, surveyed front-side station crossing.
// All lengths are mm, speeds mm/s, timestamps monotonic ms. Provided clearances
// must come from independent checks; a missing ToF echo never means clear.
export function approach(c){
  const {spacing,lag,brake,margin,workTarget,tolerance,diameter,maxSpeed,timeout}=c;
  stoppingDistance(0,lag,brake,margin);
  if(![spacing,lag,brake,margin,workTarget,tolerance,maxSpeed,timeout].every(v=>Number.isFinite(v)&&v>0)
    ||spacing<=margin||![25,32].includes(diameter)||c.calibrated!==true)
      throw new RangeError('Commission sensor offsets, travel and braking first');
  let phase='approach',start,last,zeroAt,haltAt,reason='',previous=0,lastVision=-1,lastTof=-1,count=0;
  function result(cap=0){return {phase,reason,cap}} // advisory limit only
  function fail(why){phase='locked';reason=why;return result()}
  return s=>{
    if(phase==='locked')return result();
    if(!Number.isFinite(s.at)||s.at<0||last!=null&&(s.at<=last||s.at-last>250))return fail('sampling gap');
    start??=s.at;last=s.at;
    if(s.at-start>timeout&&phase!=='parked')return fail('timeout');
    if(s.healthy!==true||s.pathClear!==true||s.armOpen!==true||s.low!==true||
       s.pumpOff!==true||s.encodersOK!==true||s.sameTarget!==true)return fail('interlock');
    if(!Array.isArray(s.wheels)||s.wheels.length!==4||!Array.from(s.wheels).every(Number.isFinite)
       ||!Number.isFinite(s.travel)||s.travel<previous||s.travel>spacing+tolerance)return fail('odometry');
    previous=s.travel;
    const v=Math.max(...s.wheels.map(Math.abs)),left=spacing-s.travel;
    if(s.wheels.some(x=>x < -1)||v>maxSpeed)return fail('unexpected motion');
    if(phase==='approach'){
      if(!Number.isFinite(s.frontMedian)||Math.abs(s.frontMedian-(207.31-diameter/2))>tolerance)return fail('lateral error');
      if(left>stoppingDistance(v,lag,brake,margin)&&s.centered!==true){
        const bound=Math.sqrt((brake*lag)**2+2*brake*(left-margin))-brake*lag;
        return result(Math.min(maxSpeed,bound));
      }
      phase='braking';haltAt=s.at;
    }
    if(phase==='braking'){
      if(s.at-haltAt>2500)return fail('stop unconfirmed');
      if(v>1){zeroAt=undefined;return result()}
      zeroAt??=s.at;
      if(s.at-zeroAt<400)return result();
      phase='verify';
    }
    if(v>1)return fail('roll after stop');
    if(s.sideClear!==true||s.centered!==true||s.exact!==true||!Number.isFinite(s.work)
      ||Math.abs(s.work-workTarget)>tolerance||Math.abs(left)>margin+tolerance||
      ![s.frameAt,s.rangeAt].every(t=>Number.isFinite(t)&&t>=zeroAt&&t<=s.at&&s.at-t<350))
      return fail('manual review');
    if(s.frameAt>lastVision&&s.rangeAt>lastTof){
      lastVision=s.frameAt;lastTof=s.rangeAt;
      if(++count>=3)phase='parked';
    }
    return result();
  };
}
