/* Queue producer census (diagnostic only): aggregate completed kernel waits by
 * waiter <- producer edge. Pure logic so host tests can prove aggregation,
 * overflow behaviour and ranking without a phone.
 *
 * vc203 G85: the key must NOT include the object uid/work area. The game's
 * job system creates a fresh "CEventFlag::Init" per job (~35 objects/frame
 * of churn), so uid-keyed edges filled all 256 slots with one-off job waits
 * and 2,244 edges were dropped per 300-frame window -- CpuFunc showed
 * 97.97 blocked ms/frame in the waits table but its shown census edges
 * summed to ~7.8 ms/frame, hiding ~90 ms/frame of producers. Aggregation
 * is by (waiter, producer, producer_tid, kind, object name, bits, mode,
 * need); the first uid/work seen is kept as an example and
 * uid_varies/work_varies mark an edge that merged many objects (printed
 * as uid/work *). A stable object (the frame flag) keeps its exact uid. */
#ifndef RECOMP_QUEUE_CENSUS_H
#define RECOMP_QUEUE_CENSUS_H
#include <stdint.h>
#include <string.h>
#define QC_SLOTS 256
typedef struct {
    int used;
    char waiter[32], producer[32], object[32];
    uint32_t producer_tid, uid, work, bits, mode;
    int kind, need;
    int uid_varies, work_varies;   /* merged >1 object: uid/work are examples only */
    uint64_t count, blocked_ns, max_ns;
} QueueCensusEdge;
typedef struct { QueueCensusEdge e[QC_SLOTS]; uint64_t dropped; } QueueCensus;
static inline uint64_t qc_hash(const char *s, uint64_t h){ while(*s){ h^=(unsigned char)*s++; h*=1099511628211ull; } return h; }
static inline void qc_copy(char *d, const char *s){ size_t n=strlen(s?s:""); if(n>31)n=31; memcpy(d,s?s:"",n); d[n]=0; }
static inline void queue_census_add(QueueCensus *q,const char *waiter,const char *producer,uint32_t producer_tid,
    int kind,const char *object,uint32_t uid,uint32_t work,uint32_t bits,uint32_t mode,int need,uint64_t blocked_ns){
    if(!q||!blocked_ns) return;
    uint64_t h=1469598103934665603ull;
    h=qc_hash(waiter?waiter:"",h); h=qc_hash(producer?producer:"",h); h=qc_hash(object?object:"",h);
    h^=((uint64_t)producer_tid<<32)|bits; h*=1099511628211ull;
    h^=((uint64_t)mode<<32)|(uint32_t)need|((uint64_t)(uint32_t)kind<<56);
    for(int k=0;k<QC_SLOTS;k++){
        QueueCensusEdge *e=&q->e[(h+k)&(QC_SLOTS-1)];
        if(!e->used){
            memset(e,0,sizeof *e); e->used=1;
            qc_copy(e->waiter,waiter); qc_copy(e->producer,producer); qc_copy(e->object,object);
            e->producer_tid=producer_tid; e->kind=kind; e->uid=uid; e->work=work;
            e->bits=bits; e->mode=mode; e->need=need;
        }
        if(e->producer_tid==producer_tid&&e->kind==kind&&e->bits==bits&&e->mode==mode&&e->need==need
           &&!strcmp(e->waiter,waiter?waiter:"")&&!strcmp(e->producer,producer?producer:"")&&!strcmp(e->object,object?object:"")){
            if(e->uid!=uid) e->uid_varies=1;
            if(e->work!=work) e->work_varies=1;
            e->count++; e->blocked_ns+=blocked_ns; if(blocked_ns>e->max_ns)e->max_ns=blocked_ns; return;
        }
    }
    q->dropped++;
}
static inline int queue_census_top(QueueCensus *q,int *idx,int max){
    if(max<=0) return 0;
    int n=0;
    for(int i=0;i<QC_SLOTS;i++) if(q->e[i].used){
        if(n==max && q->e[i].blocked_ns<=q->e[idx[n-1]].blocked_ns) continue;
        int pos=n<max?n++:max-1;
        while(pos>0 && q->e[idx[pos-1]].blocked_ns<q->e[i].blocked_ns){ idx[pos]=idx[pos-1]; pos--; }
        idx[pos]=i;
    }
    return n;
}
static inline void queue_census_reset(QueueCensus *q){ memset(q,0,sizeof *q); }
#endif
