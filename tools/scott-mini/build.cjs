/* Static packaging only; no firmware tools or device access. */
const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto'),cp=require('node:child_process');
const root=path.resolve(__dirname,'../..'),version=require('./version.json').version;
const files=['index.html','app.css','app.js','protocol.js','profiles.js','resilience.js','spectrum.js','cockpit.js','logos/contour-s.svg'];
const git=args=>cp.execFileSync('git',args,{cwd:root,encoding:'utf8'}).trim();
const commit=git(['rev-parse','HEAD']);if(!/^[0-9a-f]{40}$/.test(commit))throw Error('Git source identity unavailable');
const dirty=!!git(['status','--porcelain','--untracked-files=all','--','tools/scott-mini']);
const hash=crypto.createHash('sha256');for(const f of [...files,'version.json','build.cjs'])hash.update(f).update(fs.readFileSync(path.join(__dirname,f)));
const info={version,commit,shortCommit:commit.slice(0,7),sourceHash:hash.digest('hex'),dirty,builtAt:new Date().toISOString()};
const script='globalThis.SCOTT_BUILD=Object.freeze('+JSON.stringify(info)+');\n';
fs.writeFileSync(path.join(__dirname,'build-info.js'),script);
const at=process.argv.indexOf('--out');if(at!==-1){if(!process.argv[at+1])throw Error('Expected --out directory');const out=path.resolve(process.argv[at+1]);fs.mkdirSync(out,{recursive:true});for(const f of files){const target=path.join(out,f);fs.mkdirSync(path.dirname(target),{recursive:true});fs.copyFileSync(path.join(__dirname,f),target)}const packagedIndex=path.join(out,'index.html');fs.writeFileSync(packagedIndex,fs.readFileSync(packagedIndex,'utf8').replace(/\?v=[^\"]*/g,'?v='+info.sourceHash.slice(0,12)).replace('src=\"build-info.js\"','src=\"build-info.js?v='+info.sourceHash.slice(0,12)+'\"'));fs.writeFileSync(path.join(out,'build-info.js'),script);fs.writeFileSync(path.join(out,'build.json'),JSON.stringify(info,null,2)+'\n');fs.writeFileSync(path.join(out,'.nojekyll'),'');}
console.log(`Mini ${version} · ${info.shortCommit}${dirty?' (modified source)':''} · build ${info.sourceHash.slice(0,12)}`);
