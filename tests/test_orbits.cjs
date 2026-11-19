// Run with Node (or ELECTRON_RUN_AS_NODE=1 /usr/share/code/code).
const fs = require('fs'), Module = require('module');
const ts = require(process.env.FARGO_TYPESCRIPT || '/usr/share/code/resources/app/extensions/node_modules/typescript/lib/typescript.js');
const source = fs.readFileSync('tools/live/web/src/lib/fargo.ts', 'utf8');
const js = ts.transpileModule(source, {compilerOptions: {module: ts.ModuleKind.CommonJS}}).outputText;
global.document = {createElement: () => ({})};
const mod = new Module('fargo-test'); mod._compile(js, 'fargo-test.js');
const {orbitPoints, paintOverlay, displayRotation, planetMassColor} = mod.exports;
const assert = require('assert');
assert.strictEqual(planetMassColor(1e-9), 'rgb(35,211,238)');
assert.strictEqual(planetMassColor(1e-6), 'rgb(145,141,159)');
assert.strictEqual(planetMassColor(1e-3), 'rgb(255,70,80)');
assert.strictEqual(planetMassColor(1), planetMassColor(1e-3));
let p = {x:1,y:0,z:0,vx:0,vy:Math.sqrt(1.001),vz:0,m:0.001};
let points = orbitPoints(p);
assert.strictEqual(points.length, 257);
assert(points.every(([x,y]) => Math.abs(Math.hypot(x,y)-1)<1e-10));
p = {...p, vy: Math.sqrt(1.001*1.25)};
points = orbitPoints(p);
assert(Math.abs(points[0][0]-1)<1e-10);
assert(Math.abs(points[128][0]+5/3)<1e-10);
assert.strictEqual(orbitPoints({...p,vy:2}).length,0);
const nx=12, ny=16, fields=Array.from({length:12},()=>new Float32Array(nx*ny));
for(let j=0;j<ny;j++) { fields[1][j*nx+1]=1; fields[6][j*nx+1]=1; fields[2][j*nx]=.1; fields[7][j*nx]=-.2; }
const f={nx,ny,fields,nfields:12,version:3,theta:0,planets:[]};
function trace(field){
  const lines=[]; const ctx={canvas:{width:760,height:760},clearRect(){},beginPath(){},moveTo(x,y){lines.push(['M',x,y])},lineTo(x,y){lines.push(['L',x,y])},stroke(){}};
  paintOverlay(ctx,f,{frame:'rot',arrows:true,showGrid:false,field,orbits:false});
  return lines;
}
assert.notDeepStrictEqual(trace(0),trace(3), 'dust arrows must use dust velocity fields');
assert.deepStrictEqual(trace(0),trace(0), 'gas arrows must be repeatable');
const frame={theta:Math.PI/4, planets:[{x:0,y:1}]};
assert(Math.abs(displayRotation(frame,'rot')+Math.PI/2)<1e-12);
assert(Math.abs(displayRotation(frame,'inertial')-Math.PI/4)<1e-12);
assert.strictEqual(displayRotation({theta:1,planets:[]},'rot'),0);
const a=displayRotation(frame,'rot');
assert(Math.abs(Math.cos(a)*frame.planets[0].x-Math.sin(a)*frame.planets[0].y-1)<1e-12);
assert(Math.abs(Math.sin(a)*frame.planets[0].x+Math.cos(a)*frame.planets[0].y)<1e-12);
console.log('PASS: orbit estimates, selected-fluid arrows and both display-frame rotations');
