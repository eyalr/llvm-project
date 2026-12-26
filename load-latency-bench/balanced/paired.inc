#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
int main(int argc, char **argv) {
  assert(argc==4);
  Lib l;
  init(&l,argv[1]);
  Dl_info info;
  assert(dladdr(l.step,&info));
  unsigned char *site=(unsigned char*)info.dli_fbase+strtoul(argv[2],0,10);
  unsigned char bytes[3][5]={{0x43,0x0f,0x18,0x0c,atoi(argv[3])},
                             {0x0f,0x1f,0x44,0,0},{0x0f,0x1f,0x44,0,0}};
  assert(!memcmp(site,bytes[0],5));
  long page=sysconf(_SC_PAGESIZE);
  void *base=(void*)((uintptr_t)site&~(uintptr_t)(page-1));
  assert(site+5<=(unsigned char*)base+page);
  for(int op=0;op<3;op++){
    int permutations[6][3]={{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    for(int r=-2;r<60;r++){
      if(r>=0 && r%6==0){
        for(int i=5;i;i--){
          int j=rand()%(i+1);
          for(int m=0;m<3;m++){
            int t=permutations[i][m]; permutations[i][m]=permutations[j][m]; permutations[j][m]=t;
          }
        }
      }
      int *order=permutations[r<0 ? 0 : r%6];
      long times[3]; uint64_t checks[3];
      for(int i=0;i<3;i++){
        int v=order[i];
        assert(mprotect(base,page,PROT_READ|PROT_WRITE)==0);
        memcpy(site,bytes[v],5);
        assert(mprotect(base,page,PROT_READ|PROT_EXEC)==0);
        bench(&l,op,90001+r);
        long start=tick();
        checks[v]=bench(&l,op,87512+r);
        times[v]=tick()-start;
      }
      assert(checks[0]==checks[1] && checks[1]==checks[2]);
      if(r>=0)printf("%d %d %ld %ld %ld\n",op,r,times[0],times[1],times[2]);
    }
  }
}
