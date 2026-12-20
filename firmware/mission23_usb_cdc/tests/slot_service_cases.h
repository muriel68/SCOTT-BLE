int main(void){uint8_t p[16]={1,1,6,1},status[320],page[136];unsigned op;uint32_t token;uint8_t expected;
 allocation_fail=true;assert(!scott_slot_service_init());scott_slot_status(status);assert(status[1]==SLOT_FAILED);allocation_fail=false;assert(scott_slot_service_init());
 scott_slot_t *s=scott_slot_owner();scott_slot_session(s,11);scott_slot_publish(6,"Stored only",NULL,NULL);put32(p+4,1);put32(p+8,11);
 assert(!scott_slot_request_for(p,16,ble_epoch+1));assert(scott_slot_request(p,16));assert(!scott_slot_request(p,16));assert(scott_slot_take(&op,&token,&expected,11)&&op==1&&token==1&&expected==6);assert(!scott_slot_request(p,16));scott_slot_publish(6,"Stored only",NULL,NULL);
 p[1]=5;put32(p+4,2);assert(!scott_slot_request(p,16));p[1]=1;p[3]=0;assert(!scott_slot_request(p,16));p[3]=1;
 put32(p+8,12);assert(!scott_slot_request(p,16));put32(p+8,11);
 assert(scott_slot_request(p,16));++ble_epoch;assert(!scott_slot_take(&op,&token,&expected,11));
 s->reported=6;s->snapshot_slot=6;s->query_valid=true;s->eq_token=2;s->eq.state=LIVE_DONE;s->eq.generation=11;
 for(unsigned o=0;o<6;++o){for(unsigned k=0;k<30;++k){assert(scott_manual_coefficients(1000,1,0,s->eq.words[o][k]));}}scott_slot_publish(6,"Stored only",NULL,NULL);
 uint8_t selector[12]={1,0,0,0};put32(selector+4,2);put32(selector+8,11);
 for(unsigned i=0;i<36;++i){selector[1]=(uint8_t)i;assert(scott_slot_select(selector,12));scott_slot_page(page);assert(page[0]==1&&page[1]==i&&page[2]==5&&get32(page+4)==11);for(unsigned j=0;j<5;++j){unsigned stage=i*5+j;assert(page[16+j*24]==stage/30&&page[17+j*24]==stage%30);assert(!memcmp(page+20+j*24,s->eq.words[stage/30][stage%30],20));}}
 selector[1]=36;assert(!scott_slot_select(selector,12));selector[1]=0;put32(selector+4,3);assert(!scott_slot_select(selector,12));put32(selector+4,2);
 s->query_valid=false;s->phase=SLOT_FAILED;scott_slot_publish(6,"Failed query",NULL,NULL);assert(!scott_slot_select(selector,12));s->query_valid=true;s->phase=SLOT_QUERY_DONE;
 s->reported=4;s->hold=true;scott_slot_publish(6,"Old stored",NULL,NULL);assert(!scott_slot_select(selector,12));scott_slot_status(status);assert(status[14]==1&&!(status[15]&2));
 scott_slot_service_invalidate();scott_slot_status(status);assert(!status[2]&&!status[15]);
 scott_slot_session(s,12);scott_slot_publish(6,"Stored only",NULL,NULL);p[1]=3;p[2]=11;p[3]=1;put32(p+4,30);put32(p+8,12);assert(!scott_slot_request(p,16));p[2]=1;
#if CONFIG_SCOTT_TEN_BAND_BENCH_WRITES
 assert(scott_slot_request(p,16));assert(!scott_slot_request(p,16));assert(scott_slot_take(&op,&token,&expected,12)&&op==3&&token==30&&expected==1);
#else
 assert(!scott_slot_request(p,16));
#endif
 peer=false;assert(!scott_slot_request(p,16));free(service);service=NULL;
 puts("Mission32 slot GATT: allocation failure, one-use approval, replay/epoch/generation, 36 ordered raw pages, stale snapshot invalidation passed");return 0;}
