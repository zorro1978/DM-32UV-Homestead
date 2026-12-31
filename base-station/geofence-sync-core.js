// SPDX-License-Identifier: GPL-3.0-or-later
(function(root){"use strict";
const G=typeof module!=="undefined"&&module.exports?require("./geofence-core.js"):root.GeofenceCore;
const C=typeof module!=="undefined"&&module.exports?require("./dispatch-core.js"):root.DispatchCore;
const MAX_ZONES=4,MAX_POINTS=64,MAX=356;
const dv=p=>new DataView(p.buffer,p.byteOffset,p.byteLength),equal=(a,b)=>a.length===b.length&&a.every((x,i)=>x===b[i]);
const validRev=r=>Number.isInteger(r)&&r>=0&&r<=0xffffffff;
function pack(zones,id,clear=false){
 if(!C.validId(id))throw Error("Invalid connected radio ID.");
 const rows=clear?[]:zones.filter(z=>z.ids.includes(id)).map(G.zone);
 if(!clear&&!rows.length)throw Error("No zones assigned to this radio. Explicitly clear if needed.");
 if(rows.length>MAX_ZONES||rows.reduce((n,z)=>n+z.points.length,0)>MAX_POINTS)throw Error("Radio limit: 4 zones and 64 total vertices. Choose fewer/simpler zones; no automatic simplification.");
 const data=new Uint8Array(4+rows.reduce((n,z)=>n+24+4*z.points.length,0)),v=dv(data);data[0]=1;data[1]=rows.length;
 const names=[],labels=new Set();let off=4;
 for(let z of rows){
  if(!Number.isInteger(z.margin))throw Error("Radio edge buffer requires whole metres.");
  const label=z.name.replace(/[^ -~]/g,"?").trim().slice(0,12);if(!label||labels.has(label))throw Error("Choose distinct radio zone names (first 12 printable ASCII characters).");labels.add(label);
  const pts=z.points.map(p=>({lat:Math.round(p.lat*1e5),lon:Math.round(p.lon*1e5)}));
  // Round explicitly only to the handheld GPS resolution; refuse invalid geometry after rounding.
  G.polygon(pts.map(p=>({lat:p.lat/1e5,lon:p.lon/1e5})));
  const la=Math.round((Math.min(...pts.map(p=>p.lat))+Math.max(...pts.map(p=>p.lat)))/2),lo=Math.round((Math.min(...pts.map(p=>p.lon))+Math.max(...pts.map(p=>p.lon)))/2);
  let area2=0;for(let i=0;i<pts.length;i++){const a=pts[i],b=pts[(i+1)%pts.length];area2+=(a.lon-lo)*(b.lat-la)-(b.lon-lo)*(a.lat-la);}
  if(Math.abs(area2)<=10)throw Error("Boundary too small at radio GPS resolution.");
  data.set(new TextEncoder().encode(label),off);data[off+12]=pts.length;data[off+13]=z.margin;data[off+14]={enter:0,exit:1,both:2}[z.alert];
  v.setInt32(off+16,la,true);v.setInt32(off+20,lo,true);
  for(let i=0;i<pts.length;i++){let a=pts[i].lat-la,b=pts[i].lon-lo;if(a<-32768||a>32767||b<-32768||b>32767)throw Error("Zone too wide for compact radio coordinates.");v.setInt16(off+24+4*i,a,true);v.setInt16(off+26+4*i,b,true);}
  off+=24+4*pts.length;names.push({original:z.name,label,count:pts.length,margin:z.margin,alert:z.alert});
 }
 decode(data);return {data,names};
}
function decode(p){
 if(!(p instanceof Uint8Array)||p.length<4||p.length>MAX||p[0]!==1||p[1]>MAX_ZONES||p[2]||p[3])throw Error("Invalid handheld zone data");
 let v=dv(p),rows=[],off=4,total=0;
 for(let i=0;i<p[1];i++){
  if(p.length-off<24)throw Error("Truncated zone");let n=p[off+12],margin=p[off+13],alert=p[off+14],nameBytes=p.subarray(off,off+12),zero=nameBytes.indexOf(0);
  if(n<3||n>MAX_POINTS||p.length-off<24+4*n||margin<5||margin>100||alert>2||p[off+15]||total+n>MAX_POINTS)throw Error("Invalid handheld zone limits");
  const raw=zero<0?nameBytes:nameBytes.subarray(0,zero);if(raw.some(c=>c<32||c>126)||zero>=0&&nameBytes.subarray(zero).some(Boolean)||!new TextDecoder().decode(raw).trim())throw Error("Invalid radio zone name");
  const la=v.getInt32(off+16,true),lo=v.getInt32(off+20,true);if(Math.abs(la)>8500000||Math.abs(lo)>18000000)throw Error("Invalid zone origin");
  const points=Array.from({length:n},(_,j)=>({lat:(la+v.getInt16(off+24+4*j,true))/1e5,lon:(lo+v.getInt16(off+26+4*j,true))/1e5}));
  G.polygon(points);rows.push({label:new TextDecoder().decode(raw),points,margin,alert:["enter","exit","both"][alert],count:n});off+=24+4*n;total+=n;
 }
 if(off!==p.length)throw Error("Extra handheld zone bytes");return rows;
}
function packet(id,rev,data){if(!C.validId(id)||!validRev(rev))throw Error("Invalid radio revision");decode(data);let p=new Uint8Array(12+data.length),v=dv(p);v.setUint32(0,id,true);v.setUint32(4,rev,true);p.set(data,8);v.setUint32(p.length-4,C.crc32(p.subarray(0,-4)),true);return p;}
function parsePacket(p){if(p.length<16||p.length>MAX+12||C.crc32(p.subarray(0,-4))!==dv(p).getUint32(p.length-4,true))throw Error("Invalid write packet CRC/length");const id=dv(p).getUint32(0,true),rev=dv(p).getUint32(4,true),data=p.slice(8,-4);if(!C.validId(id))throw Error("Invalid radio ID");decode(data);return {id,rev,data};}
function snapshot(p){
 if(p.length<28||p.length>24+MAX||new TextDecoder().decode(p.subarray(0,4))!=="HGF1"||C.crc32(p.subarray(0,-4))!==dv(p).getUint32(p.length-4,true))throw Error("Invalid radio zone snapshot CRC or capability");
 const v=dv(p),id=v.getUint32(4,true),owner=v.getUint32(8,true),rev=v.getUint32(12,true),flags=p[16],data=p.slice(20,-4);
 if(!C.validId(id)||owner!==0&&!C.validId(owner)||flags>3||p[17]||p[18]||p[19]||(!rev)!==(!owner))throw Error("Invalid radio snapshot identity");
 const zones=decode(data);if(!rev&&zones.length)throw Error("Uncommitted snapshot contains zones");
 return {id,owner,rev,ready:!!(flags&1),paused:!!(flags&2),data,zones};
}
function makeSnapshot(id,owner,rev,flags,data){const p=new Uint8Array(24+data.length),v=dv(p);p.set(new TextEncoder().encode("HGF1"));v.setUint32(4,id,true);v.setUint32(8,owner,true);v.setUint32(12,rev,true);p[16]=flags;p.set(data,20);v.setUint32(p.length-4,C.crc32(p.subarray(0,-4)),true);return p;}
function ack(p){if(p.length!==5||p[0]>5)throw Error("Invalid handheld write response");return {code:p[0],rev:dv(p).getUint32(1,true)};}
const api={pack,decode,packet,parsePacket,snapshot,makeSnapshot,ack,equal,MAX_ZONES,MAX_POINTS};
if(typeof module!=="undefined"&&module.exports)module.exports=api;else root.GeoSyncCore=api;
})(globalThis);
