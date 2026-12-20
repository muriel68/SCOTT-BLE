const assert=require('node:assert/strict'),Controller=require('./app.js');
const c=new Controller({storage:{getItem:()=>null}});c.epoch=2;c.generation=1;c.online=c.ready=c.verified=true;c.slot={reported:6};c.mini={revision:3};
const fault={group:0,band:5,status:5,error:9,sequence:45,requested:-100,confirmed:null,mask:0,fault:true,progress:[6,6],revision:3};
c.receive(fault);assert(!c.verified&&!c.ready);assert.match(c.eqFaultSummary(),/error 9 BASELINE/);assert.match(c.eqFaultSummary(),/1000 Hz/);assert.match(c.eqFaultSummary(),/verification mask 0/);assert.match(c.eqFaultSummary(),/A=UNCERTAIN/);assert.match(c.eqFaultSummary(),/not inferred/);
// Subsequent session fault cleanup must not erase the error or replace it with unrelated idle telemetry.
c.slot=c.mini=null;c.receive({...fault,group:2,band:0,status:0,error:0,sequence:0});assert.equal(c.lastEqFault.sequence,45);assert.equal(c.lastEqFault.error,9);assert.equal(c.lastEqFault.slot,6);
// Newer incident retains independently matched member A while identifying B's mismatch.
c.receive({...fault,error:9,sequence:46,mask:1,progress:[4,5]});assert.equal(c.lastEqFault.sequence,46);assert.match(c.eqFaultSummary(),/A=READBACK_MATCH \/ B=READBACK_MISMATCH/);assert.equal(c.lastEqFault.confirmed,null);
// New BLE epoch replaces historical evidence, without authorising any retry or restoration.
c.epoch++;c.receive({...fault,error:7,sequence:1});assert.match(c.eqFaultSummary(),/error 7 TIMEOUT/);assert(!c.ready&&!c.verified);assert.equal(c.adjustments.size,0);
console.log('EQ fault evidence: exact error/command/member progress retained through session cleanup; partial readback preserved; no writes, retry or relaxed authority');
