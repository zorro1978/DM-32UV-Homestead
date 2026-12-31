// SPDX-License-Identifier: GPL-3.0-or-later
"use strict";
(function(){
const R=6371008.8, rad=Math.PI/180, MAX_VERTICES=128, MAX_ZONES=40;
const validPoint=p=>p&&typeof p.lat==="number"&&Number.isFinite(p.lat)&&Math.abs(p.lat)<=85&&typeof p.lon==="number"&&Number.isFinite(p.lon)&&Math.abs(p.lon)<=180;
const validId=id=>Number.isInteger(id)&&id>=1&&id<=16777215;
function project(p,o){return {x:(p.lon-o.lon)*rad*R*Math.cos(o.lat*rad),y:(p.lat-o.lat)*rad*R};}
function unproject(p,o){return {lat:o.lat+p.y/R/rad,lon:o.lon+p.x/R/rad/Math.cos(o.lat*rad)};}
function dist(a,b){return Math.hypot(a.x-b.x,a.y-b.y);}
function segDist(p,a,b){let dx=b.x-a.x,dy=b.y-a.y,t=Math.max(0,Math.min(1,((p.x-a.x)*dx+(p.y-a.y)*dy)/(dx*dx+dy*dy||1)));return dist(p,{x:a.x+dx*t,y:a.y+dy*t});}
function cross(a,b,c){return (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);}
function intersects(a,b,c,d){
 const s=(x)=>Math.abs(x)<1e-7?0:Math.sign(x);
 const q=[s(cross(a,b,c)),s(cross(a,b,d)),s(cross(c,d,a)),s(cross(c,d,b))];
 if(q[0]*q[1]<0&&q[2]*q[3]<0)return true;
 return (!q[0]&&segDist(c,a,b)<1e-5)||(!q[1]&&segDist(d,a,b)<1e-5)||(!q[2]&&segDist(a,c,d)<1e-5)||(!q[3]&&segDist(b,c,d)<1e-5);
}
function polygon(points){
 if(!Array.isArray(points)||points.length<3||points.length>MAX_VERTICES||!points.every(validPoint))throw Error("Use 3–128 valid latitude, longitude vertices (latitude ±85°).");
 const o=points[0],p=points.map(q=>project(q,o));let area=0;
 if(points.some(q=>Math.abs(q.lat-o.lat)>1||Math.abs(q.lon-o.lon)>1)||p.some(q=>dist(q,{x:0,y:0})>50000))throw Error("Use a local ranch-scale polygon (within 50 km; no dateline crossing).");
 for(let i=0;i<p.length;i++){
   let a=p[i],b=p[(i+1)%p.length];if(dist(a,b)<1)throw Error("Vertices must be at least 1 m apart.");
   const c=p[(i+2)%p.length];
   if(Math.abs(cross(a,b,c))<1e-7&&(a.x-b.x)*(c.x-b.x)+(a.y-b.y)*(c.y-b.y)>0)throw Error("Boundary doubles back on itself.");
   area+=a.x*b.y-b.x*a.y;
   for(let j=i+1;j<p.length;j++){if(j===i+1||(i===0&&j===p.length-1))continue;if(intersects(a,b,p[j],p[(j+1)%p.length]))throw Error("Boundary crosses or touches itself.");}
 }
 if(Math.abs(area)<20)throw Error("Zone area must be at least 10 m².");
 return {points:points.map(q=>({lat:q.lat,lon:q.lon})),area:Math.abs(area)/2};
}
function circle(center,radius){if(!validPoint(center)||!Number.isFinite(radius)||radius<10||radius>20000)throw Error("Circle radius must be 10–20,000 metres.");return Array.from({length:48},(_,i)=>unproject({x:radius*Math.cos(i*Math.PI/24),y:radius*Math.sin(i*Math.PI/24)},center));}
function zone(z){if(!z||typeof z.name!=="string"||!z.name.trim()||z.name.length>60||typeof z.key!=="string"||!z.key||z.key.length>80||!Array.isArray(z.ids)||z.ids.length>32||!z.ids.every(validId)||!Number.isFinite(z.margin)||z.margin<5||z.margin>100||!["both","enter","exit"].includes(z.alert))throw Error("Invalid zone or assignment.");const p=polygon(z.points);return {key:z.key,name:z.name.trim(),points:p.points,area:p.area,ids:[...new Set(z.ids)],margin:z.margin,alert:z.alert};}
function classify(z,p){
 if(!validPoint(p))return "unknown";
 let o=z.points[0];if(Math.abs(p.lon-o.lon)>180)return "unknown"; // unsupported dateline crossing
 let q=project(p,o),v=z.points.map(x=>project(x,o)),within=false,near=Infinity;
 for(let i=0,j=v.length-1;i<v.length;j=i++){let a=v[j],b=v[i];near=Math.min(near,segDist(q,a,b));if((a.y>q.y)!=(b.y>q.y)&&q.x<(b.x-a.x)*(q.y-a.y)/(b.y-a.y)+a.x)within=!within;}
 return near<=z.margin?"boundary":within?"inside":"outside";
}
function parsePoints(text){if(typeof text!=="string"||text.length>16000)throw Error("Coordinate list too long.");return text.trim().split(/\r?\n/).filter(s=>s.trim()).map(s=>{let t=s.trim().split(/\s*,\s*|\s+/);if(t.length!==2||t.some(x=>!/^[-+]?(?:\d+(?:\.\d*)?|\.\d+)$/.test(x)))throw Error("Use one latitude, longitude pair per line.");return {lat:Number(t[0]),lon:Number(t[1])};});}
function geoJSON(zones){return {type:"FeatureCollection",features:zones.map(z=>({type:"Feature",properties:{name:z.name},geometry:{type:"Polygon",coordinates:[[...z.points,z.points[0]].map(p=>[p.lon,p.lat])]}}))};}
function importGeoJSON(doc){if(!doc||doc.type!=="FeatureCollection"||!Array.isArray(doc.features)||doc.features.length>MAX_ZONES)throw Error("Import a GeoJSON FeatureCollection of up to 40 simple polygons.");
 return doc.features.map((f,i)=>{if(f?.geometry?.type!=="Polygon"||f.geometry.coordinates?.length!==1)throw Error("Only simple polygons without holes are supported.");let ring=f.geometry.coordinates[0];if(!Array.isArray(ring)||ring.length<4||ring.length>MAX_VERTICES+1||ring.some(v=>!Array.isArray(v)||v.length!==2))throw Error("Invalid polygon coordinates.");
 let a=ring[0],b=ring.at(-1);if(a[0]!==b[0]||a[1]!==b[1])throw Error("Polygon ring must be closed.");
 let name=typeof f.properties?.name==="string"?f.properties.name.trim().slice(0,60):"";return {name:name||"Imported zone "+(i+1),points:polygon(ring.slice(0,-1).map(p=>({lon:p[0],lat:p[1]}))).points};});
}
// All times refer to PC observations, not GPS generation. Cached duplicates are
// never a new observation. On disconnect, missing point, gap, or zone edit,
// establish a new baseline; do not claim a crossing across an unknown interval.
class Observer{
 constructor(){this.rows=new Map();this.states=new Map();}
 reset(){this.rows.clear();this.states.clear();}
 resetZone(key){for(let k of this.states.keys())if(k.startsWith(key+"|"))this.states.delete(k);}
 observe(zones,reports,t,active,simulation=false,maxAge=120000){
   const ids=new Set(zones.flatMap(z=>z.ids));const unique=new Map(),events=[],results=[];
   if(!active){this.reset();return {events,results:zones.flatMap(z=>z.ids.map(id=>({zone:z.key,id,state:"unknown",age:null,point:null})))};}
   for(let r of reports){if(ids.has(r.id)&&!r.own&&validPoint(r.pos)){if(unique.has(r.id))unique.set(r.id,null);else unique.set(r.id,r.pos);}}
   for(const id of this.rows.keys())if(!ids.has(id)||!unique.get(id))this.rows.delete(id);
   for(const [id,p] of unique){if(!p)continue;let prev=this.rows.get(id);if(!prev||prev.point.lat!==p.lat||prev.point.lon!==p.lon)this.rows.set(id,{point:{...p},changed:t,initial:!prev,serial:(prev?.serial||0)+1});}
   const keep=new Set();
   for(const z of zones)for(const id of z.ids){
     let key=z.key+"|"+id;keep.add(key);let sample=this.rows.get(id),old=this.states.get(key);
     if(!sample){this.states.delete(key);results.push({zone:z.key,id,state:"unknown",age:null,point:null});continue;}
     let age=t-sample.changed,label=classify(z,sample.point);
     if(age<0||age>maxAge){this.states.delete(key);results.push({zone:z.key,id,state:"stale",age,point:sample.point,reported:label});continue;}
     if(!old||old.last!==sample.serial){
       // Require a newly changed coordinate on the same connected session and
       // a previously established stable side. Boundary band suppresses jitter.
       let stable=old?.stable;
       if(label==="inside"||label==="outside"){
         if(stable&&stable!==label&&!sample.initial&&t-old.at<=maxAge&&t>=old.at){
           let kind=label==="inside"?"enter":"exit";
           if(z.alert==="both"||z.alert===kind)events.push({zone:z.key,name:z.name,id,kind,at:t,simulation});
         }
         stable=label;
       }
       this.states.set(key,{last:sample.serial,stable,at:sample.changed});
     }
     results.push({zone:z.key,id,state:label,age,point:sample.point,initial:sample.initial});
   }
   for(const key of this.states.keys())if(!keep.has(key))this.states.delete(key);
   return {events,results};
 }
}
const api={validPoint,validId,project,unproject,polygon,circle,zone,classify,parsePoints,geoJSON,importGeoJSON,Observer,MAX_ZONES,MAX_VERTICES};
if(typeof module!=="undefined"&&module.exports)module.exports=api;else globalThis.GeofenceCore=api;
})();
