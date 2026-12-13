const scene=$('scene');
function camera(factor=zoom,point=center){
 const old=zoom,wide=ic()?1518:1190,high=ic()?582:530,top=ic()?-44:0;
 if(zoom===1&&factor===1)center=[wide/2,high/2+top];zoom=clamp(factor,1,4.5);
 center=center.map((v,k)=>{const b=k?high:wide,p=k?top:0;return clamp(point[k]+(v-point[k])*old/zoom,p+b/zoom/2,p+b-b/zoom/2)});
 const w=wide/zoom,h=high/zoom;scene.setAttribute('viewBox',[center[0]-w/2,center[1]-h/2,w,h].join(' '));
 $('scale').textContent=Math.round(100*zoom)+'%';$('minus').disabled=zoom===1;$('plus').disabled=zoom===4.5
}
function point(e){return new DOMPoint(e.clientX,e.clientY).matrixTransform(scene.getScreenCTM().inverse())}
function canMove(which,col){
 const amp=which==='amp',width=amp?4:ic()?count()/2:5;
 if(col<1||col+width-1>30||(!amp&&col<20))return false;
 if(amp&&col<=st.pos+(ic()?count()/2:5)-1&&col+3>=st.pos)return false;
 if(!amp&&st.amp<=col+width-1&&st.amp+3>=col)return false;
 for(let i=0;i<(amp?8:count());i++){
 const h=pin(i,which,col);
 if(fixed[h]||st.wires.some(w=>w.a===h||w.b===h))return false
 }
 return true
}
function move(which,col){
 if(!canMove(which,col)){toast(which==='dut'?'Use free columns 20–30 for the test device.':'Those holes are occupied or outside the board.');return}
 if(st[which==='amp'?'amp':'pos']!==col)change(()=>{st[which==='amp'?'amp':'pos']=col})
}
function switchModel(kind,key){
 change(()=>{st.mode=kind;st.idx=0;st.fault='none';st.bad=2;if(ic()){if(key)st.chip=key;st.pos=count()===8?24:22}else{if(key)st.part=key;st.pos=24;st.step=13}
 if(st.amp>=st.pos-3)st.amp=12;syncHarness();tab='chart';camera(1)})
}
function removeWire(i){change(()=>st.wires.splice(i,1))}
function chooseTool(k){cancel();tool=k;scene.classList.toggle('wiring',tool==='wire');wires();configure();meter(results())}
function connect(h){
 const used=graph.seen[h]||(!ic()&&h==='H18'?'K probe':null);
 if(used){toast(label(h)+' is occupied by '+used+'. Use another hole in the same strip.');return}
 if(!start){start=h;highlight(h);scene.querySelector('[data-hole="'+h+'"]').classList.add('hot');meter(results());toast('From '+label(h)+' · Select the second socket or press Esc.',true);return}
 if(h===start){chooseTool('wire');return}
 if(graph.find(h)===graph.find(start)){toast('Those sockets already share a connection.');return}
 const a=start;change(()=>st.wires.push({a,b:h,c:color,name:'Jumper'}))
}
function hit(e){return e.target.closest('[data-hole],[data-pin],[data-fixed],[data-drag],[data-wire]')}
function inspect(el){
 const h=el.dataset.hole||el.dataset.fixed;
 if(h)return label(h)+' · '+(graph.seen[h]?graph.seen[h]+' · ':'')+nodeHint(h);
 if(el.dataset.wire!=null){const w=st.wires[+el.dataset.wire];return w?w.name+' · '+label(resolve(w.a))+' → '+label(resolve(w.b)):''}
 if(el.dataset.pin!=null){const i=+el.dataset.pin;return (pinName(i).startsWith('Pin ')?pinName(i):'Pin '+(i+1)+' · '+pinName(i))+' · '+pin(i)}
 return el.dataset.drag==='amp'?'LM358 · notch right · pin 1 at '+pin(0,'amp'):(ic()?st.chip:parts[st.part])+' · Drag along the center gap'
}
function clearHighlight(){all('#scene .lit').forEach(el=>el.classList.remove('lit'))}
function highlight(h){
 clearHighlight();if(!h||!graph)return;
 const id=graph.find(h);
 all('[data-hole]').forEach(el=>{if(graph.find(el.dataset.hole)===id)el.classList.add('lit')});
 all('[data-wire]').forEach(el=>{const w=st.wires[el.dataset.wire];if(w&&graph.find(resolve(w.a))===id)el.classList.add('lit')})
}
function boardClick(el){
 if(!el){chooseTool(tool);return}
 const h=el.dataset.hole||el.dataset.fixed,k=el.dataset.wire;
 if(tool==='wire'&&h){connect(h);return}
 if(k!=null){
 const w=st.wires[k];if(tool==='probe'){if(ic()&&w.a.startsWith('#C')&&Number(w.a.slice(2))<count()){sample(Number(w.a.slice(2)));return}toast(inspect(el)+' · '+nodeHint(resolve(w.a)));return}
 cancel();selected=+k;wires();toast(inspect(el)+' <button class="border" data-cut="'+k+'">Remove</button> <button class="icon" data-act="cancel" aria-label="Cancel">'+icon('x')+'</button>',true);return
 }
 if(el.dataset.pin!=null){sample(+el.dataset.pin);return}
 if(h&&ic()&&h.startsWith('#C')&&+h.slice(2)<count()){sample(+h.slice(2));return}
 if(h&&ic()){let i=reference().findIndex((_,i)=>net(pin(i))===net(h));if(i>=0){sample(i);return}}
 toast(inspect(el))
}
scene.addEventListener('pointerdown',e=>{
 if(e.button!==0)return;
 const el=hit(e),pos=point(e),which=el?.dataset.drag;
 drag={x:e.clientX,y:e.clientY,el,which:tool==='select'?which:null,from:pos.x,center:[...center],moved:false};
 if(tool==='select'&&el?.dataset.wire!=null){
 const index=+el.dataset.wire,w=st.wires[index];
 for(const end of ['a','b']){
 const [x,y]=sockets[resolve(w[end])];
 if(Math.hypot(pos.x-x,pos.y-y)<10)drag.cable={index,end,other:resolve(w[end==='a'?'b':'a'])}
 }
 }
 scene.setPointerCapture(e.pointerId);$('tip').hidden=true
});
scene.addEventListener('pointermove',e=>{
 const p=point(e);
 if(drag){
 const dx=e.clientX-drag.x,dy=e.clientY-drag.y;if(!drag.moved&&Math.hypot(dx,dy)<4)return;drag.moved=true;
 if(drag.cable){
 scene.classList.add('moving');
 const pair=drag.cable,[x,y]=sockets[pair.other],w=st.wires[pair.index];
 $('preview').innerHTML=path('M'+x+' '+y+' L'+p.x+' '+p.y,palette[w.c],5);
 }else if(drag.which){
 const amp=drag.which==='amp',col=(amp?st.amp:st.pos)+Math.round((p.x-drag.from)/20);drag.col=col;
 const ok=canMove(drag.which,col),c=ok?'#039577':'#d33c35';
 $('preview').innerHTML=rect(xcol(col)-10,225,amp?80:ic()?count()*10:100,90,5,c+'44','stroke="'+c+'" stroke-width="3"')+txt(xcol(col)+20,216,'Col '+col,15,c,700)
 }else if(tool==='wire'&&drag.el?.dataset.hole){
 const [x,y]=sockets[drag.el.dataset.hole];$('preview').innerHTML=path('M'+x+' '+y+' L'+p.x+' '+p.y,palette[color],5)
 }else{const s=scene.getScreenCTM().a;center=[drag.center[0]-dx/s,drag.center[1]-dy/s];scene.classList.add('drag');camera()}
 return
 }
 if(start){const [x,y]=sockets[start];$('preview').innerHTML=path('M'+x+' '+y+' L'+p.x+' '+p.y,palette[color],4,'none','stroke-dasharray="7 6"')}
 const el=hit(e),tip=$('tip');if(tool!=='select')highlight(el?.dataset.hole||el?.dataset.fixed);tip.hidden=!el||e.pointerType==='touch';if(!tip.hidden){tip.textContent=inspect(el);tip.style.left=Math.min(e.clientX+15,innerWidth-tip.offsetWidth-10)+'px';tip.style.top=Math.max(6,e.clientY-tip.offsetHeight-14)+'px'}
});
scene.addEventListener('pointerup',e=>{
 if(!drag)return;const d=drag;drag=null;$('preview').innerHTML='';scene.classList.remove('drag','moving');
 if(!d.moved)boardClick(d.el);
 else if(d.cable){
 const {index,end,other}=d.cable,w=st.wires[index];
 const target=document.elementFromPoint(e.clientX,e.clientY)?.closest('[data-hole]')?.dataset.hole;
 if(target===resolve(w[end]))return;
 if(!target||graph.seen[target]||net(target)===net(other)){toast('Drop the wire end on a free socket.');return}
 change(()=>{w[end]=target;w.name='Jumper';if(w.mux)w.mux='edited'})
 }
 else if(d.which)move(d.which,d.col);
 else if(tool==='wire'&&d.el?.dataset.hole){const target=document.elementFromPoint(e.clientX,e.clientY)?.closest('[data-hole]');if(target){if(!start)connect(d.el.dataset.hole);if(start)connect(target.dataset.hole)}}
});
scene.addEventListener('pointercancel',()=>{drag=null;scene.classList.remove('drag','moving');cancel()});
scene.addEventListener('pointerleave',()=>{$('tip').hidden=true;clearHighlight()});
scene.addEventListener('wheel',e=>{e.preventDefault();const p=point(e);camera(zoom*(e.deltaY>0?.85:1.18),[p.x,p.y])},{passive:false});
document.addEventListener('click',e=>{
 const btn=e.target.closest('button'),tr=e.target.closest('[data-index]');if(tr){sample(+tr.dataset.index);return}
 if(!btn)return;const d=btn.dataset;
 if(d.tool)chooseTool(d.tool);
 if(d.color){color=d.color;configure()}
 if(d.tab){tab=d.tab;$('out').scrollTop=0;update()}
 if(d.move)move('dut',st.pos+Number(d.move));
 if(d.cut!=null)removeWire(+d.cut);
 if(d.act==='clear')change(()=>st.wires=[]);
 if(d.act==='restore')change(()=>{st.amp=12;st.wires=standard();syncHarness()});
 if(d.act==='cancel')chooseTool(tool)
});
$('ic').onclick=()=>{if(!ic())switchModel('ic')};$('diode').onclick=()=>{if(ic())switchModel('diode')};
$('model').onchange=e=>switchModel(st.mode,e.target.value);
$('fault').onchange=e=>change(()=>{st.fault=e.target.value;if(ic()){st.idx=st.bad-1}});
$('badPin').onchange=e=>change(()=>{st.bad=+e.target.value;st.idx=st.bad-1});
$('current').oninput=e=>{const i=+e.target.value-1;if(issues.length){st.step=i+1;update()}else sample(i)};
$('run').onclick=runTest;$('csv').onclick=exportData;
$('guide').onclick=()=>{halt();update();$('help').showModal()};$('close').onclick=()=>$('help').close();
$('undo').onclick=()=>recall(historyBack,historyNext);$('redo').onclick=()=>recall(historyNext,historyBack);
$('reset').onclick=()=>{change(()=>{st=initial();tab='chart'});chooseTool('select');camera(1)};
$('plus').onclick=()=>camera(zoom*1.3);$('minus').onclick=()=>camera(zoom/1.3);$('fit').onclick=()=>camera(1);
document.addEventListener('keydown',e=>{
 if($('help').open||['INPUT','SELECT'].includes(e.target.tagName))return;
 const k=e.key.toLowerCase();if(e.ctrlKey||e.metaKey){if(['z','y'].includes(k)){e.preventDefault();$(k==='y'||e.shiftKey?'redo':'undo').click()}return}
 if(k==='escape')chooseTool('select');if(k==='delete'&&selected>=0)removeWire(selected);
 if(['s','w','p'].includes(k))chooseTool(({s:'select',w:'wire',p:'probe'})[k])
});
$('hardware').innerHTML=arduino()+breadboard();camera();validate();initializeReadings();render();
new ResizeObserver(()=>{if(tab==='chart')renderOutput()}).observe($('out'));
