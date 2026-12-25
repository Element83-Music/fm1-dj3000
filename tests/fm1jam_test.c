/* units in one room: clocks apart and drifting, a network that delays, drops and swaps datagrams */
#include "fm1jam.c"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#define N 6
static struct { double due; int to; uint8_t b[JAM_LEN]; } q[20000]; static int nq;
static jam_t u[N]; static double co[N], cr[N]; static int alive[N]; static double T, loss, jit, base_, asym; static int fails;
static double R(void){return rand()/(double)RAND_MAX;}
static uint32_t clk(int i,double t){return (uint32_t)(uint64_t)fmod(co[i]+t*(1+cr[i]),4294967296.0);}
static void run(double s){
    double e=T+s*1e6;int i,k;uint8_t o[JAM_LEN];
    for(;T<e;T+=1000){
        for(i=0;i<nq;){ if(q[i].due<=T){ if(alive[q[i].to])jam_recv(&u[q[i].to],q[i].b,JAM_LEN,clk(q[i].to,T)); q[i]=q[--nq]; } else i++; }
        for(i=0;i<N;i++) if(alive[i]&&((int)(T/1000)+i*3)%8==0) while(jam_step(&u[i],clk(i,T),o))   /* (a main loop of 8 ms) */
            for(k=0;k<N;k++) if(k!=i&&R()>=loss&&nq<20000){ double d=base_+(k>i?asym:0)+R()*jit; if(R()<.05)d+=R()*4*jit; q[nq].due=T+d;q[nq].to=k;memcpy(q[nq++].b,o,JAM_LEN);} }
}
static double spread(int a){ double m=0;int i; for(i=0;i<N;i++) if(alive[i]){ double ms=fabs((int32_t)(jam_beat(&u[i],clk(i,T))-jam_beat(&u[a],clk(a,T))))/65536.0*60000.0/(u[a].line.mbpm/1000.0); if(ms>m)m=ms;} return m; }
static void chk(const char*w,int ok){ printf("%s %s\n",ok?"  ok  ":" FAIL ",w); fails+=!ok; }
static double worst(int a,double s){double m=0;int i;for(i=0;i<s*20;i++){run(.05);double x=spread(a);if(x>m)m=x;}return m;}
static void fresh(double l,double b,double j,double as){int i;loss=l;base_=b;jit=j;asym=as;nq=0;for(i=0;i<N;i++){char n[8];sprintf(n,"U%d",i);co[i]=R()*4294967295.0;cr[i]=(R()-.5)*100e-6;alive[i]=i<N-1;jam_init(&u[i],100+i,i==0?JAM_DECK:i==1?JAM_DRUMS:JAM_SYNTH,n,clk(i,T));}}
int main(void){
    char s[160];int i,net;struct{const char*n;double l,b,j,a;}W[]={{"good room",.01,1500,3000,0},{"busy room",.10,3000,20000,0},{"bad room",.30,5000,60000,4000}};
    for(net=0;net<3;net++){ int seed; double w=0,j=0; for(seed=1;seed<=20;seed++){ srand(seed*7+net);T=seed*1e6; fresh(W[net].l,W[net].b,W[net].j,W[net].a);
            run(1); jam_take_lead(&u[0]); run(.1); jam_lead_timeline(&u[0],clk(0,T),0,140000); run(6); double x=worst(0,30); if(x>w)w=x;
            alive[N-1]=1; jam_init(&u[N-1],100+N-1,JAM_DRUMS,"late",clk(N-1,T)); double t0=T; while(!jam_running(&u[N-1])&&T-t0<2e7)run(.02); if(T-t0>j)j=T-t0; }
        sprintf(s,"%s: 6 units, 20 runs, 30 s each: worst beat difference %.1f ms; joining took at most %.1f s",W[net].n,w,j/1e6); chk(s,w<(net==0?3:net==1?10:35)&&j<(net==2?1e7:4e6)); }
    srand(5);T=0;fresh(.05,2000,8000,0);co[2]=4294967295.0-9e6; run(1);jam_take_lead(&u[0]);jam_lead_timeline(&u[0],clk(0,T),0,140000);run(6);
    sprintf(s,"a clock wrapping round: %.1f ms",worst(0,20));chk(s,atof(strchr(s,':')+1)<8);
    jam_tempo(&u[0],143000);run(1);chk("a new tempo reaches everybody in a second",u[1].line.mbpm==143000&&u[4].line.mbpm==143000&&spread(0)<8);
    uint32_t b0=jam_beat(&u[3],clk(3,T));double t0=T;jam_take_lead(&u[3]);run(2);double el=(int32_t)(jam_beat(&u[3],clk(3,T))-b0)/65536.0,wn=(T-t0)/60e6*143;
    chk("the lead passes on without a jump",fabs(el-wn)*420<3&&u[0].leader==103&&u[0].state==JAM_LOCKED&&spread(3)<10);
    jam_take_lead(&u[1]);jam_take_lead(&u[2]);run(3);chk("two take it at once: everybody agrees on one",u[0].leader==101&&u[1].leader==101&&u[2].leader==101&&u[3].leader==101);
    b0=jam_beat(&u[4],clk(4,T));t0=T;alive[1]=0;run(8);el=(int32_t)(jam_beat(&u[4],clk(4,T))-b0)/65536.0;wn=(T-t0)/60e6*143;
    sprintf(s,"the leader switched off: the beat goes on (%.1f ms off), U0 carries it",fabs(el-wn)*420);chk(s,fabs(el-wn)*420<10&&u[4].leader==100&&u[2].leader==100&&spread(0)<10);
    alive[1]=1;run(4);chk("it comes back and follows",u[1].leader==100&&u[1].state==JAM_LOCKED);
    /* a sequencer: every tick once, in order, through all that */
    {uint32_t f,n,last=0,cnt=0,bad=0;int go=0;t0=T;jam_ticks(&u[2],clk(2,T),24,&f);last=f;for(i=0;i<20000;i++){run(.003);if(i==7000)jam_take_lead(&u[4]);if(i==12000)jam_tempo(&u[4],150000);n=jam_ticks(&u[2],clk(2,T),24,&f);if(n){if(f!=last+1)bad++;last=f+n-1;cnt+=n;go=1;}}
     sprintf(s,"a drum machine's clock for 60 s, the lead and the tempo changing: %u ticks, %u lost or doubled",cnt,bad);chk(s,go&&!bad&&cnt>3400);}
    {uint32_t us=jam_to_bar(&u[2],clk(2,T));double e=(jam_beat(&u[2],clk(2,T)+us)&0x3FFFF)/65536.0;if(e>2)e-=4;chk("the wait to the next bar lands on it",fabs(e)<.002);}
    {int32_t p;int m;jam_tempo(&u[4],140000);run(1);chk("140 from 143: -2.10 %",!jam_match(&u[2],143000,1000,&p,&m)&&p==-210&&m==1);chk("140 with a 70 track: half time, 0 %",!jam_match(&u[2],70000,1000,&p,&m)&&p==0&&m==2);p=77;chk("140 with a 100 track: out of reach, nothing changed",jam_match(&u[2],100000,1000,&p,&m)==-1&&p==77);}
    for(i=0;i<2000000;i++){uint8_t b[80];int k,n=rand()%80;for(k=0;k<80;k++)b[k]=rand();if(i&1){b[0]='F',b[1]='J',b[2]=1,b[3]="SPQ"[rand()%3];n=64;}jam_recv(&u[2],b,n,rand());if(!(i&63))jam_step(&u[2],rand(),b);}
    chk("two million broken datagrams: nothing breaks",1);
    printf("%d failed, %u bytes a unit\n",fails,(unsigned)sizeof(jam_t));return fails!=0;}
