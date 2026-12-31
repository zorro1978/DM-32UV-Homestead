const test=require("node:test"),assert=require("node:assert/strict");
const Log=require("./calllog-core.js");

function makePage(seq,nowMs,total,offset,recs){
  const b=new Uint8Array(16+24*recs.length), v=new DataView(b.buffer);
  b.set(new TextEncoder().encode("HDL1"));
  v.setUint32(4,seq,true);v.setUint32(8,nowMs,true);
  b[12]=total;b[13]=offset;b[14]=recs.length;
  recs.forEach((r,i)=>{
    const o=16+24*i;
    v.setUint32(o,r.id,true);v.setUint32(o+4,r.src,true);v.setUint32(o+8,r.dst,true);
    v.setUint32(o+12,r.hz,true);v.setUint32(o+16,r.startMs,true);v.setUint16(o+20,r.durDs,true);
    b[o+22]=r.flags;b[o+23]=r.cc;
  });
  return b;
}

test("parses HDL1 page, anchors timestamps, dedupes across polls, searches, histograms, exports CSV",()=>{
  const pollNow=1700000050000;
  const page=Log.parsePage(makePage(2,50000,2,0,[
    {id:2,src:100002,dst:9990,hz:443725000,startMs:40000,durDs:45,flags:0x27,cc:1}, // DMR group enc TS2
    {id:1,src:0,dst:0,hz:146820000,startMs:20000,durDs:32,flags:0x00,cc:0},         // Analog
  ]),pollNow);
  assert.equal(page.records.length,2);
  assert.equal(page.records[0].dmr,true);assert.equal(page.records[0].enc,true);assert.equal(page.records[0].ts,2);assert.equal(page.records[0].durSec,4.5);
  assert.equal(page.records[0].at,pollNow-10000);
  assert.equal(page.records[1].dmr,false);assert.equal(page.records[1].hz,146820000);

  const m1=Log.mergeCalls([],page.records,100001);
  assert.equal(m1.added,2);
  // Overlapping poll returns same records -> 0 added
  const m2=Log.mergeCalls(m1.calls,page.records,100001);
  assert.equal(m2.added,0);assert.equal(m2.calls.length,2);

  const contacts=[{id:100002,name:"North Barn"}];
  assert.equal(Log.searchCalls(m2.calls,{query:"north barn"},contacts).length,1);
  assert.equal(Log.searchCalls(m2.calls,{mode:"analog"},contacts).length,1);
  assert.equal(Log.searchCalls(m2.calls,{mode:"enc"},contacts).length,1);

  const hrs=Log.busiestHours(m2.calls);
  assert.equal(hrs.reduce((s,b)=>s+b.count,0),2);
  const csv=Log.toCsv(m2.calls,contacts);
  assert.ok(csv.includes("North Barn (100002)")&&csv.includes("Analog"));
});

test("rejects malformed HDL1 pages",()=>{
  assert.throws(()=>Log.parsePage(new Uint8Array(10)));
  assert.throws(()=>Log.parsePage(new Uint8Array(16))); // bad magic
  const bad=makePage(1,1000,1,0,[]);bad[14]=1; // count=1 but no record bytes
  assert.throws(()=>Log.parsePage(bad));
});
