// SPDX-License-Identifier: GPL-3.0-or-later
// Homestead Base Station: offline uplink RSSI coverage logger, grid binner and CSV/JSON IO.
(function(root){"use strict";
const MAX_SAMPLES=5000, MAX_FRESH_AGE_MS=15000, DEDUPE_MS=3000;
const validId=v=>Number.isInteger(v)&&v>=1&&v<=0xffffff;
const validPos=p=>!!p&&Number.isFinite(p.lat)&&Number.isFinite(p.lon)&&Math.abs(p.lat)<=85&&Math.abs(p.lon)<=180&&!(p.lat===0&&p.lon===0);
const validRssi=r=>Number.isFinite(r)&&r>=-140&&r<=-10;
const cleanCh=c=>String(c||"").replace(/[\u0000-\u001f\u007f]/g,"").trim().slice(0,24);

function acceptSample(row,nowMs,ch,lastMap){
  if(!row||!validId(row.id)||row.own||!row.valid)return null;
  if(!validPos(row.pos)||!validRssi(row.rssi))return null;
  if(!Number.isFinite(row.age)||row.age<0||row.age>MAX_FRESH_AGE_MS)return null;
  if(!Number.isFinite(nowMs))return null;
  const rxAt=Math.round(nowMs-row.age);
  const prev=lastMap&&lastMap.get(row.id);
  if(prev&&Math.abs(rxAt-prev.rxAt)<DEDUPE_MS&&prev.lat===row.pos.lat&&prev.lon===row.pos.lon&&prev.rssi===row.rssi)return null;
  const sample={id:row.id,at:rxAt,lat:Math.round(row.pos.lat*1e5)/1e5,lon:Math.round(row.pos.lon*1e5)/1e5,rssi:Math.round(row.rssi),age:Math.round(row.age),ch:cleanCh(ch)};
  if(lastMap)lastMap.set(row.id,{rxAt,lat:sample.lat,lon:sample.lon,rssi:sample.rssi});
  return sample;
}

function appendSamples(list,incoming){
  let out=Array.isArray(list)?list.slice():[];
  for(const s of incoming){
    if(s&&validId(s.id)&&validPos(s)&&validRssi(s.rssi)&&Number.isFinite(s.at))out.push(s);
  }
  if(out.length>MAX_SAMPLES)out=out.slice(out.length-MAX_SAMPLES);
  return out;
}

function filterSamples(list,opts={}){
  if(!Array.isArray(list))return [];
  const from=Number.isFinite(opts.fromMs)?opts.fromMs:-Infinity;
  const to=Number.isFinite(opts.toMs)?opts.toMs:Infinity;
  const rid=opts.radioId?Number(opts.radioId):0;
  const ch=opts.ch?cleanCh(opts.ch).toLowerCase():"";
  return list.filter(s=>s&&s.at>=from&&s.at<=to&&(!rid||s.id===rid)&&(!ch||(s.ch||"").toLowerCase()===ch));
}

function median(vals){
  const a=vals.slice().sort((x,y)=>x-y),m=a.length>>1;
  return a.length%2?a[m]:(a[m-1]+a[m])/2;
}

function project(pt,origin){
  const latScale=111195, lonScale=latScale*Math.cos(origin.lat*Math.PI/180);
  return {x:(pt.lon-origin.lon)*lonScale,y:(pt.lat-origin.lat)*latScale};
}

function binSamples(samples,origin,cellSizeM=50,minSamples=3){
  if(!origin||!validPos(origin))return [];
  const size=[25,50,100].includes(Number(cellSizeM))?Number(cellSizeM):50;
  const minN=Math.max(1,Number(minSamples)||3);
  const map=new Map();
  for(const s of samples||[]){
    if(!validPos(s)||!validRssi(s.rssi))continue;
    const p=project(s,origin);
    const gx=Math.floor(p.x/size), gy=Math.floor(p.y/size);
    const k=gx+","+gy;
    let cell=map.get(k);
    if(!cell){cell={gx,gy,x0:gx*size,y0:gy*size,size,rssis:[]};map.set(k,cell);}
    cell.rssis.push(s.rssi);
  }
  const out=[];
  for(const c of map.values()){
    const count=c.rssis.length;
    const med=Math.round(median(c.rssis)*10)/10;
    out.push({gx:c.gx,gy:c.gy,x0:c.x0,y0:c.y0,size:c.size,count,medianRssi:med,minRssi:Math.min(...c.rssis),maxRssi:Math.max(...c.rssis),known:count>=minN});
  }
  return out;
}

function rssiColor(rssi,known){
  if(!known)return "rgba(148,163,184,0.38)";
  if(rssi>=-85)return "rgba(34,197,94,0.58)";
  if(rssi>=-95)return "rgba(163,230,53,0.56)";
  if(rssi>=-105)return "rgba(251,146,60,0.58)";
  return "rgba(239,68,68,0.60)";
}

function csvCell(v){if(typeof v==="number"&&Number.isFinite(v))return String(v);let s=String(v??"");if(/^\s*[=+\-@\t\r]/.test(s))s="'"+s;return '"'+s.replaceAll('"','""')+'"';}

function toCsv(samples){
  const cols=["at_iso","at_ms","id","lat","lon","rssi_dbm","age_ms","channel"];
  const rows=(samples||[]).map(s=>[new Date(s.at).toISOString(),s.at,s.id,s.lat,s.lon,s.rssi,s.age??0,s.ch||""].map(csvCell).join(","));
  return [cols.join(","),...rows].join("\r\n");
}

function parseCsvLine(line){
  const out=[];let cur="",q=false;
  for(let i=0;i<line.length;i++){
    const c=line[i];
    if(q){if(c==='"'&&line[i+1]==='"'){cur+='"';i++;}else if(c==='"')q=false;else cur+=c;}
    else{if(c==='"')q=true;else if(c===','){out.push(cur);cur="";}else cur+=c;}
  }
  out.push(cur);return out;
}

function fromCsv(text){
  const lines=String(text||"").split(/\r?\n/).filter(l=>l.trim());
  if(lines.length<2)throw Error("Coverage CSV has no data rows.");
  const hdr=parseCsvLine(lines[0]).map(h=>h.trim().toLowerCase());
  const idx=k=>hdr.indexOf(k);
  const iId=idx("id"),iLat=idx("lat"),iLon=idx("lon"),iRssi=idx("rssi_dbm")>=0?idx("rssi_dbm"):idx("rssi");
  const iAt=idx("at_ms")>=0?idx("at_ms"):idx("at_iso");
  const iAge=idx("age_ms"),iCh=idx("channel");
  if(iId<0||iLat<0||iLon<0||iRssi<0||iAt<0)throw Error("Missing required coverage CSV columns.");
  const res=[];
  for(let i=1;i<lines.length&&res.length<MAX_SAMPLES;i++){
    const cols=parseCsvLine(lines[i]);
    const num=x=>Number(String(x||"").trim().replace(/^'/,""));const id=num(cols[iId]),lat=num(cols[iLat]),lon=num(cols[iLon]),rssi=num(cols[iRssi]);
    const rawAt=cols[iAt];const at=/^\d+$/.test(rawAt.trim())?Number(rawAt):Date.parse(rawAt);
    const age=iAge>=0&&cols[iAge]!==""?Math.max(0,Number(cols[iAge])||0):0;
    const ch=iCh>=0?cleanCh(cols[iCh].replace(/^'/,"")):"";
    if(validId(id)&&validPos({lat,lon})&&validRssi(rssi)&&Number.isFinite(at))res.push({id,at,lat,lon,rssi:Math.round(rssi),age:Math.round(age),ch});
  }
  if(!res.length)throw Error("No valid coverage samples found in CSV.");
  return res;
}

function fromJson(obj){
  const arr=Array.isArray(obj)?obj:(obj&&Array.isArray(obj.samples)?obj.samples:null);
  if(!arr)throw Error("Invalid coverage JSON format.");
  const res=[];
  for(const s of arr){
    if(res.length>=MAX_SAMPLES)break;
    if(s&&validId(Number(s.id))&&validPos({lat:Number(s.lat),lon:Number(s.lon)})&&validRssi(Number(s.rssi))&&Number.isFinite(Number(s.at))){
      res.push({id:Number(s.id),at:Number(s.at),lat:Math.round(Number(s.lat)*1e5)/1e5,lon:Math.round(Number(s.lon)*1e5)/1e5,rssi:Math.round(Number(s.rssi)),age:Math.max(0,Math.round(Number(s.age)||0)),ch:cleanCh(s.ch)});
    }
  }
  if(!res.length)throw Error("No valid coverage samples found in JSON.");
  return res;
}

const api={acceptSample,appendSamples,filterSamples,binSamples,rssiColor,toCsv,fromCsv,fromJson,MAX_SAMPLES,MAX_FRESH_AGE_MS};
if(typeof module!=="undefined"&&module.exports)module.exports=api;else root.CoverageCore=api;
})(globalThis);
