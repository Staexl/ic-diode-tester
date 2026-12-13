const {chromium}=require('playwright'), path=require('path'),fs=require('fs'), assert=require('assert/strict');
const base=path.resolve(__dirname,'..'),file=n=>path.join(base,n);
(async()=>{
 const browser=await chromium.launch({executablePath:process.env.CHROME_PATH,headless:true});
 const page=await browser.newPage({viewport:{width:1440,height:900},deviceScaleFactor:1.6,offline:true});
 page.setDefaultTimeout(12500);let errors=[],log=[];page.on('pageerror',e=>{errors.push(e);console.error(e)});
 const ok=s=>{log.push(s);console.log('PASS '+s)};
 const click=s=>page.locator(s).first().click(),has=async(s,m)=>assert.ok((await page.locator(s).first().innerText()).includes(m),s+' expected '+m+' got '+await page.locator(s).first().innerText());
 const capture=async(s,n)=>{await page.mouse.move(0,0);await page.locator(s).screenshot({path:file('figures/'+n+'.png')})};
 const run=async()=>{await click('#run');await page.waitForFunction(()=>!document.querySelector('#run.stop'))};
 const pin=async i=>click('#pinmap [data-index="'+i+'"]');
 const select=(s,v)=>page.selectOption('#'+s,v);
 try{
 await page.goto(require('url').pathToFileURL(file('submission/IC_Diode_Tester.html')).href);
 await select('pace','150');
 await has('#readout','0.593');await has('#message','Wiring verified');await run();await has('#out','8/8');await has('#meterInfo','LM393');ok('Offline LM393 scan and same-size identification');
 await pin(0);await capture('#bench','workbench');await capture('#plots','lm393');
 const down=page.waitForEvent('download');await click('#csv');const dl=await down;await dl.saveAs(file('verification/lm393.csv'));assert.equal(fs.readFileSync(file('verification/lm393.csv'),'utf8').split('\r\n').length,9);ok('Downloaded CSV includes eight readings');
 await select('fault','open');await run();await has('#out','7/8');await has('#out','Check pin 2');await pin(1);await has('#readout','OL');await capture('#plots','open_pin');ok('Open pin 2 fails, 7/8 pins match');
 await select('fault','short');await select('badPin','5');await has('#readout','0.000');await select('fault','shift');await has('#readout','0.871');ok('Short and +180 mV faults');
 await select('model','LM351');await pin(7);await has('#readout','OL');
 await select('model','74191');await click('[data-move="1"]');await has('#place','23–30');await pin(15);await has('#readout','0.560');ok('LM351 NC and DIP-16 placement at right edge');
 await page.evaluate(()=>{
 window.audit=[];
 new MutationObserver(()=>{const m=document.getElementById('muxBar');window.audit.push([m.dataset.phase,m.dataset.enabled,m.dataset.channel,document.getElementById('muxBits').innerText.slice(-4)])}).observe(document.getElementById('muxBar'),{attributes:true,attributeFilter:['data-phase']})
 });
 await run();await has('#out','16/16');
 const audit=await page.evaluate(()=>window.audit);
 for(const [j,[state,en,ch,addr]] of audit.entries()){
  if(state==='Switching'||state==='Complete'){assert.equal(en,'0');assert.equal(ch,'')}
  if(state==='Reading'){assert.equal(en,'1');assert.equal(parseInt(addr,2),Number(ch));assert.equal(audit[j-1][0],'Settling');assert.equal(audit[j-2][0],'Switching')}
 }
 assert.deepEqual(audit.filter(e=>e[0]==='Reading').map(e=>Number(e[2])),Array.from({length:16},(_,i)=>i));
 await has('#muxEn','EN 1');ok('16 sequential addresses with EN high between channels and on completion');
 await select('pace','950');await click('#run');await page.waitForFunction(()=>document.getElementById('muxBar').dataset.phase==='Reading'&&document.getElementById('muxBar').dataset.channel==='4');
 await capture('#bench','mux_active');await click('#run');await has('#muxEn','EN 1');await has('#muxText','Stopped');
 const partial=await page.locator('#out strong').innerText();await page.waitForTimeout(1050);await has('#out strong',partial);ok('Stop isolates SIG and freezes partial results');
 await click('[data-tab=wires]');
 for(const i of [16,20,21,22,23,24,39]){
  await click('[data-cut="'+i+'"]');await has('#out','wiring issues');await click('#run');await has('#muxEn','EN 1');await click('#undo');await has('#out','Connected')
 }
 ok('Address, enable, power, SIG and channel opens block scanning');
 await select('model','7404');await select('pace','150');await run();await has('#out','14/14');await has('#muxText','C13');await has('#muxEn','EN 1');ok('DIP-14 ends on C13 and isolates');
 await click('#reset');const drag=async(s,n)=>{const b=await page.locator(s).first().boundingBox();const x=b.x+b.width/2,y=b.y+b.height/2;const pitch=await page.evaluate(()=>document.getElementById('scene').getScreenCTM().a*20);await page.mouse.move(x,y);await page.mouse.down();await page.mouse.move(x+n*pitch,y,{steps:9});await page.mouse.up()};
 await drag('[data-drag="dut"]',-2);await has('#place','22–25');await has('#message','Wiring verified');await drag('[data-drag="amp"]',-6);await has('#message','Return the LM358');await click('#undo');await has('#message','Wiring verified');ok('Device drag and invalid LM358 placement with undo');
 await drag('[data-wire="2"] circle:nth-of-type(4)',2);await has('#message','PWM is open');await click('#undo');await has('#message','Wiring verified');ok('Dragged D9 lead to A4 and restored it');
 await click('[data-tab=wires]');await click('[data-cut="2"]');await has('#out','PWM is open');await click('#run');await has('#message','PWM is open');await click('[data-tool=wire]');await click('[data-hole="@D9"]');await click('[data-hole="A2"]');await has('#message','Click two');await has('#out','Connected');ok('D9 removal blocks scan, manual jumper restores it');
 await click('[data-hole="P24"]');await click('[data-hole="M24"]');await has('#out','Short between');await click('#undo');await has('#out','Connected');await click('#redo');await has('#out','Short between');await click('[data-act="restore"]');await has('#out','Connected');ok('Rail short, undo, redo and restore');
 await click('[data-act="clear"]');await has('#out','wiring issues');await click('[data-act="restore"]');await click('#reset');await click('#diode');await run();await has('#out','Pass · 2/2');await click('[data-tab=table]');await has('#out','0.5823');await click('[data-tab=chart]');await capture('#plots','sweep');ok('1N4148 sweep and two firmware bands');
 await select('fault','reverse');await has('#readout','OL');await run();await has('#out','Fail');await select('model','led');await run();await has('#out','Pass');ok('Reverse sweep fails and LED sweep passes');
 await click('[data-tool=probe]');await click('[data-fixed="B18"]');await has('#toast','ground');await click('#plus');await has('#scale','130%');await click('#fit');await has('#scale','100%');await click('#guide');await click('#close');ok('Probe DC voltage, zoom, fit, guide');
 const tests=await page.evaluate(()=>{
 const out=[];for(const k of Object.keys(DATA.lib)){
 st=initial();switchModel('ic',k);reference().forEach((v,i)=>pollPin(i));const r=results();if(!r.pass||issues.length||!identify(r.val).startsWith(k+' '))throw Error(k+issues);out.push([k,count(),r.d,identify(r.val)]);
 for(let j=0;j<count();j++)if(reference()[j])for(const f of ['open','short','shift']){st.bad=j+1;st.fault=f;reference().forEach((v,i)=>pollPin(i));const r=results();if(r.pass||r.ok[j]||r.ok.filter(q=>!q).length!==1)throw Error(k+' pin '+j+' '+f)}
 }
 for(const name of ['1n4148','schottky','led','r1000']){st=initial();switchModel('diode',name);scanned=new Set(Array.from({length:31},(_,i)=>i));if(issues.length||results().pass===false)throw Error(name);for(const k of ['short','open','reverse']){st.fault=k;if(results().pass)throw Error(k)}}
 return out});
 console.log(tests);ok('All 8 IC profiles, all eligible single-pin faults, and 4 device models');
 await click('#reset');for(const width of [360,390,768,1024,1366]){await page.setViewportSize({width,height:768});assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),true)}
 ok('No horizontal page overflow at 360, 390, 768, 1024 and 1366 px');assert.deepEqual(errors,[]);
 fs.writeFileSync(file('verification/browser-check.json'),JSON.stringify({browser:browser.version(),tests,log},null,2))
 }finally{await browser.close()}
})().catch(e=>{console.error(e);process.exitCode=1})
