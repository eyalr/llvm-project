#define _GNU_SOURCE
#define main benchmark_main
#define NBYTES 4032
#include "training.h"
#undef main
#include <signal.h>
#include <ucontext.h>

static volatile sig_atomic_t hits[1<<21];
static uintptr_t base;
static void sample(int sig,siginfo_t *info,void *arg){
  uintptr_t pc=((ucontext_t*)arg)->uc_mcontext.gregs[REG_RIP]-base;
  if(pc < sizeof(hits)/sizeof(hits[0])) hits[pc]++;
}
int main(int argc,char **argv) {
  assert(argc==2);
  assert(fread(buf,1,sizeof buf,stdin)==sizeof buf);
  strcpy(js,"[");
  for(int k=0;k<35;k++)sprintf(js+strlen(js),"%s{\"train\":%d,\"tag\":\"abc%d\",\"active\":false,\"data\":[6,7]}",k?",":"",k,k%9);
  strcat(js,"]");
  init(libs,argv[1]);
  Dl_info di;
  assert(dladdr((void*)libs->k[0],&di));
  base=(uintptr_t)di.dli_fbase;
  nb=libs->compress((char*)buf,(char*)packed,65536,sizeof packed);
  assert(nb>0);
  struct sigaction sa={.sa_sigaction=sample,.sa_flags=SA_SIGINFO|SA_RESTART};
  assert(!sigaction(SIGPROF,&sa,NULL));
  timer_t tid;
  struct sigevent ev={.sigev_notify=SIGEV_SIGNAL,.sigev_signo=SIGPROF};
  assert(!timer_create(CLOCK_MONOTONIC,&ev,&tid));
  for(int i=0;i<28;i++) {
    struct itimerspec t={{0,71293},{0,71293}};
    assert(!timer_settime(tid,0,&t,NULL));
    long stop=tick()+(i<20?180000000:750000000);
    for(int r=0;tick()<stop;r++) sink=bench(libs,i,r,8);
    assert(!timer_settime(tid,0,&(struct itimerspec){0},NULL));
    for(int j=0;j<(1<<21);j++)
      if(hits[j]) {printf("%s %x %d\n",names[i],j,hits[j]);hits[j]=0;}
  }
}
