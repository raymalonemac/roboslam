(function(){
'use strict';
const APP='roboslam';
const PLUG=!!(window.__JUCE__&&window.__JUCE__.backend);   // running inside the plugin
const lastLocal={};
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
let saveT=0;function save(){if(PLUG)return;clearTimeout(saveT);saveT=setTimeout(()=>{try{localStorage.setItem(APP,JSON.stringify(P));}catch(e){}},250);}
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
function status(t,err){const s=$('status');s.textContent=t;s.className='msg'+(err?' err':'');}
function post(m){if(PLUG){try{window.__JUCE__.backend.emitEvent('rs',m);}catch(e){}return;}if(node)node.port.postMessage(m);}
function pushAll(){P.v.forEach((v,i)=>post({t:'v',id:i,v}));P.s.forEach((v,i)=>post({t:'s',id:i,v}));post({t:'mode',v:P.carrier});}
function ensureAudio(){
  if(PLUG)return Promise.resolve(true);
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
  P.carrier=m;save();post({t:'mode',v:m});lastLocal.car=performance.now();
  if(PLUG){renderAll();show('CARRIER',['SYNTH','SIDECHAIN','SYNTH + SIDECHAIN'][m]);return;}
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
    if(String(d.notes)!==String(M.notes)){M.notes=d.notes;renderKeys();}M.fresh=true;}
  else if(d.chunk){recChunks.push([d.l,d.r]);recLen+=d.l.length;}
  else if(d.recDone)finishRec();
}

function onPluginState(d){
  if(d.voice){M.voice=d.voice;M.output=d.output;M.bands=d.bands;M.uv=d.uv;M.vin=d.vin;M.gr=d.gr;M.peak=d.peak;
    if(String(d.notes)!==String(M.notes)){M.notes=d.notes;renderKeys();}}
  if(!d.v)return;
  const now=performance.now();let ch=false;
  d.v.forEach((x,i)=>{if(Math.abs(P.v[i]-x)>1e-5&&!(now-(lastLocal['v'+i]||0)<500)){P.v[i]=x;ch=true;}});
  d.s.forEach((x,i)=>{if(Math.abs(P.s[i]-x)>1e-5&&!(now-(lastLocal['s'+i]||0)<500)){P.s[i]=x;ch=true;}});
  if(d.car!==P.carrier&&!(now-(lastLocal.car||0)<500)){P.carrier=d.car;ch=true;}
  if(d.preset!==P.preset){P.preset=d.preset;ch=true;}
  if(ch){renderAll();if(!lcdHold)idleLcd();}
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

/* ---------- controls ---------- */
function setParam(kind,id,v,quiet){
  const arr=kind==='v'?P.v:P.s;if(arr[id]===v)return;arr[id]=v;lastLocal[kind+id]=performance.now();post({t:kind,id,v});save();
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
function sec(row,title,cls,before){const s=document.createElement('div');s.className='sec '+(cls||'');s.innerHTML='<div class="st"></div><div class="ks"></div>';
  s.querySelector('.st').textContent=title;row.insertBefore(s,before||null);return s.querySelector('.ks');}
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
  const b=document.createElement('button');b.className='nb lb';b.title=title||label;b.innerHTML='<span class="led"></span><span></span>';
  b.lastChild.textContent=label;b.addEventListener('click',toggle);host.appendChild(b);if(get)renders.push(()=>b.classList.toggle('on',!!get()));return b;
}
function buildFace(){
  const r1=$('row1'),r2=$('row2'),r3=$('row3');
  let k=sec(r1,'VOICE');
  knob(k,'v',V.gate,'Gate');knob(k,'v',V.emphasis,'Presence');knob(k,'v',V.sibilance,'Sibilance');knob(k,'v',V.unvoiced,'Consonant');
  k=sec(r1,'BANDS');
  knob(k,'v',V.bands,'Bands');knob(k,'v',V.low,'Low');knob(k,'v',V.high,'High');knob(k,'v',V.width,'Width');
  k=sec(r1,'MOTION');
  knob(k,'v',V.attack,'Attack');knob(k,'v',V.release,'Release');knob(k,'v',V.formant,'Formant',true);knob(k,'v',V.flatten,'Flatten');
  const big=document.createElement('div');big.className='big';r1.appendChild(big);
  litBtn(big,'Level',()=>P.v[V.agc]>.5,()=>{setParam('v',V.agc,P.v[V.agc]>.5?0:1);show('VOICE LEVELLING',P.v[V.agc]>.5?'ON':'OFF');},'Automatic voice levelling');
  const fz=document.createElement('button');fz.id='freeze';fz.className='nb';fz.title='Freeze the current vowel (Space)';
  fz.innerHTML='<span class="flk"></span><span>FREEZE</span>';fz.addEventListener('click',toggleFreeze);big.appendChild(fz);
  renders.push(()=>fz.classList.toggle('on',P.v[V.freeze]>.5));

  k=sec(r2,'CARRIER','src');
  ledList(k,PLUG?['SYNTH','SIDE','BOTH']:['SYNTH','FILE','BOTH'],()=>P.carrier,i=>setCarrier(i),false,'Source');
  const ld=document.createElement('div');ld.className='ld';k.appendChild(ld);
  litBtn(ld,'Load',null,()=>$('cInput').click(),'Load an audio file as the carrier: drums, a pad, a full song');
  k=sec(r2,'OSCILLATOR','osc');
  ledList(k,WAVES,()=>Math.round(P.s[S.wave]),i=>{setParam('s',S.wave,i);show('WAVE',WAVES[i]);},false,'Wave','wv');
  knob(k,'s',S.detune,'Detune');knob(k,'s',S.pw,'Width');knob(k,'s',S.pwm,'PWM');knob(k,'s',S.pwmrate,'Rate');
  knob(k,'s',S.sub,'Sub');knob(k,'s',S.noise,'Noise');
  ledList(k,['-2','-1','0','+1','+2'],()=>Math.round(P.s[S.octave])+2,i=>{setParam('s',S.octave,i-2);show('OCTAVE',(i>2?'+':'')+(i-2));},true,'Octave','oc');
  k=sec(r2,'OUTPUT');
  knob(k,'v',V.spread,'Spread');knob(k,'v',V.dry,'Dry');knob(k,'v',V.output,'Output');

  k=sec(r3,'PLAY','play',$('preSec'));
  knob(k,'s',S.glide,'Glide');knob(k,'s',S.attack,'Attack');knob(k,'s',S.release,'Release');
  knob(k,'s',S.velocity,'Velocity');knob(k,'s',S.stereo,'Stereo');knob(k,'s',S.level,'Synth');
  const bt=document.createElement('div');bt.className='btns';k.appendChild(bt);
  litBtn(bt,'Mono',()=>P.s[S.mono]>.5,()=>{setParam('s',S.mono,P.s[S.mono]>.5?0:1);show('MONO',P.s[S.mono]>.5?'ON · legato, last note':'OFF · 8 voices');});
  litBtn(bt,'Hold',()=>P.s[S.hold]>.5,()=>{setParam('s',S.hold,P.s[S.hold]>.5?0:1);show('CHORD HOLD',P.s[S.hold]>.5?'ON · chords keep sounding':'OFF');});
}
function toggleFreeze(){setParam('v',V.freeze,P.v[V.freeze]>.5?0:1);show('FREEZE',P.v[V.freeze]>.5?'ON · vowel held, play chords':'OFF');}

function applyPreset(i){
  const p=PV[i];if(!p)return;P.preset=i;
  P.v=p.v.slice();P.s=p.s.slice();save();
  if(node||PLUG){post({t:'alloff'});pushAll();demoIdx=-1;post({t:'preset',i});}
  renderAll();show(String(i+1).padStart(2,'0')+' '+PRESETS[i].name,PRESETS[i].hint);
}
function buildTransport(){
  const host=$('presets');
  PRESETS.forEach((p,i)=>{const b=document.createElement('button');b.className='nb';b.innerHTML='<span class="led"></span><span></span>';b.lastChild.textContent=p.name;b.title=p.hint;
    b.onclick=()=>applyPreset(i);host.appendChild(b);renders.push(()=>b.classList.toggle('on',P.preset===i));});
  $('demo').onclick=toggleDemo;$('mic').onclick=toggleMic;
  $('vfile').onclick=()=>$('vInput').click();
  $('vInput').onchange=e=>{loadVoiceFile(e.target.files[0]);e.target.value='';};
  $('cInput').onchange=e=>{loadCarrierFile(e.target.files[0]);e.target.value='';};
  renders.push(()=>{$('demo').classList.toggle('on',vKind==='demo');$('mic').classList.toggle('on',vKind==='mic');$('vfile').classList.toggle('on',vKind==='file');
    $('stV').textContent=PLUG?'VOICE IN':'VOICE '+({demo:'DEMO',mic:'MIC',file:'FILE'}[vKind]||'—');$('stV').classList.toggle('on',PLUG||!!vKind);
    $('stC').textContent=(PLUG?['SYNTH','SIDECHAIN','SYN+SIDE']:['SYNTH','FILE','SYN+FILE'])[P.carrier];$('stC').classList.add('on');
    $('stF').classList.toggle('on',P.v[V.freeze]>.5);$('stR').classList.toggle('on',recOn);$('rec').classList.toggle('on',recOn);$('recL').textContent=recOn?'STOP':'REC';});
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
  const lo=P.base,hi=P.base+(narrow()?24:36),whites=[];
  for(let n=lo;n<=hi;n++)if(![1,3,6,8,10].includes(n%12))whites.push(n);
  whites.forEach(n=>{const d=document.createElement('div');d.className='wk';d.dataset.n=n;if(n%12===0)d.innerHTML='<span>'+nn(n)+'</span>';kb.appendChild(d);keyEls.set(n,d);});
  const ww=100/whites.length;
  for(let n=lo;n<=hi;n++)if([1,3,6,8,10].includes(n%12)){const i=whites.indexOf(n-1);const d=document.createElement('div');d.className='bk';d.dataset.n=n;
    d.style.left=((i+1)*ww-ww*.31)+'%';d.style.width=ww*.62+'%';kb.appendChild(d);keyEls.set(n,d);}
  $('octV').textContent=nn(P.base);renderKeys();kbWide=!narrow();
}
let kbWide=true;const narrow=()=>$('unit').clientWidth<=760;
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
    show('RECORDING','press STOP to finish');renderAll();}
  else{recOn=false;post({t:'rec',on:false});renderAll();}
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
  const s=(n/sr).toFixed(1);status('Recorded '+s+' s. SAVE WAV downloads it.');show('RECORDED',s+' s · SAVE WAV');
}
function saveWav(){if(!wavBlob)return;const a=document.createElement('a');const d=new Date(),p=x=>String(x).padStart(2,'0');
  a.href=URL.createObjectURL(wavBlob);a.download='roboslam-'+d.getFullYear()+p(d.getMonth()+1)+p(d.getDate())+'-'+p(d.getHours())+p(d.getMinutes())+'.wav';
  document.body.appendChild(a);a.click();setTimeout(()=>{URL.revokeObjectURL(a.href);a.remove();},2000);}

/* ---------- spectrum: slim glowing curves ---------- */
const cv=$('rta'),cx=cv.getContext('2d');
const gl=document.createElement('canvas'),gx=gl.getContext('2d');
let W=0,H=0,dpr=1;
function resize(){dpr=Math.min(2,window.devicePixelRatio||1);W=Math.round(cv.clientWidth*dpr);H=Math.round(cv.clientHeight*dpr);
  if(!W||!H)return;cv.width=W;cv.height=H;gl.width=Math.max(1,W>>2);gl.height=Math.max(1,H>>2);fqKey='';}
new ResizeObserver(resize).observe(cv);
const OUT=new Float32Array(32),VO=new Float32Array(32),PK=new Float32Array(32),PKT=new Float32Array(32);
const TRAIL=[],NT=16;let frame=0;
let vinD=0,outD=0,grD=0,uvD=0,lastT=performance.now(),fqKey='';
function geom(){const padX=W*.035,top=H*.1,bot=H*.9;return{x0:padX*1.9,x1:W-padX*1.9,top,bot,mx0:padX*.75,mx1:W-padX*.75};}
function layoutFq(){
  const host=$('fq');if(!host||!W)return;host.innerHTML='';
  const g=geom(),lo=P.v[V.low],hi=P.v[V.high];
  const marks=[lo,250,500,1000,2000,4000,hi].filter((f,i,a)=>f>=lo&&f<=hi&&(i===0||i===a.length-1||(f>lo*1.35&&f<hi/1.35)));
  const add=(t,x,c)=>{const s=document.createElement('span');s.textContent=t;if(c)s.className=c;s.style.left=x/W*100+'%';host.appendChild(s);};
  marks.forEach((f,i)=>add(f>=1000?(f/1000).toFixed(f%1000?1:0)+'k':Math.round(f),g.x0+(g.x1-g.x0)*Math.log(f/lo)/Math.log(hi/lo),i===0||i===marks.length-1?'ends':''));
  add('IN',g.mx0);add('OUT',g.mx1);
}
function trace(c,pts){
  c.moveTo(pts[0][0],pts[0][1]);
  for(let i=0;i<pts.length-1;i++){
    const p0=pts[Math.max(0,i-1)],p1=pts[i],p2=pts[i+1],p3=pts[Math.min(pts.length-1,i+2)];
    c.bezierCurveTo(p1[0]+(p2[0]-p0[0])/6,p1[1]+(p2[1]-p0[1])/6,p2[0]-(p3[0]-p1[0])/6,p2[1]-(p3[1]-p1[1])/6,p2[0],p2[1]);
  }
}
const lift=v=>Math.min(1,Math.pow(Math.max(0,v),.75)*1.12);
function curve(arr,n,g){
  const pts=[],h=g.bot-g.top;arr=Array.from(arr,lift);
  pts.push([g.x0-(g.x1-g.x0)/(n-1)*.6,g.bot-Math.max(0,arr[0]-.06)*h]);
  for(let k=0;k<n;k++)pts.push([g.x0+(g.x1-g.x0)*k/(n-1),g.bot-arr[k]*h]);
  pts.push([g.x1+(g.x1-g.x0)/(n-1)*.6,g.bot-Math.max(0,arr[n-1]-.06)*h]);
  return pts;
}
function draw(now){
  requestAnimationFrame(draw);
  if(!W)return;
  const dt=Math.min(.05,(now-lastT)/1000);lastT=now;frame++;
  const frozen=P.v[V.freeze]>.5,n=Math.max(2,M.bands||Math.round(P.v[V.bands]));
  const key=n+'|'+P.v[V.low]+'|'+P.v[V.high]+'|'+W;if(key!==fqKey){fqKey=key;layoutFq();}
  const live=PLUG||!!(ctx&&ctx.state==='running'&&node);
  const g=geom();
  const up=1-Math.exp(-dt/.012),dn=1-Math.exp(-dt/.07);
  for(let k=0;k<n;k++){
    let t;if(live)t=M.output[k];else{const x=k/n;t=.22+.12*Math.sin(now/650+x*6.5)+.08*Math.sin(now/1100-x*13);}
    OUT[k]+=(t>OUT[k]?up:dn)*(t-OUT[k]);
    const tv=live?M.voice[k]:.15+.1*Math.sin(now/800+k*.5);VO[k]+=(tv>VO[k]?up:dn)*(tv-VO[k]);
    if(OUT[k]>=PK[k]){PK[k]=OUT[k];PKT[k]=now;}else if(now-PKT[k]>350)PK[k]=Math.max(OUT[k],PK[k]-dt*.45);
  }
  const vin=live?M.vin:0,out=live?Math.min(1,M.peak):0;
  vinD+=(vin>vinD?up:dn)*(vin-vinD);
  const ol=out>0?Math.max(0,1+20*Math.log10(out)/48):0;outD+=(ol>outD?up:dn)*(ol-outD);
  grD=Math.max(live?M.gr:0,grD-dt*6);uvD=Math.max(live?M.uv:0,uvD-dt*3);

  const col=frozen?[190,236,255]:[110,250,232],cs=a=>'rgba('+col[0]+','+col[1]+','+col[2]+','+a+')';
  cx.globalCompositeOperation='source-over';cx.globalAlpha=1;
  cx.fillStyle='#030a0a';cx.fillRect(0,0,W,H);
  // slim grid: dB lines and frequency marks
  cx.lineWidth=Math.max(1,dpr*.6);cx.strokeStyle='rgba(90,255,230,.07)';cx.beginPath();
  for(let i=0;i<=4;i++){const y=Math.round(g.top+(g.bot-g.top)*i/4)+.5;cx.moveTo(g.x0,y);cx.lineTo(g.x1,y);}
  const lo=P.v[V.low],hi=P.v[V.high];
  [250,500,1000,2000,4000].forEach(f=>{if(f>lo&&f<hi){const x=Math.round(g.x0+(g.x1-g.x0)*Math.log(f/lo)/Math.log(hi/lo))+.5;cx.moveTo(x,g.top);cx.lineTo(x,g.bot);}});
  cx.stroke();

  const pts=curve(OUT,n,g),vpts=curve(VO,n,g),ppts=curve(PK,n,g);
  if(frame%2===0){TRAIL.push(pts);if(TRAIL.length>NT)TRAIL.shift();}
  // fill under the curve
  const grd=cx.createLinearGradient(0,g.top,0,g.bot);grd.addColorStop(0,cs(.26));grd.addColorStop(1,cs(0));
  cx.beginPath();trace(cx,pts);cx.lineTo(pts[pts.length-1][0],g.bot);cx.lineTo(pts[0][0],g.bot);cx.closePath();cx.fillStyle=grd;cx.fill();
  // trails: older frames as thin fading lines
  cx.lineWidth=Math.max(1,dpr*.7);
  TRAIL.forEach((tp,i)=>{cx.beginPath();trace(cx,tp);cx.strokeStyle=cs((.03+.2*i/NT).toFixed(3));cx.stroke();});
  // peak hold
  cx.setLineDash([2*dpr,3*dpr]);cx.beginPath();trace(cx,ppts);cx.strokeStyle='rgba(220,255,250,.38)';cx.lineWidth=dpr;cx.stroke();cx.setLineDash([]);
  // voice
  cx.beginPath();trace(cx,vpts);cx.strokeStyle='rgba(170,140,255,.9)';cx.lineWidth=1.4*dpr;cx.stroke();
  // output
  cx.beginPath();trace(cx,pts);cx.strokeStyle=cs(1);cx.lineWidth=1.9*dpr;cx.lineJoin='round';cx.stroke();
  // band nodes
  cx.fillStyle='rgba(225,255,252,.95)';
  for(let k=1;k<pts.length-1;k++){cx.beginPath();cx.arc(pts[k][0],pts[k][1],1.5*dpr,0,7);cx.fill();}
  // IN / OUT: slim vertical meters
  const vm=(x,v,warn)=>{const h=(g.bot-g.top)*Math.min(1,v);cx.fillStyle='rgba(90,255,230,.08)';cx.fillRect(x-1.5*dpr,g.top,3*dpr,g.bot-g.top);
    const gg=cx.createLinearGradient(0,g.bot,0,g.top);gg.addColorStop(0,cs(.9));gg.addColorStop(1,warn?'rgba(255,120,160,1)':'rgba(230,255,252,1)');
    cx.fillStyle=gg;cx.fillRect(x-1.5*dpr,g.bot-h,3*dpr,h);};
  vm(g.mx0,live?vinD:0,false);vm(g.mx1,outD,grD>1);
  // consonant spark
  if(uvD>.35){cx.fillStyle='rgba(240,255,252,'+(Math.min(1,(uvD-.35)*1.8)*.95).toFixed(3)+')';cx.beginPath();cx.arc(g.x1-4*dpr,g.top+4*dpr,3*dpr,0,7);cx.fill();}
  // bloom: the bright lines drawn small, blurred by scaling back up
  const sx=gl.width/W;gx.clearRect(0,0,gl.width,gl.height);gx.save();gx.scale(sx,sx);
  gx.lineJoin='round';gx.beginPath();trace(gx,pts);gx.strokeStyle=cs(.95);gx.lineWidth=7*dpr;gx.stroke();
  gx.beginPath();trace(gx,vpts);gx.strokeStyle='rgba(150,110,255,.7)';gx.lineWidth=5*dpr;gx.stroke();gx.restore();
  cx.globalCompositeOperation='lighter';cx.imageSmoothingEnabled=true;cx.globalAlpha=.5;cx.drawImage(gl,0,0,W,H);
  cx.globalAlpha=1;cx.globalCompositeOperation='source-over';

  $('logo').style.setProperty('--glow',(.95+vinD*.45+(live?0:.05*Math.sin(now/900))).toFixed(3));
  if(!lcdHold)$('lbar').style.width=(outD*100).toFixed(1)+'%';
  $('stM').classList.toggle('on',now-midiLed<120);
  $('stS').classList.toggle('on',uvD>.4);
}

/* ---------- full screen: fills the screen, fitted to it ---------- */
function fsElement(){return document.fullscreenElement||document.webkitFullscreenElement||null;}
function fit(){
  const u=$('unit');
  if(!document.body.classList.contains('fs')){u.style.removeProperty('--w');return;}
  const vw=window.innerWidth,vh=window.innerHeight,m=Math.min(vw,vh)*.02;
  u.style.setProperty('--w',(vw-2*m)+'px');
  for(let i=0;i<2;i++){const r=u.offsetHeight/u.offsetWidth;const w=Math.min(vw-2*m,(vh-2*m)/r);u.style.setProperty('--w',Math.floor(w)+'px');}
}
function buildFs(){
  const b=$('fs'),de=document.documentElement;
  const can=(document.fullscreenEnabled||document.webkitFullscreenEnabled)&&(de.requestFullscreen||de.webkitRequestFullscreen);
  if(!can){b.style.display='none';$('tpGrid')&&0;return;}
  b.onclick=()=>{
    if(fsElement()){(document.exitFullscreen||document.webkitExitFullscreen).call(document);return;}
    const r=(de.requestFullscreen||de.webkitRequestFullscreen).call(de);
    if(r&&r.catch)r.catch(e=>status('Full screen was refused: '+e.message,true));
  };
  const on=()=>{const f=!!fsElement();document.body.classList.toggle('fs',f);b.classList.toggle('on',f);requestAnimationFrame(()=>{fit();buildKeysIfNeeded();});};
  document.addEventListener('fullscreenchange',on);document.addEventListener('webkitfullscreenchange',on);
}
function buildKeysIfNeeded(){if(kbWide!==!narrow())buildKeys();}
addEventListener('resize',()=>{fit();buildKeysIfNeeded();});
/* ---------- go ---------- */
if(PLUG){document.body.classList.add('plug','fs');
  window.__JUCE__.backend.addEventListener('state',onPluginState);}
buildFace();buildTransport();buildKeys();if(!PLUG){buildMidi();buildFs();}renderAll();
if(PLUG){status('Voice = the audio input · carrier = the synth (MIDI or these keys), the sidechain, or both');post({t:'ready'});requestAnimationFrame(fit);}
setTimeout(idleLcd,2600);
requestAnimationFrame(draw);
setInterval(()=>{if(recOn){const s=Math.floor((performance.now()-recStart)/1000);$('l2').textContent='● '+Math.floor(s/60)+':'+String(s%60).padStart(2,'0');lcdHold=true;clearTimeout(lcdT);lcdT=setTimeout(idleLcd,1500);}},250);
})();
