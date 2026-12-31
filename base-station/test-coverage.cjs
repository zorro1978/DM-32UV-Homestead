const test=require("node:test"),assert=require("node:assert/strict");
const Cov=require("./coverage-core.js");

test("rejects stale age, own radio, invalid GPS, invalid RSSI, and duplicates",()=>{
  const last=new Map(), now=1700000000000;
  assert.equal(Cov.acceptSample({id:100001,own:true,valid:true,rssi:-70,age:0,pos:{lat:35,lon:-99}},now,"Ch1",last),null);
  assert.equal(Cov.acceptSample({id:100002,own:false,valid:true,rssi:-70,age:20000,pos:{lat:35,lon:-99}},now,"Ch1",last),null);
  assert.equal(Cov.acceptSample({id:100002,own:false,valid:false,rssi:-70,age:1000,pos:{lat:35,lon:-99}},now,"Ch1",last),null);
  assert.equal(Cov.acceptSample({id:100002,own:false,valid:true,rssi:-70,age:1000,pos:null},now,"Ch1",last),null);
  assert.equal(Cov.acceptSample({id:100002,own:false,valid:true,rssi:-70,age:1000,pos:{lat:0,lon:0}},now,"Ch1",last),null);
  assert.equal(Cov.acceptSample({id:100002,own:false,valid:true,rssi:null,age:1000,pos:{lat:35,lon:-99}},now,"Ch1",last),null);
  const s1=Cov.acceptSample({id:100002,own:false,valid:true,rssi:-82,age:2000,pos:{lat:35.001,lon:-99.001}},now,"Farm1",last);
  assert.ok(s1&&s1.rssi===-82&&s1.at===now-2000&&s1.ch==="Farm1");
  // Same reception polled 1s later -> age increased by 1s, rxAt unchanged -> rejected as duplicate
  assert.equal(Cov.acceptSample({id:100002,own:false,valid:true,rssi:-82,age:3000,pos:{lat:35.001,lon:-99.001}},now+1000,"Farm1",last),null);
  // Fresh reception 5s later -> accepted
  const s2=Cov.acceptSample({id:100002,own:false,valid:true,rssi:-88,age:500,pos:{lat:35.0012,lon:-99.001}},now+5000,"Farm1",last);
  assert.ok(s2&&s2.rssi===-88);
});

test("grid binning computes median RSSI and marks sparse cells unknown",()=>{
  const origin={lat:35.0,lon:-99.0};
  const samples=[
    {id:100002,at:1000,lat:35.0001,lon:-99.0001,rssi:-80,age:500,ch:"A"},
    {id:100002,at:2000,lat:35.00012,lon:-99.00012,rssi:-90,age:500,ch:"A"},
    {id:100002,at:3000,lat:35.00015,lon:-99.00015,rssi:-84,age:500,ch:"A"},
    {id:100003,at:4000,lat:35.002,lon:-99.002,rssi:-110,age:500,ch:"B"},
  ];
  const bins=Cov.binSamples(samples,origin,50,3);
  assert.equal(bins.length,2);
  const dense=bins.find(b=>b.count===3), sparse=bins.find(b=>b.count===1);
  assert.equal(dense.known,true);assert.equal(dense.medianRssi,-84);
  assert.equal(sparse.known,false);assert.equal(Cov.rssiColor(sparse.medianRssi,sparse.known),"rgba(148,163,184,0.38)");
});

test("filters and CSV/JSON round-trip safely",()=>{
  const list=[
    {id:100002,at:10000,lat:35.001,lon:-99.001,rssi:-82,age:100,ch:"=EVIL"},
    {id:100003,at:20000,lat:35.002,lon:-99.002,rssi:-96,age:200,ch:"UHF"},
  ];
  assert.equal(Cov.filterSamples(list,{radioId:100003}).length,1);
  assert.equal(Cov.filterSamples(list,{fromMs:15000}).length,1);
  const csv=Cov.toCsv(list);
  assert.ok(csv.includes("\"'=EVIL\""));
  const back=Cov.fromCsv(csv);
  assert.equal(back.length,2);assert.equal(back[0].rssi,-82);
  const jback=Cov.fromJson({samples:list});
  assert.equal(jback.length,2);
});
