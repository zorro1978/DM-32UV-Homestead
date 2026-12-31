// SPDX-License-Identifier: GPL-3.0-or-later
// Homestead Base Station: USB 'l' (HDL1) channel activity log parser, deduplicator, search & busiest hours.
(function(root){"use strict";
const MAX_CALLS=2000, PAGE_MAX=16, RING_MAX=32;
const dv=b=>new DataView(b.buffer,b.byteOffset,b.byteLength);

function parsePage(p,pollNowMs=Date.now()){
  if(!(p instanceof Uint8Array)||p.length<16)throw Error("Invalid call log response");
  if(new TextDecoder().decode(p.subarray(0,4))!=="HDL1")throw Error("Invalid call log magic");
  const v=dv(p), seq=v.getUint32(4,true), nowMs=v.getUint32(8,true);
  const total=p[12], offset=p[13], count=p[14];
  if(total>RING_MAX||offset>total||count>PAGE_MAX||p.length!==16+24*count)throw Error("Invalid call log page shape");
  const records=[];
  for(let i=0;i<count;i++){
    const o=16+24*i;
    const id=v.getUint32(o,true), src=v.getUint32(o+4,true), dst=v.getUint32(o+8,true);
    const hz=v.getUint32(o+12,true), startMs=v.getUint32(o+16,true), durDs=v.getUint16(o+20,true);
    const flags=p[o+22], cc=p[o+23];
    const ageMs=(nowMs-startMs)>>>0;
    const at=Math.round(pollNowMs-ageMs);
    records.push({
      id, src, dst, hz, startMs, at,
      durSec:Math.round(durDs)/10,
      dmr:!!(flags&1), group:!!(flags&2), enc:!!(flags&4),
      ts:(flags>>4)&3, cc
    });
  }
  return {seq,nowMs,total,offset,count,records};
}

function mergeCalls(existing,incoming,radioId=0){
  const byKey=new Map();
  const keyOf=c=>[c.radioId||0,c.id,c.startMs,c.hz,c.src,c.dst].join(":");
  for(const c of existing||[])if(c&&Number.isFinite(c.at))byKey.set(keyOf(c),c);
  let added=0;
  for(const c of incoming||[]){
    if(!c||!Number.isFinite(c.at))continue;
    const rec={...c,radioId:c.radioId||radioId||0};
    const k=keyOf(rec);
    if(!byKey.has(k)){byKey.set(k,rec);added++;}
  }
  const merged=[...byKey.values()].sort((a,b)=>(b.at-a.at)||(b.id-a.id));
  return {calls:merged.slice(0,MAX_CALLS),added};
}

function resolveName(id,contacts){
  if(!id)return "—";
  const hit=(contacts||[]).find(c=>c.id===id);
  return hit&&hit.name?(hit.name+" ("+id+")"):String(id);
}

function searchCalls(calls,opts={},contacts=[]){
  const q=String(opts.query||"").trim().toLowerCase();
  const mode=opts.mode||"all";
  return (calls||[]).filter(c=>{
    if(mode==="dmr"&&!c.dmr)return false;
    if(mode==="analog"&&c.dmr)return false;
    if(mode==="enc"&&!c.enc)return false;
    if(!q)return true;
    const hay=[
      c.dmr?"dmr":"analog fm",
      c.enc?"enc encrypted":"clear",
      String(c.src||""), String(c.dst||""),
      resolveName(c.src,contacts), resolveName(c.dst,contacts),
      (c.hz/1e6).toFixed(4)
    ].join(" ").toLowerCase();
    return hay.includes(q);
  });
}

function busiestHours(calls){
  const buckets=Array.from({length:24},(_,hour)=>({hour,count:0,dmr:0,analog:0,totalSec:0}));
  for(const c of calls||[]){
    if(!Number.isFinite(c.at))continue;
    const h=new Date(c.at).getHours();
    const b=buckets[h];
    b.count++; if(c.dmr)b.dmr++; else b.analog++;
    b.totalSec=Math.round((b.totalSec+(c.durSec||0))*10)/10;
  }
  return buckets;
}

function csvCell(v){let s=String(v??"");if(/^\s*[=+\-@\t\r]/.test(s))s="'"+s;return '"'+s.replaceAll('"','""')+'"';}

function toCsv(calls,contacts=[]){
  const cols=["time_iso","mode","src_id","src_name","dst_id","dst_name","group","freq_mhz","ts","cc","dur_sec","encrypted"];
  const rows=(calls||[]).map(c=>[
    new Date(c.at).toISOString(), c.dmr?"DMR":"Analog",
    c.src||"", c.src?resolveName(c.src,contacts):"",
    c.dst||"", c.dst?resolveName(c.dst,contacts):"",
    c.dmr?(c.group?"group":"private"):"", (c.hz/1e6).toFixed(5),
    c.dmr?c.ts:"", c.dmr?c.cc:"", (c.durSec||0).toFixed(1), c.enc?"yes":"no"
  ].map(csvCell).join(","));
  return [cols.join(","),...rows].join("\r\n");
}

const api={parsePage,mergeCalls,resolveName,searchCalls,busiestHours,toCsv,MAX_CALLS,PAGE_MAX,RING_MAX};
if(typeof module!=="undefined"&&module.exports)module.exports=api;else root.CallLogCore=api;
})(globalThis);
