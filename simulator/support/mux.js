for(let i=0;i<16;i++)sockets['#C'+i]=[1240,420-i*21];
muxPins.forEach((s,i)=>sockets['#'+s]=[1454-i*37,72]);
Object.assign(sockets,{'#VCC':[1204,94],'#GND':[1204,117],'#SIG':[1358,448]});
function harness(n){
 const leads=muxPins.map((s,i)=>['@D'+(i+2),'#'+s,['Blue','Green','Yellow','Violet','Red'][i],s==='EN'?'MUX disable':'MUX '+s]);
 leads.push(['P30','#VCC','Red','MUX supply'],['M30','#GND','Black','MUX return'],['H18','#SIG','Orange','MUX common']);
 for(let i=0;i<n;i++)leads.push(['#C'+i,'!'+i,'Blue','C'+i+' → pin '+(i+1)]);
 return leads.map(([a,b,c,name])=>({a,b,c,name,mux:true}))
}
function syncHarness(){
 st.wires=st.wires.filter(w=>!w.mux&&![w.a,w.b].some(k=>k[0]==='#'||k[0]==='!'));
 if(ic())st.wires.push(...harness(count()))
}
function muxTerms(list){
 muxPins.forEach((s,i)=>list.push(['@D'+(i+2),s],['#'+s,s]));
 list.push(['#VCC','VCC'],['#GND','GND'],['#SIG','K']);
 for(let j=0;j<count();j++)list.push(['#C'+j,j===common()?'VCC':'DUT '+(j+1)])
}
const bits=i=>i.toString(2).padStart(4,'0');
let address=0,enabled=false,phase='Ready',samples=new Map();
function disableMux(state='Ready'){enabled=false;phase=state}
function setAddress(i){
 if(enabled||!ic()||issues.length||i<0||i>=count())throw Error('Invalid MUX address transition');
 address=i
}
function enableMux(){
 if(issues.length||graph.find('#C'+address)!==graph.find(pin(address))||graph.find('#SIG')!==graph.find('H18'))throw Error('MUX route is open');
 enabled=true;phase='Settling'
}
function acquire(){
 if(!enabled||issues.length)throw Error('Cannot sample a disabled MUX');
 const i=address;
 // Only the selected channel contributes a reading. Profile values represent corrected Vf.
 samples.set(i,measured(i));scanned.add(i);phase='Reading'
}
function pollPin(i){
 disableMux();setAddress(i);enableMux();acquire();disableMux('Held')
}
function initializeReadings(){
 disableMux();samples.clear();scanned.clear();
 if(!issues.length){if(ic())pollPin(st.idx);else scanned.add(active())}
}
function runMux(){
 samples.clear();let j=0;
 const pace=()=>Number($('pace').value);
 const schedule=(fn,delay)=>{timer=setTimeout(fn,delay)};
 function selectNext(){
  disableMux('Switching');st.idx=j;setAddress(j);
  schedule(()=>{enableMux();schedule(()=>{
   acquire();schedule(()=>{
    disableMux();j++;
    if(j===count()){halt('Complete');update()}else selectNext()
   },pace()-75);update()
  },50);update()},25);update()
 }
 selectNext()
}
function drawModule(){
 if(!ic())return '';
 let g='<g filter="url(#boardShadow)">'+rect(1184,52,309,414,10,'#10443e')+rect(1184,48,309,414,10,'#16665b','stroke="#49988a" stroke-width="2"')+'</g>';
 for(const [x,y] of [[1262,68],[1472,444],[1472,105],[1205,442]])g+=dot(x,y,8,'#d2ab67')+dot(x,y,5,'#11232c');
 for(let i=0;i<16;i++){
  const y=420-i*21;
  g+=path(`M1240 ${y}H1280L1320 ${190+i*10}H1355`,'#13574e',2)
 }
 g+=rect(1229,93,22,340,3,'#142329');
 for(let i=0;i<16;i++){
  const y=420-i*21;
  g+=socket('#C'+i,true)+txt(1270,y+4,'C'+i,13,i<count()?'#fff':'#95b3ad',650)
 }
 for(const [j,k] of muxPins.entries()){const x=1454-j*37;
 g+=rect(x-11,61,22,22,3,'#12252a')+socket('#'+k,true)+txt(x,100,k,13,'#f1fffc',600)}
 for(const [s,y] of [['VCC',94],['GND',117]]){
 g+=socket('#'+s,true)+txt(1205,y+(s==='VCC'?-12:17),s,10,'#f3fffd',650)}
 g+=rect(1347,437,22,22,2,'#11262a')+socket('#SIG',true)+txt(1392,452,'SIG',14);
 for(let j=0;j<12;j++)g+=rect(1332,163+13*j,116,6,1,metal);
 g+=rect(1346,155,88,164,5,chip,shadow)+dot(1357,165,4,'#92999a')+txt(1390,243,'CD74HC4067',16,'#f3f8f6',600,'transform="rotate(-90 1390 238)"');
 g+=txt(1390,134,'16 : 1  MUX',17,'#e1faf5',700)+txt(1390,348,'S3    S2    S1    S0',13,'#cfe5e3',600);
 g+=rect(1312,360,155,52,6,'#102928')+txt(1340,497,'CD74HC4067',18,'#c6d4e0',550);
 return g
}
function harnessRoute(w,x,y,u,v){
 const d=`M${x} ${y}`,end=` ${u} ${v}`;
 if(w.mux==='edited')return d+' L'+end;
 if(w.a.startsWith('#C')&&w.b[0]==='!'){
 const j=+w.a.slice(2),lower=j<count()/2,r=lower?j:count()-1-j;
 const row=lower?396-r*8:134+r*9;
 const bend=lower?1168-r*5:1173-r*6;
 return `M${u} ${v} C${u} ${row} ${u+10} ${row} ${u+31} ${row} H${bend-10} C${bend+23} ${row} ${bend} ${y} ${x} ${y}`
 }
 if(w.b==='#SIG')return d+' C882 531 1010 458 1142 470 S1358 486'+end;
 if(muxPins.includes(w.b.slice(1))&&w.a[0]==='@'){
 const j=muxPins.indexOf(w.b.slice(1)),row=-23+j*13;
 return d+` C${x} ${row+25} ${x+40} ${row} ${x+134} ${row} H${u-85} Q${u} ${row}`+end
 }
 return d+' L'+end
}
function muxState(){
 $('muxBar').hidden=!ic();if(!ic())return;
 const i=st.idx,blocked=!!issues.length,live=enabled&&!blocked;
 const code=bits(address),state=blocked?'Disabled':phase;
 $('muxText').textContent=state+' · C'+i+' → pin '+(i+1);
 $('muxBits').textContent='S3–S0  '+code;
 $('muxEn').textContent='EN '+(live?'0':'1');
 $('muxEn').className=live?'good':'muted';
 $('muxBar').dataset.enabled=live?'1':'0';$('muxBar').dataset.channel=live?String(address):'';
 $('muxBar').dataset.phase=state;
 const y=sockets['#C'+i][1],c=live?'#ffae51':'#83decb';
 let g=txt(1390,394,code.split('').join('  '),26,c,600,'style="font-family:Consolas,monospace;white-space:pre"');
 g+=txt(1393,430,live?'C'+address+' ACTIVE':'EN HIGH · OFF',13,c,700);
 if(!blocked){
 const [px,py]=sockets[pin(i)];
 g+=dot(px,py,7,c,'stroke="#232b2c" stroke-width="1.6"')+dot(1240,y,9,'none','stroke="'+c+'" stroke-width="2.5"');
 if(live){
 const channelNet=graph.find('#C'+address);
 for(const w of st.wires){
 if(graph.find(resolve(w.a))===channelNet&&(!w.name.startsWith('MUX supply')&&w.name!=='Rail bridge'&&w.name!=='Supply'&&w.name!=='LM358 pin 8'&&w.name!=='R6 supply'))g+=path(route(w),c,5.8)
 }
 g+=path(`M1250 ${y}h5m31 0L1330 240H1346M1390 320H1303V448H1358`,c,3,'none','stroke-dasharray="6 4"');
 }
 }
 $('probe').innerHTML='<g pointer-events="none">'+g+'</g>'
}
