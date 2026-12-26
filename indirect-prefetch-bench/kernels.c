#include <stdint.h>
#include <stddef.h>
#include <immintrin.h>
typedef unsigned char B;
typedef uint64_t U;
#define FN(name) U name(const B *p,B *out,size_t n)
#define LOOP _Pragma("clang loop unroll(disable) vectorize(disable)") for(size_t i=0;i<n;i++)
FN(sum){U s=0;LOOP s+=p[i];return s;}
FN(matches){U s=0;LOOP s+=p[i]==10;return s;}
FN(ascii){U s=0;LOOP s|=p[i];return s;}
FN(delims){U s=0;LOOP s+=p[i]==10||p[i]==44;return s;}
FN(digits){U s=0;LOOP s+=(unsigned)(p[i]-48)<10;return s;}
FN(rolling){U s=0;LOOP s=s*33+p[i];return s;}
FN(maxbyte){B s=0;LOOP s=s<p[i]?p[i]:s;return s;}
FN(arrayadd){LOOP out[i]=p[i]+1;return out[n-1];}
FN(histo){unsigned t[256]={};LOOP t[p[i]]++;return t[10]+t[42];}
FN(auto_count){U s=0;for(size_t i=0;i<n;i++)s+=p[i]==10;return s;}
FN(auto_sum){U s=0;for(size_t i=0;i<n;i++)s+=p[i];return s;}
FN(auto_xor){for(size_t i=0;i<n;i++)out[i]=p[i]^42;return out[n-1];}
#define LOAD(k) _mm256_loadu_si256((const __m256i*)(p+i+(k)))
#define VLOOP(step) _Pragma("clang loop unroll(disable)") for(size_t i=0;i<n;i+=step)
#define VEC(name,op) FN(name){__m256i a={},b={};VLOOP(64){a=op(a,LOAD(0));b=op(b,LOAD(32));}return __builtin_reduce_add((__v4du)_mm256_xor_si256(a,b));}
VEC(xor64,_mm256_xor_si256)
VEC(add64,_mm256_add_epi64)
VEC(max64,_mm256_max_epu8)
FN(sum32){__m256i a={};VLOOP(32)a=_mm256_add_epi64(a,_mm256_sad_epu8(LOAD(0),_mm256_setzero_si256()));return __builtin_reduce_add((__v4du)a);}
FN(count64){__m256i a={},b={},x=_mm256_set1_epi8(10);VLOOP(64){a=_mm256_sub_epi8(a,_mm256_cmpeq_epi8(x,LOAD(0)));b=_mm256_sub_epi8(b,_mm256_cmpeq_epi8(x,LOAD(32)));}return __builtin_reduce_add((__v4du)_mm256_add_epi64(_mm256_sad_epu8(a,_mm256_setzero_si256()),_mm256_sad_epu8(b,_mm256_setzero_si256())));}
FN(findbits){U s=0;VLOOP(32)s+=__builtin_popcount(_mm256_movemask_epi8(LOAD(0)));return s;}
FN(copy64){VLOOP(64){__m256i a=LOAD(0),b=LOAD(32);_mm256_storeu_si256((__m256i*)(out+i),a);_mm256_storeu_si256((__m256i*)(out+i+32),b);}return out[n-1];}
FN(crc){U s=0;VLOOP(8){U v;__builtin_memcpy(&v,p+i,8);s=_mm_crc32_u64(s,v);}return s;}
