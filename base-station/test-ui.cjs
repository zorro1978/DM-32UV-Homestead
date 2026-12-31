const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),{pathToFileURL}=require('node:url');
const {chromium}=require(process.env.PLAYWRIGHT_MODULE||'playwright');
(async()=>{
 const browser=await chromium.launch({executablePath:process.env.CHROMIUM_PATH||undefined,headless:true,args:['--no-sandbox']});
 let checks=0;const ok=x=>{checks++;console.log('PASS',x);};
 const url=pathToFileURL(path.resolve('Homestead-Base-Station.html')).href,errors=[];
 const page=await browser.newPage({viewport:{width:1250,height:940},acceptDownloads:true});
 page.on('pageerror',e=>errors.push(e.message));await page.goto(url);
 let cap=await page.evaluate(()=>({secure:isSecureContext,serial:!!navigator.serial}));assert(cap.secure&&cap.serial);ok("local HTML secure context and Web Serial visible");
 assert(await page.locator('#send').isDisabled());ok("initial transmit unavailable");
 await page.locator('#demo').click();await page.waitForFunction(()=>document.querySelector('#messages').textContent.includes('Water tank'));
 assert.match(await page.locator('#notice').innerText(),/OFFLINE DEMO/);ok("demo opens complete populated dispatch");
 await page.screenshot({path:'base-dispatch-demo.png',fullPage:true});
 await page.locator('#compose').fill('#WXC R');assert(await page.locator('#send').isDisabled());await page.locator('#compose').fill('é');assert(await page.locator('#send').isDisabled());ok("control prefix and non-ASCII validation");
 await page.locator('#recipient').selectOption('manual');await page.locator('#recipientId').fill('100002');await page.locator('#compose').fill('Test barn');page.once('dialog',d=>d.dismiss());await page.locator('#send').click();assert.equal(await page.locator('#compose').inputValue(),'Test barn');ok("cancel send leaves draft");
 page.once('dialog',d=>d.accept());await page.locator('#send').click();await page.waitForFunction(()=>document.querySelector('#messages').textContent.includes('Test barn'));assert.match(await page.locator('#sendresult').innerText(),/Demo accepted/);ok("directed demo send and actual local status display");
 await page.locator('#search').fill('Test barn');assert.equal(await page.locator('#messages .msg').count(),1);await page.locator('#search').fill('');await page.locator('#msgFilter').selectOption('rx');assert.equal(await page.locator('#messages .msg').count(),2);await page.locator('#msgFilter').selectOption('all');ok("message search and receive filter");
 await page.locator('[data-view=fleet]').click();assert.equal(await page.locator('#fleetgrid .crew').count(),5);assert.match(await page.locator('#fleetgrid').innerText(),/age unknown/);await page.screenshot({path:'base-fleet-demo.png',fullPage:true});ok("fleet cards, unknown telemetry and offline plot");
 await page.locator('#checkId').fill('Barn');await page.locator('#checkNote').fill('Water checked');await page.locator('#checkAdd').click();assert.match(await page.locator('#checkLog').innerText(),/Water checked/);ok("manual check-in");
 await page.locator('[data-view=contacts]').click();await page.locator('#readContacts').click();await page.waitForFunction(()=>document.querySelector('#radioContacts').children.length===4);await page.locator('#contactName').fill('Orchard');await page.locator('#contactId').fill('100005');await page.locator('#contactAdd').click();assert.match(await page.locator('#localContacts').innerText(),/Orchard/);ok("radio contact read plus local contact creation");
 await page.locator('#localContacts tr').filter({hasText:'Orchard'}).getByText('Compose',{exact:true}).click();assert.equal(await page.locator('#recipientId').inputValue(),'100005');ok("contact opens directed composer");
 await page.locator('[data-view=jobs]').click();await page.locator('#jobName').fill('Check shed');await page.locator('#jobCrew').fill('Orchard');await page.locator('#jobAdd').click();let task=page.locator('#jobsList .task').filter({hasText:'Check shed'});await task.getByText('Done',{exact:true}).click();assert.match(await task.getAttribute('class'),/done/);ok("manual job lifecycle");
 await page.locator('#templateText').fill('Please call base');await page.locator('#templateAdd').click();await page.locator('[data-view=dispatch]').click();await page.locator('#quicklist').getByText('Please call base',{exact:true}).click();assert.equal(await page.locator('#compose').inputValue(),'Please call base');ok("custom quick preset fills draft without sending");
 await page.locator('[data-view=channelsView]').click();await page.locator('#readZones').click();await page.waitForFunction(()=>document.querySelector('#zoneSelect').textContent.includes('Ranch'));await page.locator('#readChannels').click();await page.waitForFunction(()=>document.querySelector('#channelRows').children.length===2);ok("read-only zone/channel viewer");
 let dp=page.waitForEvent('download');page.once('dialog',d=>d.accept());await page.locator('#backupChannels').click();let dl=await dp;assert.equal(fs.statSync(await dl.path()).size,196608);assert.match(await page.locator('#backupProgress').innerText(),/48\/48/);ok("verified demo backup download exact size");
 await page.locator('[data-view=activityView]').click();dp=page.waitForEvent('download');await page.locator('#exportJson').click();dl=await dp;let j=JSON.parse(fs.readFileSync(await dl.path(),'utf8'));assert(j.simulation&&j.desk.checks.length===1&&j.desk.archive.length>=4);ok("export local desk includes clear demo provenance and observations");
 dp=page.waitForEvent('download');await page.locator('#exportCsv').click();dl=await dp;assert.match(fs.readFileSync(await dl.path(),'utf8'),/Test barn/);ok("message CSV export");
 await page.locator('[data-view=settings]').click();assert(await page.locator('#persist').isDisabled());await page.locator('#disconnect').click();await page.locator('[data-view=dispatch]').click();assert(await page.locator('#send').isDisabled());assert(!await page.locator('#messages').innerText().then(t=>t.includes('Test barn')));ok("demo never persists or mixes with real desk");
 await page.setViewportSize({width:390,height:844});assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));ok("mobile-width interface no horizontal overflow");
 await page.close();
 const sim=await browser.newPage({viewport:{width:1250,height:940}});sim.on('pageerror',e=>errors.push(e.message));
 await sim.addInitScript(()=>{
   const s=window.testRadio={writes:[],version:"WAVEX DM-32 1.8-j19l-b1",flags:1,own:100001,tg:100,txHz:438000000,seq:8,accept:1,drop:false,rows:[],positions:{}};
   const u=new TextEncoder(),v=b=>new DataView(b.buffer),put=(b,o,x)=>v(b).setUint32(o,x,true),resp=(cmd,p)=>{let b=Uint8Array.from([171,205,cmd|128,p.length&255,p.length>>8,...p,0]);b[b.length-1]=b.slice(2,-1).reduce((a,b)=>(a+b)&255,0);return b;};
   const port={async open(opts){s.baud=opts.baudRate;let ctl;this.readable=new ReadableStream({start(c){ctl=c;}});this.writable=new WritableStream({write(a){let c=String.fromCharCode(a[2]),p=a.subarray(5,-1),b;s.writes.push({c,p:[...p]});
    if(c==="I"){b=new Uint8Array(40);b.set(u.encode(s.version));b[24]=72;b[25]=8;}
    else if(c==="S"){b=new Uint8Array(64);put(b,0,438000000);b[4]=1;b[5]=s.flags&2?1:0;put(b,13,s.tg);b.set(u.encode("Crew"),17);b[42]=80;put(b,55,s.txHz);b[59]=s.seq&255;}
    else if(c==="s"){const ext=/j19l-b1|j19l-g1|j19m-g2|homestea/.test(s.version);if(s.probe==="garbage")b=Uint8Array.of(9,9,9);else if(s.probe==="timeout")return;else if(!ext)b=Uint8Array.of(0);else{b=new Uint8Array(40);b.set(u.encode("HDB1"));put(b,4,s.own);put(b,8,438000000);put(b,12,s.txHz);put(b,16,s.tg);put(b,20,s.seq);b[32]=1;b[33]=1;b[34]=8;b[35]=s.flags;b[36]=1;}}
     else if(c==="q"){if(/j19l-g1|j19m-g2|homestea/.test(s.version))b=GeoSyncCore.makeSnapshot(s.own,0,0,1,Uint8Array.of(1,0,0,0));else b=Uint8Array.of(0);}
     else if(c==="l"){if(/j19m-g2|homestea/.test(s.version)){b=new Uint8Array(16);b.set(u.encode("HDL1"));}else b=Uint8Array.of(0);}
    else if(c==="m"){let r=s.rows.slice(p[0],p[0]+10);b=new Uint8Array(8+80*r.length);put(b,0,s.seq);b[4]=s.rows.length;b[5]=p[0];b[6]=r.length;r.forEach((m,i)=>{let o=8+i*80;put(b,o,s.own);put(b,o+4,m.dst);b[o+8]=m.group;b[o+9]=1;b[o+11]=2;b.set(u.encode(m.text),o+16);});}
    else if(c==="b"){b=new Uint8Array(124);b[0]=5;for(let i=0;i<5;i++){let o=4+24*i;put(b,o,100001+i);b[o+5]=255;put(b,o+8,0xffffffff);let loc=s.positions[100001+i];if(loc){b[o+7]=1;v(b).setInt32(o+12,Math.round(loc.lat*1e5),true);v(b).setInt32(o+16,Math.round(loc.lon*1e5),true);}}}
    else if(c==="t"){if(s.drop)return;b=new Uint8Array(5);b[0]=s.accept;if(s.accept){s.rows.unshift({dst:v(p).getUint32(0,true),group:p[16],text:new TextDecoder().decode(p.subarray(19))});s.seq++;}put(b,1,s.seq);}
    else if(c==="G")b=new Uint8Array();else if(c==="T"){b=Uint8Array.of(s.accept);if(s.drop)return;}
    else throw Error("unexpected "+c);let r=resp(a[2],b);ctl.enqueue(r.subarray(0,4));ctl.enqueue(r.subarray(4));}});},async close(){}};
   Object.defineProperty(navigator,"serial",{value:{requestPort:async()=>port,addEventListener(){}}});
 });
 await sim.goto(url);await sim.locator('#connect').click();await sim.waitForFunction(()=>document.querySelector('#notice').textContent.includes('extended PC link detected'));assert.equal(await sim.evaluate(()=>testRadio.baud),115200);assert(!(await sim.evaluate(()=>testRadio.writes)).some(x=>x.c==="t"||x.c==="T"));ok("actual serial transport with fragmented fake responses, no autonomous TX");
 await sim.locator('[data-view=geofences]').click();await sim.locator('#gfName').fill('Live advisory');await sim.locator('#gfPoints').fill('35.000,-100.001\n35.002,-100.001\n35.002,-99.999\n35.000,-99.999');await sim.locator('#gfIds').fill('100002');await sim.locator('#gfConsent').check();await sim.locator('#gfSave').click();assert.match(await sim.locator('#gfStatus').innerText(),/NO USABLE REPORT/);
 const refreshGeo=async()=>{await sim.locator('[data-view=dispatch]').click();await sim.waitForFunction(()=>!document.querySelector('#refresh').disabled);await sim.locator('#refresh').click();await sim.waitForFunction(()=>!document.querySelector('#refresh').disabled);await sim.locator('[data-view=geofences]').click();};
 await sim.evaluate(()=>testRadio.positions[100002]={lat:35.001,lon:-100});await refreshGeo();assert.match(await sim.locator('#gfStatus').innerText(),/INSIDE/);assert(!await sim.locator('#gfAlertBanner').isVisible());ok("first live cached location has no geofence alert");
 await sim.evaluate(()=>testRadio.positions[100002]={lat:35.004,lon:-100});await refreshGeo();assert.match(await sim.locator('#gfStatus').innerText(),/OUTSIDE/);assert.match(await sim.locator('#gfAlertBanner').innerText(),/actual location age unknown/);assert.match(await sim.locator('#gfEvents').innerText(),/EXIT/);assert(!(await sim.evaluate(()=>testRadio.writes)).some(x=>x.c==="t"||x.c==="T"));ok("changed live report yields local advisory without transmission");
 await refreshGeo();assert.equal(await sim.locator('#gfEvents .gfitem').count(),1);await sim.locator('#gfDismiss').click();await sim.locator('#disconnect').click();await sim.waitForFunction(()=>document.querySelector('#gfStatus').textContent.includes('NO USABLE REPORT'));await sim.evaluate(()=>testRadio.positions[100002]={lat:35.001,lon:-100});await sim.locator('#connect').click();await sim.waitForFunction(()=>document.querySelector('#gfStatus').textContent.includes('INSIDE'));assert.equal(await sim.locator('#gfEvents .gfitem').count(),1);assert(!await sim.locator('#gfAlertBanner').isVisible());ok("duplicate and reconnect do not generate crossing alerts");await sim.locator('[data-view=dispatch]').click();
 await sim.locator('#recipient').selectOption('manual');await sim.locator('#recipientId').fill('123456');await sim.locator('#recipientType').selectOption('group');await sim.locator('#compose').fill('Group test');await sim.evaluate(()=>testRadio.own=100010);sim.once('dialog',d=>d.accept());await sim.locator('#send').click();await sim.waitForFunction(()=>document.querySelector('#sendresult').textContent.includes('changed'));assert(!(await sim.evaluate(()=>testRadio.writes)).some(x=>x.c==="t"));ok("channel/identity changed recheck blocks sending");
 await sim.waitForFunction(()=>!document.querySelector('#send').disabled);await sim.evaluate(()=>testRadio.accept=0);sim.once('dialog',d=>d.accept());await sim.locator('#send').click();await sim.waitForFunction(()=>document.querySelector('#sendresult').textContent.includes('refused'));assert.equal(await sim.locator('#compose').inputValue(),'Group test');ok("refusal retains draft");
 await sim.waitForFunction(()=>!document.querySelector('#send').disabled);await sim.evaluate(()=>testRadio.accept=1);sim.once('dialog',d=>d.accept());await sim.locator('#send').click();await sim.waitForFunction(()=>document.querySelector('#messages').textContent.includes('Group test'));let last=(await sim.evaluate(()=>testRadio.writes)).filter(x=>x.c==="t").at(-1);assert.equal(last.p[16],1);assert.equal(last.p[0]|last.p[1]<<8|last.p[2]<<16,123456);assert.match(await sim.locator('#messages').innerText(),/delivery unknown/);ok("extended group TX exact ID, actual local sent state without delivery claim");
 await sim.locator('#compose').fill('Timeout');await sim.waitForFunction(()=>!document.querySelector('#send').disabled);await sim.evaluate(()=>testRadio.drop=true);sim.once('dialog',d=>d.accept());await sim.locator('#send').click();await sim.waitForFunction(()=>document.querySelector('#sendresult').textContent.includes('unknown'));assert(await sim.locator('#send').isDisabled());assert.equal((await sim.evaluate(()=>testRadio.writes)).filter(x=>x.c==="t").length,3);ok("unknown send result disconnects and never retries");
 await sim.evaluate(()=>{testRadio.version="WAVEX DM-32 1.8-jim"+"my19l";testRadio.drop=false;});await sim.locator('#connect').click();await sim.waitForFunction(()=>document.querySelector('#notice').textContent.includes('basic messaging'));assert(await sim.locator('#recipient').isDisabled());await sim.locator('#compose').fill('Legacy test');sim.once('dialog',d=>d.accept());await sim.locator('#send').click();await sim.waitForFunction(()=>document.querySelector('#sendresult').textContent.includes('Radio accepted'));assert((await sim.evaluate(()=>testRadio.writes)).some(x=>x.c==="T"));ok("Jim"+"my19l fallback legacy send");
 await sim.locator('#disconnect').click();await sim.evaluate(()=>testRadio.version="WAVEX DM-32 1.8-jim"+"my19k");await sim.locator('#connect').click();await sim.waitForFunction(()=>document.querySelector('#notice').textContent.includes('read-only'));assert(await sim.locator('#compose').isDisabled());ok("unverified firmware remains read-only");

 await sim.locator('#disconnect').click();
 await sim.evaluate(()=>{testRadio.version="WAVEX DM-32 1.8-homestea";testRadio.probe="";testRadio.drop=false;testRadio.writes=[];});
 await sim.locator('#connect').click();
 await sim.waitForFunction(()=>document.querySelector('#notice').textContent.includes('extended PC link detected'));
 assert.match(await sim.locator('#notice').innerText(),/call log/);
 assert.equal(await sim.locator('[data-view=fleet]').isHidden(),false);
 assert.equal(await sim.locator('[data-view=calllogView]').isHidden(),false);
 assert.match(await sim.locator('#firmware').innerText(),/1\.8-homestead7/);
 ok("public homestead7 truncated identity gets extended features, geofences and call log");
 await sim.locator('#disconnect').click();
 await sim.evaluate(()=>{testRadio.version="WAVEX DM-32 1.8-j19m-g2";testRadio.writes=[];});
 await sim.locator('#connect').click();
 await sim.waitForFunction(()=>document.querySelector('#notice').textContent.includes('extended PC link detected'));
 assert.match(await sim.locator('#notice').innerText(),/PC geofences/);
 assert.match(await sim.locator('#notice').innerText(),/call log/);
 ok("private j19m-g2b identity gets extended features by probing");
 await sim.locator('#disconnect').click();
 await sim.evaluate(()=>{testRadio.version="WAVEX DM-32 1.8-j19l-g1";});
 await sim.locator('#connect').click();
 await sim.waitForFunction(()=>document.querySelector('#notice').textContent.includes('extended PC link detected'));
 assert.match(await sim.locator('#notice').innerText(),/PC geofences/);
 assert.equal((await sim.locator('#notice').innerText()).includes('call log'),false);
 ok("Geo1 gets extended features and geofences, not the call log");
 await sim.locator('#disconnect').click();
 await sim.evaluate(()=>{testRadio.version="WAVEX DM-32 1.8";testRadio.writes=[];});
 await sim.locator('#connect').click();
 await sim.waitForFunction(()=>document.querySelector('#notice').textContent.includes('not supported by this firmware'));
 assert.match(await sim.locator('#notice').innerText(),/basic messaging/);
 assert.equal(await sim.locator('[data-view=fleet]').isHidden(),true);
 assert.equal(await sim.locator('[data-view=contacts]').isHidden(),true);
 assert.equal(await sim.locator('[data-view=calllogView]').isHidden(),true);
 assert.deepEqual((await sim.evaluate(()=>testRadio.writes)).map(x=>x.c).filter(c=>c==="q"||c==="l"),[]);
 assert(!(await sim.evaluate(()=>testRadio.writes)).some(x=>["W","C","j","t","T"].includes(x.c)));
 ok("stock WaveX 1.8 stays basic, hides extended tabs, and probing sends no writes");
 await sim.locator('#disconnect').click();
 await sim.evaluate(()=>{testRadio.version="WAVEX DM-32 1.8";testRadio.probe="garbage";});
 await sim.locator('#connect').click();
 await sim.waitForFunction(()=>document.querySelector('#notice').textContent.includes('not supported by this firmware'));
 assert.equal(await sim.locator('[data-view=fleet]').isHidden(),true);
 ok("garbage probe reply does not enable extended features");
 await sim.locator('#disconnect').click();
 await sim.evaluate(()=>{testRadio.version="WAVEX DM-32 1.8";testRadio.probe="timeout";});
 await sim.locator('#connect').click();
 await sim.waitForFunction(()=>document.querySelector('#notice').textContent.includes('not supported by this firmware'),null,{timeout:8000});
 assert.equal(await sim.locator('#connection').innerText(),'Connected');
 ok("probe timeout leaves the link connected and extended features off");
 assert.deepEqual(errors,[]);ok("no browser errors");await browser.close();console.log(checks+" UI checks passed");
})().catch(e=>{console.error(e);process.exit(1);});
