// Plays samples from the worker, nudging the rate slightly to keep a steady amount buffered.
class Player extends AudioWorkletProcessor {
  constructor() {
    super();
    this.size = 16384;
    this.ring = new Float32Array(this.size * 2);
    this.write = 0; this.read = 0; this.primed = false; this.gain = 0;
    this.port.onmessage = ({ data }) => { data.port.onmessage = e => this.push(e.data); };
  }
  push(s) {
    for (let i = 0; i < s.length; i += 2) {
      const at = (this.write++ % this.size) * 2;
      this.ring[at] = s[i] / 32768;
      this.ring[at + 1] = s[i + 1] / 32768;
    }
    if (this.write - this.read > this.size * 0.6) this.read = this.write - 2600;
  }
  process(_, [out]) {
    const L = out[0], R = out[1] || out[0], have = this.write - this.read, target = 2400;
    if (!this.primed && have > target) this.primed = true;
    const step = 32728.5 / sampleRate * (1 + Math.max(-0.01, Math.min(0.01, (have - target) / target * 0.01)));
    for (let i = 0; i < L.length; i++) {
      if (this.primed && this.write - this.read < 2) this.primed = false;
      // Fade around gaps so that they don't click
      this.gain += ((this.primed ? 1 : 0) - this.gain) * 0.02;
      const base = Math.floor(this.read), f = this.read - base;
      const a = (base % this.size) * 2, b = ((base + 1) % this.size) * 2;
      L[i] = (this.ring[a] * (1 - f) + this.ring[b] * f) * this.gain;
      R[i] = (this.ring[a + 1] * (1 - f) + this.ring[b + 1] * f) * this.gain;
      if (this.primed) this.read += step;
    }
    return true;
  }
}
registerProcessor('player', Player);
