// Test the generated worker source in actual threads, using Node's worker_threads.
const assert = require('node:assert/strict');
const { Worker } = require('node:worker_threads');
const calculs = require(process.argv[2]);
const direct = require(process.argv[3]);
assert.equal(direct.equipe, undefined);
assert.equal(direct.wasm, calculs.wasm);
const live = new Set();
const urls = new Map();
URL.createObjectURL = blob => { const url = 'blob:' + Math.random(); urls.set(url, blob); return url; };
URL.revokeObjectURL = url => urls.delete(url);
global.Worker = class {
  constructor(url) {
    this.thread = new Worker(`
      const { parentPort, workerData } = require('node:worker_threads');
      global.self = global;
      global.postMessage = (...args) => parentPort.postMessage(...args);
      workerData.text().then(src => {
        (0, eval)(src);
        parentPort.on('message', data => self.onmessage({data}));
      });
    `, { eval: true, workerData: urls.get(url) });
    live.add(this);
    this.thread.on('message', data => this.onmessage({data}));
    this.thread.on('error', e => this.onerror(e));
  }
  postMessage(x) { this.thread.postMessage(x); }
  terminate() { live.delete(this); this.thread.terminate(); }
};
function preparer(m, hauteurs) {
  const x = m.zone(hauteurs.length), y = m.zone(hauteurs.length);
  x.vue().set(hauteurs);
  return (gain, transfert) => {
    if (gain < 0) throw Error('gain interdit');
    m.relief64(x, y, hauteurs.length, gain);
    const v = y.vue().slice();
    transfert.push(v.buffer);
    return v;
  };
}
(async () => {
  const h = [0, .25, .5, .75, 1];
  await assert.rejects(calculs.equipe(0, preparer, h), RangeError);
  await assert.rejects(calculs.equipe(1, () => false), /manquante/);
  await assert.rejects(calculs.equipe(1, preparer, () => 1));
  assert.equal(live.size, 0);
  const groupe = await calculs.equipe(2, preparer, h);
  assert.equal(live.size, 2);
  assert.equal(urls.size, 0);
  await assert.rejects(groupe.calculer(() => 1));
  const resultats = await Promise.all(Array.from({length: 20}, (_, k) => groupe.calculer(k)));
  resultats.forEach((v, k) => assert.deepEqual([...v], h.map(x => k*x*x*(3-2*x))));
  assert.throws(() => groupe.limiter(0), RangeError);
  assert.throws(() => groupe.limiter(3), RangeError);
  groupe.limiter(1);
  // One task already running while a third worker starts.
  const enCours = groupe.calculer(5);
  assert.equal(await groupe.ajouter(h), 3);
  assert.equal(groupe.nombre, 3);
  assert.equal((await enCours)[4], 5);
  groupe.limiter(3);
  await assert.rejects(groupe.ajouter(() => 1));
  assert.equal(groupe.nombre, 3);
  assert.equal((await groupe.calculer(4))[4], 4);
  const compte = await calculs.equipe(1, () => {
    let n = 0;
    return () => ++n;
  });
  await compte.ajouter();
  assert.deepEqual(await Promise.all([compte.calculer(), compte.calculer()]), [1, 2]);
  compte.limiter(2);
  assert.deepEqual(await Promise.all([compte.calculer(), compte.calculer()]), [3, 1]);
  const ajout = compte.ajouter();
  compte.fermer();
  await assert.rejects(ajout, /fermée/);
  assert.equal(urls.size, 0);
  const attente = Array.from({length: 10}, () => groupe.calculer(1));
  groupe.fermer();
  assert.ok((await Promise.allSettled(attente)).every(t => t.status === 'rejected'));
  await assert.rejects(groupe.calculer(1), /fermée/);
  const autre = await calculs.equipe(1, preparer, h);
  await assert.rejects(autre.calculer(-1), /gain interdit/);
  assert.equal(live.size, 0);
  console.log('WORKERS=OK');
})().catch(e => { console.error(e); process.exitCode = 1; })
  .finally(() => { for (const w of live) w.terminate(); });
