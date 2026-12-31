// SPDX-License-Identifier: GPL-3.0-or-later
"use strict";
const GF=(()=>{
const G=GeofenceCore,q=id=>document.getElementById(id);
let observed=new G.Observer(),result={events:[],results:[]},editing=null,origin=null,span=1200,mode="polygon",demoMoved=false,context=null,mapTransform=null,overlay=null,demoOverride=null,initialFit=false,lastZones="",lastEvents="";
const pointText=p=>p.map(v=>v.lat.toFixed(6)+", "+v.lon.toFixed(6)).join("\n");
const newKey=()=>crypto.randomUUID?.()||Date.now()+"-"+Math.random().toString(36).slice(2);
function getZones(){
 if(!Array.isArray(desk.geofences))desk.geofences=[];
 return desk.geofences.slice(0,G.MAX_ZONES).flatMap(z=>{try{return [G.zone(z)];}catch{return [];}});
}
function msg(t){q("gfMessage").textContent=t;}
function showDraft(points){q("gfPoints").value=pointText(points);draw();}
function draft(){try{return G.parsePoints(q("gfPoints").value);}catch{return [];}}
function resetEditor(){editing=null;q("gfName").value="";q("gfIds").value="";q("gfMargin").value="15";q("gfAlert").value="both";q("gfConsent").checked=false;q("gfPoints").value="";q("gfSave").textContent="Save zone";mode="polygon";q("gfDraw").textContent="Click map to add vertices";draw();}
function getIDs(){const s=q("gfIds").value.trim();if(!s)return [];let ids=s.split(/[\s,;]+/).map(v=>/^\d{1,8}$/.test(v)?Number(v):NaN);if(ids.some(id=>!G.validId(id)))throw Error("Enter valid individual DMR IDs separated by commas.");return [...new Set(ids)];}
function setOrigin(p,s){if(!G.validPoint(p))throw Error("Enter valid map centre coordinates (latitude ±85°).");origin={lat:p.lat,lon:p.lon};span=Math.max(50,Math.min(50000,s||span));q("gfLat").value=origin.lat.toFixed(6);q("gfLon").value=origin.lon.toFixed(6);q("gfSpan").value=Math.round(span);draw();}
function fit(){
 let z=getZones(),points=[...z.flatMap(x=>x.points),...result.results.filter(x=>x.point).map(x=>x.point),...draft(),...(overlay?[overlay.nw,overlay.se]:[])].filter(G.validPoint);
 if(!points.length&&current?.gps&&G.validPoint(current))points=[{lat:current.lat,lon:current.lon}];
 if(!points.length){msg("Enter a map centre or import local GeoJSON. No real location is assumed.");return;}
 let lo=Math.min(...points.map(p=>p.lon)),hi=Math.max(...points.map(p=>p.lon)),la=Math.min(...points.map(p=>p.lat)),ha=Math.max(...points.map(p=>p.lat));
 if(hi-lo>1||ha-la>1){msg("Zones span too wide an area. Centre on one local site.");return;}
 let o={lat:(la+ha)/2,lon:(lo+hi)/2},c=q("gfMap"),ratio=c.width/c.height;
 let radius=Math.max(100,...points.map(p=>{let t=G.project(p,o);return Math.max(Math.abs(t.x)*2,Math.abs(t.y)*2*ratio);}));
 setOrigin(o,Math.min(50000,radius*1.25));
}
function draw(){
 const c=q("gfMap"),ctx=c.getContext("2d"),w=c.width,h=c.height;ctx.clearRect(0,0,w,h);ctx.fillStyle="#101b14";ctx.fillRect(0,0,w,h);
 ctx.font="15px system-ui";ctx.fillStyle="#a8b9ac";
 if(!origin){mapTransform=null;ctx.fillText("Set a map centre, import a boundary or try Demo",24,40);return;}
 const px=p=>{let t=G.project(p,origin);return [w/2+t.x*w/span,h/2-t.y*w/span];};
 if(overlay){let a=px(overlay.nw),b=px(overlay.se);if(b[0]>0&&a[0]<w&&b[1]>0&&a[1]<h){ctx.globalAlpha=.72;ctx.drawImage(overlay.image,a[0],a[1],b[0]-a[0],b[1]-a[1]);ctx.globalAlpha=1;}}
 if(typeof ANALYTICS!=="undefined")ANALYTICS.drawCoverageOverlay(ctx,w,h,origin,span,px);
 const xy=(x,y)=>G.unproject({x:(x-w/2)*span/w,y:(h/2-y)*span/w},origin);
 const step=Math.pow(10,Math.floor(Math.log10(span/5))),spacing=step*w/span;
 ctx.strokeStyle="#2b4232";ctx.lineWidth=1;
 for(let x=w/2%spacing;x<w;x+=spacing){ctx.beginPath();ctx.moveTo(x,0);ctx.lineTo(x,h);ctx.stroke();}
 for(let y=h/2%spacing;y<h;y+=spacing){ctx.beginPath();ctx.moveTo(0,y);ctx.lineTo(w,y);ctx.stroke();}
 const shape=(p,stroke,fill,close)=>{let pts=p.filter(G.validPoint).map(px);if(!pts.length)return;ctx.beginPath();ctx.moveTo(...pts[0]);for(let v of pts.slice(1))ctx.lineTo(...v);if(close)ctx.closePath();if(fill){ctx.fillStyle=fill;ctx.fill();}ctx.strokeStyle=stroke;ctx.lineWidth=3;ctx.stroke();};
 const label=(text,p,color)=>{let [x,y]=px(p);if(x<0||x>w||y<0||y>h)return;ctx.fillStyle=color;ctx.fillText(text,Math.max(4,Math.min(w-180,x+10)),Math.max(20,y-10));};
 for(let z of getZones()){shape(z.points,"#9edb77","#9edb7720",true);label(z.name,z.points[0],"#c9e9ae");}
 let d=draft();shape(d,"#ffca79",d.length>=3?"#ffca791a":null,d.length>=3);ctx.fillStyle="#ffca79";for(let p of d.filter(G.validPoint)){let [x,y]=px(p);ctx.beginPath();ctx.arc(x,y,4,0,2*Math.PI);ctx.fill();}
 let by=new Map();for(let r of result.results)if(r.point){let arr=by.get(r.id)||[];arr.push(r);by.set(r.id,arr);}
 for(let [id,rs] of by){let r=rs[0],color=rs.some(x=>x.state==="stale"||x.state==="unknown")?"#9aa9a0":rs.some(x=>x.state==="outside")?"#ffd18a":rs.some(x=>x.state==="boundary")?"#e9cd8f":"#b8ed87",[x,y]=px(r.point);if(x<0||x>w||y<0||y>h)continue;ctx.fillStyle=color;ctx.beginPath();ctx.arc(x,y,7,0,Math.PI*2);ctx.fill();label("R "+id,r.point,color);}
 ctx.fillStyle="#b8c8b9";ctx.fillText("N ↑  ·  "+(overlay?"Local reference image":"Offline coordinate grid (no imagery)")+"",14,21);ctx.fillText(Math.round(step)+" m grid · approx. "+Math.round(span)+" m across",14,h-15);
 ctx.strokeStyle="#d5e8cc";ctx.beginPath();ctx.moveTo(w-20-spacing,h-20);ctx.lineTo(w-20,h-20);ctx.stroke();
 mapTransform={xy};
}
function render(){
 const zones=getZones(),list=q("gfZones"),statuses=q("gfStatus"),events=q("gfEvents");
 const zoneSignature=JSON.stringify(zones),eventSignature=JSON.stringify(desk.geofenceEvents||[]);
 statuses.replaceChildren();q("gfMode").textContent=demo?"SIMULATION":ident?.extended?"Passive fleet positions":"Offline planning";
 if(zoneSignature!==lastZones){lastZones=zoneSignature;list.replaceChildren();
 
 if(!zones.length)list.append(el("p","No boundaries yet. Draw a polygon or import GeoJSON.","empty"));
 for(let z of zones){
  let item=el("div",undefined,"gfitem");item.append(el("strong",z.name),el("small",(z.area/10000).toFixed(2)+" ha · "+(z.area/4046.8564224).toFixed(2)+" acres · "+z.ids.length+" assigned · "+z.margin+" m edge buffer","muted"));
  let row=el("div",undefined,"row");row.append(btn("Edit",()=>{editing=z.key;q("gfName").value=z.name;q("gfIds").value=z.ids.join(", ");q("gfMargin").value=z.margin;q("gfAlert").value=z.alert;q("gfConsent").checked=false;showDraft(z.points);q("gfSave").textContent="Update zone";}),btn("Centre",()=>{let o=z.points[0];let m=Math.max(100,...z.points.map(p=>Math.hypot(...Object.values(G.project(p,o)))*2));setOrigin(o,m*1.6);}),btn("Delete",()=>{if(!confirm("Delete this local boundary?"))return;desk.geofences=getZones().filter(x=>x.key!==z.key);observed.resetZone(z.key);if(editing===z.key)resetEditor();save();tick();}));item.append(row);list.append(item);
 }
 }
 if(!result.results.length)statuses.append(el("p","Assign participating radios to a zone to see advisory status.","muted"));
 for(let r of result.results){let z=zones.find(x=>x.key===r.zone);if(!z)continue;
  let item=el("div",undefined,"gfitem"),state=r.state==="boundary"?"EDGE BUFFER":r.state==="stale"?"NO RECENT COORDINATE CHANGE":r.state==="unknown"?"NO USABLE REPORT":r.state.toUpperCase()+" · LAST REPORTED";
  item.append(el("strong",z.name+" · Radio "+r.id),el("span",state,r.state==="inside"?"gfok":r.state==="outside"?"warn":"muted"),el("small",r.age===null?"Not available":(r.initial?"Initial cache observed ":"Coordinate last changed on PC ")+Math.max(0,Math.floor(r.age/1000))+"s ago · GPS fix age unknown","muted"));statuses.append(item);
 }
 if(eventSignature!==lastEvents){lastEvents=eventSignature;events.replaceChildren();
 for(let e of (desk.geofenceEvents||[]).slice(0,70)){let r=el("div",undefined,"gfitem");r.append(el("strong",(e.simulation?"DEMO · ":"")+e.name+" · R "+e.id+" · "+e.kind.toUpperCase()),el("small",new Date(e.at).toLocaleString()+" · observed position change, not confirmed crossing","muted"));events.append(r);}
 if(!events.children.length)events.append(el("p","No observed changes yet.","muted"));
 }
 q("gfMove").disabled=!demo;q("gfSound").checked=!!desk.geofenceSound;GS.render();
 draw();
}
function tick(){
 const zones=getZones(),active=!!ident?.extended&&!!live&&!failed&&(demo||Date.now()-lastFleet<=30000);
 let reports=demo&&demoOverride?fleet.map(f=>f.id===100002?{...f,pos:demoOverride}:f):fleet;
 const t=Date.now();result=observed.observe(zones,reports,t,active,demo);
 if(result.events.length){
   desk.geofenceEvents=[...result.events.slice().reverse(),...(desk.geofenceEvents||[])].slice(0,250);
   let e=result.events[0];q("gfAlertBanner").textContent=(demo?"DEMO · ":"")+e.name+" · Radio "+e.id+" · reported "+(e.kind==="enter"?"inside":"outside")+"; actual location age unknown.";
   q("gfAlertBanner").hidden=false;q("gfDismiss").hidden=false;
   if(!demo&&desk.geofenceSound&&audioCtx?.state==="running"){try{const o=audioCtx.createOscillator(),g=audioCtx.createGain();o.frequency.value=520;g.gain.value=.05;g.gain.exponentialRampToValueAtTime(.001,audioCtx.currentTime+.4);o.connect(g).connect(audioCtx.destination);o.start();o.stop(audioCtx.currentTime+.45);}catch{}}
   save();record((demo?"Demo ":"")+"Geofence: "+result.events.map(e=>e.name+" / Radio "+e.id+" "+e.kind+" (observed report)").join("; "),"geo");
 }
 q("gfCount").textContent=desk.geofenceEvents?.length?" ("+desk.geofenceEvents.length+")":"";if(selected==="geofences")render();
}
function changeContext(){
 if(context===desk)return;
 context=desk;lastZones="";lastEvents="";msg("");if(!Array.isArray(desk.geofenceEvents))desk.geofenceEvents=[];desk.geofenceEvents=desk.geofenceEvents.filter(e=>e&&typeof e.name==="string"&&G.validId(e.id)&&["enter","exit"].includes(e.kind)&&Number.isFinite(e.at)).slice(0,250);desk.geofenceSound=desk.geofenceSound===true;observed.reset();result={events:[],results:[]};origin=null;overlay=null;span=1200;demoMoved=false;demoOverride=null;initialFit=false;
 q("gfLat").value="";q("gfLon").value="";q("gfImage").closest("details").open=false;for(let id of ["gfNorth","gfSouth","gfWest","gfEast","gfImage"])q(id).value="";q("gfSpan").value="1200";q("gfAlertBanner").hidden=true;q("gfDismiss").hidden=true;q("gfCount").textContent="";
 resetEditor();
 if(demo&&!desk.geofences?.length){let o={lat:35.0011,lon:-99.9987};desk.geofences=[G.zone({key:"demo-pasture",name:"Demo north pasture",points:[{x:-90,y:-90},{x:90,y:-90},{x:90,y:90},{x:-90,y:90}].map(p=>G.unproject(p,o)),ids:[100002],margin:15,alert:"both"})];setOrigin(o,900);}
 tick();
}
function open(){changeContext();tick();if(!initialFit&&!origin){initialFit=true;fit();}render();}
q("gfCentre").onclick=()=>{try{let a=q("gfLat").value.trim(),b=q("gfLon").value.trim(),s=Number(q("gfSpan").value);if(!a||!b||!Number.isFinite(s)||s<50||s>50000)throw Error("Enter latitude, longitude and 50–50,000 m width.");setOrigin({lat:Number(a),lon:Number(b)},s);msg("Map centred.");}catch(e){msg(e.message);}};
q("gfFit").onclick=fit;q("gfZoomIn").onclick=()=>origin&&setOrigin(origin,span/1.6);q("gfZoomOut").onclick=()=>origin&&setOrigin(origin,span*1.6);
q("gfPanN").onclick=()=>origin&&setOrigin(G.unproject({x:0,y:span/4},origin),span);q("gfPanS").onclick=()=>origin&&setOrigin(G.unproject({x:0,y:-span/4},origin),span);q("gfPanW").onclick=()=>origin&&setOrigin(G.unproject({x:-span/4,y:0},origin),span);q("gfPanE").onclick=()=>origin&&setOrigin(G.unproject({x:span/4,y:0},origin),span);
q("gfMap").onclick=e=>{if(!origin||!mapTransform)return;let c=q("gfMap"),r=c.getBoundingClientRect(),p=mapTransform.xy((e.clientX-r.left)*c.width/r.width,(e.clientY-r.top)*c.height/r.height);if(!G.validPoint(p))return;
 if(mode==="circle"){try{showDraft(G.circle(p,Number(q("gfRadius").value)));msg("Circle added. Name and save the zone.");}catch(e){msg(e.message);}return;}
 let d=draft();if(d.length>=G.MAX_VERTICES){msg("Vertex limit reached.");return;}d.push(p);showDraft(d);};
q("gfDraw").onclick=()=>{mode="polygon";msg("Click map to add vertices; close automatically on Save.");};
q("gfCircle").onclick=()=>{mode="circle";msg("Click the map to place circle centre.");};
q("gfUndo").onclick=()=>showDraft(draft().slice(0,-1));q("gfNew").onclick=()=>{resetEditor();msg("New boundary.");};q("gfPoints").oninput=draw;
q("gfSave").onclick=()=>{try{
 let zones=getZones(),ids=getIDs();if(ids.length&&!q("gfConsent").checked)throw Error("Confirm these radios are participating and authorized before assigning.");
 if(!editing&&zones.length>=G.MAX_ZONES)throw Error("Maximum 40 zones.");
 const z=G.zone({key:editing||newKey(),name:q("gfName").value.trim(),points:G.parsePoints(q("gfPoints").value),ids,margin:Number(q("gfMargin").value),alert:q("gfAlert").value});
 desk.geofences=[...zones.filter(x=>x.key!==z.key),z];observed.resetZone(z.key);save();resetEditor();tick();if(!origin)fit();msg("Zone saved locally. Initial report establishes baseline only.");
 }catch(e){msg(e.message);}};
q("gfExport").onclick=()=>download("homestead-zones-"+slug()+".geojson",JSON.stringify(G.geoJSON(getZones()),null,2),"application/geo+json");
q("gfImport").onchange=async()=>{let f=q("gfImport").files[0],target=desk;if(!f)return;try{if(f.size>1000000)throw Error("GeoJSON import limit is 1 MB.");let z=G.importGeoJSON(JSON.parse(await f.text()));if(target!==desk)throw Error("Desk changed during import.");let zones=getZones();if(zones.length+z.length>G.MAX_ZONES)throw Error("Maximum 40 zones.");desk.geofences=[...zones,...z.map(v=>G.zone({...v,key:newKey(),margin:15,alert:"both",ids:[]}))];save();tick();fit();msg("Imported "+z.length+" boundaries. No radio assignments imported.");}catch(e){msg(e.message);}finally{q("gfImport").value="";}};
q("gfImage").onchange=async()=>{let f=q("gfImage").files[0],target=desk;if(!f)return;let url;
 try{if(!["image/png","image/jpeg"].includes(f.type)||f.size>10000000)throw Error("Select a PNG or JPEG under 10 MB.");
 let values=["gfNorth","gfSouth","gfWest","gfEast"].map(id=>q(id).value.trim());if(values.some(x=>!x))throw Error("Enter all four known image bounds before loading.");let [n,s,w,e]=values.map(Number),nw={lat:n,lon:w},se={lat:s,lon:e};
 if(!G.validPoint(nw)||!G.validPoint(se)||n<=s||e<=w||n-s>1||e-w>1||Math.hypot(...Object.values(G.project(se,nw)))>50000)throw Error("Use valid north-up local bounds within 50 km (no dateline crossing).");
 url=URL.createObjectURL(f);let image=new Image();image.src=url;await image.decode();if(target!==desk)throw Error("Desk changed during image loading.");if(image.naturalWidth>4096||image.naturalHeight>4096||!image.naturalWidth||!image.naturalHeight)throw Error("Image dimensions must be 1–4096 pixels.");overlay={image,nw,se};fit();msg("Local reference image loaded (session only).");
 }catch(e){msg(e.message);}finally{if(url)URL.revokeObjectURL(url);q("gfImage").value="";}};
q("gfClearImage").onclick=()=>{overlay=null;draw();msg("Reference image removed.");};
q("gfSound").onchange=async()=>{let target=desk;desk.geofenceSound=q("gfSound").checked;if(desk.geofenceSound&&!demo){try{audioCtx??=new AudioContext();await audioCtx.resume();}catch{target.geofenceSound=false;msg("Audio unavailable.");}}if(target===desk){save();render();}};
q("gfDismiss").onclick=()=>{q("gfAlertBanner").hidden=true;q("gfDismiss").hidden=true;};
q("gfMove").onclick=()=>{if(!demo)return;demoMoved=!demoMoved;demoOverride=demoMoved?{lat:35.004,lon:-99.995}: {lat:35.0011,lon:-99.9987};tick();msg("Demo crew position changed. No RF activity.");};
return {zones:getZones,tick,open,changeContext,reset:()=>{observed.reset();q("gfAlertBanner").hidden=true;q("gfDismiss").hidden=true;tick();},render};
})();
