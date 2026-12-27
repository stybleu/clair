const calculs = require(process.argv[2]);
(async () => {
  const m = await calculs.ouvre();
  console.log(m.pression(0).toFixed(3), m.pression(8.4).toFixed(4), m.quotient(17, 5), m.pair(4), m.pair(3), m.cachee === undefined);
  const x = m.zone(4); x.vue().set([1, 2, 3, 10]); console.log(m.moyenne(x, 4), m.moyenne(x, 0));
  const y = m.zone(5, Float32Array); m.carres(5, y); console.log([...y.vue()].join(' ')); y.rends();
  console.log(m.bavarde(4));
  for (let i = 0; i < 300; i++) m.zone(100000).rends();
  console.log(m.memoire.buffer.byteLength < 8e6);
  const grand = m.zone(2e6); grand.vue()[1999999] = 7; console.log(grand.vue()[1999999], x.vue()[3]);
  const avant = m.memoire.buffer.byteLength, muet = await calculs.ouvre({ ecris() {} }); for (let i = 0; i < 20000; i++) muet.bavarde(200); console.log('fuite', muet.memoire.buffer.byteLength > 4e6);
  try { m.hors(7); } catch (e) { console.log(e.message); }
  let dit = ''; const n = await calculs.ouvre({ ecris: t => { dit += t; } }); n.bavarde(1); console.log(JSON.stringify(dit));
})();
