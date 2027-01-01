const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const dir = process.argv[2];
const standard = require(dir + '/standard.js');
const auto = require(dir + '/auto.js');
const scalar = require(dir + '/scalar.js');
const vector = require(dir + '/vector.js');

function check(m) {
  for (const [T, fn, round] of [[Float32Array, m.relief, Math.fround], [Float64Array, m.relief64, x => x]]) {
    const input = m.zone(260, T), output = m.zone(260, T);
    const gain = round(1.7);
    for (let i = 0; i < 260; i++) input.vue()[i] = (i * 43 % 251) / 250;
    for (const n of [0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 257]) {
      output.vue().fill(-1);
      fn(input, output.adresse + T.BYTES_PER_ELEMENT, n, gain);
      assert.equal(output.vue()[0], -1);
      for (let i = 0; i < n; i++) {
        const h = input.vue()[i];
        const expected = round(round(round(gain * h) * h) * round(3 - 2 * h));
        assert.equal(output.vue()[i + 1], expected);
      }
      assert.equal(output.vue()[n + 1], -1);
    }
    input.rends();
    output.rends();
  }
}

function bench(m) {
  const n = 512 * 512;
  const x = m.zone(n, Float32Array), y = m.zone(n, Float32Array);
  const a = x.vue();
  for (let i = 0; i < n; i++) a[i] = (i % 251) / 250;
  const run = () => {
    const start = performance.now();
    for (let i = 0; i < 50; i++) m.relief(x, y, n, 1.7);
    return (performance.now() - start) / 50;
  };
  run();
  const median = Array.from({length: 9}, run).sort((a, b) => a - b)[4];
  x.rends();
  y.rends();
  return median;
}

(async () => {
  const bytes = name => fs.readFileSync(dir + '/' + name + '.wasm');
  assert.equal(standard.simd, false);
  assert.equal(standard.wasm, scalar.wasm);
  assert(!fs.readFileSync(dir + '/standard.js', 'utf8').includes('WebAssembly.validate'));
  check(await standard.ouvre());
  assert.equal(scalar.simd, false);
  assert.equal(vector.simd, true);
  assert.equal(scalar.wasm, bytes('scalar').toString('base64'));
  assert.equal(vector.wasm, bytes('vector').toString('base64'));
  assert.notEqual(scalar.wasm, vector.wasm);
  const supported = WebAssembly.validate(bytes('vector'));
  assert.equal(auto.simd, supported);
  assert.equal(auto.wasm, supported ? vector.wasm : scalar.wasm);

  const fallback = vm.runInNewContext(fs.readFileSync(dir + '/auto.js', 'utf8') + '\nauto',
    {WebAssembly: {validate: () => false, Memory: WebAssembly.Memory, instantiate: WebAssembly.instantiate}, atob});
  assert.equal(fallback.simd, false);
  assert.equal(fallback.wasm, scalar.wasm);
  check(await fallback.ouvre());
  check(await auto.ouvre());
  // A Worker needs just these two pieces, without the feature probe.
  const open = vm.runInNewContext(auto.ouvre.toString(), {wasm: auto.wasm, atob});
  check(await open());
  console.log('RELIEF=OK SIMD=' + supported);
  if (process.argv.includes('--bench') && supported) {
    const a = bench(await scalar.ouvre()), b = bench(await vector.ouvre());
    console.log('512x512  classique ' + a.toFixed(3) + ' ms  SIMD ' + b.toFixed(3) + ' ms  x' + (a/b).toFixed(2));
  }
})().catch(err => { console.error(err); process.exitCode = 1; });
