// RoboSlam audio worklet: vocoder + carrier synth (WebAssembly) at the device's sample rate.
// Input 0: voice (any channel count, mixed to mono). Input 1: external carrier (stereo).
class RoboSlamProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    const wasi = new Proxy({}, { get: () => () => 0 });
    const mod = new WebAssembly.Module(options.processorOptions.wasm);
    this.e = new WebAssembly.Instance(mod, { wasi_snapshot_preview1: wasi }).exports;
    if (this.e._initialize) this.e._initialize();
    this.e.rs_init(sampleRate);
    this.mode = 0; this.blocks = 0; this.peak = 0; this.vpeak = 0;
    this.rec = false; this.recL = null; this.recR = null; this.recN = 0;
    this.port.onmessage = (ev) => {
      const m = ev.data, e = this.e;
      switch (m.t) {
        case 'v': e.rs_set(m.id, m.v); break;
        case 's': e.rs_synth_set(m.id, m.v); break;
        case 'on': e.rs_note_on(m.n, m.vel); break;
        case 'off': e.rs_note_off(m.n); break;
        case 'alloff': e.rs_all_off(); break;
        case 'panic': e.rs_panic(); break;
        case 'bend': e.rs_bend(m.v); break;
        case 'mode': this.mode = m.v; break;
        case 'rec':
          if (m.on) { this.rec = true; this.newChunk(); }
          else { this.flush(); this.rec = false; this.port.postMessage({ recDone: true }); }
          break;
      }
    };
  }
  newChunk() { this.recL = new Float32Array(16384); this.recR = new Float32Array(16384); this.recN = 0; }
  flush() {
    if (!this.recL || !this.recN) return;
    const l = this.recL.slice(0, this.recN), r = this.recR.slice(0, this.recN);
    this.port.postMessage({ chunk: true, l, r }, [l.buffer, r.buffer]);
    this.newChunk();
  }
  process(inputs, outputs) {
    const e = this.e, out = outputs[0], n = out[0].length;
    const mem = new Float32Array(e.memory.buffer);
    const vp = e.rs_voice() >> 2, xl = e.rs_ext_l() >> 2, xr = e.rs_ext_r() >> 2;
    const vin = inputs[0], ext = inputs[1];
    if (vin && vin.length) {
      const c = vin.length, g = 1 / c;
      for (let i = 0; i < n; i++) { let s = 0; for (let k = 0; k < c; k++) s += vin[k][i]; mem[vp + i] = s * g; }
    } else mem.fill(0, vp, vp + n);
    if (ext && ext.length) {
      const a = ext[0], b = ext[1] || ext[0];
      for (let i = 0; i < n; i++) { mem[xl + i] = a[i]; mem[xr + i] = b[i]; }
    } else { mem.fill(0, xl, xl + n); mem.fill(0, xr, xr + n); }
    e.rs_process(n, this.mode);
    const m2 = new Float32Array(e.memory.buffer);
    const lp = e.rs_out_l() >> 2, rp = e.rs_out_r() >> 2;
    const L = out[0], R = out[1] || out[0];
    let pk = this.peak;
    for (let i = 0; i < n; i++) {
      const a = m2[lp + i], b = m2[rp + i];
      L[i] = a; R[i] = b;
      const q = a > 0 ? a : -a; if (q > pk) pk = q;
    }
    this.peak = pk;
    if (this.rec) {
      for (let i = 0; i < n; i++) {
        this.recL[this.recN] = L[i]; this.recR[this.recN] = R[i];
        if (++this.recN === this.recL.length) this.flush();
      }
    }
    if ((++this.blocks & 3) === 0) {
      const mp = e.rs_meters() >> 2;
      const f = new Float32Array(e.memory.buffer, mp << 2, 101);
      const bands = new Int32Array(e.memory.buffer, (mp + 96) << 2, 1)[0];
      const g = e.rs_gated(), np = e.rs_notes() >> 2;
      const notes = Array.from(new Int32Array(e.memory.buffer, np << 2, g));
      this.port.postMessage({
        voice: f.slice(0, 32), output: f.slice(64, 96), bands,
        uv: f[97], vin: f[98], gr: f[99], agc: f[100], peak: this.peak, notes,
      });
      this.peak = 0;
    }
    return true;
  }
}
registerProcessor('roboslam', RoboSlamProcessor);
