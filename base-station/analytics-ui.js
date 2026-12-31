// SPDX-License-Identifier: GPL-3.0-or-later
// Homestead Base Station 1.0: Coverage Heatmap, Battery Health & Forecast, Channel Activity Log.
"use strict";
const ANALYTICS=(()=>{
const Cov=CoverageCore, Batt=BatteryCore, Log=CallLogCore;
const q=id=>document.getElementById(id);
const lastCovMap=new Map();
let battAlertedIds=new Set(), lastContext=null;

function ensureDesk(){
  if(!Array.isArray(desk.coverage))desk.coverage=[];
  if(!Array.isArray(desk.batteryLog))desk.batteryLog=[];
  if(!Array.isArray(desk.callLog))desk.callLog=[];
  if(!desk.batteryOpts||typeof desk.batteryOpts!=="object")desk.batteryOpts={low:15,leadMin:45,sound:false};
  desk.batteryOpts.low=Math.max(1,Math.min(50,Number(desk.batteryOpts.low??15)));
  desk.batteryOpts.leadMin=Math.max(5,Math.min(240,Number(desk.batteryOpts.leadMin??45)));
  desk.batteryOpts.sound=!!desk.batteryOpts.sound;
}

function getFilteredCoverage(){
  ensureDesk();
  const days=Number(q("covDays")?.value||0);
  const fromMs=days>0?(Date.now()-days*86400000):-Infinity;
  const radioId=Number(q("covRadio")?.value||0);
  const ch=(q("covChannel")?.value||"").trim();
  return Cov.filterSamples(desk.coverage,{fromMs,radioId,ch});
}

function drawCoverageOverlay(ctx,w,h,origin,span,px){
  if(!q("covEnable")?.checked||!origin)return;
  const samples=getFilteredCoverage();
  const cellM=Number(q("covCell")?.value||50);
  const bins=Cov.binSamples(samples,origin,cellM,3);
  for(const b of bins){
    const p1=GeofenceCore.unproject({x:b.x0,y:b.y0+b.size},origin);
    const p2=GeofenceCore.unproject({x:b.x0+b.size,y:b.y0},origin);
    const a=px(p1), c=px(p2);
    const rw=c[0]-a[0], rh=c[1]-a[1];
    if(c[0]<0||a[0]>w||c[1]<0||a[1]>h||rw<1||rh<1)continue;
    ctx.fillStyle=Cov.rssiColor(b.medianRssi,b.known);
    ctx.fillRect(a[0],a[1],rw,rh);
    ctx.strokeStyle=b.known?"rgba(255,255,255,0.22)":"rgba(148,163,184,0.45)";
    ctx.lineWidth=1;
    ctx.strokeRect(a[0],a[1],rw,rh);
    if(rw>=24&&rh>=18){
      ctx.fillStyle="#f8fafc";
      ctx.font="11px system-ui";
      const txt=b.known?(Math.round(b.medianRssi)+" ("+b.count+")"):("? ("+b.count+")");
      ctx.fillText(txt,a[0]+3,a[1]+Math.min(rh-4,14));
    }
  }
  ctx.font="15px system-ui";
}

function refreshCoverageFilters(){
  ensureDesk();
  const rSel=q("covRadio"), cSel=q("covChannel");
  if(!rSel||!cSel)return;
  const curR=rSel.value, curC=cSel.value;
  const ids=[...new Set(desk.coverage.map(s=>s.id))].sort((a,b)=>a-b);
  const chs=[...new Set(desk.coverage.map(s=>s.ch).filter(Boolean))].sort();
  rSel.replaceChildren(el("option","All radios"));rSel.firstChild.value="";
  for(const id of ids){const o=el("option",nameOf(id,false)+" ("+id+")");o.value=String(id);rSel.append(o);}
  if(ids.map(String).includes(curR))rSel.value=curR;
  cSel.replaceChildren(el("option","All channels"));cSel.firstChild.value="";
  for(const ch of chs){const o=el("option",ch);o.value=ch;cSel.append(o);}
  if(chs.includes(curC))cSel.value=curC;
  const shown=getFilteredCoverage();
  const st=q("covStats");
  if(st)st.textContent=shown.length+" of "+desk.coverage.length+" uplink sample(s) shown · cells with <3 samples marked Unknown (gray).";
}

function renderBattery(){
  ensureDesk();
  const box=q("battHealth");if(!box)return;
  if(q("battLow"))q("battLow").value=String(desk.batteryOpts.low);
  if(q("battLead"))q("battLead").value=String(desk.batteryOpts.leadMin);
  if(q("battSound"))q("battSound").checked=!!desk.batteryOpts.sound;
  const ids=[...new Set([...fleet.map(f=>f.id),...desk.batteryLog.map(r=>r.id)])].sort((a,b)=>a-b);
  box.replaceChildren();
  if(!ids.length){box.append(el("div","No battery history yet. Connect a radio with the extended PC link, or try Demo.","empty"));return;}
  const nowMs=Date.now();
  const cmp=Batt.compareFleetHealth(desk.batteryLog);
  const alerts=[];
  for(const id of ids){
    const fc=Batt.forecastRadio(desk.batteryLog,id,{lowThreshold:desk.batteryOpts.low,leadMin:desk.batteryOpts.leadMin,nowMs});
    const sib=cmp.radios[id];
    const card=el("div",undefined,"card");
    const top=el("div",undefined,"row space");
    top.append(el("strong",nameOf(id,false)+" · "+id),el("span",fc.latestPct===null?"—":(fc.latestPct+"%"),fc.alert?"bad":fc.latestPct!==null&&fc.latestPct<=25?"warn":"ok"));
    card.append(top);
    if(fc.status==="ok"){
      const clk=new Date(fc.etaMs).toLocaleTimeString([],{hour:"numeric",minute:"2-digit"});
      card.append(el("p","Drain: "+fc.ratePctHr+" %/hr · Reaches "+desk.batteryOpts.low+"% around "+clk+" (~"+fc.minsLeft+" min) · Confidence: "+fc.confidence));
    }else if(fc.status==="low"){
      card.append(el("p","At or below "+desk.batteryOpts.low+"% low threshold now!","bad"));
    }else{
      card.append(el("p","Forecast: not enough data ("+fc.reason+")","muted"));
    }
    if(sib&&sib.degraded){
      card.append(el("small","⚠ Pack health: draining +"+sib.pctVsMedian+"% faster than fleet median ("+sib.ratePctHr+" vs "+sib.fleetMedian+" %/hr over "+sib.totalHr+"h)","bad"));
    }else if(sib&&sib.pctVsMedian!==null){
      card.append(el("small","Pack health: normal ("+(sib.pctVsMedian>=0?"+":"")+sib.pctVsMedian+"% vs fleet median "+sib.fleetMedian+" %/hr over "+sib.totalHr+"h)","muted"));
    }else{
      card.append(el("small","Pack health: collecting multi-hour fleet baseline","muted"));
    }
    box.append(card);
    if(fc.alert)alerts.push({id,fc});
  }
  const banner=q("battAlertBanner"), dismiss=q("battDismiss");
  if(alerts.length){
    const msg=alerts.map(a=>nameOf(a.id,false)+" ("+a.id+") "+(a.fc.minsLeft===0?"at/below "+desk.batteryOpts.low+"%":("~"+a.fc.minsLeft+" min to "+desk.batteryOpts.low+"%"))).join(" · ");
    if(banner){banner.textContent=(demo?"DEMO · ":"")+"Low battery forecast: "+msg;banner.hidden=false;}
    if(dismiss)dismiss.hidden=false;
    const newlyAlerted=alerts.some(a=>!battAlertedIds.has(a.id));
    if(newlyAlerted){
      for(const a of alerts)battAlertedIds.add(a.id);
      if(!demo&&desk.batteryOpts.sound&&audioCtx?.state==="running"){
        try{const o=audioCtx.createOscillator(),g=audioCtx.createGain();o.frequency.value=440;g.gain.value=.06;g.gain.exponentialRampToValueAtTime(.001,audioCtx.currentTime+.45);o.connect(g).connect(audioCtx.destination);o.start();o.stop(audioCtx.currentTime+.5);}catch{}
      }
    }
  }else{
    battAlertedIds.clear();
    if(banner)banner.hidden=true;
    if(dismiss)dismiss.hidden=true;
  }
}

function renderCallLog(){
  ensureDesk();
  const box=q("callLogRows"), chart=q("callLogChart"), stat=q("callLogStat");
  if(!box)return;
  const query=q("callLogSearch")?.value||"";
  const mode=q("callLogMode")?.value||"all";
  const allContacts=[...(desk.contacts||[]),...(radioContacts||[])];
  const rows=Log.searchCalls(desk.callLog,{query,mode},allContacts);
  if(stat)stat.textContent=rows.length+" of "+desk.callLog.length+" heard call(s) shown"+(ident?.activityLog?" · live polling ('l') active":(ident?" · firmware lacks 'l' call log":" · disconnected"));
  // Busiest hours 24-bar pure-DOM chart
  if(chart){
    const hrs=Log.busiestHours(rows);
    const maxC=Math.max(1,...hrs.map(b=>b.count));
    chart.replaceChildren();
    for(const b of hrs){
      const col=el("div",undefined,"hbar-col");
      const bar=el("div",undefined,"hbar");
      bar.style.height=Math.max(2,Math.round((b.count/maxC)*64))+"px";
      bar.title=String(b.hour).padStart(2,"0")+":00 — "+b.count+" call(s), "+b.totalSec+"s total";
      col.append(bar,el("small",b.hour%3===0?String(b.hour):""));
      chart.append(col);
    }
  }
  box.replaceChildren();
  if(!rows.length){box.append(el("div","No heard calls recorded yet. Connect 1.8-j19m-g2 or try Demo.","empty"));return;}
  for(const c of rows.slice(0,200)){
    const row=el("div",undefined,"msg");
    const meta=el("div",undefined,"meta");
    const modeTxt=c.dmr?("DMR TS"+c.ts+" CC"+c.cc+(c.group?" Group":" Private")):"Analog FM";
    meta.append(el("span",new Date(c.at).toLocaleString()+" · "+(c.hz/1e6).toFixed(4)+" MHz · "+modeTxt),el("span",c.enc?"ENC":c.dmr?"CLR":"FM",c.enc?"ok":"muted"));
    const body=c.dmr?("From "+Log.resolveName(c.src,allContacts)+" → "+Log.resolveName(c.dst,allContacts)+" · "+c.durSec.toFixed(1)+"s"):("Analog carrier · "+c.durSec.toFixed(1)+"s");
    row.append(meta,el("p",body));
    box.append(row);
  }
}

function onFleet(fleetRows,curStatus,nowMs){
  ensureDesk();
  const chHint=curStatus&&curStatus.name?curStatus.name:(curStatus&&curStatus.hz?(curStatus.hz/1e6).toFixed(4)+"MHz":"");
  const newCov=[], newBatt=[];
  for(const r of fleetRows||[]){
    const cs=Cov.acceptSample(r,nowMs,chHint,lastCovMap);
    if(cs)newCov.push(cs);
    const bs=Batt.acceptReading(desk.batteryLog,r,nowMs);
    if(bs)newBatt.push(bs);
  }
  let dirty=false;
  if(newCov.length){desk.coverage=Cov.appendSamples(desk.coverage,newCov);dirty=true;}
  if(newBatt.length){desk.batteryLog=Batt.appendReadings(desk.batteryLog,newBatt);dirty=true;}
  if(dirty)save();
  refreshCoverageFilters();
  renderBattery();
  if(selected==="geofences"&&q("covEnable")?.checked)GF.render();
}

function onCallLog(records,radioId){
  ensureDesk();
  const m=Log.mergeCalls(desk.callLog,records,radioId);
  if(m.added>0){desk.callLog=m.calls;save();}
  renderCallLog();
}

function changeContext(){
  if(lastContext===desk)return;
  lastContext=desk;lastCovMap.clear();battAlertedIds.clear();
  ensureDesk();
  if(demo&&!desk.coverage.length&&!desk.batteryLog.length){
    const nowMs=Date.now();
    // Seed synthetic demo coverage samples around demo pasture (35.0011, -99.9987)
    const demoCov=[];
    for(let i=0;i<18;i++){
      const ring=i<6?0:i<12?1:2;
      demoCov.push({id:100002+(i%2),at:nowMs-(18-i)*60000,lat:35.0005+ring*0.0005+(i%3)*0.00008,lon:-99.9992+ring*0.0005+(i%2)*0.00008,rssi:-78-ring*12-(i%4),age:1200,ch:"Ranch"});
    }
    desk.coverage=demoCov;
    // Seed synthetic demo battery discharge history (R4 draining faster than siblings!)
    const demoBatt=[];
    const add=(id,startPct,rate)=>{for(let m=180;m>=0;m-=15)demoBatt.push({id,at:nowMs-m*60000,pct:Math.max(12,Math.round(startPct-((180-m)/60)*rate))});};
    add(100001,96,4); add(100002,88,5); add(100003,62,5.5); add(100004,44,10);
    desk.batteryLog=demoBatt;
  }
  refreshCoverageFilters();renderBattery();renderCallLog();
}

// Wire controls
["covEnable","covCell","covDays","covRadio","covChannel"].forEach(id=>{
  const eln=q(id);if(eln)eln.addEventListener("change",()=>{refreshCoverageFilters();GF.render();});
});
q("covExportCsv")?.addEventListener("click",()=>download("homestead-coverage-"+slug()+".csv",Cov.toCsv(getFilteredCoverage()),"text/csv"));
q("covExportJson")?.addEventListener("click",()=>download("homestead-coverage-"+slug()+".json",JSON.stringify({version:"Homestead Base Station 1.0",note:"Uplink RSSI heard by base radio",samples:getFilteredCoverage()},null,2),"application/json"));
q("covImport")?.addEventListener("change",async()=>{
  const f=q("covImport").files[0];if(!f)return;
  try{
    if(f.size>2000000)throw Error("Coverage import limit is 2 MB.");
    const txt=await f.text();
    const imp=f.name.toLowerCase().endsWith(".json")?Cov.fromJson(JSON.parse(txt)):Cov.fromCsv(txt);
    ensureDesk();desk.coverage=Cov.appendSamples(desk.coverage,imp);save();refreshCoverageFilters();GF.render();
    notice("Imported "+imp.length+" coverage sample(s).");
  }catch(e){notice("Coverage import failed: "+e.message,"warn");}
  finally{q("covImport").value="";}
});
q("covClear")?.addEventListener("click",()=>{
  if(!window.confirm("Clear local coverage samples? Radio data is not changed."))return;
  ensureDesk();desk.coverage=[];lastCovMap.clear();save();refreshCoverageFilters();GF.render();
});

["battLow","battLead","battSound"].forEach(id=>{
  const eln=q(id);if(eln)eln.addEventListener("change",async()=>{
    ensureDesk();
    desk.batteryOpts.low=Math.max(1,Math.min(50,Number(q("battLow").value)||15));
    desk.batteryOpts.leadMin=Math.max(5,Math.min(240,Number(q("battLead").value)||45));
    desk.batteryOpts.sound=!!q("battSound").checked;
    if(desk.batteryOpts.sound){try{audioCtx??=new AudioContext();await audioCtx.resume();}catch{}}
    save();renderBattery();
  });
});
q("battDismiss")?.addEventListener("click",()=>{if(q("battAlertBanner"))q("battAlertBanner").hidden=true;if(q("battDismiss"))q("battDismiss").hidden=true;});

q("callLogSearch")?.addEventListener("input",renderCallLog);
q("callLogMode")?.addEventListener("change",renderCallLog);
q("callLogExportCsv")?.addEventListener("click",()=>{
  ensureDesk();
  const allContacts=[...(desk.contacts||[]),...(radioContacts||[])];
  const rows=Log.searchCalls(desk.callLog,{query:q("callLogSearch")?.value||"",mode:q("callLogMode")?.value||"all"},allContacts);
  download("homestead-call-log-"+slug()+".csv",Log.toCsv(rows,allContacts),"text/csv");
});
q("callLogClear")?.addEventListener("click",()=>{
  if(!window.confirm("Clear local channel activity log? Radio ring buffer is not changed."))return;
  ensureDesk();desk.callLog=[];save();renderCallLog();
});

return {drawCoverageOverlay,onFleet,onCallLog,changeContext,renderBattery,renderCallLog,refreshCoverageFilters};
})();
