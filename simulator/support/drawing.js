const rect=(x,y,w,h,r,c,more='')=>`<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${r}" fill="${c}" ${more}/>`;
const dot=(x,y,r,c,more='')=>`<circle cx="${x}" cy="${y}" r="${r}" fill="${c}" ${more}/>`;
const path=(d,c,w=1,fill='none',more='')=>`<path d="${d}" stroke="${c}" stroke-width="${w}" fill="${fill}" stroke-linecap="round" stroke-linejoin="round" ${more}/>`;
const txt=(x,y,t,size=12,c='#edfaff',bold=500,attr='')=>`<text x="${x}" y="${y}" text-anchor="middle" font-size="${size}" font-family="Segoe UI,Arial,sans-serif" fill="${c}" font-weight="${bold}" ${attr}>${t}</text>`;
const grad=(id,stops,vertical=false)=>`<linearGradient id="${id}" x2="${vertical?0:1}" y2="${vertical?1:0}">${stops.map((s,i)=>`<stop offset="${i/(stops.length-1)}" stop-color="${s}"/>`).join('')}</linearGradient>`;
const metal='url(#metal)',chip='url(#chip)',plastic='url(#plastic)',ink='#536171',shadow='filter="url(#drop)"';
$('defs').innerHTML=grad('metal',['#757d85','#dae2e7','#f8fafa','#b6bcc2','#737d88'])+grad('usb',['#87929f','#eef1f3','#c4cbd1','#f4f6f7','#9aa3ac'],true)+grad('chip',['#444951','#292e34','#191d23','#0d1015'],true)+grad('pcb',['#1286b3','#086998','#07618c'],true)+grad('plastic',['#fbfbf8','#e8ebeb','#fafafa'],true)+grad('band',['#996b45','#edd5a7','#f5e6c3','#c39262','#725239'],true)+grad('cap',['#faba47','#ed8c18','#a35105'],true)+grad('glass',['#802812','#ffb27e','#ee5d23','#a43214'],true)+
'<filter id="drop" x="-35%" y="-40%" width="180%" height="200%"><feDropShadow dx="1.5" dy="3" stdDeviation="2.4" flood-opacity=".36"/></filter><filter id="boardShadow" x="-20%" y="-25%" width="140%" height="160%"><feDropShadow dx="0" dy="7" stdDeviation="8" flood-opacity=".38"/></filter><g id="hole"><rect x="-5.6" y="-5.3" width="11.2" height="11.4" rx="1.7" fill="#fff"/><rect x="-5.3" y="-5.5" width="10.6" height="10.6" rx="1.7" fill="#b0b8bc"/><path d="M-5 -5H5L3 -3H-3L-5 5Z" fill="#839095"/><rect x="-3.15" y="-3.2" width="6.3" height="6.4" rx=".8" fill="#384249"/></g>';
function socket(h,uno=false){
 const [x,y]=sockets[h];
 return `<g data-hole="${h}" transform="translate(${x} ${y})">`+(uno?rect(-6.3,-6.4,12.6,12.8,1.4,'#30363b')+rect(-3.8,-4,7.6,8,.6,'#05080d')+path('M-3 3h6v-5','#9a845c',1.2):'<use href="#hole"/>')+dot(0,0,5.6,'transparent','class="edge"')+rect(-8,-8,16,16,1,'transparent')+'</g>'
}
function arduino(){
 let g='<g filter="url(#boardShadow)">'+path('M72 95H439L451 107V139L469 157V385L456 399V424H72Q63 424 63 415V104Q63 95 72 95Z','#064568',3,'url(#pcb)')+'</g>';
 g+=path('M73 98H437L448 109V141L466 159V383L454 397V420H73Q67 420 67 412V106Q67 98 73 98Z','#58b2cb',1.3);
 for(let i=0;i<14;i++){
 g+=path(`M${155+i*16} 123v${48+i*3}l${28-i*2} ${28-i*2}v${40+(i%3)*12}`,'#06608a',2)+path(`M${216+16*i} 396v-16l-10 -10v-31`,'#044f7c',2)}
 for(const [x,y] of [[82,115],[445,151],[449,378],[145,404]])g+=dot(x,y,10,'#98a5aa')+dot(x,y,8.3,'#d2d7d8')+dot(x,y,6.8,'#15252f');
 g+=rect(130,104,168,24,2,'#141b21')+rect(306,104,136,24,2,'#141b21')+rect(200,391,133,24,2,'#141b21')+rect(339,391,103,24,2,'#141b21');
 for(const k of [...digital,...bottom]){
 const [x,y]=sockets['@'+k],d=y===117,t=k.replace(/^D/,'').replace('GND2','GND').replace('GND3','GND');
 g+=socket('@'+k,true);
 const yy=d?142:376,vert=t.length>=3;
 if(['D9','A0','5V','GND'].includes(k))g+=rect(x-7,yy-(vert?16:11),14,vert?33:18,2,'#064b69');
 g+=txt(x,yy+(vert?3:2),t,vert?9.4:11,'#fff',600,vert?`transform="rotate(-90 ${x} ${yy})"`:'')
 }
 g+=txt(313,161,'DIGITAL   (PWM ~)',10.7)+txt(273,361,'POWER',10.8)+txt(388,361,'ANALOG IN',10.8);
 g+='<g '+shadow+'>'+rect(30,157,96,77,4,'url(#usb)','stroke="#8b969e" stroke-width="2"')+rect(29,157,9,77,1,metal)+rect(48,166,44,5,1,'#89939c')+rect(48,219,44,5,1,'#89939c');
 for(const y of [177,206])g+=rect(69,y,11,8,1,'#3d4549')+rect(71,y,7,5,1,'#78848e');
 g+=rect(50,333,86,53,4,chip)+rect(50,331,13,57,3,'#0c1117')+rect(54,337,4,46,2,'#424b50')+rect(114,341,14,36,2,'#171b1e');
 g+=rect(95,109,27,29,3,'url(#usb)')+dot(108.5,123,10,'#5e2622')+dot(108.5,122,8.6,'#ee5045')+dot(107,119,4,'#ff7362')+'</g>'+txt(109,150,'RESET',9);
 for(const x of [161,199])g+=dot(x,325,17,'#13212d',shadow)+dot(x,323,14,'url(#usb)')+path(`M${x-9} 323h18m-9-9v18`,'#808892',1.3);
 for(let i=0;i<14;i++){const x=230+14*i;g+=rect(x,277,7,70,1,metal)}
 g+='<g '+shadow+'>'+rect(220,282,207,60,4,'#0c1319')+rect(223,285,201,53,4,chip)+dot(232,328,3,'#888e90')+txt(323,315,'ATMEGA328P-PU',13,'#a0a4a3',600)+'</g>';
 g+='<g transform="rotate(45 167 214)">';
 for(let j=0;j<4;j++){g+='<g transform="rotate('+j*90+' 167 214)">';for(let i=0;i<8;i++)g+=rect(151+i*4.4,183,2.9,11,0,metal);g+='</g>'}
 g+=rect(146,193,42,42,2,chip)+dot(152,200,2,'#9a9da0')+'</g>';
 g+=rect(132,260,51,18,9,metal)+rect(137,263,41,12,6,'#b5bec7')+txt(158,272,'16.000',8,'#465361');
 for(const [x,y] of [[81,267],[81,283],[104,255],[104,273],[104,290],[201,181],[201,195],[201,209],[201,259],[239,165],[259,165],[145,159],[167,159],[149,291],[184,291],[372,179],[395,179],[376,254],[396,254]]){
 g+=rect(x,y,14,7,1,metal)+rect(x+3,y,8,7,0,x%2?'#303637':'#d6bb8d')}
 for(const [x,y] of [[434,224],[173,365]])for(let i=0;i<3;i++)for(let j=0;j<2;j++)g+=rect(x+j*10,y+i*10,10,10,1,'#151a20')+rect(x+j*10+3,y+i*10+3,4,4,0,'#dfbd65');
 for(const [x,y,t,c] of [[420,191,'ON','#9bfa5b'],[223,208,'TX','#ffc134'],[223,227,'RX','#ffc134'],[223,188,'L','#f7a322']])g+=txt(x+19,y+4,t,9)+rect(x-6,y-4,13,8,1,'#c6c7b7')+rect(x-3,y-4,7,8,1,c);
 g+=path('M307 216C290 191 267 190 267 212S290 239 307 216 347 188 347 212 324 239 307 216Z','#f0fdff',5.2)+path('M279 213h11m34 0h11m-5-5v10','#f0fdff',2.6)+txt(307,255,'ARDUINO',15,'#f4ffff',700,'letter-spacing="1.2"')+rect(360,203,57,32,7,'#f5ffff')+txt(388,226,'UNO',21,'#0b739a',800);
 return g+txt(264,497,'Arduino Uno',18,'#c6d4e0',550)
}
function breadboard(){
 let g='<g filter="url(#boardShadow)">'+rect(500,66,664,401,10,'#a0aab2')+rect(500,60,664,402,10,plastic)+'</g>';
 for(const y of [138,401])g+=rect(501,y,662,3,0,'#c9cfd1')+rect(501,y+3,662,1,0,'white');
 g+=rect(504,256,656,28,3,'#c8ccce')+rect(505,260,654,24,3,'#dfe2e2')+rect(505,284,654,2,0,'white');
 for(const y of [79,133,410,457])g+=path(`M530 ${y}H1134`,y===79||y===410?'#eb595a':'#4288c9',2);
 for(const [r,y] of Object.entries(ys)){
 const power='PMLN'.includes(r),plus='PL'.includes(r);
 for(const x of [517,1147])g+=txt(x,y+4,power?(plus?'+':'−'):r.toLowerCase(),power?17:14,power?(plus?'#e34448':'#357fc0'):ink,600);
 for(let i=1;i<=30;i++)g+=socket(r+i)}
 for(let i=1;i<=30;i++)if(i===1||i%5===0)for(const y of [152,396])g+=txt(xcol(i),y,i,11,ink,650);
 return g+txt(832,497,'LM358 tester  ·  Breadboard',18,'#c6d4e0',550)
}
function resistor(name,a,b){
 const [x,y]=sockets[a],[u,v]=sockets[b],length=Math.hypot(u-x,v-y),angle=Math.atan2(v-y,u-x)*180/Math.PI;
 const colors={R1:['#f47323','#f47323','#42210f'],R4:['#cc2821','#cc2821','#703616'],R5:['#cc2821','#cc2821','#171821'],R10:['#663518','#161617','#ca2923']};
 const shades=colors[name]||['#713213','#15161b',['R2','R3'].includes(name)?'#f28126':'#efcc2c'];
 let g=`<g data-fixed="${a}" transform="translate(${x} ${y}) rotate(${angle})">`+path(`M0 0H${length}`,'#747b7c',4)+path(`M0 -1H${length}`,'#e5ecee',1.8);
 g+=`<g transform="translate(${length/2} 0)" ${shadow}>`;
 if(name[0]==='C')g+=rect(-10,-16,20,32,7,'url(#cap)')+txt(0,4,'474',10,'#703f11',700,'transform="rotate(90)"');
 else{g+=path('M-22 -7Q-19 -10 -13 -9L-8 -7H8L13 -9Q22 -10 22 -6V6Q22 10 13 9L8 7H-8L-13 9Q-22 10 -22 6Z','#926c42',.7,'url(#band)');
 [...shades,'#bf923a'].forEach((c,i)=>{g+=rect([-16,-8,-1,12][i],i===0||i===3?-9:-7,4,i===0||i===3?18:14,0,c)});g+=rect(-20,-5,40,2,1,'#ffffff45')}
 return g+'</g></g>'
}
function dip(which){
 const amp=which==='amp',n=amp?8:count(),x=xcol(amp?st.amp:st.pos)-9,w=n*10-2;
 let g='';
 for(let i=0;i<n;i++){const h=pin(i,which),[a,b]=sockets[h],top=b<270;
 g+=`<g ${amp?'data-fixed="'+h+'"':'data-pin="'+i+'"'}>`+rect(a-5,top?b-2:b-15,10,18,1,metal,'class="leg"')+rect(a-8,top?b-8:b-12,16,21,2,'transparent')+'</g>'}
 g+=`<g data-drag="${which}" ${shadow}>`+rect(x,247,w,46,4,'#101419')+rect(x+1,248,w-2,42,4,chip)+rect(x+4,251,w-8,2,1,'#575c60');
 g+=dot(amp?x+w-9:x+9,amp?257:283,3.1,'#b9c1be')+path(amp?`M${x+w} 263a7 7 0 0 0 0 14`:`M${x} 263a7 7 0 0 1 0 14`,'#555b60',1.1,'#090b10');
 g+=txt(x+w/2,275,amp?'LM358':st.chip,15,'#ebeee9',600);
 return g+'</g>'
}
function drawPart(){
 const x=xcol(st.pos),y=300,rev=st.fault==='reverse';
 let g=`<g data-drag="dut" transform="translate(${x+40} ${y}) rotate(${rev?180:0})">`+path('M-40 0H40','#60686c',4)+path('M-40 -1H40','#e4e7e6',2);
 if(st.fault==='open')g=`<g data-drag="dut" transform="translate(${x+40} ${y})">`+path('M-40 0H-15M15 0H40','#656c78',4)+txt(0,-12,'OPEN',13,ink,700);
 else if(st.fault==='short')g+=path('M-40 0H40','#19222c',6);
 else if(st.part==='led')g+=dot(0,0,17,'#a62424',shadow)+dot(0,-1,14,'#ff362a')+dot(-5,-6,5,'#ffb7a7')+rect(10,-10,3,20,1,'#901e21');
 else if(st.part==='r1000')return '<g data-drag="dut">'+resistor('R10',pin(0),pin(1))+'</g>';
 else g+=rect(-21,-9,42,18,5,st.part==='1n4148'?'url(#glass)':chip,shadow)+rect(10,-9,6,18,0,st.part==='1n4148'?'#26262f':'#e1dfdf');
 return g+'</g>'
}
function components(){
 let g=fixtures.map(([r,a,b])=>resistor(r,a,b)).join('');
 const x=xcol(18);
 g+=`<g data-fixed="B18" ${shadow}>`+path(`M${x-20} 180l10 -12m10 12v-12m20 12l-10 -12`,'#757b7d',5)+path(`M${x-18} 167v-6a18 17 0 0 1 36 0v6Z`,'#181b21',2,chip)+txt(x,162,'3904',10,'white',550)+'</g>';
 return g+dip('amp')+(ic()?dip('dut'):drawPart())
}
function route(w){
 const [x,y]=sockets[resolve(w.a)],[u,v]=sockets[resolve(w.b)];
 const d=`M${x} ${y}`,end=` ${u} ${v}`;
 if(w.mux)return harnessRoute(w,x,y,u,v);
 switch(w.name){
 case 'PWM drive':return d+' C249 16 563 9'+end;
 case 'Vf output':return d+' C354 496 461 493 499 406 S574 291 640 301 S741 324'+end;
 case 'Supply':return d+' C274 518 555 513'+end;
 case 'Return':return d+' C288 494 565 493'+end;
 case 'Positive reference':return d+` C1140 385 ${u} 388`+end;
 case 'Rail bridge':return d+' C524 127 516 377'+end;
 case 'Common ground':return d+' C495 140 502 408'+end;
 case 'Collector':return d+' C909 258 895 266'+end;
 default:return d+` Q${(x+u)/2+(Math.abs(x-u)<8?9:0)} ${(y+v)/2-Math.min(21,Math.abs(x-u)*.24)}`+end
 }
}
function cable(d,c,i,thick=6.6){
 return `<g ${i<0?'pointer-events="none"':'data-wire="'+i+'"'} class="${i===selected?'picked':''}">`+path(d,'#03081344',thick+3,'none','transform="translate(1 2)"')+path(d,'#111a24',thick+1.6,'none','class="line"')+path(d,c,thick)+path(d,'#ffffff55',1.5,'none','transform="translate(-.6 -1.6)"')+path(d,'transparent',13)+'</g>'
}
function plugs(h,c){const [x,y]=sockets[h];return dot(x,y,6,'#1f2835')+dot(x,y,4.2,c)+dot(x-1,y-1,1.6,'#ffffffa6')}
function wires(){
 let g='';st.wires.forEach((w,i)=>{const ch=w.a.startsWith('#C'),c=ch?'#489dcc':palette[w.c];g+=cable(route(w),c,i,w.mux?(ch?3.6:4.5):6.6)+`<g data-wire="${i}">`+plugs(resolve(w.a),c)+plugs(resolve(w.b),c)+'</g>'});
 $('links').innerHTML=g
}
function showProbe(){
 muxState();if(ic())return;
 let i=ic()?st.idx:1,[x,y]=sockets[contact(i)],top=y<270,c=palette.Orange;
 const d=top?`M882 340 C955 384 892 125 ${x-48} 172 Q${x} 176 ${x} 220`:`M882 340 C889 407 ${x} 406 ${x} ${y}`;
 let g=cable(d,c,-1,6)+plugs('H18',c);
 g+=`<g pointer-events="none" transform="translate(${x} ${y}) rotate(${top?180:0})">`+path('M0 0V18','#727678',4)+path('M0 0V18','#e9eff2',2)+rect(-6,14,12,38,4,'#723814')+rect(-5.3,14,10.6,36,4,'#f88527')+rect(-8,14,16,5,2,'#ffad60')+rect(-3,20,2,25,1,'#ffbf71')+dot(0,0,7,'none','stroke="#ff8b22" stroke-width="3"')+'</g>';
 if(ic()){const [a,b]=sockets[pin(i)];g+=dot(a,b,5,c,'pointer-events="none"')+dot(a,b,2.5,'white','pointer-events="none"')}
 $('probe').innerHTML=g
}
