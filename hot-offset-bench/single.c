#define _GNU_SOURCE
#include <stdio.h>
#include <assert.h>
#include <time.h>
#include <dlfcn.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
static char buf[131072],pack[150000],out[150000],js[65536];
typedef struct {
 void *(*parse)(const char *);
 void (*drop)(void *);
 int (*compress)(const char*,char*,int,int);
 int (*dec)(const char*,char*,int,int);
} App;
static long tick(void){
 struct timespec t;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);
 return t.tv_sec*1000000000L+t.tv_nsec;
}
static int test(App *a,int kind,int n,int loops,int nb){
 int sum=0;
 for(int i=0;i<loops;i++){
   if(kind==0){void *j=a->parse(js);assert(j);a->drop(j);sum++;}
   if(kind==1)sum+=a->compress(buf,out,n,sizeof out);
   if(kind==2)sum+=a->dec(pack,out,nb,n);
 }
 return sum;
}
int main(int argc,char **argv){
 assert(argc==5);App a[3];int isjson=atoi(argv[1]);
 assert(fread(buf,1,sizeof buf,stdin)==sizeof buf);
 for(int i=0;i<3;i++){
  void *h=dlopen(argv[i+2],RTLD_NOW);assert(h);
  a[i]=(App){dlsym(h,"cJSON_Parse"),dlsym(h,"cJSON_Delete"),dlsym(h,"LZ4_compress_default"),dlsym(h,"LZ4_decompress_safe")};
 }
 const char *items[]={"{\"a\":true,\"b\":null,\"c\":false}","[0,123,4.567,-11,1e3]","{\"name\":\"file/path.txt\",\"state\":\"active\",\"child\":[1,2,3]}","[\"hello\",\"workspace\",\"layout\",\"profile\"]"};
 for(int t=0;t<4;t++){
  strcpy(js,"[");for(int i=0;i<120;i++){if(i)strcat(js,",");strcat(js,items[t]);}strcat(js,"]");
  int n=(int[]){4096,16384,49152,98304}[t],nb=0;
  if(!isjson){
   nb=a[0].compress(buf,pack,n,sizeof pack);assert(nb>0);
   for(int j=0;j<3;j++){
    assert(a[j].compress(buf,out,n,sizeof out)==nb && !memcmp(pack,out,nb));
    assert(a[j].dec(pack,out,nb,n)==n && !memcmp(buf,out,n));
   }
  }
  for(int k=isjson?0:1;k<=(isjson?0:2);k++){
   int loops=(int[]){6,300000/n,700000/n}[k];
   for(int r=-3;r<33;r++){
    long dt[3];int v[3],order[]={0,1,2};
    for(int i=2;i>0;i--){int j=rand()%(i+1);int tmp=order[i];order[i]=order[j];order[j]=tmp;}
    for(int i=0;i<3;i++){
     int j=order[i];long s=tick();v[j]=test(a+j,k,n,loops,nb);dt[j]=tick()-s;
    }
    assert(v[0]==v[1] && v[1]==v[2]);
    if(r>=0)printf("%d %d %ld %ld %ld\n",t,k,dt[0],dt[1],dt[2]);
   }
  }
 }
}
