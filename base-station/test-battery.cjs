const test=require("node:test"),assert=require("node:assert/strict");
const Batt=require("./battery-core.js");

test("robust drain fit forecasts ETA, ignores TX-sag outlier, and triggers alert within lead time",()=>{
  const t0=1700000000000;
  // 10%/hr drain from 50% down to 20% over 3 hours, with one -15% TX-sag outlier
  const readings=[];
  for(let m=0;m<=180;m+=15){
    let pct=Math.round(50-(m/60)*10);
    if(m===90)pct-=12; // transient TX sag outlier
    readings.push({id:100002,at:t0+m*60000,pct});
  }
  const f=Batt.forecastRadio(readings,100002,{lowThreshold:15,leadMin:45,nowMs:t0+180*60000});
  assert.equal(f.status,"ok");
  assert.ok(Math.abs(f.ratePctHr-10)<1.0,"rate ~10%/hr, got "+f.ratePctHr);
  assert.ok(f.minsLeft>=25&&f.minsLeft<=35,"~30 min left to 15%, got "+f.minsLeft);
  assert.equal(f.alert,true);
  assert.equal(f.confidence,"high");
});

test("charging / upward jump resets discharge segment so forecast does not use pre-charge data",()=>{
  const t0=1700000000000;
  const readings=[
    {id:100002,at:t0,pct:80},{id:100002,at:t0+30*60000,pct:70},{id:100002,at:t0+60*60000,pct:60},
    // Charged back to 98%
    {id:100002,at:t0+90*60000,pct:98},{id:100002,at:t0+95*60000,pct:97}
  ];
  const f=Batt.forecastRadio(readings,100002,{lowThreshold:15,leadMin:45,nowMs:t0+95*60000});
  assert.equal(f.status,"insufficient");
  assert.equal(f.alert,false);
});

test("long-term fleet comparison flags pack draining >30% faster than fleet median",()=>{
  const t0=1700000000000;
  const readings=[];
  const addSession=(id,start,hrs,rate)=>{
    for(let m=0;m<=hrs*60;m+=30)readings.push({id,at:start+m*60000,pct:Math.max(10,Math.round(95-(m/60)*rate))});
  };
  // R1, R2, R3 drain at ~5%/hr; R4 drains at 9%/hr (+80% faster!)
  addSession(100001,t0,4,5);
  addSession(100002,t0,4,5);
  addSession(100003,t0,4,5.5);
  addSession(100004,t0,4,9);
  const cmp=Batt.compareFleetHealth(readings);
  assert.equal(cmp.radios[100001].degraded,false);
  assert.equal(cmp.radios[100002].degraded,false);
  assert.equal(cmp.radios[100004].degraded,true);
  assert.ok(cmp.radios[100004].pctVsMedian>30);
});
