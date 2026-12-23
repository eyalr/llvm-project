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
  nb=libs->compress((char*)buf,(char*)packed,65536,sizeof packed);
  for(int i=0;i<28;i++) sink=bench(libs,i,7,i==27?2048:20);
  return 0;
}
