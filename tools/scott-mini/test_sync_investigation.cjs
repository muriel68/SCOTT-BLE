// Regression for the bench status-0/shared-mailbox synchronisation failure.
const assert=require('node:assert/strict'),P=require('./protocol.js'),Controller=require('./app.js');
const view=p=>new DataView(p.buffer);
function response(q,completion=2){const p=new Uint8Array(192),v=view(p);p.set([1,completion,q[1],q[2]]);p.set(q.slice(4),4);p[16]=q[3];p[17]=3;p[19]=3;p.fill(0xab,24,56);p.fill(0xcd,56,88);p.set([4,0,q[1],q[2]],88);v.setInt16(98,-32768);for(let j=0;j<2;j++){const a=144+j*24;v.setUint16(a,0x1252+q[1]*150+q[2]*5+j*75);p[a+2]=1;p.fill(j+1,a+4,a+24)}return v}
function setup(){const c=new Controller({storage:{getItem(){return null}},wait:async()=>{}});c.online=true;c.epoch=1;c.generation=2;c.slot={generation:2,reported:2,snapshotToken:9,flags:7,xml:'ab'.repeat(32)};c.mini={generation:2,revision:0,eqQuery:true};c.session={masks:[1023,1023,1023]};c.readSession=async()=>{};c.readMini=async()=>c.mini;c.readSlot=async()=>c.slot;return c}
(async()=>{
 const c=setup();let request,polls=0,queries=0;
 c.write=async(id,p)=>{assert.equal(id,17);request=p;polls=0;queries++;for(let g=0;g<3;g++)for(let b=0;b<10;b++){const raw=new Uint8Array(56);raw.set([4,0,g,b]);c.receive(P.value(view(raw)))}};
 c.read=async id=>{if(id===17){polls++;if(polls===1)return response(request,1);if(polls===2){const old=request.slice();view(old).setUint32(4,view(request).getUint32(4)-1);return response(old)}return response(request)}const p=new Uint8Array(328),v=view(p),g=id-4;p.set([2,g]);v.setUint32(2,2);v.setUint16(6,1023);for(let b=0;b<10;b++)for(let j=0;j<2;j++){const a=8+(b*2+j)*16;v.setUint16(a,0x1252+g*150+b*5+j*75);v.setUint32(a+2,P.HZ[b]*1000);v.setUint16(a+6,1000);p[a+10]=1}return v};
 await c.readControls();assert.equal(queries,30);assert(c.controlSync);assert(c.values.every(v=>v.status===0&&v.revision===0&&v.confirmed===null&&v.source.coherent&&v.source.raw.every(r=>r.words)));assert(!c.ready&&!c.verified);
 const q=P.eqQuery(0,0,2,100,2,9),expected={group:0,band:0,slot:2,token:100,generation:2,snapshot:9,xml:'ab'.repeat(32),revision:0};
 for(const offset of [8,12]){const v=response(q);v.setUint32(offset,99);assert.throws(()=>P.eqResult(v,expected),/identity mismatch/)}
 const failed=response(q,3);assert.throws(()=>P.eqResult(failed,expected),/rejected/);assert.equal(P.eqResult(response(q,1),expected),null);
 const stale=setup();stale.write=async()=>{};stale.read=async()=>response(P.eqQuery(0,0,2,99,2,9));await assert.rejects(()=>stale.localValue(0,0),/timed out/);assert.equal(stale.controlSync,null);
 const changed=setup();changed.write=async()=>{changed.generation=3};await assert.rejects(()=>changed.localValue(0,0),/context changed/);
 console.log('Mini correlated synchronisation: all30 idle/status0 entries complete despite shared telemetry noise; pending/stale tokens, generation/snapshot mismatch, failures and context changes rejected.');
})().catch(e=>{console.error(e);process.exit(1)});
