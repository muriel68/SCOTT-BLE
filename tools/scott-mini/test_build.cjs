const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),os=require('node:os'),cp=require('node:child_process'),vm=require('node:vm'),P=require('./protocol.js');
const out=fs.mkdtempSync(path.join(os.tmpdir(),'scott-mini-package-'));
cp.execFileSync(process.execPath,[path.join(__dirname,'build.cjs'),'--out',out],{stdio:'pipe'});
const info=JSON.parse(fs.readFileSync(path.join(out,'build.json'),'utf8'));
assert.equal(info.version,require('./version.json').version);assert.equal(info.commit,cp.execFileSync('git',['rev-parse','HEAD'],{cwd:__dirname,encoding:'utf8'}).trim());assert.equal(info.shortCommit,info.commit.slice(0,7));assert.match(info.sourceHash,/^[a-f0-9]{64}$/);assert.equal(typeof info.dirty,'boolean');assert(Number.isFinite(Date.parse(info.builtAt)));
const sandbox={};vm.runInNewContext(fs.readFileSync(path.join(out,'build-info.js'),'utf8'),sandbox);assert.equal(sandbox.SCOTT_BUILD.commit,info.commit);assert.equal(sandbox.SCOTT_BUILD.sourceHash,info.sourceHash);
const html=fs.readFileSync(path.join(out,'index.html'),'utf8');for(const match of html.matchAll(/(?:src|href)="([^"?#]+)(?:\?[^"#]*)?"/g)){if(match[1]==='./')continue;assert(fs.existsSync(path.join(out,match[1])),'Packaged asset '+match[1]);}
const p=new Uint8Array(320);p[0]=1;new TextEncoder().encodeInto('2026.09.16-10:43',p.subarray(272,303));assert.equal(P.slot(new DataView(p.buffer)).dspFirmware,'2026.09.16-10:43');p.fill(0,272,303);assert.equal(P.slot(new DataView(p.buffer)).dspFirmware,'');
console.log('Mini build: real Git/version/hash metadata, complete static assets, existing DSP firmware field decoding passed');
