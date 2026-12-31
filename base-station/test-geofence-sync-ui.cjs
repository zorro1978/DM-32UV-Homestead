const assert=require('node:assert/strict'),path=require('node:path'),{pathToFileURL}=require('node:url');
const {chromium}=require(process.env.PLAYWRIGHT_MODULE||'playwright');
(async()=>{
 const browser=await chromium.launch({executablePath:process.env.CHROMIUM_PATH||undefined,headless:true,args:['--no-sandbox']});
 let count=0,errors=[],external=[];const ok=t=>{count++;console.log('PASS',t);};
 const page=await browser.newPage({viewport:{width:1350,height:920}});page.on('pageerror',e=>errors.push(e.message));page.on('request',r=>{if(/^https?:/.test(r.url()))external.push(r.url());});
 await page.addInitScript(()=>{
   let s=window.gr={writes:[],id:100002,owner:0,rev:0,battery:90,data:Uint8Array.of(1,0,0,0),flags:1,corrupt:false,afterWrite:false,version:"WAVEX DM-32 1.8-j19l-g1"};
   const u=new TextEncoder(),v=b=>new DataView(b.buffer),put=(b,o,x)=>v(b).setUint32(o,x,true),resp=(cmd,p)=>{let b=Uint8Array.from([171,205,cmd|128,p.length&255,p.length>>8,...p,0]);b[b.length-1]=b.slice(2,-1).reduce((a,b)=>(a+b)&255,0);return b;};
   const port={async open(opts){s.baud=opts.baudRate;let ctl;this.readable=new ReadableStream({start(c){ctl=c;}});this.writable=new WritableStream({write(a){let c=String.fromCharCode(a[2]),p=a.subarray(5,-1),b;s.writes.push({c,p:[...p]});
    if(c==="I"){b=new Uint8Array(40);b.set(u.encode(s.version));b[24]=72;b[25]=8;}
    else if(c==="S"){b=new Uint8Array(64);put(b,0,438000000);b[4]=1;b[5]=s.flags&2?1:0;b[42]=s.battery;put(b,55,438000000);put(b,13,100);}
    else if(c==="s"){b=new Uint8Array(40);b.set(u.encode("HDB1"));put(b,4,s.id);put(b,8,438000000);put(b,12,438000000);put(b,16,100);b[32]=1;b[33]=1;b[34]=8;b[35]=s.flags;b[36]=1;}
    else if(c==="m"){b=new Uint8Array(8);}
    else if(c==="b"){b=new Uint8Array(124);b[0]=5;for(let i=0;i<5;i++){let o=4+24*i;put(b,o,100001+i);b[o+5]=255;put(b,o+8,0xffffffff);}}
    else if(c==="q"){b=GeoSyncCore.makeSnapshot(s.id,s.owner,s.rev,1,s.data);if(s.corrupt&&s.afterWrite)b[b.length-1]^=1;}
    else if(c==="j"){let q=GeoSyncCore.parsePacket(p);b=new Uint8Array(5);if(q.id===s.id&&q.rev===s.rev){s.rev++;s.owner=s.id;s.data=q.data;s.afterWrite=true;b[0]=1;}else b[0]=4;put(b,1,s.rev);}
    else if(c==="l")b=Uint8Array.of(0);
     else throw Error("unexpected "+c);
    let r=resp(a[2],b);ctl.enqueue(r.subarray(0,4));ctl.enqueue(r.subarray(4));}});},async close(){}};
   Object.defineProperty(navigator,"serial",{value:{requestPort:async()=>port,addEventListener(){}}});
 });
 const url=pathToFileURL(path.resolve('Homestead-Base-Station.html')).href;await page.goto(url);await page.locator('[data-view=geofences]').click();assert(await page.locator('#gsPush').isDisabled());ok("no radio setup or write while disconnected");
 await page.locator('#connect').click();await page.waitForFunction(()=>document.querySelector('#gsMode').textContent.includes('PC geofences detected'));await page.waitForFunction(()=>!document.querySelector('#gsInspect').disabled);
 await page.locator('#gsInspect').click();await page.waitForFunction(()=>document.querySelector('#gsResult').textContent.includes('Inspected radio 100002'));assert.match(await page.locator('#gsCurrent').innerText(),/revision 0/);ok("read-only exact identity and revision");
 await page.locator('#gfName').fill('North pasture');await page.locator('#gfPoints').fill('35.000,-100.001\n35.002,-100.001\n35.002,-99.999\n35.000,-99.999');await page.locator('#gfIds').fill('100002');await page.locator('#gfConsent').check();await page.locator('#gfSave').click();
 const writes=()=>page.evaluate(()=>gr.writes.filter(x=>x.c==="j").length);
 await page.waitForFunction(()=>!document.querySelector('#gsPush').disabled);page.once('dialog',d=>d.dismiss());await page.locator('#gsPush').click();assert.equal(await writes(),0);ok("cancel prevents USB write");
 await page.evaluate(()=>gr.battery=19);page.once('dialog',d=>d.accept());await page.locator('#gsPush').click();await page.waitForFunction(()=>document.querySelector('#gsResult').textContent.includes('20% battery'));assert.equal(await writes(),0);ok("low battery pre-check");
 await page.evaluate(()=>{gr.battery=90;gr.id=100003});page.once('dialog',d=>d.accept());await page.locator('#gsPush').click();await page.waitForFunction(()=>document.querySelector('#gsResult').textContent.includes('changed'));assert.equal(await writes(),0);ok("changed ID refuses");
 await page.evaluate(()=>gr.id=100002);await page.waitForFunction(()=>!document.querySelector('#gsInspect').disabled);await page.locator('#gsInspect').click();await page.waitForFunction(()=>document.querySelector('#gsResult').textContent.includes('100002'));await page.waitForFunction(()=>!document.querySelector('#gsPush').disabled);
 page.once('dialog',d=>d.accept());await page.locator('#gsPush').click();await page.waitForFunction(()=>document.querySelector('#gsResult').textContent.includes('Verified read-back'));assert.equal(await writes(),1);assert.match(await page.locator('#gsCurrent').innerText(),/1 stored/);ok("approved matching radio receives exact config, verifies readback");
 assert(!(await page.evaluate(()=>gr.writes)).some(x=>x.c==="t"||x.c==="T"));ok("no RF transmission");
 await page.waitForFunction(()=>!document.querySelector('#gsClear').disabled);page.once('dialog',d=>d.accept());await page.locator('#gsClear').click();await page.waitForFunction(()=>document.querySelector('#gsResult').textContent.includes('Verified read-back: 0'));assert.equal(await writes(),2);ok("explicit clear active zones");
 await page.waitForFunction(()=>!document.querySelector('#gsPush').disabled);await page.evaluate(()=>{gr.afterWrite=false;gr.corrupt=true;});page.once('dialog',d=>d.accept());await page.locator('#gsPush').click();await page.waitForFunction(()=>document.querySelector('#gsResult').textContent.includes('Outcome uncertain')||document.querySelector('#gsResult').textContent.includes('outcome uncertain'));assert.equal(await writes(),3);assert(await page.locator('#gsPush').isDisabled());ok("corrupt read-back disconnects without automatic retry");
 await page.locator('#demo').click();await page.waitForFunction(()=>document.querySelector('#gsMode').textContent.includes('Demo'));await page.waitForFunction(()=>!document.querySelector('#gsInspect').disabled);await page.locator('#gsInspect').click();await page.waitForFunction(()=>document.querySelector('#gsResult').textContent.includes('100001'));await page.locator('#gfZones .gfitem').filter({hasText:'Demo north pasture'}).getByText('Edit',{exact:true}).click();await page.locator('#gfIds').fill('100001,100002');await page.locator('#gfConsent').check();await page.locator('#gfSave').click();await page.waitForFunction(()=>!document.querySelector('#gsPush').disabled);
 page.once('dialog',d=>d.accept());await page.locator('#gsPush').click();await page.waitForFunction(()=>document.querySelector('#gsResult').textContent.includes('Demo only: Verified read-back'));assert.equal(await writes(),3);ok("demo synchronization isolated from real link");
 await page.screenshot({path:'geo1-sync-demo.png',fullPage:true});assert.deepEqual(errors,[]);assert.deepEqual(external,[]);ok("no browser errors or internet requests");
 await browser.close();console.log(count+" sync UI checks passed");
})().catch(e=>{console.error(e);process.exit(1);});
