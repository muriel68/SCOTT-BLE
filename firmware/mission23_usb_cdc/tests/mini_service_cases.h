// Real manual-worker progression, simulated DSP replies, delayed BLE query read.
static void adjustment_query_race(void){
 static scott_manual_t m;static scott_live_t live;static scott_slot_t slot;
 scott_overlay_t overlay={0};uint8_t xml[32]={0x5a},query[16]={1,0,5,2},result[192],tx[30],rx[29],device[2][20];
 ++ble_epoch;scott_manual_init(&m,true);scott_manual_session(&m,12,true,true);
 memset(&live,0,sizeof(live));memset(&slot,0,sizeof(slot));live.generation=slot.generation=slot.eq.generation=12;live.state=slot.eq.state=LIVE_DONE;live.completed=180;memset(live.sha256,0xa5,32);
 slot.phase=SLOT_EQ_DONE;slot.eq_token=91;slot.reported=slot.snapshot_slot=2;slot.query_valid=slot.bracketed=true;
 for(unsigned j=0;j<2;++j){manual_target_t target={true,scott_eq_stage[j][5],1000,1,0,20,20000};assert(scott_manual_bind(&m,0,5,j,target));assert(scott_manual_coefficients(1000,1,0,device[j]));memcpy(live.words[j][5],device[j],20);}
 uint8_t command[16]={2,1,0,5,0xfd,0xa8,0,0,0,0,0,101,0,0,0,12};manual_command_t decoded;
 assert(scott_manual_decode(command,16,&decoded)&&decoded.gain==-600);assert(scott_manual_command(&m,decoded,1000));
 scott_mini_publish(&m,&overlay,2,true,false);put32(query+4,201);put32(query+8,12);put32(query+12,91);assert(scott_mini_eq_request(query,16));
 scott_mini_eq_process(&m,&live,&slot,1,xml,true);scott_mini_eq_result(result);assert(result[1]==EQ_VIEW_COMPLETE&&result[19]==1);
 uint64_t now=1200;
 for(unsigned step=0;step<6;++step){
  size_t count=scott_manual_next(&m,now,tx);assert(count&&scott_frame_valid(tx,count,0x42));unsigned member=m.member;memset(rx,0,29);
  size_t bytes;if(tx[4]==3){memcpy(device[member],tx+9,20);rx[0]=0x43;rx[1]=5;rx[2]=0xfa;rx[3]=1;memcpy(rx+4,tx+4,5);bytes=10;}
  else{rx[0]=0x43;rx[1]=24;rx[2]=0xe7;rx[3]=1;memcpy(rx+4,tx+4,4);memcpy(rx+8,device[member],20);bytes=29;}
  for(size_t i=4;i<bytes-1;++i)rx[bytes-1]=(uint8_t)(rx[bytes-1]+rx[i]);
  assert(scott_manual_receive(&m,rx,bytes,now+1));assert(scott_manual_accept(&m,12,true,now+22));scott_live_update_verified(&live,&m);
  scott_mini_eq_process(&m,&live,&slot,1,xml,true);scott_mini_eq_result(result);
  assert(result[1]==EQ_VIEW_COMPLETE&&result[18]==0&&get32(result+4)==201&&get32(result+20)==m.verified_revision);
  if(step<5)assert(result[19]==1&&!result[17]); // Busy/partial never exports a coherent coefficient set.
  else assert(result[19]==3&&result[17]==3&&result[108]==VERIFY_READBACK_MATCH&&result[109]==VERIFY_READBACK_MATCH);
  if(step==2)assert(m.slots[5].verification[0]==VERIFY_WRITE_ACK&&!m.slots[5].value.confirmed_known);
  now+=122;
 }
 assert(m.transactions==6);assert(!m.active&&!m.fault&&m.verified_revision==2&&m.slots[5].value.confirmed==-600&&m.slots[5].value.verified_mask==3);
 for(unsigned j=0;j<2;++j)assert(m.slots[5].verification[j]==VERIFY_READBACK_MATCH&&!memcmp(live.words[j][5],device[j],20)&&!memcmp(m.slots[5].member[j].last,device[j],20));
 assert(slot.eq_token==91&&slot.reported==2&&live.sha256[0]==0xa5); // Snapshot identity stays fixed; revision advances.
 assert(!memcmp(result+148,device[0],20)&&!memcmp(result+172,device[1],20));
 m.slots[5].pending=true;scott_mini_eq_process(&m,&live,&slot,1,xml,true);scott_mini_eq_result(result);assert(result[1]==EQ_VIEW_COMPLETE&&result[19]==1&&!result[17]);m.slots[5].pending=false;
 m.active=true;scott_mini_eq_process(&m,&live,&slot,1,xml,true);scott_mini_eq_result(result);assert(result[1]==EQ_VIEW_COMPLETE&&result[19]==1&&!result[17]);m.active=false;
 m.fault=true;scott_mini_eq_process(&m,&live,&slot,1,xml,true);scott_mini_eq_result(result);assert(result[1]==EQ_VIEW_FAILED&&result[18]==1);
 puts("Mini adjustment race: Front1kHz -600, ACK-only unconfirmed, A/B independent readback, stable identity/revision refresh and fault rejection passed");
}
int main(void){
 uint8_t status[64],p[16]={1,1,0,1},selector[12]={1,1},page[176];unsigned action;uint32_t token;
 allocation_fail=true;assert(!scott_mini_init());scott_mini_status(status);assert(!status[1]);allocation_fail=false;assert(scott_mini_init());
 scott_manual_t m={0};scott_overlay_t o={0};m.generation=11;m.last_sequence=100;
 scott_names_t *n=scott_mini_names();n->generation=11;scott_mini_publish(&m,&o,6,true,false);scott_mini_status(status);assert(status[1]==1&&get32(status+20)==100&&status[13]==6);
 put32(p+4,101);put32(p+8,11);assert(!scott_mini_request_for(p,16,ble_epoch+1));assert(scott_mini_request(p,16));assert(!scott_mini_request(p,16));assert(scott_mini_take(&action,&token,11)&&action==1&&token==101);scott_mini_result(token,0);scott_mini_publish(&m,&o,6,true,false);assert(!scott_mini_request(p,16));
 put32(p+4,102);put32(p+8,12);assert(!scott_mini_request(p,16));put32(p+8,11);p[3]=0;assert(!scott_mini_request(p,16));p[3]=1;p[1]=5;assert(!scott_mini_request(p,16));p[1]=1;
 assert(scott_mini_request(p,16));++ble_epoch;assert(!scott_mini_take(&action,&token,11));scott_mini_publish(&m,&o,6,true,false);
 n->token=77;n->known[0]=1;strcpy(n->names[0],"Actual saved name.pct6");memset(n->hash[0],0x5a,32);scott_mini_publish(&m,&o,6,true,false);
 put32(selector+4,11);put32(selector+8,77);assert(scott_mini_select(selector,12));scott_mini_page(page);assert(page[0]==1&&page[1]==1&&page[2]==1&&get32(page+4)==11&&get32(page+8)==77&&!strcmp((const char *)page+48,"Actual saved name.pct6")&&page[16]==0x5a);
 selector[1]=2;assert(scott_mini_select(selector,12));scott_mini_page(page);assert(page[2]==0&&page[48]==0);selector[1]=11;assert(!scott_mini_select(selector,12));selector[1]=1;put32(selector+8,78);assert(!scott_mini_select(selector,12));
 o.state=OVERLAY_BYPASSED;m.resetting=true;scott_mini_publish(&m,&o,6,true,false);scott_mini_status(status);assert(status[3]==OVERLAY_BYPASSED&&status[29]);
 scott_mini_publish(&m,&o,6,true,true);put32(p+4,103);assert(!scott_mini_request(p,16));peer=false;assert(!scott_mini_request(p,16));

 peer=true;++ble_epoch;m.resetting=false;m.connected=m.healthy=true;m.verified_revision=0;
 static scott_slot_t slot;static scott_live_t live;uint8_t xml[32]={0xab},eq[192],query[16]={1,0,0,6};
 slot.generation=live.generation=slot.eq.generation=11;slot.eq_token=77;slot.query_valid=slot.bracketed=true;slot.reported=slot.snapshot_slot=6;slot.phase=SLOT_EQ_DONE;slot.eq.state=live.state=LIVE_DONE;live.completed=180;
 m.slots[0].member[0].target.verified=true;m.slots[0].member[0].target.address=scott_eq_stage[0][0];memset(live.words[0][0],0x5a,20);
 scott_mini_publish(&m,&o,6,true,false);put32(query+4,201);put32(query+8,11);put32(query+12,77);
 assert(scott_mini_eq_request(query,16));assert(!scott_mini_eq_request(query,16));scott_mini_eq_result(eq);assert(eq[1]==EQ_VIEW_PENDING);
 scott_mini_eq_process(&m,&live,&slot,5,xml,true);scott_mini_eq_result(eq);assert(eq[1]==EQ_VIEW_COMPLETE&&eq[17]==1&&eq[19]==3&&get32(eq+4)==201&&eq[89]==0&&!memcmp(eq+148,live.words[0][0],20));
 uint8_t direct[192];m.active=true;scott_eq_view(query,&m,&live,&slot,5,xml,true,direct);assert(direct[1]==EQ_VIEW_COMPLETE&&direct[19]==1&&!direct[17]);m.active=false;
 live.verified_revision=1;scott_eq_view(query,&m,&live,&slot,5,xml,true,direct);assert(direct[1]==EQ_VIEW_FAILED);live.verified_revision=0;
 scott_eq_view(query,&m,&live,&slot,4,xml,true,direct);assert(direct[1]==EQ_VIEW_FAILED);
 m.slots[0].member[0].target.address=0xffff;scott_eq_view(query,&m,&live,&slot,5,xml,true,direct);assert(direct[1]==EQ_VIEW_FAILED&&direct[18]==2);m.slots[0].member[0].target.address=scott_eq_stage[0][0];
 assert(!m.slots[0].member[0].baseline);assert(!scott_mini_eq_request(query,16));
 ++slot.eq_token;scott_mini_eq_process(&m,&live,&slot,5,xml,true);scott_mini_eq_result(eq);assert(eq[1]==EQ_VIEW_FAILED);
 put32(query+4,202);assert(scott_mini_eq_request(query,16));scott_mini_eq_process(&m,&live,&slot,5,xml,true);scott_mini_eq_result(eq);assert(eq[1]==EQ_VIEW_FAILED);
 put32(query+4,203);put32(query+12,slot.eq_token);assert(scott_mini_eq_request(query,16));++ble_epoch;scott_mini_eq_result(eq);assert(eq[1]==EQ_VIEW_EMPTY);scott_mini_eq_process(&m,&live,&slot,5,xml,true);
 // Scalar probe is explicit; write requests remain rejected without qualified binding caps.
 peer=true;++ble_epoch;m.resetting=false;o.state=OVERLAY_ACTIVE;scott_mini_publish(&m,&o,6,true,false);
 static scott_gain_t scalar;scalar.generation=11;scalar.slot=6;scalar.group=1;scalar.state=GAIN_INSPECTED;scalar.read_mask=3;scalar.token=501;memcpy(scalar.last[2],"\x01\x00\x00\x00",4);scott_mini_gain_publish(&scalar);scott_mini_status(status);assert(status[60]==1&&status[61]==0&&status[38]==3&&status[44]==1);
 uint8_t probe[16]={1,4,2,1};put32(probe+4,302);put32(probe+8,11);assert(scott_mini_request(probe,16));assert(scott_mini_take(&action,&token,11)&&action==4&&token==302&&scott_mini_gain_group()==2);scott_mini_publish(&m,&o,6,true,false);scott_mini_gain_publish(&scalar);
 probe[1]=5;probe[2]=1;put32(probe+4,303);assert(!scott_mini_request(probe,16));
 scalar.verified_binding[1]=true;scott_mini_gain_publish(&scalar);scott_mini_status(status);assert(status[61]==2); // Rear-only build.
 scott_mini_publish(&m,&o,6,true,false);scott_mini_status(status);assert(status[61]==2&&status[38]==3&&status[44]==1&&get32(status+40)==501); // Read between base/scalar publications.
 probe[12]=0xfd;probe[13]=0xa8;assert(scott_mini_request(probe,16));assert(scott_mini_take(&action,&token,11)&&action==5&&scott_mini_gain_value()==-600);scott_mini_publish(&m,&o,6,true,false);scott_mini_gain_publish(&scalar);
 probe[2]=2;put32(probe+4,304);assert(!scott_mini_request(probe,16));probe[2]=1;probe[12]=1;probe[13]=45;assert(!scott_mini_request(probe,16));
 scalar.verified_binding[0]=scalar.verified_binding[2]=true;scott_mini_gain_publish(&scalar);scott_mini_status(status);assert(status[61]==7);
 probe[2]=2;probe[12]=0xff;probe[13]=0x9c;put32(probe+4,305);assert(scott_mini_request(probe,16));assert(scott_mini_take(&action,&token,11)&&action==5&&scott_mini_gain_group()==2&&scott_mini_gain_value()==-100);
 adjustment_query_race();
 free(mini);mini=NULL;puts("Mini GATT: allocation failure, approval/replay/epoch/generation, real/unknown name pages, stale tokens and controller bypass state passed");return 0;
}
