const test=require("node:test"),assert=require("node:assert/strict"),path=require("node:path");
const {chromium}=require("playwright");

test("Homestead Base Station 1.0 UI: Coverage heatmap, Battery health & forecast, and Channel activity log in Demo mode",async()=>{
  const browser=await chromium.launch({executablePath:process.env.CHROME_PATH||"/usr/bin/google-chrome",headless:true,args:["--no-sandbox"]});
  try{
    const page=await browser.newPage();
    const errors=[];
    page.on("pageerror",e=>errors.push(e.message));
    await page.goto("file://"+path.resolve(__dirname,"Homestead-Base-Station.html"));
    await page.click("#demo");
    await page.waitForSelector("#connection:has-text('Demo')");

    // 1. Battery health & forecast + low-battery alert banner on Fleet tab
    await page.click("button[data-view='fleet']");
    await page.waitForSelector("#battHealth .card");
    const battText=await page.textContent("#battHealth");
    assert.ok(battText.includes("Drain:"),"Shows drain rate");
    assert.ok(battText.includes("faster than fleet median"),"Flags degraded pack in demo");
    const alertHidden=await page.getAttribute("#battAlertBanner","hidden");
    assert.equal(alertHidden,null,"Low-battery alert banner visible for fast-draining demo pack");

    // 2. Coverage heatmap overlay on Geofences tab
    await page.click("button[data-view='geofences']");
    await page.check("#covEnable");
    await page.selectOption("#covCell","50");
    const covStats=await page.textContent("#covStats");
    assert.ok(covStats.includes("uplink sample(s) shown"),"Shows coverage sample count");

    // 3. Channel activity log tab: search + busiest-hours chart
    await page.click("button[data-view='calllogView']");
    await page.waitForSelector("#callLogRows .msg");
    const logText=await page.textContent("#callLogRows");
    assert.ok(logText.includes("Barn crew (100002)")||logText.includes("100002"),"Resolves contact name in call log");
    assert.ok(logText.includes("Analog"),"Shows analog heard call");
    assert.ok(logText.includes("ENC"),"Shows encrypted DMR badge");
    const bars=await page.locator("#callLogChart .hbar").count();
    assert.equal(bars,24,"Busiest-hours chart has 24 hour buckets");
    await page.fill("#callLogSearch","Analog");
    const filteredCount=await page.locator("#callLogRows .msg").count();
    assert.equal(filteredCount,1,"Search filters call log to Analog");

    assert.deepEqual(errors,[],"Zero uncaught page errors");
  }finally{
    await browser.close();
  }
});
