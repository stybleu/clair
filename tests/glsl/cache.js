const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const shaders = vm.runInNewContext(fs.readFileSync(process.argv[2], 'utf8') + '\noptim');
assert.deepEqual(Object.keys(shaders), ['premier', 'second', 'prudent']);
assert.equal(shaders.premier, shaders.second);
const compile = shaders.compileGL;
let builds = 0, freed = 0;
function context() {
  return {
    canvas: new EventTarget(),
    createShader: stage => ({stage}),
    shaderSource: (s, src) => { s.src = src; },
    compileShader: () => { builds++; },
    deleteShader: () => { freed++; }
  };
}
const a = context(), b = context();
const shader = compile(a, 1, shaders.premier);
assert.equal(shader, compile(a, 1, shaders.second));
assert.notEqual(shader, compile(a, 1, shaders.prudent));
assert.notEqual(shader, compile(a, 2, shaders.premier));
assert.notEqual(shader, compile(b, 1, shaders.premier));
assert.equal(builds, 4);
a.canvas.dispatchEvent(new Event('webglcontextlost'));
assert.notEqual(shader, compile(a, 1, shaders.premier));
compile.clear(a);
compile.clear(a);
compile.clear(b);
assert.equal(freed, 2);
assert.notEqual(shader, compile(a, 1, shaders.premier));
assert.equal(builds, 6);
