// SPDX-License-Identifier: GPL-3.0-or-later
// Homestead Dispatch: strictly limited to the existing WaveX PC-link I/S/G/T protocol.
(function(root){"use strict";
const SYNC=[0xab,0xcd], MAX_FRAME=1030, MAX_TEXT=50, MAX_MESSAGES=64;
const COMMANDS=new Set(["I","S","G","T","s","m","t","a","b","l","k","c","h","L","q","j"]);
const checksum=a=>a.reduce((s,b)=>(s+b)&255,0);
function frame(cmd,payload=new Uint8Array()){
  if(!COMMANDS.has(cmd))throw Error("Unsupported command");
  if(!(payload instanceof Uint8Array))throw Error("Invalid payload");
  if((cmd==="I"||cmd==="S")&&payload.length!==0 || cmd==="G"&&(payload.length!==1||payload[0]>MAX_MESSAGES) || cmd==="T"&&(payload.length<1||payload.length>MAX_TEXT||payload.some(x=>x<32||x>126)||/^#W/i.test(new TextDecoder().decode(payload))))throw Error("Invalid command payload");
  if(cmd==="k"&&payload.length!==1||cmd==="c"&&payload.length!==3||cmd==="h"&&(payload.length!==1||payload[0]!==0)||cmd==="L"&&(payload.length!==3||payload[0]>=48||payload[1]!==0||payload[2]>3))throw Error("Invalid read-only channel request");
  if((cmd==="s"||cmd==="b")&&payload.length!==0 || (cmd==="m"||cmd==="l")&&(payload.length!==1||payload[0]>32) || cmd==="a"&&payload.length!==1 || cmd==="t"&&!validDirected(payload))throw Error("Invalid extension payload");
  if(cmd==="q"&&payload.length!==0||cmd==="j"&&(payload.length<16||payload.length>368||!validId(dv(payload).getUint32(0,true))||crc32(payload.subarray(0,-4))!==dv(payload).getUint32(payload.length-4,true)))throw Error("Invalid geofence command");
  const b=new Uint8Array(6+payload.length);b.set(SYNC);b[2]=cmd.charCodeAt(0);b[3]=payload.length&255;b[4]=payload.length>>8;b.set(payload,5);b[b.length-1]=checksum(b.subarray(2,-1));return b;
}
class Parser{
  constructor(){this.buffer=[];}
  feed(bytes){
    this.buffer.push(...bytes);let result=[];
    for(;;){
      while(this.buffer.length>=2&&(this.buffer[0]!==SYNC[0]||this.buffer[1]!==SYNC[1]))this.buffer.shift();
      if(this.buffer.length===1&&this.buffer[0]!==SYNC[0])this.buffer=[];
      if(this.buffer.length<5)break;
      const c=this.buffer[2],n=this.buffer[3]|this.buffer[4]<<8;
      if(!COMMANDS.has(String.fromCharCode(c&127))||n>MAX_FRAME){this.buffer.shift();continue;}
      if(this.buffer.length<n+6)break;
      const f=this.buffer.splice(0,n+6);
      if(checksum(f.slice(2,-1))!==f[f.length-1]){this.buffer.unshift(...f.slice(1));continue;}
      if(c&128)result.push({cmd:String.fromCharCode(c&127),payload:new Uint8Array(f.slice(5,-1))});
    }
    return result;
  }
}
const string=b=>new TextDecoder("utf-8").decode(b.subarray(0,b.indexOf(0)<0?b.length:b.indexOf(0))).replace(/[\u0000-\u001f\u007f]/g,"");
const KNOWN_VERSIONS={"WAVEX DM-32 1.8-homestea":"1.8-homestead7","WAVEX DM-32 1.8-homestead7":"1.8-homestead7","WAVEX DM-32 1.8-j19m-g2":"1.8-j19m-g2","WAVEX DM-32 1.8-j19l-g1":"1.8-j19l-g1","WAVEX DM-32 1.8-j19l-b1":"1.8-j19l-b1",["WAVEX DM-32 1.8-jim"+"my19l"]:"1.8-jim"+"my19l"};
function identity(p){
  if(p.length!==40)throw Error("Invalid identity response");
  const version=string(p.subarray(0,24));if(!version.startsWith("WAVEX DM-32 "))throw Error("Not a supported WaveX radio");
  if(p[32]!==0)throw Error("Set Cable to PC link on the radio, then reconnect");
  // Capabilities are NOT decided here: probeCapabilities() asks the radio. The version is only a display label.
  // The 'I' reply holds 24 bytes of name, so longer names arrive cut short (homestead7 arrives as "WAVEX DM-32 1.8-homestea").
  const label=KNOWN_VERSIONS[version]||version.slice(12)||version;
  const legacyBasic=version==="WAVEX DM-32 1.8-jim"+"my19l"||version==="WAVEX DM-32 1.8";
  return {version,label,extended:false,geofence:false,activityLog:false,verified:legacyBasic,legacyBasic,probed:false,size:p[24]|p[25]<<8};
}
function status(p){
  if(p.length!==64)throw Error("Invalid radio status response");
  const dv=new DataView(p.buffer,p.byteOffset,p.byteLength);
  return {hz:dv.getUint32(0,true),mode:p[4],rx:!!(p[5]&1),tx:!!(p[5]&2),scan:!!(p[5]&4),am:!!(p[5]&8),monitor:!!(p[5]&16),level:Math.min(p[6],12),dbm:dv.getInt16(7,true),src:dv.getUint32(9,true),tg:dv.getUint32(13,true),name:string(p.subarray(17,33)),caller:string(p.subarray(33,40)),millivolts:dv.getUint16(40,true),battery:p[42],gps:!!p[43],gpsUsed:p[44],lat:dv.getInt32(45,true)/1e5,lon:dv.getInt32(49,true)/1e5,txHz:dv.getUint32(55,true),seq:p[59]};
}
function message(p){
  if(p.length===0)return null;if(p.length!==72||p[0]>1||p[1]>1)throw Error("Invalid message response");
  return {mine:!!p[0],dmr:!!p[1],src:new DataView(p.buffer,p.byteOffset,p.byteLength).getUint32(4,true),text:string(p.subarray(8,68))};
}
function textPayload(text){
  if(typeof text!=="string"||!text.trim()||text.length>MAX_TEXT||/[^ -~]/.test(text))throw Error("Enter 1–50 printable ASCII characters");
  if(/^#W/i.test(text))throw Error("Reserved radio control prefix; use plain text");
  return new TextEncoder().encode(text);
}
function target(s){return [s.mode,s.name,s.hz,s.txHz,s.tg].join("|");}
function canSend(s,ident){return !!(ident?.verified&&s&&s.mode===1&&!s.am&&!s.rx&&!s.tx&&!s.scan&&s.tg>0);}
function accepted(p){if(p.length!==1||p[0]>1)throw Error("Invalid send response");return p[0]===1;}
class SerialLink{
  constructor(port,timeout=1800){this.port=port;this.timeout=timeout;this.parser=new Parser();this.pending=null;this.closed=false;this.reader=null;this.writer=null;this.onError=()=>{};this.loopPromise=null;this.closePromise=null;}
  async open(){
    await this.port.open({baudRate:115200,dataBits:8,stopBits:1,parity:"none",flowControl:"none"});
    if(this.closed){try{await this.port.close();}catch{}throw Error("Connection cancelled");}
    this.reader=this.port.readable.getReader();this.writer=this.port.writable.getWriter();this.loopPromise=this.readLoop();
  }
  async readLoop(){
    try{while(!this.closed){const {value,done}=await this.reader.read();if(done){if(!this.closed)throw Error("Radio disconnected");break;}for(const f of this.parser.feed(value)){const p=this.pending;if(this.ignoreLate&&!p&&f.cmd===this.ignoreLate){this.ignoreLate=null;continue;}if(p&&f.cmd===p.cmd){this.pending=null;clearTimeout(p.timer);p.resolve(f.payload);}}}}
    catch(e){if(!this.closed)this.fail(e);}
  }
  fail(e){if(this.closed)return;this.onError(e);void this.close(e);}
  // Read-only capability probe: a timeout or refusal rejects only this probe and keeps the link open.
  async probe(cmd,payload=new Uint8Array(),timeout=1500){
    if(this.closed||!this.writer)throw Error("Radio is disconnected");if(this.pending)throw Error("Another request is pending");
    this.ignoreLate=null;
    const bytes=frame(cmd,payload);
    return new Promise((resolve,reject)=>{
      const timer=setTimeout(()=>{if(this.pending&&this.pending.probe){this.pending=null;this.ignoreLate=cmd;const e=Error("Probe timed out");e.probe=true;reject(e);}},timeout);
      this.pending={cmd,resolve,reject,timer,probe:true};
      try{Promise.resolve(this.writer.write(bytes)).catch(e=>this.fail(e));}catch(e){this.fail(e);}
    });
  }
  async request(cmd,payload=new Uint8Array()){
    if(this.closed||!this.writer)throw Error("Radio is disconnected");if(this.pending)throw Error("Another request is pending");
    this.ignoreLate=null;
    const bytes=frame(cmd,payload);
    return new Promise((resolve,reject)=>{
      const timer=setTimeout(()=>this.fail(Error("Radio response timed out. Reconnect before continuing.")),cmd==="j"?10000:this.timeout);
      this.pending={cmd,resolve,reject,timer};
      try{Promise.resolve(this.writer.write(bytes)).catch(e=>this.fail(e));}catch(e){this.fail(e);}
    });
  }
  async close(reason=Error("Radio disconnected")){
    if(this.closePromise)return this.closePromise;
    this.closed=true;
    if(this.pending){clearTimeout(this.pending.timer);this.pending.reject(reason);this.pending=null;}
    this.closePromise=(async()=>{try{await this.reader?.cancel();}catch{}try{await this.loopPromise;}catch{}try{this.reader?.releaseLock();}catch{}try{await this.writer?.abort();}catch{}try{this.writer?.releaseLock();}catch{}try{await this.port.close();}catch{}})();
    return this.closePromise;
  }
}
async function snapshot(link,initial){
  const messages=[];
  for(let i=0;i<=MAX_MESSAGES;i++){
    const m=message(await link.request("G",Uint8Array.of(i)));
    if(m===null){const after=status(await link.request("S"));return {messages,after,stable:initial.seq===after.seq};}
    if(i===MAX_MESSAGES)throw Error("Radio message buffer exceeded its documented limit");
    messages.push(m);
  }
}
const dv=p=>new DataView(p.buffer,p.byteOffset,p.byteLength);
const validId=x=>Number.isInteger(x)&&x>=1&&x<=0xffffff;
function extStatus(p){
  if(p.length!==40||string(p.subarray(0,4))!=="HDB1")throw Error("Unsupported Dispatch extension");
  const v=dv(p);if(p[32]>1||p[33]>2||p[34]>15)throw Error("Invalid extension status");
  return {own:v.getUint32(4,true),rxHz:v.getUint32(8,true),txHz:v.getUint32(12,true),destination:v.getUint32(16,true),seq:v.getUint32(20,true),posSeq:v.getUint32(24,true),clock:v.getUint32(28,true),group:!!p[32],slot:p[33],color:p[34],flags:p[35],mode:p[36]};
}
function extCanSend(s,x,ident){return !!(ident?.extended&&s&&x&&s.mode===1&&!s.am&&!s.rx&&!s.tx&&!s.scan&&!s.monitor&&x.mode===1&&x.flags===1&&validId(x.own)&&x.slot>=1&&x.slot<=2&&x.rxHz===s.hz&&x.txHz===s.txHz);}
function extTarget(x){return [x.own,x.rxHz,x.txHz,x.slot,x.color,x.destination,x.group].join("|");}
function validDirected(p){
  if(p.length<20||p.length>69)return false;
  const v=dv(p);
  if(!validId(v.getUint32(0,true))||!v.getUint32(4,true)||!v.getUint32(8,true)||!validId(v.getUint32(12,true))||p[16]>1||p[17]<1||p[17]>2||p[18]>15)return false;
  try{textPayload(new TextDecoder().decode(p.subarray(19)));return !p.subarray(19).some(c=>c<32||c>126);}catch{return false;}
}
function directedPayload(text,dest,group,x){
  if(!validId(dest)||typeof group!=="boolean"||!x)throw Error("Enter a valid DMR destination (1–16777215)");
  const t=textPayload(text),p=new Uint8Array(19+t.length),v=dv(p);
  v.setUint32(0,dest,true);v.setUint32(4,x.rxHz,true);v.setUint32(8,x.txHz,true);
  v.setUint32(12,x.own,true);p[16]=+group;p[17]=x.slot;p[18]=x.color;p.set(t,19);if(!validDirected(p))throw Error("Invalid directed send");return p;
}
function directedResult(p){if(p.length===1&&p[0]===0)return {accepted:false,seq:null};if(p.length!==5||p[0]>1)throw Error("Invalid directed send response");return {accepted:!!p[0],seq:dv(p).getUint32(1,true)};}
function messagePage(p,first){
  if(p.length<8||p[4]>32||p[5]!==first||p[6]>10||first+p[6]>p[4]||p.length!==8+80*p[6]||(!p[6]&&first<p[4]))throw Error("Invalid DMR message page");
  const rows=[];for(let i=0;i<p[6];i++){const r=p.subarray(8+80*i,88+80*i),v=dv(r);if(r[8]>1||r[9]>1||r[10]>1||r[11]>3)throw Error("Invalid DMR message metadata");rows.push({dmr:true,src:v.getUint32(0,true),dst:v.getUint32(4,true),group:!!r[8],mine:!!r[9],unread:!!r[10],state:r[11],at:v.getUint16(12,true),text:string(r.subarray(16,80))});}
  return {seq:dv(p).getUint32(0,true),total:p[4],rows};
}
async function extSnapshot(link,expected){let rows=[],seq=null,total=null;for(let i=0;i<4;i++){const raw=await link.request("m",Uint8Array.of(rows.length));if(raw.length===1&&raw[0]===0)return {stable:false,rows:[]};const q=messagePage(raw,rows.length);if(seq===null){seq=q.seq;total=q.total;}if(q.seq!==seq||q.total!==total||q.seq!==expected)return {stable:false,rows:[]};rows.push(...q.rows);if(rows.length===total){const after=extStatus(await link.request("s"));return {stable:after.seq===seq,rows,after};}}
  throw Error("DMR message page limit exceeded");}
function contactsPage(p,first){if(p.length<4||p[1]!==first||p[2]>25||first+p[2]>p[0]||p.length!==4+20*p[2]||(!p[2]&&first<p[0]))throw Error("Invalid contact page");let rows=[];for(let i=0;i<p[2];i++){let r=p.subarray(4+20*i,24+20*i);let id=dv(r).getUint32(0,true);if(!validId(id)||r[4]>1)throw Error("Invalid radio contact");rows.push({id,group:!!r[4],name:string(r.subarray(5,17))});}return {total:p[0],rows};}
async function contacts(link){let rows=[],total=null;for(let i=0;i<11;i++){const page=contactsPage(await link.request("a",Uint8Array.of(rows.length)),rows.length);if(total===null)total=page.total;if(page.total!==total)throw Error("Contact list changed. Refresh again.");rows.push(...page.rows);if(rows.length===total)return rows;}throw Error("Contact page limit exceeded");}
function fleet(p){if(p.length!==124||p[0]!==5)throw Error("Invalid fleet response");let rows=[];for(let i=0;i<5;i++){let r=p.subarray(4+24*i,28+24*i),v=dv(r),id=v.getUint32(0,true),age=v.getUint32(8,true),lat=v.getInt32(12,true)/1e5,lon=v.getInt32(16,true)/1e5;if(!validId(id)||r[7]>1||r[4]>31||r[5]>100&&r[5]!==255)throw Error("Invalid fleet record");rows.push({id,slot:i+1,own:!!(r[4]&16),valid:!!(r[4]&1),parked:!!(r[4]&2),weak:!!(r[4]&4),base:!!(r[4]&8),battery:r[5]===255?null:r[5],rssi:r[6]?v.getInt8(6):null,age:age===0xffffffff?null:age,pos:r[7]&&Math.abs(lat)<=90&&Math.abs(lon)<=180?{lat,lon}:null});}return rows;}
function messageKey(m){return JSON.stringify([m.dmr,m.src,m.dst??null,m.group??null,m.mine,m.at??null,m.text]);}
// Retain one local observation for each overlapping record. Identical records and
// overwritten radio entries cannot be uniquely identified; flag uncertain gaps.
function reconcile(old,rows){let a=old.map(messageKey),b=rows.map(messageKey),overlap=0;
  for(let k=Math.min(a.length,b.length);k>=1;k--){if(a.slice(0,k).every((x,i)=>x===b[b.length-k+i])){overlap=k;break;}}
  // Newest-first buffer: new prefix, then retained old prefix.
  return {newRows:rows.slice(0,b.length-overlap),overlap,gap:!!(old.length&&rows.length&&!overlap)};
}
function zonePage(p,first){if(p.length<3||p[1]!==first||p[2]>46||first+p[2]>p[0]||p.length!==3+22*p[2]||(!p[2]&&first<p[0]))throw Error("Invalid zone page");let rows=[];for(let i=0;i<p[2];i++){let r=p.subarray(3+22*i,25+22*i);rows.push({index:first+i,kind:r[0],shown:!!(r[1]&1),count:dv(r).getUint16(2,true),name:string(r.subarray(4))});}return {total:p[0],rows};}
async function zones(link){let rows=[],total=null;for(let i=0;i<6;i++){let p=zonePage(await link.request("k",Uint8Array.of(rows.length)),rows.length);if(total===null)total=p.total;if(p.total!==total)throw Error("Zone list changed");rows.push(...p.rows);if(rows.length===total)return rows;}throw Error("Zone page limit");}
function channelPage(p,zone,first){if(p.length<4||p[0]!==zone||dv(p).getUint16(1,true)!==first||p[3]>25||p.length!==4+40*p[3])throw Error("Invalid channel page");let rows=[];for(let i=0;i<p[3];i++){let r=p.subarray(4+i*40,44+i*40),v=dv(r),name=string(r.subarray(0,14));if(name.length===14&&r[35])name+=string(r.subarray(35,37));rows.push({index:first+i,name,rx:v.getUint32(14,true),tx:v.getUint32(18,true),dmr:r[27]===1,mode:r[27],dst:v.getUint32(30,true),group:!!(r[26]&2),slot:r[28]&16?2:1,color:r[28]&15,skip:!!(r[26]&64)});}return rows;}
async function channels(link,zone,count,progress=()=>{}){if(!Number.isInteger(count)||count<0||count>4096)throw Error("Invalid zone channel count");let rows=[];while(rows.length<count){let first=rows.length,r=channelPage(await link.request("c",Uint8Array.of(zone,first&255,first>>8)),zone,first);if(!r.length||first+r.length>count)throw Error("Channel list changed");rows.push(...r);progress(rows.length,count);}return rows;}
function crc32(p){let c=0xffffffff;for(const b of p){c^=b;for(let i=0;i<8;i++)c=(c>>>1)^((c&1)?0xedb88320:0);}return (c^0xffffffff)>>>0;}
function sectorCrcs(p){if(p.length!==194||p[0]!==0||p[1]!==48)throw Error("Invalid channel CRC table");return Array.from({length:48},(_,i)=>dv(p).getUint32(2+4*i,true));}
async function channelBackup(link,progress=()=>{}){let a=sectorCrcs(await link.request("h",Uint8Array.of(0))),data=new Uint8Array(48*4096);for(let s=0;s<48;s++){for(let part=0;part<4;part++){let p=await link.request("L",Uint8Array.of(s,0,part));if(p.length!==1024)throw Error("Invalid channel backup part");data.set(p,s*4096+part*1024);}if(crc32(data.subarray(s*4096,(s+1)*4096))!==a[s])throw Error("Channel data changed or corrupt at sector "+s);progress(s+1,48);}let b=sectorCrcs(await link.request("h",Uint8Array.of(0)));if(a.some((x,i)=>x!==b[i]))throw Error("Channel area changed during backup; not exported");return data;}
async function callLog(link,pollNowMs=Date.now()){
  const L=typeof CallLogCore!=="undefined"?CallLogCore:null;if(!L)return [];
  const all=[];let off=0;
  for(let guard=0;guard<4;guard++){
    const page=L.parsePage(await link.request("l",new Uint8Array([off])),pollNowMs);
    all.push(...page.records);
    off+=page.count;
    if(!page.count||off>=page.total)break;
  }
  return all;
}
function wellFormedGeofence(q){
  if(!(q instanceof Uint8Array)||q.length<28||q.length>24+356)return false;
  if(new TextDecoder().decode(q.subarray(0,4))!=="HGF1")return false;
  const v=new DataView(q.buffer,q.byteOffset,q.byteLength);
  if(crc32(q.subarray(0,-4))!==v.getUint32(q.length-4,true))return false;
  const sync=typeof GeoSyncCore!=="undefined"?GeoSyncCore:(typeof require==="function"?(()=>{try{return require("./geofence-sync-core.js");}catch{return null;}})():null);
  if(sync){try{sync.snapshot(q);}catch{return false;}}
  return true;
}
function wellFormedCallLog(l){
  if(!(l instanceof Uint8Array)||l.length<16)return false;
  if(new TextDecoder().decode(l.subarray(0,4))!=="HDL1")return false;
  const total=l[12],offset=l[13],count=l[14];
  if(total>32||offset>total||count>16||l.length!==16+24*count)return false;
  const log=typeof CallLogCore!=="undefined"?CallLogCore:(typeof require==="function"?(()=>{try{return require("./calllog-core.js");}catch{return null;}})():null);
  if(log){try{log.parsePage(l);}catch{return false;}}
  return true;
}
async function probeCapabilities(link,ident,timeout=1500){
  const out={...ident,extended:false,geofence:false,activityLog:false,probed:true};
  const ask=async(cmd,payload)=>{
    let timer=null;
    try{
      const run=typeof link.probe==="function"?link.probe(cmd,payload,timeout):link.request(cmd,payload);
      Promise.resolve(run).catch(()=>{});
      return await Promise.race([run,new Promise((_,rej)=>{timer=setTimeout(()=>{const e=Error("Probe timed out");e.probe=true;rej(e);},timeout);})]);
    }catch(e){if(link.closed)throw e;return null;}
    finally{clearTimeout(timer);}
  };
  // 's' first. Stock WaveX answers unknown lowercase commands with a 1-byte refusal and changes nothing.
  const s=await ask("s",new Uint8Array());
  if(s){try{extStatus(s);out.extended=true;}catch{}}
  if(out.extended){
    out.verified=true;
    const q=await ask("q",new Uint8Array());
    if(q&&wellFormedGeofence(q))out.geofence=true;
    const l=await ask("l",Uint8Array.of(0));
    if(l&&wellFormedCallLog(l))out.activityLog=true;
  }
  return out;
}
const api={probeCapabilities,callLog,frame,Parser,identity,status,message,textPayload,target,canSend,accepted,SerialLink,snapshot,MAX_TEXT,extStatus,extCanSend,extTarget,directedPayload,directedResult,messagePage,extSnapshot,contactsPage,contacts,fleet,reconcile,messageKey,validId,zones,zonePage,channelPage,channels,crc32,sectorCrcs,channelBackup};
if(typeof module!=="undefined"&&module.exports)module.exports=api;else root.DispatchCore=api;
})(globalThis);
