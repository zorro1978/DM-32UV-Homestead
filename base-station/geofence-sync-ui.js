// SPDX-License-Identifier: GPL-3.0-or-later
"use strict";
const GS=(()=>{
const q=id=>document.getElementById(id),W=GeoSyncCore;
let cached=null,epoch=-1;
function text(s){q("gsResult").textContent=s;}
function render(){
 if(epoch!==gen){cached=null;epoch=gen;}
 const supported=!!ident?.geofence&&!!live&&!failed;
 q("gsInspect").disabled=!supported||busy;q("gsPush").disabled=!supported||busy||!cached?.ready;q("gsClear").disabled=!supported||busy||!cached?.ready;
 q("gsMode").textContent=demo?"Demo · no physical writes":!ident?"Connect a radio to check PC geofences":supported?"PC geofences detected":"PC geofences are not supported by this firmware";
 if(!cached){q("gsCurrent").textContent=demo?"Demo: assign a zone to radio 100001, then inspect and push.":"Inspect the connected radio before pushing.";return;}
 const assigned=GF.zones().filter(z=>z.ids.includes(cached.id));
 q("gsCurrent").textContent="Connected DMR ID "+cached.id+" · stored owner "+(cached.owner||"none")+" · revision "+cached.rev+" · "+cached.zones.length+" stored / "+assigned.length+" assigned · "+(cached.ready?"storage ready":"storage locked")+" · "+(cached.paused?"paused":"not paused")+(cached.zones.length?" · "+cached.zones.map(z=>z.label).join(", "):"");
}
async function inspect(){
 if(!ident?.geofence||busy||!live)return;
 const g=gen,l=live;stop();busy=true;renderStatus();try{
  const id=await C.probeCapabilities(l,C.identity(await l.request("I"))),r=W.snapshot(await l.request("q"));
  if(g!==gen)return;if(!id.geofence)throw Error("Connected radio does not support PC geofences.");
  cached=r;epoch=g;text("Inspected radio "+r.id+". "+(r.ready?"Storage available.":"Storage blocked, no writes permitted."));
 }catch(e){if(g===gen){cached=null;text(e.message);await lose(e);}}
 finally{if(g===gen){busy=false;renderStatus();schedule(g);}}
}
async function push(clear=false){
 if(!ident?.geofence||busy||!cached?.ready||!live)return;
 const g=gen,l=live,prior=cached;let plan;
 try{plan=W.pack(GF.zones(),prior.id,clear);}catch(e){text(e.message);return;}
 const labels=plan.names.map(n=>n.original===n.label?n.label:n.original+" → "+n.label).join(", ");
 if(!confirm((demo?"SIMULATE ":"")+ (clear?"Clear active zones":"Replace handheld zones")+" for radio "+prior.id+"?\nStored: "+prior.zones.map(z=>z.label).join(", ")+"\nNew: "+(labels||"none")+"\nOnly PC-geofence records are changed, not codeplug/settings. Geometry rounded to 1e-5 degree (GPS resolution)."+(clear?" Prior recovery copy may retain old geometry.":"")))return;
 stop();busy=true;renderStatus();let attempted=false;
 try{
  const info=await C.probeCapabilities(l,C.identity(await l.request("I"))),s=C.status(await l.request("S")),x=C.extStatus(await l.request("s")),fresh=W.snapshot(await l.request("q"));
  if(g!==gen)return;
  if(!info.geofence||fresh.id!==prior.id||x.own!==prior.id||fresh.rev!==prior.rev||fresh.owner!==prior.owner||!W.equal(fresh.data,prior.data)||!fresh.ready){cached=fresh;text("Radio or stored zones changed. Nothing written; inspect again.");return;}
  if(!C.extCanSend(s,x,info)||s.battery<20||s.battery>100){text("Radio must be idle in DMR mode with at least 20% battery. Nothing written.");return;}
  attempted=true;
  const ack=W.ack(await l.request("j",W.packet(prior.id,prior.rev,plan.data)));if(g!==gen)return;
  if(ack.code===5)throw Error("Radio could not verify storage. Outcome uncertain; inspect after reconnect.");
  if(ack.code!==1){text("Radio refused zone write ("+ack.code+"). No retry. Inspect again.");cached=null;return;}
  const after=W.snapshot(await l.request("q"));if(g!==gen)return;
  if(after.id!==prior.id||after.owner!==prior.id||after.rev!==ack.rev||!W.equal(after.data,plan.data)||!after.ready)throw Error("Radio read-back mismatch. Outcome uncertain.");
  cached=after;epoch=g;
  text((demo?"Demo only: ":"")+"Verified read-back: "+after.zones.length+" active zones on radio "+after.id+", revision "+after.rev+".");
  record((demo?"Demo ":"")+"Handheld geofences verified for radio "+after.id+" ("+after.zones.length+" zones)","geo-sync");
 }catch(e){if(g===gen){cached=null;text((attempted?"Write outcome uncertain. No automatic retry. ":"Nothing written. ")+e.message);await lose(e);}}
 finally{if(g===gen){busy=false;renderStatus();schedule(g);}}
}
q("gsInspect").onclick=()=>void inspect();q("gsPush").onclick=()=>void push(false);q("gsClear").onclick=()=>void push(true);
return {render};
})();
