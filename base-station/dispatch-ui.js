// SPDX-License-Identifier: GPL-3.0-or-later
"use strict";
const C=DispatchCore,$=id=>document.getElementById(id),MODE=["FM","DMR","P25","NXDN","NXDN96","dPMR","YSF","M17","D-STAR","SSB"];
const STORE="homestead-base-station-v1",DEFAULTS=["Copy that","On my way","Please check in","At the barn","Job complete","Call me when clear"];
function freshDesk(){return {contacts:[],jobs:[],templates:[...DEFAULTS],checks:[],events:[],archive:[],sound:false,showpos:false,geofences:[],geofenceEvents:[],geofenceSound:false,coverage:[],batteryLog:[],batteryOpts:{low:15,leadMin:45,sound:false},callLog:[]};}
function validStored(o){return o&&Array.isArray(o.contacts)&&Array.isArray(o.jobs)&&Array.isArray(o.templates)&&Array.isArray(o.checks)&&Array.isArray(o.events)&&Array.isArray(o.archive);}
let realDesk=freshDesk(),desk=realDesk,persist=false;
try{const raw=localStorage.getItem(STORE);if(raw){let p=JSON.parse(raw);if(validStored(p)){realDesk=desk={...freshDesk(),...p};persist=true;}}}catch{}
let live=null,ident=null,current=null,ext=null,buf=[],fleet=[],radioContacts=[],zoneList=[],channelList=[],seen=null,prevRows=[],timer=null,busy=false,gen=0,demo=false,failed=false,port=null,lastFleet=0,selected="dispatch",connSeq=0,audioCtx=null;
function el(tag,text,cls){let e=document.createElement(tag);if(text!==undefined)e.textContent=text;if(cls)e.className=cls;return e;}
function btn(text,fn){let b=el("button",text);b.addEventListener("click",fn);return b;}
function notice(text,t=""){$("notice").textContent=text;$("notice").className="banner"+(t?" "+t:"");}
function now(){return new Date().toISOString();}
function save(){
  if(demo||!persist)return;
  try{localStorage.setItem(STORE,JSON.stringify(realDesk));}
  catch{persist=false;$("persist").checked=false;notice("Local storage unavailable or full. Export a JSON copy instead.","warn");}
}
function record(text,kind="info"){desk.events.unshift({at:now(),kind,text,simulation:demo});desk.events=desk.events.slice(0,1000);save();renderEvents();}
function fmtTime(x){try{return new Date(x).toLocaleString();}catch{return String(x);}}
function show(view){selected=view;document.querySelectorAll(".view").forEach(x=>x.hidden=x.id!==view);document.querySelectorAll(".tab").forEach(x=>x.setAttribute("aria-selected",String(x.dataset.view===view)));if(view==="fleet")renderFleet();if(view==="geofences")GF.open();if(view==="activityView")renderEvents();}
document.querySelectorAll(".tab").forEach(b=>b.addEventListener("click",()=>show(b.dataset.view)));
function nameOf(id,group=false){return [...desk.contacts,...radioContacts].find(x=>x.id===id&&x.group===group)?.name||(group?"Talkgroup ":"Radio ")+id;}
function selectedDest(){
  if(!ident?.extended||!ext)return null;
  if($("recipient").value==="current")return {id:ext.destination,group:ext.group};
  const v=$("recipientId").value.trim();if(!/^\d{1,8}$/.test(v))return null;let id=Number(v);
  return C.validId(id)?{id,group:$("recipientType").value==="group"}:null;
}
function ready(){
  if(!ident||!current||failed||busy)return false;
  if(ident.extended){const d=selectedDest();return C.extCanSend(current,ext,ident)&&d&&C.validId(d.id);}
  return C.canSend(current,ident);
}
function renderComposer(){
  let selectedContact=$("recipient").value;
  const direct=!!ident?.extended;
  if(direct&&selectedContact==="current"&&ext){$("recipientId").value=ext.destination?String(ext.destination):"";$("recipientType").value=ext.group?"group":"private";}
  $("recipient").disabled=!direct;$("recipientId").disabled=!direct||selectedContact==="current";$("recipientType").disabled=!direct||selectedContact==="current";
  $("compose").disabled=!ident?.verified;
  if(direct){let d=selectedDest();$("destination").textContent=d?nameOf(d.id,d.group)+" · "+d.id+" · "+(d.group?"Talkgroup":"Individual"):"Choose a valid recipient";}
  else $("destination").textContent=current?(current.name||"VFO")+" · reported ID "+(current.tg||"unknown"):"—";
  $("sendhint").textContent=demo?"Simulation only. No physical device or RF.":ident?.extended?"Directed send uses the selected channel, slot and color code.":ident?.verified?"Basic messaging: verify the actual destination on the radio. Reported ID may be last heard.":"Connect a supported radio on an idle DMR channel.";
  let v=false;try{C.textPayload($("compose").value);v=true;}catch{}
  $("count").textContent=new TextEncoder().encode($("compose").value).length+" / 50 bytes";
  $("send").disabled=!v||!ready();
}
function applyFeatureTabs(){
  const connected=!!ident;
  const hide=(view,on)=>{const b=document.querySelector('.tab[data-view="'+view+'"]');if(b)b.hidden=!!on;if(on&&selected===view)show("dispatch");};
  hide("fleet",connected&&!ident.extended);
  hide("contacts",connected&&!ident.extended);
  hide("calllogView",connected&&!ident.activityLog);
  const push=document.getElementById("gsPush")?.closest("section");
  if(push)push.hidden=connected&&!ident.geofence;
}
function renderStatus(){
  const s=current;
  $("connection").textContent=demo?"DEMO · simulated":ident?"Connected":busy?"Connecting / reading…":"Disconnected";
  $("connection").className="pill"+(demo?" demo":ident?" online":"");
  $("connect").disabled=!!live||busy||!navigator.serial;$("demo").disabled=!!live||busy;$("disconnect").disabled=!live&&!busy;
  $("refresh").disabled=!ident||busy;$("readContacts").disabled=!ident?.extended||busy;$("readZones").disabled=!ident?.verified||busy;$("readChannels").disabled=!ident?.verified||busy||!zoneList.length;$("zoneSelect").disabled=!ident?.verified||busy||!zoneList.length;$("backupChannels").disabled=!ident?.verified||busy;$("exportChannels").disabled=!channelList.length;
  $("channel").textContent=s?s.name||"VFO":"—";$("freq").textContent=s?(s.hz/1e6).toFixed(5)+" MHz · "+(s.am?"AM":MODE[s.mode]||"Unknown"):"No radio";
  $("activity").textContent=s?s.tx?"Transmitting":s.rx?"Receiving":s.scan?"Scanning":"Idle":"—";
  $("signal").textContent=s?s.dbm+" dBm"+(ext?" · CC"+ext.color+" TS"+ext.slot:""):"—";
  $("battery").textContent=s&&s.battery<=100?s.battery+"%":"—";$("voltage").textContent=s?(s.millivolts/1000).toFixed(2)+" V":"—";
  $("gps").textContent=s?s.gps?"Fix":"No fix":"—";$("firmware").textContent=ident?ident.label:"—";
  $("radioStatus").replaceChildren();
  for(const [k,v] of Object.entries({Firmware:ident?.label||"Disconnected",Compatibility:!ident?"Not connected":ident.extended?("Extended PC link"+(ident.geofence?" · PC geofences":"")+(ident.activityLog?" · call log":"")):ident.verified?"Basic messaging":"Read-only","Base ID":ext?.own||"Unknown","Transmit MHz":s?(s.txHz/1e6).toFixed(5):"—","Radio destination":ext?ext.destination+" ("+(ext.group?"group":"private")+")":"Unknown / reported ID only","Link mode":"PC link · 115200 8N1","Polling":"Best effort, 2.5s status; passive fleet every 10s"}))$("radioStatus").append(el("div",k+": "+v));
  renderComposer();GS.render();applyFeatureTabs();
}
function filterMsg(m){const d=$("msgFilter").value,q=$("search").value.trim().toLowerCase();if(d==="rx"&&m.mine||d==="tx"&&!m.mine||d==="unread"&&!m.unread)return false;return !q||[m.text,m.src,m.dst,nameOf(m.mine?m.dst:m.src,m.group)].join(" ").toLowerCase().includes(q);}
function stateLabel(m){return m.mine?m.state===1?"Radio sending":m.state===2?"Radio sent · delivery unknown":m.state===3?"Radio failed":"Outgoing · no receipt":m.unread?"Unread on radio":"Received";}
function renderMessages(){
  const archive=$("msgSource").value==="archive",rows=(archive?desk.archive:buf).filter(filterMsg);
  const box=$("messages");box.replaceChildren();
  if(!rows.length)box.append(el("div",archive?"No matching local observations.":"No matching messages in the current radio buffer.","empty"));
  for(const m of rows){
    const d=el("div",undefined,"msg"+(m.mine?" mine":""));const meta=el("div",undefined,"meta");
    const id=m.mine?m.dst:m.src;
    let label=m.mine?"To ":"From ";label+=id?nameOf(id,m.mine&&m.group)+" · "+id:"unknown";
    if(m.dmr===false)label+=" · WaveX";
    meta.append(el("span",label),el("span",stateLabel(m),m.state===3?"bad":m.unread?"unread":m.state===1?"warn":""));
    d.append(meta,el("p",m.text));
    const row=el("div",undefined,"row");if(archive)row.append(el("small","Observed "+fmtTime(m.observed)),el("small",m.simulation?"Demo":""));
    if(!archive&&Number.isInteger(m.at)&&m.at>=0&&m.at<1440)row.append(el("small","Radio clock "+String(Math.floor(m.at/60)).padStart(2,"0")+":"+String(m.at%60).padStart(2,"0")));
    if(!m.mine&&C.validId(m.src))row.append(btn("Reply",()=>choose(m.src,false)));
    if(row.childElementCount)d.append(row);box.append(d);
  }
  $("messagehint").textContent=(ident?"":"Disconnected • last snapshot. ")+(archive?"Local observations; best-effort archive, not guaranteed complete.":ident?.extended?"DMR radio buffer with actual local transmit state.":"Legacy radio buffer; no explicit delivery state.")+" "+rows.length+" shown.";
}
function beep(){if(!desk.sound||demo||!audioCtx||audioCtx.state!=="running")return;try{const o=audioCtx.createOscillator(),g=audioCtx.createGain();o.frequency.value=660;g.gain.setValueAtTime(.07,audioCtx.currentTime);g.gain.exponentialRampToValueAtTime(.001,audioCtx.currentTime+.18);o.connect(g).connect(audioCtx.destination);o.start();o.stop(audioCtx.currentTime+.2);}catch{}}
function applyRows(rows,initial=false){
  const match=C.reconcile(prevRows,rows),observed=now();
  const newer=match.newRows.map(m=>({...m,observed,connection:connSeq,simulation:demo}));
  // Reconcile state changes on the retained prefix through the current connection.
  for(let i=0;i<match.overlap;i++){
    const m=rows[rows.length-match.overlap+i],k=C.messageKey(m);
    const existing=desk.archive.find(x=>x.connection===connSeq&&C.messageKey(x)===k);
    if(existing){existing.state=m.state;existing.unread=m.unread;}
  }
  desk.archive=[...newer,...desk.archive].slice(0,1200);
  if(match.gap&&!initial)record("Radio buffer changed without overlap; history may have a gap.","warning");
  if(!initial&&newer.some(m=>!m.mine)){record(newer.filter(m=>!m.mine).length+" new incoming observation(s)","rx");beep();}
  buf=rows;prevRows=rows;save();renderMessages();renderEvents();
}
["search","msgFilter","msgSource"].forEach(id=>$(id).addEventListener(id==="search"?"input":"change",renderMessages));
function stop(){clearTimeout(timer);timer=null;}
function schedule(g){stop();if(g===gen&&live&&!failed)timer=setTimeout(()=>void poll(g),2500);}
async function poll(g,force=false){
  if(g!==gen||!live)return;if(busy){schedule(g);return;}busy=true;renderStatus();
  try{
    const l=live;const s=C.status(await l.request("S"));if(g!==gen)return;current=s;
    if(ident.extended){
      const x=C.extStatus(await l.request("s"));if(g!==gen)return;ext=x;
      if(force||seen!==x.seq){const snap=await C.extSnapshot(l,x.seq);if(g!==gen)return;if(snap.stable){const initial=seen===null&&prevRows.length===0;ext=snap.after;seen=x.seq;applyRows(snap.rows,initial);}else{seen=null;}}
      if(force||Date.now()-lastFleet>=10000){const f=C.fleet(await l.request("b"));if(g!==gen)return;fleet=f;lastFleet=Date.now();renderFleet();GF.tick();if(typeof ANALYTICS!=="undefined")ANALYTICS.onFleet(f,current,Date.now());}
      if(ident.activityLog&&(force||Date.now()-lastFleet<1500)){try{const cl=await C.callLog(l);if(g!==gen)return;if(typeof ANALYTICS!=="undefined")ANALYTICS.onCallLog(cl,ext?.id||0);}catch{}}
    }else{
      if(force||seen!==s.seq){const snap=await C.snapshot(l,s);if(g!==gen)return;current=snap.after;if(snap.stable){const initial=seen===null&&prevRows.length===0;seen=snap.after.seq;applyRows(snap.messages,initial);}else seen=null;}
    }
    if(!demo)notice(ident.extended?"Connected · extended PC link detected (directed messages, fleet status"+([ident.geofence?"PC geofences":"",ident.activityLog?"call log":""].filter(Boolean).length?", "+[ident.geofence?"PC geofences":"",ident.activityLog?"call log":""].filter(Boolean).join(", "):"")+").":ident.verified?"Connected · basic messaging only. Extended features are not supported by this firmware.":"Connected · read-only. Extended features are not supported by this firmware.",ident.verified?"":"warn");
  }catch(e){if(g===gen)await lose(e);}
  finally{if(g===gen){busy=false;renderStatus();schedule(g);}}
}
async function lose(e){record("Connection lost: "+e.message,"warning");const l=live;gen++;stop();live=null;ident=null;current=null;ext=null;busy=false;failed=true;port=null;if(demo){demo=false;desk=realDesk;buf=[];fleet=[];radioContacts=[];zoneList=[];channelList=[];$("compose").value="";renderDesk();if(typeof ANALYTICS!=="undefined")ANALYTICS.changeContext();}notice(e.message+" · Reconnect before continuing.","error");renderStatus();renderMessages();renderFleet();GF.changeContext();if(typeof ANALYTICS!=="undefined")ANALYTICS.changeContext();GF.reset();try{await l?.close();}catch{}}
async function disconnect(){
  const l=live;gen++;stop();record("Disconnected");live=null;ident=null;current=null;ext=null;busy=false;failed=false;port=null;seen=null;prevRows=[];lastFleet=0;
  if(demo){demo=false;desk=realDesk;buf=[];fleet=[];radioContacts=[];zoneList=[];channelList=[];$("compose").value="";$("sendresult").textContent="";renderDesk();if(typeof ANALYTICS!=="undefined")ANALYTICS.changeContext();}
  notice("Disconnected. No transmissions are possible.");renderStatus();renderMessages();renderFleet();GF.changeContext();if(typeof ANALYTICS!=="undefined")ANALYTICS.changeContext();GF.reset();try{await l?.close();}catch{}
}
async function start(l,isDemo,g){
  if(g!==gen){await l.close();return;}
  live=l;demo=isDemo;failed=false;seen=null;prevRows=[];buf=[];fleet=[];radioContacts=[];zoneList=[];channelList=[];lastFleet=0;connSeq=Date.now();$("sendresult").textContent="";
  if(demo){desk=freshDesk();desk.contacts=[{id:100002,group:false,name:"Barn crew"},{id:100003,group:false,name:"South pasture"}];desk.jobs=[{id:"job-demo",name:"Check water tank",crew:"Barn crew",done:false,at:now()}];}else desk=realDesk;
  renderDesk();if(typeof ANALYTICS!=="undefined")ANALYTICS.changeContext();GF.reset();l.onError=e=>{if(g===gen)void lose(e);};
  try{
    await l.open();if(g!==gen){await l.close();return;}
    ident=C.identity(await l.request("I"));if(g!==gen)return;ident=await C.probeCapabilities(l,ident);if(g!==gen)return;
    if(ident.extended){ext=C.extStatus(await l.request("s"));if(g!==gen)return;}
    record((demo?"Demo started: ":"Connected: ")+ident.version);busy=false;
    notice(demo?"OFFLINE DEMO · every radio interaction is simulated.":ident.verified?"Connected. Reading status.":"Read-only mode.",demo||!ident.verified?"warn":"");
    await poll(g,true);
  }catch(e){if(g===gen)await lose(e);}
}
$("connect").addEventListener("click",async()=>{if(busy||live)return;const g=++gen;busy=true;renderStatus();
  try{const p=await navigator.serial.requestPort();if(g!==gen)return;port=p;await start(new C.SerialLink(p),false,g);}catch(e){if(g===gen){busy=false;notice(e.name==="NotFoundError"?"No port selected.":"Serial setup failed: "+e.message,"warn");renderStatus();}}});
$("disconnect").addEventListener("click",()=>void disconnect());
$("refresh").addEventListener("click",()=>{stop();void poll(gen,true);});
if(navigator.serial)navigator.serial.addEventListener("disconnect",e=>{if(port&&(e.target===port||e.port===port))void lose(Error("Radio disconnected"));});else notice("Web Serial unavailable here. Open the downloaded HTML in desktop Chrome or Edge, or use Demo.","warn");
function choose(id,group){if(ident?.extended){$("recipient").value="manual";$("recipientId").value=String(id);$("recipientType").value=group?"group":"private";renderComposer();}else notice("Direct addressing is not supported by this firmware. Use the destination already selected on the radio.","warn");show("dispatch");}
function fill(text){$("compose").value=text;renderComposer();show("dispatch");}
function updateRecipient(){
  const val=$("recipient").value;if(val.startsWith("book:")){let c=JSON.parse(val.slice(5));$("recipientId").value=String(c.id);$("recipientType").value=c.group?"group":"private";}
  renderComposer();
}
$("recipient").addEventListener("change",updateRecipient);$("recipientId").addEventListener("input",renderComposer);$("recipientType").addEventListener("change",renderComposer);$("compose").addEventListener("input",renderComposer);
$("send").addEventListener("click",async()=>{
  if(!ready())return;const body=$("compose").value;let payload;try{payload=C.textPayload(body);}catch(e){$("sendresult").textContent=e.message;return;}
  const g=gen,l=live,direct=ident.extended,d=selectedDest(),expected=direct?C.extTarget(ext):C.target(current),dest=direct?nameOf(d.id,d.group)+" ("+d.id+", "+(d.group?"group":"private")+")":$("destination").textContent;
  if(!window.confirm((demo?"Simulate sending":"Confirm radio transmission")+" to "+dest+"?\n"+current.name+" · "+(current.hz/1e6).toFixed(5)+" MHz\n"+body+(direct?"":"\nVerify the actual destination on the radio.")))return;
  stop();busy=true;renderStatus();let attempted=false;
  try{
    const s=C.status(await l.request("S"));if(g!==gen)return;current=s;
    let ok=false;
    if(direct){
      const x=C.extStatus(await l.request("s"));if(g!==gen)return;ext=x;
      if(!C.extCanSend(s,x,ident)||C.extTarget(x)!==expected){$("sendresult").textContent="Radio channel, identity, destination or activity changed. Nothing transmitted.";return;}
      const p=C.directedPayload(body,d.id,d.group,x);attempted=true;ok=C.directedResult(await l.request("t",p)).accepted;
    }else{
      if(!C.canSend(s,ident)||C.target(s)!==expected){$("sendresult").textContent="Radio changed or busy. Nothing transmitted.";return;}
      attempted=true;ok=C.accepted(await l.request("T",payload));
    }
    if(g!==gen)return;
    $("sendresult").textContent=ok?demo?"Demo accepted; no RF.":"Radio accepted. Check outgoing state; delivery unconfirmed.":"Radio refused. Draft retained.";
    record((ok?"Accepted: ":"Refused: ")+dest+" · "+body,ok?"tx":"warning");
    if(ok)$("compose").value="";seen=null;
  }catch(e){if(attempted){$("sendresult").textContent="Outcome unknown. No automatic retry.";record("Send outcome unknown; not retried","warning");}if(g===gen)await lose(e);}
  finally{if(g===gen){busy=false;renderStatus();void poll(g,true);}}
});
function renderBook(){
  const opt=$("recipient").value;const sel=$("recipient");sel.replaceChildren(new Option("Current radio destination","current"),new Option("Enter radio ID / talkgroup","manual"));
  let keys=new Set();for(const c of [...desk.contacts,...radioContacts]){let k=c.id+"|"+c.group;if(keys.has(k))continue;keys.add(k);sel.add(new Option(c.name+" · "+c.id+(c.group?" (group)":""),"book:"+JSON.stringify({id:c.id,group:c.group})));}
  if([...sel.options].some(x=>x.value===opt))sel.value=opt;
  for(const [id,rows,local] of [["radioContacts",radioContacts,false],["localContacts",desk.contacts,true]]){
    const tbody=$(id);tbody.replaceChildren();
    for(const c of rows){let tr=el("tr"),td=el("td");td.append(btn("Compose",()=>choose(c.id,c.group)));if(local)td.append(btn("Remove",()=>{desk.contacts=desk.contacts.filter(x=>x!==c);save();renderBook();}));tr.append(el("td",c.name),el("td",String(c.id)),el("td",c.group?"Group":"Private"),td);tbody.append(tr);}
  }
  renderComposer();
}
$("readContacts").addEventListener("click",async()=>{if(!ident?.extended||busy)return;stop();busy=true;renderStatus();const g=gen;
  try{const rows=await C.contacts(live);if(g!==gen)return;radioContacts=rows;record("Read "+rows.length+" contact(s) from radio");renderBook();}
  catch(e){if(g===gen)await lose(e);}finally{if(g===gen){busy=false;renderStatus();schedule(g);}}});
$("contactAdd").addEventListener("click",()=>{const name=$("contactName").value.trim(),v=$("contactId").value.trim(),id=Number(v),group=$("contactType").value==="group";if(!name||name.length>35||!/^\d{1,8}$/.test(v)||!C.validId(id)){notice("Enter a contact name and valid DMR ID (1–16777215).","warn");return;}if(desk.contacts.length>=255){notice("Local address book is full.","warn");return;}desk.contacts=desk.contacts.filter(x=>x.id!==id||x.group!==group);desk.contacts.push({name,id,group});$("contactName").value="";$("contactId").value="";save();renderBook();renderFleet();record("Local contact saved: "+name);});
function ageLabel(age){return age===null?"Not heard":age<60000?Math.floor(age/1000)+"s ago":Math.floor(age/60000)+"m ago";}
function renderFleet(){
  const box=$("fleetgrid");box.replaceChildren();
  $("fleetMode").textContent=demo?"Demo · simulated":ident?.extended?"Passive reports":"Not supported by this firmware";
  for(const f of fleet){
    const d=el("div",undefined,"crew"),heading=el("h3");heading.append(el("span","Radio "+f.slot+(f.own?" · Base":"")),el("span",f.own?"Local":f.age===null?"Unknown":ageLabel(f.age),"muted tiny"));
    d.append(heading,el("p",nameOf(f.id)+" · "+f.id),el("strong",f.battery===null?"Battery —":f.battery+"%"));
    let bar=el("div",undefined,"bar"),i=el("i");i.style.width=(f.battery??0)+"%";if(f.battery!==null&&f.battery<25)i.style.background="#ffd18a";bar.append(i);d.append(bar,el("p",f.rssi===null?"Signal unknown":"Last signal "+f.rssi+" dBm"),el("p",f.age!==null&&f.age>600000?"Stale report (>10 min)":f.weak?"Weak battery reported":f.base?"Base relay reported":f.parked?"Parked relay reported":"No additional status","muted"));
    d.append(el("p",f.pos?desk.showpos?f.pos.lat.toFixed(5)+", "+f.pos.lon.toFixed(5)+" · age unknown":"Shared position available · age unknown":"No shared position","muted"));
    const row=el("div",undefined,"row");row.append(btn("Message",()=>choose(f.id,false)),btn("Check-in",()=>{$("checkId").value="Radio "+f.slot;show("fleet");$("checkNote").focus();}));d.append(row);box.append(d);
  }
  if(!fleet.length)box.append(el("div","No passive fleet reports. Connect a radio with the extended PC link, or use Demo.","empty"));
  drawMap();
}
function drawMap(){
  const c=$("map"),ctx=c.getContext("2d");if(!ctx)return;const w=c.width,h=c.height;ctx.fillStyle="#101b14";ctx.fillRect(0,0,w,h);ctx.strokeStyle="#304b37";for(let x=0;x<w;x+=50){ctx.beginPath();ctx.moveTo(x,0);ctx.lineTo(x,h);ctx.stroke();}for(let y=0;y<h;y+=50){ctx.beginPath();ctx.moveTo(0,y);ctx.lineTo(w,y);ctx.stroke();}
  const points=(demo||desk.showpos?fleet:[]).filter(f=>f.pos).map(f=>({...f.pos,label:"R"+f.slot,own:false}));
  if(current?.gps&&Math.abs(current.lat)<=90&&Math.abs(current.lon)<=180)points.push({lat:current.lat,lon:current.lon,label:"BASE",own:true});
  ctx.font="18px system-ui";ctx.fillStyle="#a8b9ac";
  if(!points.length){ctx.fillText("No shared positions available",30,45);return;}
  let lat0=points.reduce((s,p)=>s+p.lat,0)/points.length,lon0=points.reduce((s,p)=>s+p.lon,0)/points.length;
  const lonScale=Math.max(.05,Math.abs(Math.cos(lat0*Math.PI/180))),spread=Math.max(.0002,...points.map(p=>Math.max(Math.abs((p.lon-lon0)*lonScale),Math.abs(p.lat-lat0)*w/h))),scale=(w-100)/(2*spread);
  // Simple local relative plot only; dateline and large-area distances are not implied.
  for(const p of points){let x=w/2+(p.lon-lon0)*lonScale*scale,y=h/2-(p.lat-lat0)*scale;ctx.fillStyle=p.own?"#ffd18a":"#b8ed87";ctx.beginPath();ctx.arc(x,y,8,0,Math.PI*2);ctx.fill();ctx.fillText(p.label,Math.max(10,Math.min(w-80,x+12)),Math.max(20,y-10));}
  ctx.fillStyle="#a8b9ac";ctx.fillText("N ↑   relative positions only · timestamp unknown",18,h-15);
}
$("checkAdd").addEventListener("click",()=>{const id=$("checkId").value.trim(),note=$("checkNote").value.trim();if(!id||id.length>35||note.length>120)return;desk.checks.unshift({id,note,at:now(),simulation:demo});desk.checks=desk.checks.slice(0,300);$("checkNote").value="";record("Manual check-in: "+id+(note?" · "+note:""),"check");renderChecks();});
function renderChecks(){$("checkLog").replaceChildren();for(const c of desk.checks)$("checkLog").append(el("div",fmtTime(c.at)+" · "+c.id+" · "+c.note));}
function renderJobs(){
  $("jobsList").replaceChildren();for(const j of desk.jobs){let d=el("div",undefined,"task"+(j.done?" done":"")),desc=el("div",undefined,"text");desc.append(el("strong",j.name),el("p",j.crew||"Unassigned","muted tiny"));d.append(desc,btn("Draft text",()=>fill(j.name)),btn(j.done?"Reopen":"Done",()=>{j.done=!j.done;record((j.done?"Completed: ":"Reopened: ")+j.name,"job");renderJobs();}),btn("Remove",()=>{desk.jobs=desk.jobs.filter(x=>x!==j);save();renderJobs();}));$("jobsList").append(d);}
}
$("jobAdd").addEventListener("click",()=>{const name=$("jobName").value.trim(),crew=$("jobCrew").value.trim();if(!name||desk.jobs.length>=100)return;desk.jobs.push({id:String(Date.now())+Math.random(),name,crew,done:false,at:now()});$("jobName").value="";$("jobCrew").value="";record("Job added: "+name,"job");renderJobs();});
function renderTemplates(){$("quicklist").replaceChildren();$("templateList").replaceChildren();for(const t of desk.templates){$("quicklist").append(btn(t,()=>fill(t)));const d=el("div",undefined,"task");d.append(el("span",t,"text"),btn("Remove",()=>{desk.templates=desk.templates.filter(x=>x!==t);save();renderTemplates();}));$("templateList").append(d);}}
$("templateAdd").addEventListener("click",()=>{const t=$("templateText").value.trim();try{C.textPayload(t);}catch(e){notice(e.message,"warn");return;}if(desk.templates.length>=16||desk.templates.includes(t))return;desk.templates.push(t);$("templateText").value="";save();renderTemplates();});
function renderEvents(){$("events").replaceChildren();for(const e of desk.events){const d=el("div");d.append(el("time",fmtTime(e.at)+" · "),el("span",e.text));$("events").append(d);}const stats=$("stats");stats.replaceChildren();for(const [k,v] of Object.entries({"Observed received":desk.archive.filter(x=>!x.mine).length,"Observed outgoing":desk.archive.filter(x=>x.mine).length,"Accepted requests":desk.events.filter(x=>x.kind==="tx").length,"Manual check-ins":desk.checks.length,"Open jobs":desk.jobs.filter(x=>!x.done).length,"Completed jobs":desk.jobs.filter(x=>x.done).length}))stats.append(el("p",k+": "+v));}
function download(file,body,type){const url=URL.createObjectURL(new Blob([body],{type})),a=el("a");a.href=url;a.download=file;a.click();setTimeout(()=>URL.revokeObjectURL(url),1000);}
function slug(){return new Date().toISOString().replace(/[:.]/g,"-");}
$("exportJson").addEventListener("click",()=>download("homestead-base-"+slug()+".json",JSON.stringify({version:"Homestead Base Station 1.0",at:now(),simulation:demo,firmware:ident?.version??null,desk,radioBuffer:buf,fleet,radioContacts,notes:"Best-effort local observations; no delivery receipts. Shared positions have unknown age."},null,2),"application/json"));
function csv(v){let s=String(v??"");if(/^\s*[=+\-@\t\r]/.test(s))s="'"+s;return '"'+s.replaceAll('"','""')+'"';}
$("exportCsv").addEventListener("click",()=>{const cols=["observed","mine","src","dst","group","state","text","simulation"];download("homestead-messages-"+slug()+".csv",[cols.join(","),...desk.archive.map(m=>cols.map(k=>csv(m[k])).join(","))].join("\r\n"),"text/csv");});
$("persist").addEventListener("change",()=>{if(demo){$("persist").checked=false;return;}persist=$("persist").checked;if(persist){save();}else{try{localStorage.removeItem(STORE);}catch{}notice("Persistence off. In-memory desk remains until closed.");}});
$("sound").addEventListener("change",async()=>{desk.sound=$("sound").checked;if(desk.sound){try{audioCtx??=new AudioContext();await audioCtx.resume();beep();}catch{notice("Sound unavailable in this browser.","warn");}}save();});
$("showpos").addEventListener("change",()=>{desk.showpos=$("showpos").checked;save();renderFleet();});
$("eraseLocal").addEventListener("click",()=>{if(!window.confirm("Erase local desk contacts, jobs, templates, check-ins, geofences and message observations? Radio data is not changed."))return;if(!demo){realDesk=freshDesk();desk=realDesk;persist=false;try{localStorage.removeItem(STORE);}catch{}}else desk=freshDesk();prevRows=[];renderDesk();if(typeof ANALYTICS!=="undefined")ANALYTICS.changeContext();notice("Local desk cleared. Radio buffer unchanged.");});
function renderChannels(){
 const sel=$("zoneSelect"),v=sel.value;sel.replaceChildren();for(const z of zoneList)sel.add(new Option(z.name+" · "+z.count,z.index));if(!zoneList.length)sel.add(new Option("Read zones first",""));if([...sel.options].some(x=>x.value===v))sel.value=v;
 $("channelRows").replaceChildren();for(const c of channelList){let tr=el("tr");for(const x of [c.name,(c.rx/1e6).toFixed(5),(c.tx/1e6).toFixed(5),c.dmr?"DMR":c.mode===0?"FM":"Digital "+c.mode,c.dmr?c.dst+" "+(c.group?"group":"private"):"—",c.dmr?c.color+" / "+c.slot:"—"])tr.append(el("td",x));$("channelRows").append(tr);}
}
async function reading(fn){if(!ident?.verified||busy)return;stop();busy=true;renderStatus();const g=gen,l=live;try{await fn(l,g);}catch(e){if(g===gen){$("backupProgress").textContent=e.message;record("Read failed: "+e.message,"warning");notice(e.message,"warn");}}finally{if(g===gen){busy=false;renderStatus();schedule(g);}}}
$("readZones").addEventListener("click",()=>void reading(async(l,g)=>{const z=await C.zones(l);if(g!==gen)return;zoneList=z;channelList=[];renderChannels();record("Read "+z.length+" zone(s)");}));
$("readChannels").addEventListener("click",()=>void reading(async(l,g)=>{let z=zoneList.find(x=>x.index===Number($("zoneSelect").value));if(!z)return;let rows=await C.channels(l,z.index,z.count,(a,b)=>{$("backupProgress").textContent="Read "+a+" / "+b+" channel records";});if(g!==gen)return;channelList=rows;renderChannels();record("Read "+rows.length+" channels");}));
$("exportChannels").addEventListener("click",()=>{let keys=["name","rx","tx","mode","dst","group","color","slot","skip"];download("homestead-channels-"+slug()+".csv",[keys.join(","),...channelList.map(x=>keys.map(k=>csv(x[k])).join(","))].join("\r\n"),"text/csv");});
$("backupChannels").addEventListener("click",()=>{if(!window.confirm((demo?"Simulate reading":"Read and download")+" the 192 KiB user-channel area? No radio writes."))return;void reading(async(l,g)=>{const data=await C.channelBackup(l,(a,b)=>{$("backupProgress").textContent="Verified sector "+a+" / "+b;});if(g!==gen)return;download((demo?"demo-":"")+"homestead-channel-area-"+slug()+".bin",data,"application/octet-stream");$("backupProgress").textContent="48/48 sectors verified. Backup downloaded.";record("Verified channel-area backup exported");});});
function renderDesk(){$("persist").disabled=demo;$("persist").checked=!demo&&persist;$("sound").checked=desk.sound;$("showpos").checked=desk.showpos;renderBook();renderChannels();renderTemplates();renderJobs();renderChecks();renderEvents();renderMessages();renderFleet();renderStatus();GF.changeContext();if(typeof ANALYTICS!=="undefined")ANALYTICS.changeContext();}
// Strictly local demo implements the same wire response formats. Synthetic IDs and coordinates only.
function demoLink(){
  let geoRev=0,geoOwner=0,geoData=Uint8Array.of(1,0,0,0),seq=3,rows=[{src:100003,dst:100001,group:false,mine:false,unread:true,state:0,at:600,text:"South pasture fence checked."},{src:100002,dst:100001,group:false,mine:false,unread:true,state:0,at:598,text:"Water tank is full."},{src:100001,dst:100,group:true,mine:true,unread:false,state:2,at:590,text:"Morning crew check-in"}];
  const contacts=[{id:100,group:true,name:"Ranch Crew"},{id:100002,group:false,name:"Barn"},{id:100003,group:false,name:"Pasture"},{id:100004,group:false,name:"Workshop"}];
  const u=new TextEncoder(),view=b=>new DataView(b.buffer),put=(b,i,v)=>view(b).setUint32(i,v,true);
  function x(){let b=new Uint8Array(40);b.set(u.encode("HDB1"));put(b,4,100001);put(b,8,438000000);put(b,12,438000000);put(b,16,100);put(b,20,seq);b[32]=1;b[33]=1;b[34]=8;b[35]=1;b[36]=1;return b;}
  return {onError:()=>{},async open(){},async close(){},async request(cmd,p=new Uint8Array()){
    C.frame(cmd,p);
    if(cmd==="I"){let b=new Uint8Array(40);b.set(u.encode("WAVEX DM-32 1.8-homestea"));b[24]=72;b[25]=8;return b;}
    if(cmd==="S"){let b=new Uint8Array(64);put(b,0,438000000);b[4]=1;b[6]=8;view(b).setInt16(7,-77,true);put(b,13,100);b.set(u.encode("Ranch Crew"),17);view(b).setUint16(40,7900,true);b[42]=85;b[43]=1;view(b).setInt32(45,3500000,true);view(b).setInt32(49,-10000000,true);put(b,55,438000000);b[59]=seq&255;return b;}
    if(cmd==="s")return x();
    if(cmd==="q")return GeoSyncCore.makeSnapshot(100001,geoOwner,geoRev,1,geoData);
    if(cmd==="j"){let a=GeoSyncCore.parsePacket(p),b=new Uint8Array(5);if(a.id===100001&&a.rev===geoRev){if(!GeoSyncCore.equal(a.data,geoData)||!geoOwner){geoRev++;geoData=a.data;geoOwner=a.id;}b[0]=1;}else b[0]=4;put(b,1,geoRev);return b;}
    if(cmd==="t"){let v=view(p),d=v.getUint32(0,true),g=!!p[16];rows.unshift({src:100001,dst:d,group:g,mine:true,unread:false,state:2,at:605,text:new TextDecoder().decode(p.subarray(19))});rows=rows.slice(0,32);seq++;let b=new Uint8Array(5);b[0]=1;put(b,1,seq);return b;}
    if(cmd==="m"){let first=p[0],r=rows.slice(first,first+10),b=new Uint8Array(8+80*r.length);put(b,0,seq);b[4]=rows.length;b[5]=first;b[6]=r.length;for(let i=0;i<r.length;i++){let q=r[i],o=8+80*i;put(b,o,q.src);put(b,o+4,q.dst);b[o+8]=+q.group;b[o+9]=+q.mine;b[o+10]=+q.unread;b[o+11]=q.state;view(b).setUint16(o+12,q.at,true);b.set(u.encode(q.text),o+16);}return b;}
    if(cmd==="a"){let r=contacts.slice(p[0],p[0]+25),b=new Uint8Array(4+20*r.length);b[0]=contacts.length;b[1]=p[0];b[2]=r.length;r.forEach((q,i)=>{let o=4+20*i;put(b,o,q.id);b[o+4]=+q.group;b.set(u.encode(q.name),o+5);});return b;}
    if(cmd==="k"){let b=new Uint8Array(25);b[0]=1;b[1]=p[0];b[2]=1;b[3]=3;b[4]=3;view(b).setUint16(5,2,true);b.set(u.encode("Ranch"),7);return b;}
    if(cmd==="c"){let b=new Uint8Array(84);b[0]=p[0];b[1]=p[1];b[2]=p[2];b[3]=2;for(let i=0;i<2;i++){let off=4+40*i;b.set(u.encode(i?"Barn":"Crew"),off);put(b,off+14,438000000);put(b,off+18,438000000);b[off+26]=2;b[off+27]=1;b[off+28]=8;put(b,off+30,100+i);}return b;}
    if(cmd==="h"){let b=new Uint8Array(194);b[1]=48;let crc=C.crc32(new Uint8Array(4096));for(let i=0;i<48;i++)put(b,2+4*i,crc);return b;}
    if(cmd==="L")return new Uint8Array(1024);
    if(cmd==="l"){
      const demoCalls=[
        {id:3,src:100002,dst:100,hz:438000000,startMs:860000,durDs:42,flags:0x17,cc:8},
        {id:2,src:100003,dst:100001,hz:438000000,startMs:620000,durDs:65,flags:0x15,cc:8},
        {id:1,src:0,dst:0,hz:146820000,startMs:300000,durDs:31,flags:0x00,cc:0}
      ];
      const off=p[0]||0, slice=demoCalls.slice(off,off+16), b=new Uint8Array(16+24*slice.length);
      b.set(u.encode("HDL1"));put(b,4,demoCalls.length);put(b,8,900000);b[12]=demoCalls.length;b[13]=off;b[14]=slice.length;
      slice.forEach((c,i)=>{const o=16+24*i;put(b,o,c.id);put(b,o+4,c.src);put(b,o+8,c.dst);put(b,o+12,c.hz);put(b,o+16,c.startMs);view(b).setUint16(o+20,c.durDs,true);b[o+22]=c.flags;b[o+23]=c.cc;});
      return b;
    }
    if(cmd==="b"){let b=new Uint8Array(124);b[0]=5;for(let i=0;i<5;i++){let o=4+24*i;put(b,o,100001+i);b[o+4]=i===0?16:i===4?0:1;b[o+5]=[85,78,42,19,255][i];b[o+6]=i===0||i===4?0:256-75-i*6;b[o+7]=i===1||i===2?1:0;put(b,o+8,i===4?0xffffffff:i*30000);if(b[o+7]){view(b).setInt32(o+12,3500000+i*110,true);view(b).setInt32(o+16,-10000000+i*130,true);}}return b;}
    throw Error("Unsupported demo command");
  }};
}
$("demo").addEventListener("click",()=>{if(busy||live)return;const g=++gen;busy=true;renderStatus();void start(demoLink(),true,g);});
renderDesk();if(typeof ANALYTICS!=="undefined")ANALYTICS.changeContext();
setInterval(()=>GF.tick(),5000);
