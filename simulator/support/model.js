const muxPins=['S0','S1','S2','S3','EN'];
const $=id=>document.getElementById(id), all=q=>Array.from(document.querySelectorAll(q));
const icons={
 help:'M22 12a10 10 0 1 1-20 0 10 10 0 1 1 20 0 M9 9a3 3 0 1 1 5 2.3Q12 12 12 14 M12 17v.1',
 reset:'M3 11a9 9 0 1 1 2 7 M3 4v7h7', cursor:'M4 3l16 8-7 2-3 7z',wire:'M6 17v-5a3 3 0 0 1 3-3h6a3 3 0 0 0 3-3 M8 19a2 2 0 1 1-4 0 2 2 0 1 1 4 0M20 4a2 2 0 1 1-4 0 2 2 0 1 1 4 0',
 probe:'M3 21l5-5m-2-2 4 4 11-11-4-4zM5 13l6 6m2-12 4 4',undo:'M9 5 3 11l6 6M3 11h11a6 6 0 0 1 6 6v2',redo:'M15 5l6 6-6 6m6-6H10a6 6 0 0 0-6 6v2',
 minus:'M5 12h14',plus:'M5 12h14M12 5v14',fit:'M3 9V4h5m8 0h5v5M3 15v5h5m8 0h5v-5',
 chip:'M5 5h14v14H5zM9 2v3m6-3v3M9 19v3m6-3v3M2 9h3m-3 6h3m14-6h3m-3 6h3M9 9h6v6H9z',diode:'M2 12h5m0-6 10 6-10 6zM17 6v12m0-6h5',
 chart:'M4 4v16h17M8 16v-5m5 5V5m5 11V8',table:'M3 4h18v16H3zM3 9h18M3 14h18M9 9v11',
 download:'M12 3v12m-5-5 5 5 5-5M4 16v4h16v-4',settings:'M3 6h4m4 0h10M3 12h10m4 0h4M3 18h4m4 0h10M7 4h4v4H7zM13 10h4v4h-4zM7 16h4v4H7z',
 x:'M6 6l12 12M6 18 18 6',left:'M15 5l-7 7 7 7',right:'M9 5l7 7-7 7',check:'M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0M8 12l3 3 5-6',
 trash:'M3 6h18M9 6V3h6v3M6 6l1 15h10l1-15M10 10v7m4-7v7',play:'M6 4l13 8-13 8z',stop:'M5 5h14v14H5z',warn:'M12 3 1.5 21h21zM12 10v4m0 3v.2',move:'M3 12h18M7 8l-4 4 4 4m10-8 4 4-4 4'
};
const icon=k=>'<svg class="ico" viewBox="0 0 24 24" aria-hidden="true" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" fill="'+(['play','stop'].includes(k)?'currentColor':'none')+'"><path d="'+icons[k]+'"/></svg>';
all('[data-i]').forEach(el=>el.insertAdjacentHTML('afterbegin',icon(el.dataset.i)));
const devices={LM393:'Dual comparator',LM351:'Op amp','7404':'Hex inverter','7402':'Quad NOR','7421':'Dual AND','7495':'Shift register','74191':'Up/down counter','4013':'Dual flip-flop'};
const parts={'1n4148':'1N4148','schottky':'Schottky diode','led':'Red LED','r1000':'1 kΩ check resistor'};
const bands={'1n4148':[[.4,.62],[.5,.75]],schottky:[[.05,.35],[.10,.45]],led:[[1.35,1.9],[1.5,2]]};
const palette={Red:'#f4474e',Black:'#303946',Green:'#14bc80',Yellow:'#f6c23f',Blue:'#358ffa',Violet:'#9961ed',Orange:'#ff8a2e'};
const clamp=(x,a,b)=>Math.min(b,Math.max(a,x)), fix=(x,n=3)=>Number(x).toFixed(n);
const sockets={}, xcol=i=>542+(i-1)*20, ys={P:96,M:116,A:160,B:180,C:200,D:220,E:240,F:300,G:320,H:340,I:360,J:380,L:424,N:444};
for(const [r,y] of Object.entries(ys))for(let i=1;i<=30;i++)sockets[r+i]=[xcol(i),y];
const digital=['SCL','SDA','AREF','GND2',...Array.from({length:14},(_,i)=>'D'+(13-i))];
digital.forEach((s,i)=>sockets['@'+s]=[146+16*i+(i>=10?10:0),117]);
const bottom=['NC','IOREF','RST','3V3','5V','GND','GND3','VIN','A0','A1','A2','A3','A4','A5'];
bottom.forEach((s,i)=>sockets['@'+s]=[210+16*i+(i>=8?10:0),403]);
function net(h){return h[0]==='#'?h:h[0]==='@'?h.startsWith('@GND')?'@GND':h:/^[A-E]/.test(h)?'u'+h.slice(1):/^[F-J]/.test(h)?'l'+h.slice(1):h[0]}
const label=h=>h[0]==='#'?'MUX '+h.slice(1):h[0]==='@'?'Uno '+h.slice(1).replace(/GND[23]/,'GND'):({L:'Lower +',P:'Upper +',M:'Upper −',N:'Lower −'}[h[0]]||'')?({L:'Lower +',P:'Upper +',M:'Upper −',N:'Lower −'}[h[0]])+' '+h.slice(1):h;
const fixtures=[
 ['R2','B2','B6','10 kΩ'],['R3','D6','D10','10 kΩ'],['C1','A6','M6','470 nF'],['C2','A10','M10','470 nF'],
 ['R4','E10','F10','2.2 kΩ'],['R5','G10','N10','22 Ω'],['R1','B16','M16','324 Ω'],
 ['R6','H12','H7','100 kΩ'],['R7','I12','N12','100 kΩ'],['R8','I13','I18','100 kΩ'],['R9','G13','G17','100 kΩ'],['R10','H17','N17','1 kΩ pull-down']
];
const fixed={};for(const [k,a,b,v] of fixtures)for(const h of [a,b])fixed[h]=k+' · '+v;
Object.assign(fixed,{B17:'T1 emitter',B18:'T1 base',B19:'T1 collector'});
// LM358 notch points right. Pins 1–4 are on the upper bank.
const jumperList=[
 ['@5V','L2','Red','Supply'],['@GND','N3','Black','Return'],['@D9','A2','Yellow','PWM drive'],['@A0','H14','Green','Vf output'],
 ['M1','N1','Black','Common ground'],['P3','L3','Red','Rail bridge'],
 ['A12','M12','Black','LM358 pin 4'],['C10','C13','Blue','Filter output'],['C14','C17','Violet','Emitter feedback'],
 ['D15','D18','Green','Base drive'],['A16','A17','Violet','Sense resistor'],['D19','F18','Orange','Collector'],
 ['I7','L7','Red','R6 supply'],['J17','J14','Blue','Output feedback'],['J15','L15','Red','LM358 pin 8'],
 ['L29','ref','Red','Positive reference']
];

const standard=()=>jumperList.map(([a,b,c,name])=>({a,b,c,name}));
function initial(){return {mode:'ic',chip:'LM393',part:'1n4148',fault:'none',bad:2,pos:24,amp:12,idx:0,step:13,wires:standard().concat(harness(8))}}
let st=initial(),historyBack=[],historyNext=[],tool='select',tab='chart',color='Blue',start='',selected=-1,drag=null,timer=null,zoom=1,center=[595,265],notice=0,scanned=new Set(),issues=[],graph;
const ic=()=>st.mode==='ic', reference=()=>DATA.lib[st.chip], count=()=>ic()?reference().length:2,common=()=>ic()?reference().indexOf(0):0;
function pinName(i){return ({LM393:['OUT1','IN1−','IN1+','GND','IN2+','IN2−','OUT2','VCC'],LM351:['BAL1','IN−','IN+','VCC−','BAL2','OUT','VCC','NC']}[st.chip]||[])[i]||(i===common()?'GND':i===count()-1?'VCC':reference()[i]===null?'NC':'Pin '+(i+1))}
function pin(i,kind='dut',pos){const amp=kind==='amp',n=amp?8:count(),col=pos??(amp?st.amp:st.pos);
 if(!amp&&!ic())return 'F'+(col+4*i);
 const first=i<n/2,upper=amp?first:!first;
 return (upper?'E':'F')+(col+(amp?(first?3-i:i-4):(first?i:n-1-i)))}
function contact(i){return pin(i).replace('E','D').replace('F','G')}
function resolve(h){return h[0]==='!'?contact(+h.slice(1)):h==='ref'?pin(common()).replace('F','H'):h}
function occupied(){const m={...fixed};for(let i=0;i<8;i++)m[pin(i,'amp')]='LM358 pin '+(i+1);for(let i=0;i<count();i++)m[pin(i)]=ic()?st.chip+' pin '+(i+1):i?'Cathode side':'Anode side';return m}
function terminals(){
 const t={'@5V':'VCC','@GND':'GND','@D9':'PWM','@A0':'OUT',A2:'PWM',B6:'N1',D10:'N2',F10:'N3',M6:'GND',M10:'GND',N10:'GND',M16:'GND',H7:'VCC',I12:'P5',N12:'GND',I13:'P6',I18:'K',G13:'P6',G17:'OUT',N17:'GND',B16:'E',B17:'E',B18:'B',B19:'K',H12:'P5',H17:'OUT'};
 const a=Object.entries(t);['B','E','N2','GND','P5','P6','OUT','VCC'].forEach((v,i)=>a.push([pin(i,'amp'),v]));
 for(let i=0;i<count();i++)a.push([pin(i),i===common()?'VCC':'DUT '+(i+1)]);
 if(ic())muxTerms(a);
 return a
}
function validate(){
 const parents={},seen=ic()?occupied():{...occupied(),H18:'K probe'},problems=[],names=new Map(),bySignal=new Map();
 function root(k){if(!parents[k])parents[k]=k;return parents[k]===k?k:parents[k]=root(parents[k])}
 const find=h=>root(net(h));
 for(const w of st.wires){const a=resolve(w.a),b=resolve(w.b);for(const h of [a,b]){if(seen[h])problems.push(label(h)+' already holds '+seen[h]);seen[h]=w.name}parents[find(a)]=find(b)}
 const terms=terminals();
 for(const [h,n] of terms){const k=find(h);if(names.has(k)&&names.get(k)!==n)problems.push('Short between '+names.get(k)+' and '+n+' at '+label(h));else names.set(k,n);if(bySignal.has(n)&&find(bySignal.get(n))!==k)problems.push(n+' is open between '+label(bySignal.get(n))+' and '+label(h));else bySignal.set(n,h)}
 for(const w of st.wires)for(const h of [w.a,w.b])if(h[0]==='@'&&!(ic()&&/^@D[2-6]$/.test(h))&&!['@GND','@A0','@D9','@5V','@A1','@A2'].includes(net(h)))problems.push(label(h)+' is outside the modeled tester');
 if(ic())for(let i=count();i<16;i++)if(seen['#C'+i])problems.push('Leave unused MUX channel C'+i+' disconnected');
 if(!ic())for(let i=0;i<count();i++)if(seen[contact(i)])problems.push('Free '+contact(i)+' for the orange probe');
 if(st.amp!==12&&problems.length)problems.unshift('Return the LM358 to columns 12–15 or restore wiring');
 graph={find,signal:h=>names.get(find(h)),seen};issues=[...new Set(problems)];return issues
}
function measured(i){
 if(!ic())return sweep()[i][1];
 const v=(DATA.sample[st.chip]||reference())[i];
 if(i===st.bad-1){if(st.fault==='open')return null;if(st.fault==='short')return 0;if(st.fault==='shift')return v+.18}
 return v
}
function sweep(){return DATA.sweep[st.fault==='none'?st.part:st.fault]}
function offset(values,ref){let a=[];values.forEach((v,i)=>{const r=ref[i];if(v!==null&&v>=.25&&v<3&&r!==null&&r>=.25&&r<=1)a.push(Math.round((v-r)*1000))});a.sort((a,b)=>a-b);return a.length?Math.trunc((a[(a.length-1)>>1]+a[a.length>>1])/2)/1000:0}
function same(x,r,d){return x==null||x>=3||r==null?(x==null||x>=3)&&r==null:x<.25||r<.25?x<.25&&r<.25:Math.abs(x-d-r)<=(r>1?.15:.05)+1e-9}
function identify(values){
 let best={score:-1};
 for(const [name,r] of Object.entries(DATA.lib)){
  if(r.length!==values.length)continue;
  const d=offset(values,r),score=values.reduce((s,v,i)=>s+Number(same(v,r[i],d)),0);
  if(score>best.score)best={name,score};
 }
 return best.score*2<values.length?'Unknown':best.name+' · '+best.score+'/'+values.length
}
function results(){
 const n=ic()?count():31, val=Array.from({length:n},(_,i)=>ic()?(samples.has(i)?samples.get(i):reference()[i]):measured(i)),done=scanned.size===n&&!issues.length;
 if(ic()){const r=reference(),d=done?offset(val,r):0,ok=val.map((x,i)=>same(x,r[i],d)),good=ok.filter(Boolean).length;
 return {val,done,ok,d,pass:good===n,summary:done?(good===n?'Match':'Mismatch')+' · '+good+'/'+n+' pins':scanned.size+' / '+n+' pins'}}
 const lim=bands[st.part],ok=val.map((v,i)=>{const b=i===1?lim?.[0]:i===19?lim?.[1]:null;return b?v>=b[0]&&v<=b[1]:null});
 const pass=lim?ok[1]&&ok[19]:null;
 return {val,done,ok,pass,summary:done?(pass==null?'Sweep complete':pass?'Pass · 2/2 points':'Fail · '+ok.filter(Boolean).length+'/2 points'):scanned.size+' / 31 points'}
}
const active=()=>ic()?st.idx:st.step-1,volts=(v,n=3)=>v===null||v>=3?'OL':fix(v,n)+' V';
function nodeHint(h){
 const sig=graph.signal(h);if(!sig)return 'Isolated strip';
 if(issues.length)return sig;
 if(sig==='VCC')return '5.100 V · positive reference';if(sig==='GND')return '0 V · Uno ground';
 if(ic()){
 if(sig==='EN')return 'EN · '+(enabled?'LOW · connected':'HIGH · isolated');
 if(/^S[0-3]$/.test(sig))return sig+' · '+((address>>Number(sig[1]))&1?'HIGH':'LOW');
 if(sig==='K')return enabled?'K → C'+address:'K · MUX isolated';
 return sig.startsWith('DUT')?'Pin '+sig.slice(4)+' · C'+(+sig.slice(4)-1):sig+' · DC inspection in diode mode'
 }
 const row=sweep()[active()],j=['PWM','N1','N2','N3','B','E','K','P5','P6','OUT'].indexOf(sig);
 if(j!==-1)return sig+' · '+fix(row[4+j])+' V to ground';
 if(sig==='DUT 2')return 'K · '+fix(row[10])+' V to ground';return sig
}
