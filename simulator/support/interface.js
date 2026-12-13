const opt=(k,t,s)=>`<option value="${k}" ${s===String(k)?'selected':''}>${t}</option>`;
function configure(){
 const c=ic();
 for(const el of all('[data-tool]')){el.classList.toggle('on',el.dataset.tool===tool);el.setAttribute('aria-pressed',el.dataset.tool===tool)}
 $('colors').hidden=tool!=='wire';$('colors').innerHTML=Object.entries(palette).map(([k,v])=>`<button data-color="${k}" style="background:${v}" title="${k}" aria-label="${k} wire" class="${k===color?'current':''}"></button>`).join('');
 for(const k of ['ic','diode']){$(k).classList.toggle('on',st.mode===k);$(k).setAttribute('aria-pressed',st.mode===k)}
 $('model').innerHTML=c?['LM393','LM351','7404','7402','7421','7495','74191','4013'].map(k=>opt(k,k+' · '+devices[k],st.chip)).join(''):Object.keys(parts).map(k=>opt(k,parts[k],st.part)).join('');
 const faults={none:'None',open:'Open circuit',short:'Short circuit',...(c?{shift:'High drop (+180 mV)'}:st.part!=='r1000'?{reverse:'Reversed polarity'}:{})};
 $('fault').innerHTML=Object.keys(faults).map(k=>opt(k,faults[k],st.fault)).join('');
 $('badPin').hidden=!c||st.fault==='none';if(c)$('badPin').innerHTML=reference().map((v,i)=>v&&v!==null?opt(i+1,'Pin '+(i+1),String(st.bad)):'').join('');
 $('drive').hidden=c;$('muxSetup').hidden=!c;$('readTitle').textContent=c?'Pin reading':'Probe reading';$('current').value=st.step;$('chartTitle').textContent=c?'Pin signature':'I–V curve';
 $('undo').disabled=!historyBack.length;$('redo').disabled=!historyNext.length;
 $('pinTitle').textContent=c?'IC pinout':'Test device';
 $('place').innerHTML=`<span class="tiny mono muted">${st.pos}–${st.pos+(c?count()/2-1:4)}</span>`+
 [-1,1].map(n=>`<button data-move="${n}" class="icon border" title="Move ${n<0?'left':'right'}" aria-label="Move device ${n<0?'left':'right'}" ${!canMove('dut',st.pos+n)?'disabled':''}>${icon(n<0?'left':'right')}</button>`).join('');
 $('settingInfo').textContent=c?'Click a pin to sample its channel. '+(DATA.sample[st.chip]?'Uses saved meter readings.':'Replays firmware reference values.'):(st.part==='r1000'?'Compare voltage with current through the 1 kΩ check resistor.':st.fault==='reverse'?'Reversed polarity blocks forward current.':'The orange lead samples K. A band marks the diode cathode.')+' Select Probe to inspect DC node voltages.';
 $('source').textContent='Diode readings replay 31 settled steps per model from firmware v'+DATA.version+' running in the project’s DC simulator (5.10 V, R1 = 324 Ω). IC mode uses the LM351 and LM393 meter files and six firmware profiles. Only the two meter files supply independent values. The other six replay their own references. The 7402 values on pins 6 and 8 and the 7495 label are provisional. The full scan removes the median voltage offset on eligible pins.';
}
function meter(res){
 const c=ic(),i=active(),blocked=issues.length>0,v=res.val[i],run=!!timer;
 $('setpoint').textContent=fix(st.step/20,2)+' mA';
 $('run').innerHTML=icon(run?'stop':'play')+(run?'Stop':c?'Run scan':'Run sweep');$('run').classList.toggle('stop',run);
 $('live').className='tiny row '+(blocked||res.done&&res.pass===false?'bad':run?'amber':'good');
 $('live').innerHTML='<i class="dot"></i>'+(blocked?'Paused':run?'Running':c&&phase==='Complete'?'Complete':'Simulated');
 $('readout').className=blocked||res.ok[i]===false?'bad':'';
 $('readout').innerHTML=blocked||(c&&!scanned.has(i))?'—':v===null||v>=3?'OL':fix(v)+'<span>V</span>';
 $('where').textContent=c?(pinName(i).startsWith('Pin ')?pinName(i):'Pin '+(i+1)+' · '+pinName(i))+' · C'+i+' · '+contact(i):parts[st.part]+' · '+(st.fault==='none'?'K probe':$('fault').selectedOptions[0].textContent);
 const rows=c?[['Reference',volts(reference()[i])],['Fixed reference','Pin '+(common()+1)+' · '+resolve('ref')],['Scan offset',res.done?fix(res.d)+' V':'—'],['Closest profile',res.done?identify(res.val):'—']]:[['DUT current',blocked?'—':fix(sweep()[i][2],4)+' mA'],['PWM duty',blocked?'—':fix(Math.round(st.step/20/(5100*2222/22222/324)*4096)/4096*100,1)+'%'],['A0 reading',blocked?'—':fix(v,4)+' V']];
 $('meterInfo').innerHTML=rows.map(([k,t])=>`<span>${k}</span><b>${t}</b>`).join('');
 let msg=blocked?issues[0]:run?(c?phase+' · pin '+(i+1)+' of '+count():'Sweeping point '+(i+1)+' of 31'):start?label(start)+' selected. Click another free socket.':tool==='wire'?'Click two free sockets to add a jumper.':tool==='probe'?'Click a pin or socket to inspect it.':c&&res.done?res.summary:'Wiring verified';
 $('message').innerHTML=icon(blocked||res.done&&res.pass===false?'warn':tool==='wire'?'wire':tool==='probe'?'probe':'check')+msg;$('message').className='row '+(blocked||res.done&&res.pass===false?'bad':run?'amber':'good');
 $('status').innerHTML='<span class="tag">Uno R3 &nbsp;·&nbsp; </span>5.10 V &nbsp;·&nbsp; R1 324 Ω';
 const btn=j=>`<button data-index="${j}" class="${i===j?'active':!blocked&&scanned.has(j)?res.ok[j]?'tested':'bad':''}" title="Probe pin ${j+1} at ${contact(j)}" ${i===j?'aria-current="true"':''}><span>${pinName(j)}</span><i>${j+1}</i></button>`;
 $('pinmap').innerHTML=c?Array.from({length:count()/2},(_,j)=>'<div class="pinline">'+btn(j)+btn(count()-1-j)+'</div>').join(''):'';
 $('pinmap').hidden=!c;
 $('csv').disabled=blocked||!scanned.size;
 for(const e of all('[data-tab]'))e.classList.toggle('on',e.dataset.tab===tab)
}
function chart(res){
 const c=ic(),n=res.val.length,width=Math.max(280,$('out').clientWidth-($('out').clientWidth<600?25:48));
 const r=c?reference():[], full=issues.length===0,limit=c?Math.max(1,Math.ceil(Math.max(...r,...res.val.filter(v=>v<3))*2)/2):Math.max(.4,Math.ceil(Math.max(...res.val)*5)/5);
 const left=43,right=width-12,w=right-left,base=118,y=v=>base-(v||0)/limit*100,
 x=j=>left+(j+(c?.5:0))*w/(c?n:n-1),bw=Math.min(42,.53*w/n);
 let g='';
 for(let j=0;j<=4;j++){const v=limit*j/4;g+=path(`M${left} ${y(v)}H${right}`,'#324250',1,'none',j?'stroke-dasharray="4 5"':'')+txt(left-8,y(v)+4,fix(v,2),11,'#aabcd0',500,'style="text-anchor:end"')}
 if(c){
 for(let j=0;j<n;j++){
 const u=x(j),seen=full&&scanned.has(j),v=res.val[j],b=seen?v:r[j],col=res.ok[j]===false?'#ff887f':j===active()?'#ffb264':'#51dabb';
 g+=`<g data-index="${j}"><title>Pin ${j+1} · ${pinName(j)} · ${seen?volts(v):'Reference '+volts(r[j])}</title>`+rect(u-w/n*.5,0,w/n,144,0,'transparent');
 if(seen)g+=rect(u-bw/2,y(v)-(!v?2:0),bw,Math.max(base-y(v),2),2.4,col);
 g+=rect(u-bw/2-2,y(r[j])-1,bw+4,Math.max(base-y(r[j])+1,2),3,'none','stroke="#adbed1" stroke-width="1.2" stroke-dasharray="3 2"');
 if(w/n>=40||b===null)g+=txt(u,Math.max(12,y(b)-7),b===null?'OL':!b?'0':fix(b,3),11,seen?col:'#bed0de',600);
 g+=txt(u,137,j+1,12,j===active()?'#ffbd77':'#bccddb',600)+'</g>'
 }
 }else{
 const pts=res.val.map((v,j)=>[x(j),y(v)]);let line='';
 pts.forEach(([u,b],j)=>{if(full&&scanned.has(j))line+=(scanned.has(j-1)?'L':'M')+u+' '+b+' '});
 if(line)g+=path(line,'#51dabb',2.5);
 pts.forEach(([u,b],j)=>{g+=`<g data-index="${j}"><title>${fix((j+1)/20,2)} mA drive · ${scanned.has(j)?volts(res.val[j]):'Select to sample'}</title>`+rect(u-w/60,0,w/30,142,0,'transparent');
 if(full&&scanned.has(j))g+=dot(u,b,j===active()?5:res.ok[j]!==null?4:2.5,j===active()?'#ffb264':res.ok[j]===false?'#ff887f':'#51dabb');
 if(j%(w>520?5:10)===0)g+=txt(u,137,fix((j+1)/20,2),11,'#bccddb');g+='</g>'})
 }
 const summary=full?res.summary+((res.done&&res.pass===false&&c)?' · Check pin '+(res.ok.indexOf(false)+1):''):'Check wiring';
 return `<div class="chart"><div class="chartHead between"><div class="row legend"><span>${c?'Vf (V)':'Vf (V) vs. PWM drive (mA)'}</span><span><i></i>${c?'Scanned':'ADC'}</span>${c?'<span><i class="ref"></i>Reference</span>':''}<span><i class="focus"></i>Selected</span></div><strong class="${!full||res.done&&res.pass===false?'bad':res.done?'good':''}">${summary}</strong></div><svg viewBox="0 0 ${width} 146" preserveAspectRatio="none" role="group" aria-label="${c?'Voltage per pin':'Diode sweep'}">${g}</svg></div>`
}
const table=(head,body)=>'<table><thead><tr>'+head.map(h=>'<th>'+h+'</th>').join('')+'</tr></thead><tbody>'+body.join('')+'</tbody></table>';
function readingTable(res){
 const c=ic(),rows=res.val.map((v,i)=>{
 const seen=scanned.has(i)&&!issues.length,ok=res.ok[i],ref=c?volts(reference()[i]):bands[st.part]?.[i===1?0:i===19?1:2]?.join('–')||'—';
 return `<tr data-index="${i}" class="${active()===i?'amber':''}"><td>${c?(i+1)+' / C'+i:fix((i+1)/20,2)}</td><td>${c?pinName(i):seen?fix(sweep()[i][2],4):'—'}</td><td>${seen?volts(v,c?3:4):'—'}</td><td>${ref}</td><td class="${!seen||ok==null?'muted':ok?'good':'bad'}">${!seen?'Pending':ok==null?'Sampled':ok?c?'Match':'Pass':c?'Mismatch':'Fail'}</td></tr>`});
 return table(c?['Pin / MUX','Function','Measured','Reference','Result']:['PWM (mA)','DUT (mA)','ADC','Band (V)','Result'],rows)
}
function wiring(){
 const rows=st.wires.map((w,i)=>`<tr><td class="name"><span style="color:${palette[w.c]};display:inline-block;width:17px;border-radius:4px;border:1px solid #aabacc77;height:7px;background:currentColor"></span> &nbsp;${w.name}</td><td>${label(resolve(w.a))}</td><td>${label(resolve(w.b))}</td><td><button class="mini" data-cut="${i}" title="Remove ${w.name}" aria-label="Remove ${w.name}">${icon('trash')}</button></td></tr>`);
 if(!ic())rows.push(`<tr><td class="name">K probe · movable</td><td>H18</td><td>${contact(ic()?st.idx:1)}</td><td></td></tr>`);
 return `<div class="between"><b class="${issues.length?'bad':'good'}">${issues.length?issues.length+' wiring issues':'Connected'}</b><div class="row"><button class="border mini" data-act="clear">Clear wires</button><button class="border mini" data-act="restore">Restore wiring</button></div></div>`+(issues.length?'<div class="warning">'+issues.join('<br>')+'</div>':'')+table(['Jumper','From','To',''],rows)+(ic()?table(['Channel','S3–S0','IC pin','Contact'],reference().map((_,j)=>'<tr data-index="'+j+'"><td>C'+j+'</td><td>'+bits(j)+'</td><td>'+(j+1)+'</td><td>'+contact(j)+'</td></tr>')):'')+table(['Part','Value','Lead 1','Lead 2'],fixtures.map(([k,a,b,v])=>`<tr><td>${k}</td><td>${v}</td><td>${a}</td><td>${b}</td></tr>`))+table(['Package','Pin','Role','Hole'],[...['Base drive','Emitter feedback','Filter input','Ground','Half supply','Feedback','Vf output','Supply'].map((v,i)=>`<tr><td>LM358</td><td>${i+1}</td><td>${v}</td><td>${pin(i,'amp')}</td></tr>`),...['Emitter','Base','Collector'].map((v,i)=>`<tr><td>2N3904</td><td>${i+1}</td><td>${v}</td><td>B${17+i}</td></tr>`),...Array.from({length:count()},(_,i)=>`<tr><td>${ic()?st.chip:parts[st.part]}</td><td>${i+1}</td><td>${ic()?pinName(i):i?'K side':'Anode side'}</td><td>${pin(i)}</td></tr>`)])
}
function renderOutput(res=results()){
 const out=$('out'),scroll=out.scrollTop;out.innerHTML=tab==='chart'?chart(res):tab==='table'?readingTable(res):wiring();out.scrollTop=scroll
}
function update(){const res=results();showProbe();meter(res);renderOutput(res)}
function render(){validate();configure();$('breakout').innerHTML=drawModule();camera();$('parts').innerHTML=components();wires();update()}
function halt(state='Stopped'){clearTimeout(timer);clearInterval(timer);timer=null;disableMux(state)}
function cancel(){clearHighlight();selected=-1;start='';$('preview').innerHTML='';$('toast').hidden=true;$('tip').hidden=true;clearTimeout(notice);all('.hot').forEach(el=>el.classList.remove('hot'))}
function saveState(){historyBack.push(JSON.stringify(st));if(historyBack.length>70)historyBack.shift();historyNext=[]}
function change(f){halt();cancel();saveState();f();validate();initializeReadings();render()}
function recall(a,b){if(!a.length)return;halt();cancel();b.push(JSON.stringify(st));st=JSON.parse(a.pop());validate();initializeReadings();render()}
function toast(str,persist=false){clearTimeout(notice);$('toast').innerHTML=str;$('toast').hidden=false;if(!persist)notice=setTimeout(()=>$('toast').hidden=true,4000)}
function sample(i){
 if(issues.length){toast(issues[0]+' · See Wiring');return}
 halt();if(ic()){st.idx=i;pollPin(i)}else{st.step=i+1;scanned.add(i)}$('current').value=st.step;update()
}
function runTest(){
 if(timer){halt();update();return}
 cancel();chooseTool('select');if(issues.length){tab='wires';update();toast('Fix the wiring before testing.');return}
 scanned.clear();tab='chart';if(ic()){runMux();return}let p=0,n=31;
 function step(){if(ic())st.idx=p;else st.step=p+1;scanned.add(p++);$('current').value=st.step;if(p===n)halt();update()}
 timer=setInterval(step,ic()?380:90);step()
}
function exportData(){
 const r=results(),c=ic(),rows=[c?'device,fault,fault_pin,pin,channel,S3_S2_S1_S0,name,vf_V,ref_V,offset_V,match':'device,fault,pwm_mA,reported_mA,dut_sim_mA,vf_V,state,band_test'];
 r.val.forEach((v,i)=>{if(!scanned.has(i))return;
 rows.push((c?[st.chip,st.fault,st.fault==='none'?'':st.bad,i+1,'C'+i,bits(i),pinName(i),v??'OL',reference()[i]??'OL',fix(r.d),r.ok[i]?'yes':'no']:[st.part,st.fault,fix((i+1)/20,2),sweep()[i][0],sweep()[i][2],v,v>=3?'OL':v<.1?'SHORT':'OK',r.ok[i]===null?'':r.ok[i]?'PASS':'FAIL']).join(','))});
 const link=document.createElement('a');link.href=URL.createObjectURL(new Blob(['\ufeff'+rows.join('\r\n')],{type:'text/csv;charset=utf-8'}));link.download='simulated-'+(c?st.chip:st.part)+'-'+st.fault+'.csv';link.click();setTimeout(()=>URL.revokeObjectURL(link.href),1500)
}
