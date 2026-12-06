(function(){
'use strict';
const APP='roboslam';
const $=id=>document.getElementById(id);
const clamp01=v=>v<0?0:v>1?1:v;
const NN=['C','C#','D','D#','E','F','F#','G','G#','A','A#','B'];
const nn=n=>NN[((n%12)+12)%12]+(Math.floor(n/12)-1);
const PR=__PARAMS__, PRESETS=__PRESETS__;
const VI=PR.v, SI=PR.s;
const V={}, S={};VI.forEach((p,i)=>V[p.id]=i);SI.forEach((p,i)=>S[p.id]=i);
const WAVES=['SAW','SUPER','PULSE','NOISE'];
const WASM_B64='__WASM__', VOICE_B64='__VOICE__';
const WORKLET_SRC=__WORKLET__;
function b64(s){const b=atob(s),u=new Uint8Array(b.length);for(let i=0;i<b.length;i++)u[i]=b.charCodeAt(i);return u.buffer;}

/* ---------- presets come from the engine itself ---------- */
const PV=(()=>{
  const wasi=new Proxy({},{get:()=>()=>0});
  const e=new WebAssembly.Instance(new WebAssembly.Module(b64(WASM_B64)),{wasi_snapshot_preview1:wasi}).exports;
  if(e._initialize)e._initialize();
  const out=[];
  for(let i=0;i<e.rs_preset_count();i++){e.rs_preset(i);
    out.push({v:Array.from(new Float32Array(e.memory.buffer,e.rs_preset_v(),VI.length)),s:Array.from(new Float32Array(e.memory.buffer,e.rs_preset_s(),SI.length))});}
  return out;
})();

/* ---------- state ---------- */
const DEF={v:PV[0].v.slice(),s:PV[0].s.slice(),preset:0,carrier:0,base:48,midiIn:''};
let P;
try{P=Object.assign(JSON.parse(JSON.stringify(DEF)),JSON.parse(localStorage.getItem(APP)||'{}'));}catch(e){P=JSON.parse(JSON.stringify(DEF));}
if(!Array.isArray(P.v)||P.v.length!==VI.length)P.v=DEF.v.slice();
if(!Array.isArray(P.s)||P.s.length!==SI.length)P.s=DEF.s.slice();
let saveT=0;function save(){clearTimeout(saveT);saveT=setTimeout(()=>{try{localStorage.setItem(APP,JSON.stringify(P));}catch(e){}},250);}
const renders=[];function renderAll(){renders.forEach(f=>f());}

/* ---------- value mapping ---------- */
const toF=(p,v)=>Math.pow(clamp01((v-p.lo)/(p.hi-p.lo)),1/p.skew);
function fromF(p,f){let v=p.lo+(p.hi-p.lo)*Math.pow(clamp01(f),p.skew);
  if(p.steps)v=Math.round(v);else v=+v.toPrecision(4);return Math.min(p.hi,Math.max(p.lo,v));}
function fmt(p,v){
  switch(p.unit){
    case 'Hz':return v>=1000?(v/1000).toFixed(v>=10000?1:2)+' kHz':(v<10?v.toFixed(2):Math.round(v))+' Hz';
    case 'ms':return v>=1000?(v/1000).toFixed(2)+' s':(v<10?v.toFixed(1):Math.round(v))+' ms';
    case 'dB':return (v>0?'+':'')+v.toFixed(1)+' dB';
    case 'st':return (v>0?'+':'')+v.toFixed(1)+' st';
    case '%':return Math.round(v*100)+'%';
    default:return p.steps?String(Math.round(v)):v.toFixed(2);
  }
}

/* ---------- audio ---------- */
let ctx=null,node=null,starting=null;
let vSrc=null,vKind=null,micStream=null,cSrc=null,cBuf=null,cName='';
let demoBuf=null,demoT0=0,demoIdx=-1,autoChords=false,demoNotes=[];
function status(t,err){const s=$('status');s.textContent=t;s.className=err?'err':'';}
function post(m){if(node)node.port.postMessage(m);}
function pushAll(){P.v.forEach((v,i)=>post({t:'v',id:i,v}));P.s.forEach((v,i)=>post({t:'s',id:i,v}));post({t:'mode',v:P.carrier});}
function ensureAudio(){
  if(node){if(ctx.state!=='running')ctx.resume();return Promise.resolve(true);}
  if(starting)return starting;
  starting=(async()=>{
    try{
      const AC=window.AudioContext||window.webkitAudioContext;
      ctx=new AC({latencyHint:'interactive'});
      const url=URL.createObjectURL(new Blob([WORKLET_SRC],{type:'text/javascript'}));
      await ctx.audioWorklet.addModule(url);
      node=new AudioWorkletNode(ctx,'roboslam',{numberOfInputs:2,numberOfOutputs:1,outputChannelCount:[2],
        channelCountMode:'explicit',channelCount:2,processorOptions:{wasm:b64(WASM_B64)}});
      node.port.onmessage=onWorklet;
      node.connect(ctx.destination);
      pushAll();
      if(ctx.state!=='running')await ctx.resume();
      show('READY','Play keys, or press DEMO / MIC');
      return true;
    }catch(e){status('Audio could not start: '+e.message,true);ctx=null;starting=null;return false;}
  })();
  return starting;
}
['pointerdown','keydown'].forEach(t=>addEventListener(t,()=>{ensureAudio();},{capture:true}));

function stopVoice(){
  if(vSrc){try{vSrc.stop&&vSrc.stop();}catch(e){}vSrc.disconnect();vSrc=null;}
  if(micStream){micStream.getTracks().forEach(t=>t.stop());micStream=null;}
  if(vKind==='demo')stopDemoChords();
  vKind=null;renderAll();
}
async function loadDemo(){
  if(demoBuf)return demoBuf;
  const b=await ctx.decodeAudioData(b64(VOICE_B64));
  const gap=Math.round(ctx.sampleRate*.55),out=ctx.createBuffer(1,b.length+gap,ctx.sampleRate);
  out.getChannelData(0).set(b.getChannelData(0));
  return demoBuf=out;
}
async function toggleDemo(){
  if(vKind==='demo'){stopVoice();show('DEMO','OFF');status('Demo off.');return;}
  if(!await ensureAudio())return;
  stopVoice();
  try{
    const buf=await loadDemo();
    const s=ctx.createBufferSource();s.buffer=buf;s.loop=true;s.connect(node,0,0);
    demoT0=ctx.currentTime+.05;s.start(demoT0);vSrc=s;vKind='demo';
    autoChords=P.carrier!==1;demoIdx=-1;
    status(autoChords?'Demo voice with chords. Play the keys to take over the chords.':'Demo voice through your carrier file.');
    renderAll();
  }catch(e){status('Could not play the demo voice: '+e.message,true);}
}
const CHORDS=[['Am',[57,60,64,69],45],['F',[53,57,60,65],41],['C',[55,60,64,67],48],['G',[55,59,62,67],43]];
function demoTick(){
  if(vKind!=='demo'||!autoChords||!demoBuf)return;
  const per=demoBuf.duration,idx=Math.floor((ctx.currentTime-demoT0+.08)/per);
  if(idx===demoIdx)return;demoIdx=idx;
  const c=CHORDS[((idx%CHORDS.length)+CHORDS.length)%CHORDS.length];
  demoNotes.forEach(n=>post({t:'off',n}));
  demoNotes=P.s[S.mono]>.5?[c[2]]:c[1];
  demoNotes.forEach(n=>post({t:'on',n,vel:.85}));
  show('DEMO',c[0]+' chord · '+(PRESETS[P.preset]?PRESETS[P.preset].name:''));
}
function stopDemoChords(){demoNotes.forEach(n=>post({t:'off',n}));demoNotes=[];autoChords=false;}
setInterval(()=>{if(ctx)demoTick();},30);

async function toggleMic(){
  if(vKind==='mic'){stopVoice();show('MIC','OFF');status('Mic off.');return;}
  if(!await ensureAudio())return;
  stopVoice();
  try{
    micStream=await navigator.mediaDevices.getUserMedia({audio:{echoCancellation:false,noiseSuppression:false,autoGainControl:false}});
    vSrc=ctx.createMediaStreamSource(micStream);vSrc.connect(node,0,0);vKind='mic';
    status('Mic on. Use headphones so the speakers do not feed back into the mic.');show('MIC','ON · talk or sing');renderAll();
  }catch(e){status('Microphone not available: '+e.message,true);}
}
async function loadVoiceFile(file){
  if(!file||!await ensureAudio())return;
  try{
    const buf=await ctx.decodeAudioData(await file.arrayBuffer());
    stopVoice();
    const s=ctx.createBufferSource();s.buffer=buf;s.loop=true;s.connect(node,0,0);s.start();vSrc=s;vKind='file';
    status('Voice file: '+file.name+' (looping).');show('VOICE FILE',file.name);renderAll();
  }catch(e){status('Could not read that audio file.',true);}
}
async function loadCarrierFile(file){
  if(!file||!await ensureAudio())return;
  try{
    cBuf=await ctx.decodeAudioData(await file.arrayBuffer());cName=file.name;
    $('cname').textContent=file.name;
    if(P.carrier===0)setCarrier(1);else startCarrier();
    show('CARRIER FILE',file.name);
  }catch(e){status('Could not read that audio file.',true);}
}
function startCarrier(){
  if(cSrc){try{cSrc.stop();}catch(e){}cSrc.disconnect();cSrc=null;}
  if(!cBuf||P.carrier===0||!ctx)return;
  cSrc=ctx.createBufferSource();cSrc.buffer=cBuf;cSrc.loop=true;cSrc.connect(node,0,1);cSrc.start();
}
function setCarrier(m){
  P.carrier=m;save();post({t:'mode',v:m});
  if(m!==0&&!cBuf){status('Load a carrier file: drums, a pad or a full song all work.');}
  if(m===1)stopDemoChords();
  startCarrier();renderAll();show('CARRIER',['SYNTH','FILE','SYNTH + FILE'][m]);
}

/* ---------- worklet feedback ---------- */
const M={voice:new Float32Array(32),output:new Float32Array(32),bands:20,uv:0,vin:0,gr:0,peak:0,notes:[]};
let recChunks=[],recLen=0,recOn=false,recStart=0,wavBlob=null;
function onWorklet(ev){
  const d=ev.data;
  if(d.voice){M.voice=d.voice;M.output=d.output;M.bands=d.bands;M.uv=d.uv;M.vin=d.vin;M.gr=d.gr;M.peak=d.peak;
    if(String(d.notes)!==String(M.notes)){M.notes=d.notes;renderKeys();}}
  else if(d.chunk){recChunks.push([d.l,d.r]);recLen+=d.l.length;}
  else if(d.recDone)finishRec();
}

/* ---------- LCD ---------- */
let lcdT=0,lcdHold=false;
function show(a,b,frac){
  $('l1').textContent=a;$('l2').textContent=b==null?'':b;
  lcdHold=frac!=null;if(frac!=null)$('lbar').style.width=clamp01(frac)*100+'%';
  clearTimeout(lcdT);lcdT=setTimeout(idleLcd,1800);
}
function modified(){const p=PV[P.preset];if(!p)return true;
  return P.v.some((v,i)=>Math.abs(v-p.v[i])>1e-4)||P.s.some((v,i)=>Math.abs(v-p.s[i])>1e-4);}
function idleLcd(){lcdHold=false;const p=PRESETS[P.preset];
  $('l1').textContent=(p?String(P.preset+1).padStart(2,'0')+' '+p.name:'ROBOSLAM')+(modified()?' *':'');
  $('l2').textContent=p?p.hint:'';}

/* ---------- faceplate controls ---------- */
function setParam(kind,id,v,quiet){
  const arr=kind==='v'?P.v:P.s;if(arr[id]===v)return;arr[id]=v;post({t:kind,id,v});save();
  if(kind==='s'&&id===S.mono)stopDemoChords();
  if(!quiet)renderAll();
}
function knob(host,kind,id,label,bi){
  const p=(kind==='v'?VI:SI)[id],arr=()=>kind==='v'?P.v:P.s;
  const el=document.createElement('div');el.className='kn';el.title=p.name;
  el.innerHTML='<div class="dial"><div class="ledr dim"><i></i></div><div class="glw"><div class="ledr lit"><i></i></div></div><div class="cap"><div class="knp"></div></div></div><div class="kl"></div>';
  el.querySelector('.kl').textContent=label||p.name;
  const get=()=>arr()[id];
  function render(){const f=toF(p,get()),a=f*300;
    if(bi){const c=toF(p,0)*300;el.style.setProperty('--s',Math.min(c,a)-1+'deg');el.style.setProperty('--e',Math.max(c,a)+1+'deg');}
    else{el.style.setProperty('--s','0deg');el.style.setProperty('--e',(f<.002?0:a+2)+'deg');}
    el.style.setProperty('--r',(a-150)+'deg');}
  const showV=()=>show(label||p.name,fmt(p,get()),toF(p,get()));
  function apply(f){const v=fromF(p,f);if(v!==get()){setParam(kind,id,v,true);render();idleMaybe();}showV();}
  let y0=0,f0=0;
  el.addEventListener('pointerdown',ev=>{ev.preventDefault();el.setPointerCapture(ev.pointerId);y0=ev.clientY;f0=toF(p,get());el.classList.add('grab');showV();
    const span=p.steps&&p.steps<8?120:(ev.pointerType==='touch'?190:240);
    const mv=e=>apply(f0+(y0-e.clientY)/(e.shiftKey?span*4:span));
    const up=()=>{el.classList.remove('grab');el.removeEventListener('pointermove',mv);el.removeEventListener('pointerup',up);el.removeEventListener('pointercancel',up);};
    el.addEventListener('pointermove',mv);el.addEventListener('pointerup',up);el.addEventListener('pointercancel',up);});
  el.addEventListener('wheel',e=>{e.preventDefault();const st=p.steps?1/(p.hi-p.lo):(e.shiftKey?.002:.012);apply(toF(p,get())+(e.deltaY<0?st:-st));},{passive:false});
  el.addEventListener('dblclick',()=>{apply(toF(p,PV[P.preset]?(kind==='v'?PV[P.preset].v:PV[P.preset].s)[id]:p.d));});
  el.addEventListener('pointerenter',e=>{if(e.pointerType==='mouse')showV();});
  host.appendChild(el);renders.push(render);return el;
}
let idleMaybeT=0;function idleMaybe(){clearTimeout(idleMaybeT);idleMaybeT=setTimeout(()=>{renderAll();},120);}
function sec(row,title,cls){const s=document.createElement('div');s.className='sec '+(cls||'');s.innerHTML='<div class="st"></div><div class="ks"></div>';
  s.querySelector('.st').textContent=title;row.appendChild(s);return s.querySelector('.ks');}
function ledList(host,labels,get,set,horiz,title,cls){
  const w=document.createElement('div');w.className='leds'+(horiz?' h':'')+(cls?' '+cls:'');w.title=title;
  const lr=document.createElement('div');lr.className='lr';w.appendChild(lr);
  labels.forEach((l,i)=>{const r=document.createElement('div');r.className='lrow';r.innerHTML='<span class="led"></span><span></span>';
    r.lastChild.textContent=l;r.addEventListener('click',()=>set(i));lr.appendChild(r);
    renders.push(()=>r.classList.toggle('on',get()===i));});
  const c=document.createElement('div');c.className='kl';c.textContent=title;w.appendChild(c);
  host.appendChild(w);return w;
}
function litBtn(host,label,get,toggle,title){
  const b=document.createElement('button');b.className='lb';b.title=title||label;b.innerHTML='<span class="led"></span><span></span>';
  b.lastChild.textContent=label;b.addEventListener('click',toggle);host.appendChild(b);renders.push(()=>b.classList.toggle('on',!!get()));return b;
}
function buildFace(){
  const r1=$('row1'),r2=$('row2');
  let k=sec(r1,'VOICE');
  knob(k,'v',V.gate,'Gate');knob(k,'v',V.emphasis,'Presence');knob(k,'v',V.sibilance,'Sibilance');knob(k,'v',V.unvoiced,'Consonant');
  k=sec(r1,'BANDS');
  knob(k,'v',V.bands,'Bands');knob(k,'v',V.low,'Low');knob(k,'v',V.high,'High');knob(k,'v',V.width,'Width');
  k=sec(r1,'MOTION');
  knob(k,'v',V.attack,'Attack');knob(k,'v',V.release,'Release');knob(k,'v',V.formant,'Formant',true);knob(k,'v',V.flatten,'Flatten');
  const big=document.createElement('div');big.className='big';r1.appendChild(big);
  litBtn(big,'Level',()=>P.v[V.agc]>.5,()=>{setParam('v',V.agc,P.v[V.agc]>.5?0:1);show('VOICE LEVELLING',P.v[V.agc]>.5?'ON':'OFF');},'Automatic voice levelling');
  const fz=document.createElement('button');fz.id='freeze';fz.className='lb';fz.title='Freeze the current vowel (Space)';
  fz.innerHTML='<span class="flk"></span><span>FREEZE</span>';fz.addEventListener('click',toggleFreeze);big.appendChild(fz);
  renders.push(()=>fz.classList.toggle('on',P.v[V.freeze]>.5));

  k=sec(r2,'CARRIER','car');
  ledList(k,WAVES,()=>Math.round(P.s[S.wave]),i=>{setParam('s',S.wave,i);show('WAVE',WAVES[i]);},false,'Wave','wv');
  knob(k,'s',S.detune,'Detune');knob(k,'s',S.pwm,'PWM');knob(k,'s',S.sub,'Sub');knob(k,'s',S.noise,'Noise');
  ledList(k,['-2','-1','0','+1','+2'],()=>Math.round(P.s[S.octave])+2,i=>{setParam('s',S.octave,i-2);show('OCTAVE',(i>2?'+':'')+(i-2));},true,'Octave','oc');
  knob(k,'s',S.glide,'Glide');knob(k,'s',S.attack,'Attack');knob(k,'s',S.release,'Release');
  const bt=document.createElement('div');bt.className='btns';k.appendChild(bt);
  litBtn(bt,'Mono',()=>P.s[S.mono]>.5,()=>{setParam('s',S.mono,P.s[S.mono]>.5?0:1);show('MONO',P.s[S.mono]>.5?'ON · legato, last note':'OFF · 8 voices');});
  litBtn(bt,'Hold',()=>P.s[S.hold]>.5,()=>{setParam('s',S.hold,P.s[S.hold]>.5?0:1);show('CHORD HOLD',P.s[S.hold]>.5?'ON · chords keep sounding':'OFF');});
  k=sec(r2,'OUTPUT');
  knob(k,'v',V.spread,'Spread');knob(k,'v',V.dry,'Dry');knob(k,'v',V.output,'Output');
}
function toggleFreeze(){setParam('v',V.freeze,P.v[V.freeze]>.5?0:1);show('FREEZE',P.v[V.freeze]>.5?'ON · vowel held, play chords':'OFF');}

/* ---------- side panel ---------- */
function sideFader(kind,id,label){
  const p=(kind==='v'?VI:SI)[id],arr=()=>kind==='v'?P.v:P.s;
  const w=document.createElement('div');w.className='sf';
  w.innerHTML='<div class="sfv"></div><div class="sft"><div class="sfl"></div><div class="sfth"><i></i></div></div><div class="sfn"></div>';
  w.querySelector('.sfn').textContent=label;$('sideKnobs').appendChild(w);
  const tr=w.querySelector('.sft'),fl=w.querySelector('.sfl'),th=w.querySelector('.sfth'),vl=w.querySelector('.sfv');
  function render(){const f=toF(p,arr()[id]);fl.style.height=f*100+'%';th.style.bottom=f*100+'%';vl.textContent=fmt(p,arr()[id]);}
  function setFrom(ev){const r=tr.getBoundingClientRect();const v=fromF(p,1-(ev.clientY-r.top)/r.height);
    if(v!==arr()[id]){setParam(kind,id,v,true);render();idleMaybe();}show(label,fmt(p,v),toF(p,v));}
  tr.addEventListener('pointerdown',ev=>{tr.setPointerCapture(ev.pointerId);tr.classList.add('grab');setFrom(ev);
    const mv=e=>setFrom(e),up=()=>{tr.classList.remove('grab');tr.removeEventListener('pointermove',mv);tr.removeEventListener('pointerup',up);tr.removeEventListener('pointercancel',up);};
    tr.addEventListener('pointermove',mv);tr.addEventListener('pointerup',up);tr.addEventListener('pointercancel',up);});
  tr.addEventListener('dblclick',()=>{setParam(kind,id,p.d);show(label,fmt(p,p.d));});
  renders.push(render);
}
function applyPreset(i){
  const p=PV[i];if(!p)return;P.preset=i;
  P.v=p.v.slice();P.s=p.s.slice();save();
  if(node){post({t:'alloff'});pushAll();demoIdx=-1;}
  renderAll();show(String(i+1).padStart(2,'0')+' '+PRESETS[i].name,PRESETS[i].hint);
}
function buildSide(){
  const host=$('presets');
  PRESETS.forEach((p,i)=>{const b=document.createElement('button');b.textContent=p.name;b.title=p.hint;b.onclick=()=>applyPreset(i);host.appendChild(b);
    renders.push(()=>b.classList.toggle('on',P.preset===i));});
  renders.push(()=>{$('presetHint').textContent=(PRESETS[P.preset]?PRESETS[P.preset].hint:'')+(modified()?' · edited':'');});
  const seg=$('carSeg');
  [['SYNTH',0],['FILE',1],['SYNTH + FILE',2]].forEach(([l,m])=>{const b=document.createElement('button');b.textContent=l;b.onclick=()=>setCarrier(m);seg.appendChild(b);
    renders.push(()=>b.classList.toggle('on',P.carrier===m));});
  sideFader('s',S.pw,'Width');sideFader('s',S.pwmrate,'PWM rate');sideFader('s',S.velocity,'Velocity');sideFader('s',S.stereo,'Stereo');sideFader('s',S.level,'Synth');
  $('demo').onclick=toggleDemo;$('mic').onclick=toggleMic;
  $('vfile').onclick=()=>$('vInput').click();$('cfile').onclick=()=>$('cInput').click();
  $('vInput').onchange=e=>{loadVoiceFile(e.target.files[0]);e.target.value='';};
  $('cInput').onchange=e=>{loadCarrierFile(e.target.files[0]);e.target.value='';};
  renders.push(()=>{$('demo').classList.toggle('on',vKind==='demo');$('mic').classList.toggle('on',vKind==='mic');$('vfile').classList.toggle('on',vKind==='file');
    $('stV').textContent='VOICE '+({demo:'DEMO',mic:'MIC',file:'FILE'}[vKind]||'—');$('stV').classList.toggle('on',!!vKind);
    $('stC').textContent=['SYNTH','FILE','SYN+FILE'][P.carrier];$('stC').classList.add('on');
    $('stF').classList.toggle('on',P.v[V.freeze]>.5);$('stR').classList.toggle('on',recOn);
    $('demo').textContent=vKind==='demo'?'STOP':'DEMO';});
  $('lcd').addEventListener('click',e=>applyPreset((P.preset+(e.shiftKey?-1:1)+PRESETS.length)%PRESETS.length));
  $('lcd').title='Tap for the next preset (Shift = previous)';
  $('rec').onclick=toggleRec;$('save').onclick=saveWav;
}

/* ---------- keyboard, computer keys, MIDI ---------- */
const held=new Set();
function noteOn(n,vel){if(n<0||n>127)return;if(autoChords)stopDemoChords();
  ensureAudio().then(()=>post({t:'on',n,vel:vel==null?.85:vel}));held.add(n);renderKeys();if(!lcdHold)show(nn(n),'');}
function noteOff(n){if(!held.has(n))return;held.delete(n);post({t:'off',n});renderKeys();}
const keyEls=new Map();
function buildKeys(){
  const kb=$('kb');kb.innerHTML='';keyEls.clear();
  const lo=P.base,hi=P.base+24,whites=[];
  for(let n=lo;n<=hi;n++)if(![1,3,6,8,10].includes(n%12))whites.push(n);
  whites.forEach(n=>{const d=document.createElement('div');d.className='wk';d.dataset.n=n;if(n%12===0)d.innerHTML='<span>'+nn(n)+'</span>';kb.appendChild(d);keyEls.set(n,d);});
  const ww=100/whites.length;
  for(let n=lo;n<=hi;n++)if([1,3,6,8,10].includes(n%12)){const i=whites.indexOf(n-1);const d=document.createElement('div');d.className='bk';d.dataset.n=n;
    d.style.left=((i+1)*ww-ww*.31)+'%';d.style.width=ww*.62+'%';kb.appendChild(d);keyEls.set(n,d);}
  $('octV').textContent=nn(P.base);renderKeys();
}
function renderKeys(){const on=new Set([...held,...M.notes]);keyEls.forEach((d,n)=>d.classList.toggle('dn',on.has(n)));}
(function(){
  const kb=$('kb'),ptr=new Map();
  const noteAt=(x,y)=>{const el=document.elementFromPoint(x,y);return el&&el.dataset&&el.dataset.n!=null&&kb.contains(el)?+el.dataset.n:null;};
  kb.addEventListener('pointerdown',e=>{e.preventDefault();kb.setPointerCapture(e.pointerId);const n=noteAt(e.clientX,e.clientY);ptr.set(e.pointerId,n);if(n!=null)noteOn(n);});
  kb.addEventListener('pointermove',e=>{if(!ptr.has(e.pointerId))return;const n=noteAt(e.clientX,e.clientY),o=ptr.get(e.pointerId);
    if(n!==o){if(o!=null)noteOff(o);if(n!=null)noteOn(n);ptr.set(e.pointerId,n);}});
  const up=e=>{const o=ptr.get(e.pointerId);if(o!=null)noteOff(o);ptr.delete(e.pointerId);};
  kb.addEventListener('pointerup',up);kb.addEventListener('pointercancel',up);
  $('octDn').onclick=()=>{P.base=Math.max(24,P.base-12);save();buildKeys();};
  $('octUp').onclick=()=>{P.base=Math.min(84,P.base+12);save();buildKeys();};
})();
const QW='awsedftgyhujkolp;';const qDown=new Map();
addEventListener('keydown',e=>{
  if(e.metaKey||e.ctrlKey||e.altKey||e.repeat||/INPUT|SELECT|TEXTAREA/.test(e.target.tagName))return;
  const k=e.key.toLowerCase();
  if(k===' '){e.preventDefault();toggleFreeze();return;}
  if(k==='z'){P.base=Math.max(24,P.base-12);save();buildKeys();return;}
  if(k==='x'){P.base=Math.min(84,P.base+12);save();buildKeys();return;}
  const i=QW.indexOf(k);if(i<0)return;const n=P.base+i;qDown.set(k,n);noteOn(n);});
addEventListener('keyup',e=>{const k=e.key.toLowerCase();if(qDown.has(k)){noteOff(qDown.get(k));qDown.delete(k);}});
addEventListener('blur',()=>{[...held].forEach(noteOff);qDown.clear();});
let midi=null,midiLed=0;
function midiMsg(ev){
  const [st,a,b]=ev.data,ty=st&0xf0;
  if(P.midiIn!=='all'&&ev.target.id!==P.midiIn)return;
  midiLed=performance.now();
  if(ty===0x90&&b>0){if(autoChords)stopDemoChords();ensureAudio();post({t:'on',n:a,vel:b/127});}
  else if(ty===0x80||(ty===0x90&&b===0))post({t:'off',n:a});
  else if(ty===0xe0)post({t:'bend',v:((b<<7|a)-8192)/8192*2});
  else if(ty===0xb0){if(a===64)setParam('s',S.hold,b>=64?1:0);else if(a===123||a===120)post({t:'alloff'});}
}
function buildMidi(){
  const sel=$('midiIn');
  if(!navigator.requestMIDIAccess){sel.style.display='none';return;}
  const fill=()=>{sel.innerHTML='';const add=(v,l)=>{const o=document.createElement('option');o.value=v;o.textContent=l;sel.appendChild(o);};
    add('','MIDI off');add('all','MIDI: all inputs');
    if(midi)midi.inputs.forEach(i=>add(i.id,'MIDI: '+i.name));sel.value=P.midiIn;if(sel.value!==P.midiIn)sel.value=P.midiIn?'all':'';};
  const connect=()=>{if(!midi)return;midi.inputs.forEach(i=>{i.onmidimessage=P.midiIn?midiMsg:null;});};
  sel.onfocus=sel.onpointerdown=()=>{if(midi)return;navigator.requestMIDIAccess().then(m=>{midi=m;m.onstatechange=()=>{fill();connect();};fill();connect();},()=>status('MIDI access was refused.',true));};
  sel.onchange=()=>{P.midiIn=sel.value;save();connect();show('MIDI',sel.options[sel.selectedIndex].textContent.replace('MIDI: ',''));};
  fill();
  if(P.midiIn)navigator.requestMIDIAccess().then(m=>{midi=m;m.onstatechange=()=>{fill();connect();};fill();connect();},()=>{});
}

/* ---------- recording ---------- */
async function toggleRec(){
  if(!recOn){if(!await ensureAudio())return;recChunks=[];recLen=0;wavBlob=null;$('save').disabled=true;recOn=true;recStart=performance.now();post({t:'rec',on:true});
    show('RECORDING','press REC again to stop');renderAll();$('rec').classList.add('on');$('rec').textContent='STOP';}
  else{recOn=false;post({t:'rec',on:false});$('rec').classList.remove('on');$('rec').textContent='REC';renderAll();}
}
function finishRec(){
  if(!recLen){status('Nothing recorded.');return;}
  const sr=ctx.sampleRate,n=recLen,buf=new ArrayBuffer(44+n*4),dv=new DataView(buf);
  const w=(o,s)=>{for(let i=0;i<s.length;i++)dv.setUint8(o+i,s.charCodeAt(i));};
  w(0,'RIFF');dv.setUint32(4,36+n*4,true);w(8,'WAVE');w(12,'fmt ');dv.setUint32(16,16,true);dv.setUint16(20,1,true);dv.setUint16(22,2,true);
  dv.setUint32(24,sr,true);dv.setUint32(28,sr*4,true);dv.setUint16(32,4,true);dv.setUint16(34,16,true);w(36,'data');dv.setUint32(40,n*4,true);
  let o=44;for(const [l,r] of recChunks)for(let i=0;i<l.length;i++){
    dv.setInt16(o,Math.max(-1,Math.min(1,l[i]))*32767,true);dv.setInt16(o+2,Math.max(-1,Math.min(1,r[i]))*32767,true);o+=4;}
  wavBlob=new Blob([buf],{type:'audio/wav'});recChunks=[];$('save').disabled=false;
  const s=(n/sr).toFixed(1);status('Recorded '+s+' s. SAVE WAV to download it.');show('RECORDED',s+' s · SAVE WAV');
}
function saveWav(){if(!wavBlob)return;const a=document.createElement('a');const d=new Date(),p=x=>String(x).padStart(2,'0');
  a.href=URL.createObjectURL(wavBlob);a.download='roboslam-'+d.getFullYear()+p(d.getMonth()+1)+p(d.getDate())+'-'+p(d.getHours())+p(d.getMinutes())+'.wav';
  document.body.appendChild(a);a.click();setTimeout(()=>{URL.revokeObjectURL(a.href);a.remove();},2000);}

/* ---------- the band display ---------- */
const cv=$('bandsCv'),cx=cv.getContext('2d');
const glowA=document.createElement('canvas'),gA=glowA.getContext('2d');
const glowB=document.createElement('canvas'),gB=glowB.getContext('2d');
let W=0,H=0,dpr=1;
function resize(){dpr=Math.min(2,window.devicePixelRatio||1);W=Math.round(cv.clientWidth*dpr);H=Math.round(cv.clientHeight*dpr);
  if(!W||!H)return;cv.width=W;cv.height=H;glowA.width=Math.max(1,W>>2);glowA.height=Math.max(1,H>>2);glowB.width=Math.max(1,W>>4);glowB.height=Math.max(1,H>>4);layoutFq();}
new ResizeObserver(resize).observe(cv);
const NS=18;
const disp=new Float32Array(32),peakH=new Float32Array(32),peakT=new Float32Array(32),ghost=new Float32Array(32);
let vinD=0,outD=0,grD=0,uvD=0,lastT=performance.now();
function segColor(t,frozen,a){
  // teal at the bottom, mint above, white-hot at the very top; icy when frozen
  let r,g,b;
  if(t<.62){const u=t/.62;r=24+u*70;g=214+u*36;b=196+u*34;}else if(t<.86){const u=(t-.62)/.24;r=94+u*96;g=250;b=230+u*16;}else{r=225;g=255;b=252;}
  if(frozen){r=r*.55+120*.45;g=g*.7+235*.3;b=255;}
  return 'rgba('+(r|0)+','+(g|0)+','+(b|0)+','+a+')';
}
function geom(){
  const pad=H*.09,mw=Math.max(4,W*.016),gap=W*.018;
  const x0=pad+mw+gap,x1=W-pad-mw-gap,segH=(H-2*pad)/NS;
  return {pad,mw,gap,x0,x1,segH};
}
function layoutFq(){
  const host=$('fq');if(!host||!W)return;host.innerHTML='';
  const g=geom(),n=M.bands||Math.round(P.v[V.bands]),lo=P.v[V.low],hi=P.v[V.high],cw=(g.x1-g.x0)/n;
  const marks=[lo,250,500,1000,2000,4000,hi].filter((f,i,a)=>f>=lo&&f<=hi&&(i===0||i===a.length-1||(f>lo*1.35&&f<hi/1.35)));
  marks.forEach((f,i)=>{const k=Math.log(f/lo)/Math.log(hi/lo)*(n-1);const x=(g.x0+cw*(k+.5))/W*100;
    const s=document.createElement('span');s.textContent=f>=1000?(f/1000).toFixed(f%1000?1:0)+'k':Math.round(f);if(i===0||i===marks.length-1)s.className='ends';
    s.style.left=x+'%';host.appendChild(s);});
  const io=document.createElement('span');io.textContent='IN';io.style.left=(g.pad+g.mw/2)/W*100+'%';host.appendChild(io);
  const oo=document.createElement('span');oo.textContent='OUT';oo.style.left=(W-g.pad-g.mw/2)/W*100+'%';host.appendChild(oo);
}
let fqKey='';
function draw(now){
  requestAnimationFrame(draw);
  if(!W)return;
  const dt=Math.min(.1,(now-lastT)/1000);lastT=now;
  const frozen=P.v[V.freeze]>.5,n=M.bands||Math.round(P.v[V.bands]);
  const key=n+'|'+P.v[V.low]+'|'+P.v[V.high];if(key!==fqKey){fqKey=key;layoutFq();}
  const live=ctx&&ctx.state==='running';
  const g=geom(),cw=(g.x1-g.x0)/n,sw=cw*.7,sh=g.segH*.7;
  // levels: fast up, slow down; an idle shimmer before the sound starts
  for(let k=0;k<n;k++){
    let target=live?M.output[k]:0;
    if(!live){const x=k/n;target=.12+.1*Math.sin(now/700+x*7)+.08*Math.sin(now/1300-x*11);}
    disp[k]=target>disp[k]?target:Math.max(target,disp[k]-dt*1.4);
    if(disp[k]>=peakH[k]){peakH[k]=disp[k];peakT[k]=now;}else if(now-peakT[k]>500)peakH[k]=Math.max(disp[k],peakH[k]-dt*.5);
    const gv=live?M.voice[k]:0;ghost[k]=gv>ghost[k]?gv:Math.max(gv,ghost[k]-dt*1.8);
  }
  const vin=live?M.vin:0,out=live?Math.min(1,M.peak):0;
  vinD=vin>vinD?vin:Math.max(vin,vinD-dt*1.2);
  const outLvl=out>0?Math.max(0,1+20*Math.log10(out)/48):0;outD=outLvl>outD?outLvl:Math.max(outLvl,outD-dt*1.2);
  grD=Math.max(live?M.gr:0,grD-dt*6);uvD=Math.max(live?M.uv:0,uvD-dt*3);

  cx.globalCompositeOperation='source-over';
  cx.fillStyle='#020707';cx.fillRect(0,0,W,H);
  // faint grid
  cx.fillStyle='rgba(60,255,225,.035)';
  for(let s=0;s<NS;s++)cx.fillRect(g.x0,H-g.pad-(s+1)*g.segH,g.x1-g.x0,Math.max(1,dpr*.5));
  gA.clearRect(0,0,glowA.width,glowA.height);
  const sx=glowA.width/W,sy=glowA.height/H;
  const seg=(x,y,w,h,col,glow)=>{cx.fillStyle=col;cx.fillRect(x,y,w,h);if(glow){gA.fillStyle=col;gA.fillRect(x*sx,y*sy,Math.max(1,w*sx),Math.max(1,h*sy));}};
  for(let k=0;k<n;k++){
    const x=g.x0+cw*k+(cw-sw)/2,lit=Math.round(disp[k]*NS),pk=Math.min(NS-1,Math.round(peakH[k]*NS)-1);
    for(let s=0;s<NS;s++){
      const y=H-g.pad-(s+1)*g.segH+(g.segH-sh)/2,t=s/(NS-1);
      if(s<lit)seg(x,y,sw,sh,segColor(t,frozen,1),true);
      else if(s===pk&&pk>0)seg(x,y,sw,sh,segColor(t,frozen,.85),true);
      else{cx.fillStyle='rgba(70,255,228,.055)';cx.fillRect(x,y,sw,sh);}
    }
    if(live&&ghost[k]>.02){const y=H-g.pad-ghost[k]*NS*g.segH;cx.fillStyle='rgba(170,140,255,.95)';cx.fillRect(x-cw*.08,y-dpr,sw+cw*.16,2*dpr);
      gA.fillStyle='rgba(150,110,255,.9)';gA.fillRect((x-cw*.08)*sx,(y-2*dpr)*sy,(sw+cw*.16)*sx,Math.max(1,4*dpr*sy));}
  }
  // IN and OUT meters
  const meter=(x,v,warn)=>{const lit=Math.round(v*NS);for(let s=0;s<NS;s++){const y=H-g.pad-(s+1)*g.segH+(g.segH-sh)/2;
    if(s<lit)seg(x,y,g.mw,sh,warn&&s>=NS-3?'rgba(255,120,160,1)':segColor(s/(NS-1),false,1),true);else{cx.fillStyle='rgba(70,255,228,.055)';cx.fillRect(x,y,g.mw,sh);}}};
  meter(g.pad,live?vinD:0,false);meter(W-g.pad-g.mw,outD,grD>1);
  // consonant flash on the top-right of the band area
  if(uvD>.35){cx.fillStyle='rgba(235,255,252,'+Math.min(1,(uvD-.35)*1.8)*.9+')';const r=g.segH*.32;cx.beginPath();cx.arc(g.x1-r,g.pad+r,r,0,7);cx.fill();
    gA.fillStyle='rgba(200,255,250,.9)';gA.beginPath();gA.arc((g.x1-r)*sx,(g.pad+r)*sy,r*sx*1.6,0,7);gA.fill();}
  // bloom: blur by downscaling, add back twice
  gB.clearRect(0,0,glowB.width,glowB.height);gB.drawImage(glowA,0,0,glowB.width,glowB.height);
  cx.globalCompositeOperation='lighter';cx.imageSmoothingEnabled=true;
  cx.globalAlpha=.55;cx.drawImage(glowA,0,0,W,H);
  cx.globalAlpha=.75;cx.drawImage(glowB,0,0,W,H);
  cx.globalAlpha=1;cx.globalCompositeOperation='source-over';

  // the rest of the unit breathes with the sound
  const face=$('face');
  face.style.setProperty('--ug',(.14+outD*.42).toFixed(3));
  $('logo').style.setProperty('--glow',(.9+vinD*.5+(live?0:.05*Math.sin(now/900))).toFixed(3));
  if(!lcdHold)$('lbar').style.width=(outD*100).toFixed(1)+'%';
  $('stM').classList.toggle('on',now-midiLed<120);
}

/* ---------- zoom + hide (shared HUD) ---------- */
const EYE='<svg viewBox="0 0 24 24"><path d="M2 12s3.6-7 10-7 10 7 10 7-3.6 7-10 7S2 12 2 12z"/><circle cx="12" cy="12" r="3"/></svg>';
const EYE_OFF='<svg viewBox="0 0 24 24"><path d="M2 12s3.6-7 10-7 10 7 10 7-3.6 7-10 7S2 12 2 12z"/><circle cx="12" cy="12" r="3"/><path d="M4 20L20 4"/></svg>';
function setSolo(on){document.body.classList.toggle('solo',on);$('hideBtn').innerHTML=on?EYE_OFF:EYE;try{localStorage.setItem(APP+'Solo',on?'1':'');}catch(e){}}
let zoom=1;try{zoom=+(localStorage.getItem(APP+'Zoom')||1)||1;}catch(e){}
const zf=$('zf'),zl=zf.querySelector('.zl'),zt=zf.querySelector('.zt'),rack=document.querySelector('.rack');
function setZoom(z){zoom=Math.min(2,Math.max(.5,Math.round(z*100)/100));rack.style.setProperty('--z',zoom);
  const f=(zoom-.5)/1.5;zl.style.width=f*100+'%';zt.style.left=f*100+'%';$('zv').textContent=Math.round(zoom*100)+'%';
  try{localStorage.setItem(APP+'Zoom',zoom);}catch(e){}}
function zFrom(ev){const r=zf.getBoundingClientRect();setZoom(.5+clamp01((ev.clientX-r.left)/r.width)*1.5);}
zf.addEventListener('pointerdown',ev=>{zf.setPointerCapture(ev.pointerId);zFrom(ev);
  const mv=e=>zFrom(e),up=()=>{zf.removeEventListener('pointermove',mv);zf.removeEventListener('pointerup',up);zf.removeEventListener('pointercancel',up);};
  zf.addEventListener('pointermove',mv);zf.addEventListener('pointerup',up);zf.addEventListener('pointercancel',up);});
zf.addEventListener('dblclick',()=>setZoom(1));
zf.addEventListener('wheel',e=>{e.preventDefault();setZoom(zoom-e.deltaY/1000);},{passive:false});
$('fitBtn').onclick=()=>setZoom(1);
$('hideBtn').innerHTML=EYE;$('hideBtn').onclick=()=>setSolo(!document.body.classList.contains('solo'));
setZoom(zoom);try{if(localStorage.getItem(APP+'Solo'))setSolo(true);}catch(e){}

/* ---------- go ---------- */
buildFace();buildSide();buildKeys();buildMidi();renderAll();
setTimeout(idleLcd,2600);
requestAnimationFrame(draw);
setInterval(()=>{if(recOn){const s=Math.floor((performance.now()-recStart)/1000);$('rtime').textContent=Math.floor(s/60)+':'+String(s%60).padStart(2,'0');}},250);
})();
