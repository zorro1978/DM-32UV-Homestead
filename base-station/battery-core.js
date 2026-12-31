// SPDX-License-Identifier: GPL-3.0-or-later
// Homestead Base Station: battery history, robust Theil-Sen drain forecast & fleet sibling health.
// Note: DM-32UV battery % is a linear 2-cell pack voltage estimate (6.6-8.3 V, ~17 mV/%), not coulomb-counted.
(function(root){"use strict";
const MAX_READINGS=4000, MIN_DEDUPE_MS=30000, CHARGE_JUMP_PCT=4, SESSION_GAP_MS=2*3600*1000;
const validId=v=>Number.isInteger(v)&&v>=1&&v<=0xffffff;
const validPct=v=>Number.isFinite(v)&&v>=0&&v<=100;

function acceptReading(existing,row,nowMs){
  if(!row||!validId(row.id)||!validPct(row.battery)||!Number.isFinite(nowMs))return null;
  if(!row.own&&(!row.valid||!Number.isFinite(row.age)||row.age<0||row.age>60000))return null;
  const at=Math.round(row.own?nowMs:(nowMs-row.age));
  const pct=Math.round(row.battery);
  for(let i=(existing?existing.length:0)-1;i>=0;i--){
    const e=existing[i];
    if(e.id===row.id){
      if(Math.abs(at-e.at)<MIN_DEDUPE_MS&&e.pct===pct)return null;
      if(at<=e.at)return null;
      break;
    }
  }
  return {id:row.id,at,pct};
}

function appendReadings(list,incoming){
  let out=Array.isArray(list)?list.slice():[];
  for(const r of incoming){
    if(r&&validId(r.id)&&validPct(r.pct)&&Number.isFinite(r.at))out.push({id:r.id,at:r.at,pct:Math.round(r.pct)});
  }
  out.sort((a,b)=>a.at-b.at);
  if(out.length>MAX_READINGS)out=out.slice(out.length-MAX_READINGS);
  return out;
}

function median(vals){
  const a=vals.slice().sort((x,y)=>x-y),m=a.length>>1;
  return a.length%2?a[m]:(a[m-1]+a[m])/2;
}

function activeDischargeSegment(radioSamples,windowMs,nowMs){
  const cutoff=nowMs-windowMs;
  const sorted=radioSamples.filter(s=>s.at>=cutoff&&s.at<=nowMs+60000).sort((a,b)=>a.at-b.at);
  if(!sorted.length)return [];
  let start=sorted.length-1;
  for(let i=sorted.length-1;i>0;i--){
    const dt=sorted[i].at-sorted[i-1].at;
    const dp=sorted[i].pct-sorted[i-1].pct;
    // Ignore recovery from a single transient TX-sag dip (e.g. 35 -> 23 -> 33); split only on real charge/swap above pre-dip level
    const preDip=(i>=2)?sorted[i-2].pct:sorted[i-1].pct;
    const realCharge=dp>=CHARGE_JUMP_PCT&&(sorted[i].pct-preDip>=CHARGE_JUMP_PCT||i<2);
    if(dt>SESSION_GAP_MS||realCharge)break;
    start=i-1;
  }
  return sorted.slice(start);
}

function forecastRadio(allReadings,radioId,opts={}){
  const low=Math.max(1,Math.min(50,Number(opts.lowThreshold??15)));
  const leadMin=Math.max(5,Math.min(240,Number(opts.leadMin??45)));
  const windowMs=Number(opts.windowMs??4*3600*1000);
  const nowMs=Number.isFinite(opts.nowMs)?opts.nowMs:Date.now();
  const mine=(allReadings||[]).filter(r=>r.id===radioId).sort((a,b)=>a.at-b.at);
  if(!mine.length)return {id:radioId,latestPct:null,latestAt:null,status:"insufficient",reason:"No battery readings yet",ratePctHr:null,minsLeft:null,etaMs:null,confidence:"none",alert:false};
  const latest=mine[mine.length-1];
  if(latest.pct<=low){
    return {id:radioId,latestPct:latest.pct,latestAt:latest.at,status:"low",reason:"At or below "+low+"% threshold",ratePctHr:null,minsLeft:0,etaMs:nowMs,confidence:"high",alert:true};
  }
  const seg=activeDischargeSegment(mine,windowMs,nowMs);
  if(seg.length<4)return {id:radioId,latestPct:latest.pct,latestAt:latest.at,status:"insufficient",reason:"Need ≥4 readings in current discharge",ratePctHr:null,minsLeft:null,etaMs:null,confidence:"none",alert:false};
  const spanMs=seg[seg.length-1].at-seg[0].at;
  if(spanMs<15*60*1000)return {id:radioId,latestPct:latest.pct,latestAt:latest.at,status:"insufficient",reason:"Need ≥15 min of discharge data",ratePctHr:null,minsLeft:null,etaMs:null,confidence:"none",alert:false};
  // Theil-Sen robust median slope over pairs separated by >= 5 min
  const slopes=[];
  for(let i=0;i<seg.length;i++){
    for(let j=i+1;j<seg.length;j++){
      const dtHr=(seg[j].at-seg[i].at)/3600000;
      if(dtHr<5/60)continue;
      slopes.push((seg[i].pct-seg[j].pct)/dtHr); // positive = draining %/hr
    }
  }
  if(!slopes.length)return {id:radioId,latestPct:latest.pct,latestAt:latest.at,status:"insufficient",reason:"Readings too close together",ratePctHr:null,minsLeft:null,etaMs:null,confidence:"none",alert:false};
  const rate=median(slopes);
  const drop=seg[0].pct-seg[seg.length-1].pct;
  if(rate<0.2||drop<2){
    return {id:radioId,latestPct:latest.pct,latestAt:latest.at,status:"insufficient",reason:"Drain too small or flat plateau to forecast",ratePctHr:Math.max(0,Math.round(rate*10)/10),minsLeft:null,etaMs:null,confidence:"none",alert:false};
  }
  const minsLeft=Math.max(0,Math.round(((latest.pct-low)/rate)*60));
  const etaMs=nowMs+minsLeft*60000;
  const spanMin=spanMs/60000;
  const confidence=(spanMin>=120&&drop>=8)?"high":(spanMin>=45&&drop>=4)?"medium":"low";
  return {id:radioId,latestPct:latest.pct,latestAt:latest.at,status:"ok",reason:"",ratePctHr:Math.round(rate*10)/10,minsLeft,etaMs,confidence,alert:minsLeft<=leadMin};
}

function compareFleetHealth(allReadings,opts={}){
  const minHours=Number(opts.minHours??2);
  const byId=new Map();
  for(const r of allReadings||[]){
    if(!byId.has(r.id))byId.set(r.id,[]);
    byId.get(r.id).push(r);
  }
  const stats=[];
  for(const [id,arr] of byId.entries()){
    arr.sort((a,b)=>a.at-b.at);
    // Split into discharge sessions
    let totalDrop=0, totalHr=0, sessions=0;
    let sStart=0;
    const flush=(a,b)=>{
      if(b-a<2)return;
      const dtHr=(arr[b].at-arr[a].at)/3600000;
      const dp=arr[a].pct-arr[b].pct;
      if(dtHr>=0.5&&dp>=3){totalDrop+=dp;totalHr+=dtHr;sessions++;}
    };
    for(let i=1;i<arr.length;i++){
      const dt=arr[i].at-arr[i-1].at;
      const dp=arr[i].pct-arr[i-1].pct;
      if(dt>3*3600*1000||dp>=CHARGE_JUMP_PCT){flush(sStart,i-1);sStart=i;}
    }
    flush(sStart,arr.length-1);
    const rate=totalHr>=minHours?(totalDrop/totalHr):null;
    stats.push({id,totalHr:Math.round(totalHr*10)/10,sessions,ratePctHr:rate===null?null:Math.round(rate*100)/100});
  }
  const qualified=stats.filter(s=>s.ratePctHr!==null);
  const fleetMedian=qualified.length>=2?median(qualified.map(s=>s.ratePctHr)):null;
  const out={};
  for(const s of stats){
    const pctVsMedian=(fleetMedian&&s.ratePctHr!==null&&fleetMedian>0)?Math.round(((s.ratePctHr-fleetMedian)/fleetMedian)*100):null;
    const degraded=pctVsMedian!==null&&pctVsMedian>30;
    out[s.id]={...s,fleetMedian:fleetMedian===null?null:Math.round(fleetMedian*100)/100,pctVsMedian,degraded};
  }
  return {fleetMedian:fleetMedian===null?null:Math.round(fleetMedian*100)/100,radios:out};
}

const api={acceptReading,appendReadings,forecastRadio,compareFleetHealth,MAX_READINGS,CHARGE_JUMP_PCT};
if(typeof module!=="undefined"&&module.exports)module.exports=api;else root.BatteryCore=api;
})(globalThis);
