#include <stdio.h>
#include "../debug/queue_census.h"
#include "../core/thread_dyn.h"
static int checks,fails;
#define CHECK(x) do{checks++;if(!(x)){fails++;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
int main(void){
 QueueCensus q; queue_census_reset(&q);
 /* vc202-shaped edges: GpuFunc/CpuFunc released by main, CRI by main, timeout separate */
 for(int i=0;i<300;i++){
   queue_census_add(&q,"OS_Thread [GpuFunc]","main",0x40010003,5,"CEventFlag::Init",0x40020001,0,0x10,1,0,90000000ull);
   queue_census_add(&q,"OS_Thread [CpuFunc]","main",0x40010003,5,"CEventFlag::Init",0x40020003,0,0x18,1,0,110000000ull);
   queue_census_add(&q,"CRI Server Manager","main",0x40010003,1,"sema",0x40020005,0,0,0,1,1000000ull);
   queue_census_add(&q,"main","(timeout)",0,5,"CEventFlag::Init",0x40020007,0,1,1,0,500000ull);
 }
 int idx[12]; int n=queue_census_top(&q,idx,12);
 CHECK(n==4);
 CHECK(!strcmp(q.e[idx[0]].waiter,"OS_Thread [CpuFunc]")&&!strcmp(q.e[idx[0]].producer,"main"));
 CHECK(q.e[idx[0]].count==300&&q.e[idx[0]].blocked_ns==300ull*110000000ull&&q.e[idx[0]].max_ns==110000000ull);
 CHECK(!strcmp(q.e[idx[1]].waiter,"OS_Thread [GpuFunc]"));
 CHECK(q.dropped==0);
 /* distinct pattern = distinct edge; zero blocked ignored */
 queue_census_add(&q,"OS_Thread [GpuFunc]","main",0x40010003,5,"CEventFlag::Init",0x40020001,0,0x20,1,0,123);
 queue_census_add(&q,"x","y",1,1,"z",2,0,0,0,1,0);
 n=queue_census_top(&q,idx,12); CHECK(n==5);
 /* main placement: G85 2big whole big set; T820 >=4 excludes aq+window; 3big excludes aq */
 int out[8]; int big2[2]={6,7};
 CHECK(thread_dyn_main_cpus(big2,2,6,7,out)==2&&out[0]==6&&out[1]==7);
 int big4[4]={7,4,5,6};
 CHECK(thread_dyn_main_cpus(big4,4,7,4,out)==2&&out[0]==5&&out[1]==6);
 int big3[3]={7,6,5};
 CHECK(thread_dyn_main_cpus(big3,3,7,6,out)==2&&out[0]==6&&out[1]==5);
 CHECK(thread_dyn_main_cpus(big2,1,6,7,out)==0);
 /* model: main work 5% of frame at little capacity 495 vs big 1024.
    Same instruction work takes 495/1024 as long on big: serial producer
    slice in a 113.6ms frame shrinks, never grows. */
 double frame=113.6, main_slice=frame*0.05, big_slice=main_slice*495.0/1024.0;
 CHECK(big_slice<main_slice&&main_slice-big_slice>2.9&&main_slice-big_slice<3.0);
 /* vc203 churn: per-job event flags (unique uid every wait, same
    waiter/producer/object/bits/mode) must aggregate into ONE edge with
    uid_varies set and zero drops -- uid-keyed, 300x8 job waits overflowed
    the 256 slots and hid ~90 ms/frame of CpuFunc producers on G85. */
 { QueueCensus c; queue_census_reset(&c);
   for(int f=0;f<300;f++) for(int j=0;j<8;j++)
     queue_census_add(&c,"OS_Thread [CpuFunc]","CThread",0x40010112,5,"CEventFlag::Init",
                      0x40020001u+2u*(uint32_t)(f*8+j),0,0x1,0x5,0,12000000ull);
   /* stable frame flag keeps its exact uid, separate edge */
   for(int f=0;f<300;f++)
     queue_census_add(&c,"main","OS_Thread [CpuFunc]",0x4001011c,5,"CEventFlag::Init",
                      0x400200ef,0,0x18,0x4,0,109000000ull);
   int ci[12]; int cn=queue_census_top(&c,ci,12);
   CHECK(cn==2&&c.dropped==0);
   CHECK(!strcmp(c.e[ci[0]].waiter,"main")&&c.e[ci[0]].uid==0x400200ef&&!c.e[ci[0]].uid_varies);
   CHECK(!strcmp(c.e[ci[1]].producer,"CThread")&&c.e[ci[1]].count==2400
         &&c.e[ci[1]].blocked_ns==2400ull*12000000ull&&c.e[ci[1]].uid_varies);
   /* same edge, different producer instance = distinct edge */
   queue_census_add(&c,"OS_Thread [CpuFunc]","CThread",0x40010110,5,"CEventFlag::Init",0x40030001,0,0x1,0x5,0,1000);
   cn=queue_census_top(&c,ci,12); CHECK(cn==3&&c.dropped==0);
 }
 /* vc203 job-worker placement decision: CThread critical only on
    exactly 2 big cores; T820 (>=4) and 3-big keep movable-little. */
 CHECK(thread_dyn_job_critical("CThread",2)==1);
 CHECK(thread_dyn_job_critical("CThread",4)==0);
 CHECK(thread_dyn_job_critical("CThread",3)==0);
 CHECK(thread_dyn_job_critical("CThread",1)==0);
 CHECK(thread_dyn_job_critical("main",2)==0);
 CHECK(thread_dyn_job_critical("CriManaDecodeThread",2)==0);
 CHECK(thread_dyn_job_critical(0,2)==0);
 printf("queue_census+main_big: %d checks, %d failed; model main slice %.2f->%.2f ms/frame\n",checks,fails,main_slice,big_slice);
 return fails!=0;
}
