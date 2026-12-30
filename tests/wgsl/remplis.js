// V0.92 : remplis() de tout.js met chaque uniform à sa place dans les octets du tampon (node tests/wgsl/remplis.js build/wgsl_test/tout.js)
const fs = require("fs");
const code = fs.readFileSync(process.argv[2], "utf8") + "\nmodule.exports = tout;";
const m = new module.constructor();
m._compile(code, "tout.js");
const S = m.exports;
const b = S.remplis("fragment", { jour: true, fort: [false, true], lampes: [1, 2, 3, 4, 5, 6, 7, 8, 9], poses: [1, 2, 3, 4, 5, 6, 7, 8],
                                  matiere: [1, 2, 3, 4, 5, 6, 7, 8, 9], niveau: -3 });
const f = new Float32Array(b), u = new Uint32Array(b), i = new Int32Array(b);
const voulu = [[b.byteLength, 160], [u[0], 1], [u[2], 0], [u[3], 1], [f[4], 1], [f[6], 3], [f[8], 4], [f[12], 7], [f[14], 9],
               [f[16], 1], [f[19], 4], [f[20], 5], [f[23], 8], [f[24], 1], [f[26], 3], [f[28], 4], [f[32], 7], [f[34], 9], [i[36], -3]];
const faux = voulu.filter(([a, b]) => a !== b);
const c = new Float32Array(S.remplis("double", { facteur: 2.5 }));
if (faux.length || c[0] !== 2.5 || Object.keys(S).join() !== "sommet,fragment,simple,double,image") { console.log("remplis : FAUX", faux); process.exit(1); }
console.log("remplis : OK");
