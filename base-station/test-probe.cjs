const test=require("node:test"),assert=require("node:assert/strict");
const C=require("./dispatch-core.js");
global.GeoSyncCore=require("./geofence-sync-core.js");
global.CallLogCore=require("./calllog-core.js");

function idFrame(version){const a=new Uint8Array(40);a.set(Buffer.from(version).subarray(0,24));a[24]=72;a[25]=8;return a;}
function hdb1(){const b=new Uint8Array(40);b.set(Buffer.from("HDB1"));const v=new DataView(b.buffer);v.setUint32(4,100001,true);v.setUint32(8,438000000,true);v.setUint32(12,438000000,true);v.setUint32(16,100,true);b[32]=1;b[33]=1;b[34]=8;b[35]=1;b[36]=1;return b;}
function hgf1(){return GeoSyncCore.makeSnapshot(100001,0,0,1,Uint8Array.of(1,0,0,0));}
function hdl1(){const b=new Uint8Array(16);b.set(Buffer.from("HDL1"));return b;}
const refused=()=>Uint8Array.of(0);

function radio(kind){
  const sent=[];
  return {sent,closed:false,async request(cmd,p){sent.push(cmd);return this.answer(cmd);},async probe(cmd,p){sent.push(cmd);return this.answer(cmd);},
    answer(cmd){
      if(kind==="stock")return refused();
      if(kind==="base1"){if(cmd==="s")return hdb1();return refused();}
      if(kind==="geo1"){if(cmd==="s")return hdb1();if(cmd==="q")return hgf1();return refused();}
      if(kind==="h7"){if(cmd==="s")return hdb1();if(cmd==="q")return hgf1();if(cmd==="l")return hdl1();return refused();}
      if(kind==="garbage"){if(cmd==="s")return Uint8Array.of(9,9,9);return refused();}
      if(kind==="badgeo"){if(cmd==="s")return hdb1();if(cmd==="q"){const b=hgf1();b[b.length-1]^=0xff;return b;}if(cmd==="l")return Uint8Array.of(1,2);}
      if(kind==="timeout")return new Promise(()=>{});
      return refused();
    }};
}

test("identity no longer decides capabilities from the version string",()=>{
  for(const v of ["WAVEX DM-32 1.8-homestea","WAVEX DM-32 1.8-j19m-g2","WAVEX DM-32 1.8-j19l-g1","WAVEX DM-32 1.8"]){
    const i=C.identity(idFrame(v));
    assert.equal(i.extended,false);assert.equal(i.geofence,false);assert.equal(i.activityLog,false);
  }
  assert.equal(C.identity(idFrame("WAVEX DM-32 1.8-homestea")).label,"1.8-homestead7");
  assert.equal(C.identity(idFrame("WAVEX DM-32 1.8-jim"+"my19l")).verified,true);
  assert.equal(C.identity(idFrame("WAVEX DM-32 1.8")).verified,true); // stock WaveX 1.8 keeps basic messaging
  assert.equal(C.identity(idFrame("WAVEX DM-32 1.8-jim"+"my19k")).verified,false);
});

test("homestead7 (truncated name) gets extended, geofences and call log by probing",async()=>{
  const r=radio("h7");const i=await C.probeCapabilities(r,C.identity(idFrame("WAVEX DM-32 1.8-homestea")));
  assert.deepEqual([i.extended,i.geofence,i.activityLog,i.verified],[true,true,true,true]);
  assert.deepEqual(r.sent,["s","q","l"]);
});

test("private j19m-g2b and Geo1 probe results",async()=>{
  let i=await C.probeCapabilities(radio("h7"),C.identity(idFrame("WAVEX DM-32 1.8-j19m-g2")));
  assert.deepEqual([i.extended,i.geofence,i.activityLog],[true,true,true]);
  i=await C.probeCapabilities(radio("geo1"),C.identity(idFrame("WAVEX DM-32 1.8-j19l-g1")));
  assert.deepEqual([i.extended,i.geofence,i.activityLog],[true,true,false]);
  i=await C.probeCapabilities(radio("base1"),C.identity(idFrame("WAVEX DM-32 1.8-j19l-b1")));
  assert.deepEqual([i.extended,i.geofence,i.activityLog],[true,false,false]);
});

test("stock WaveX refusal: no extended features, q and l never sent",async()=>{
  const r=radio("stock");const i=await C.probeCapabilities(r,C.identity(idFrame("WAVEX DM-32 1.8")));
  assert.deepEqual([i.extended,i.geofence,i.activityLog,i.verified],[false,false,false,true]);
  assert.deepEqual(r.sent,["s"]);
});

test("garbage replies and bad CRC do not enable features",async()=>{
  let i=await C.probeCapabilities(radio("garbage"),C.identity(idFrame("WAVEX DM-32 1.8")));
  assert.equal(i.extended,false);
  i=await C.probeCapabilities(radio("badgeo"),C.identity(idFrame("WAVEX DM-32 1.8-homestea")));
  assert.deepEqual([i.extended,i.geofence,i.activityLog],[true,false,false]);
});

test("probe timeout leaves capabilities off and does not hang",async()=>{
  const r=radio("timeout");const t0=Date.now();
  const i=await C.probeCapabilities(r,C.identity(idFrame("WAVEX DM-32 1.8")),60);
  assert.equal(i.extended,false);assert.ok(Date.now()-t0<2000);
});

function frameOf(cmd,payload){const b=new Uint8Array(6+payload.length);b.set([0xab,0xcd]);b[2]=cmd.charCodeAt(0)|0x80;b[3]=payload.length&255;b[4]=payload.length>>8;b.set(payload,5);let s=0;for(let i=2;i<b.length-1;i++)s=(s+b[i])&255;b[b.length-1]=s;return b;}
test("SerialLink probe timeout keeps the port open and drops the late reply",async()=>{
  let ctrl;const writes=[];
  const port={readable:new ReadableStream({start(c){ctrl=c;}}),writable:new WritableStream({write(ch){writes.push(ch);}}),async open(){},async close(){}};
  const l=new C.SerialLink(port);await l.open();
  await assert.rejects(l.probe("s",new Uint8Array(),40),/Probe timed out/);
  assert.equal(l.closed,false);
  ctrl.enqueue(frameOf("s",hdb1())); // late answer to the timed-out probe
  await new Promise(r=>setTimeout(r,20));
  const next=l.request("s");
  setTimeout(()=>ctrl.enqueue(frameOf("s",refused())),10);
  const got=await next;
  assert.equal(got.length,1);assert.equal(got[0],0);
  await l.close();
});
