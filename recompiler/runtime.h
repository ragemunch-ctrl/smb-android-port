/* Runtime for statically recompiled x86 code. Guest memory is a flat 4 GB window at MEM. */
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
typedef struct { uint32_t r[8]; double st[8]; int top; uint16_t fcw, fsw; uint32_t df, fs_base, mxcsr, eflags; uint8_t cf, zf, sf, of, pf; } CPU;
/* flags can carry across calls in hand-written runtime code, so sync them at every boundary */
#define FL_OUT (c->cf=cf,c->zf=zf,c->sf=sf,c->of=of,c->pf=pf)
#define FL_IN  (cf=c->cf,zf=c->zf,sf=c->sf,of=c->of,pf=c->pf)
extern uint8_t *MEM;
void rc_dispatch(CPU *c, uint32_t target);
void rc_trap(CPU *c, uint32_t at, const char *why);
#define R32(i) (c->r[i])
#define R16(i) ((uint16_t)c->r[i])
#define R8L(i) ((uint8_t)c->r[i])
#define R8H(i) ((uint8_t)(c->r[i]>>8))
#define W16(i,v) (c->r[i]=(c->r[i]&0xffff0000u)|(uint16_t)(v))
#define W8L(i,v) (c->r[i]=(c->r[i]&0xffffff00u)|(uint8_t)(v))
#define W8H(i,v) (c->r[i]=(c->r[i]&0xffff00ffu)|((uint32_t)(uint8_t)(v)<<8))
#define LD(n,t) static inline t rd##n(uint32_t a){t v;memcpy(&v,MEM+a,sizeof v);return v;} \
                static inline void wr##n(uint32_t a,t v){memcpy(MEM+a,&v,sizeof v);}
LD(8,uint8_t) LD(16,uint16_t) LD(32,uint32_t) LD(64,uint64_t) LD(f32,float) LD(f64,double)
static inline void push32(CPU *c,uint32_t v){c->r[4]-=4;wr32(c->r[4],v);}
static inline uint32_t pop32(CPU *c){uint32_t v=rd32(c->r[4]);c->r[4]+=4;return v;}
static inline int parity(uint32_t v){return !__builtin_parity(v&0xff);}
/* x87 */
#define ST(i) (c->st[(c->top+(i))&7])
static inline void fpush(CPU *c,double v){c->top=(c->top-1)&7;ST(0)=v;}
static inline void fpop(CPU *c){c->top=(c->top+1)&7;}
/* precision control 0 = 24-bit, which Direct3D 9 selects by default */
static inline double PR(CPU *c,double v){if(c->fcw&0x300)return v; uint64_t u;memcpy(&u,&v,8);
  if((u&0x7ff0000000000000ull)==0x7ff0000000000000ull)return v; uint64_t rem=u&0x1fffffffull; u&=~0x1fffffffull;
  if(rem>0x10000000ull||(rem==0x10000000ull&&((u>>29)&1)))u+=0x20000000ull; memcpy(&v,&u,8); return v;}
static inline double frnd(CPU *c,double v){switch((c->fcw>>10)&3){case 0:return nearbyint(v);case 1:return floor(v);case 2:return ceil(v);default:return trunc(v);}}
static inline uint32_t fi32(double v){return (v>=-2147483648.0&&v<2147483648.0)?(uint32_t)(int32_t)v:0x80000000u;}
static inline uint16_t fi16(double v){return (v>=-32768.0&&v<32768.0)?(uint16_t)(int16_t)v:0x8000u;}
static inline uint64_t fi64(double v){return (v>=-9223372036854775808.0&&v<9223372036854775808.0)?(uint64_t)(int64_t)v:0x8000000000000000ull;}
static inline void fcmp_sw(CPU *c,double a,double b){c->fsw&=~0x4700;
  if(isnan(a)||isnan(b))c->fsw|=0x4500;else if(a<b)c->fsw|=0x0100;else if(a==b)c->fsw|=0x4000;}
static inline uint16_t fstsw(CPU *c){return (c->fsw&~0x3800)|(c->top<<11);}
static inline double rdf80(uint32_t a){uint64_t m=rd64(a);uint16_t e=rd16(a+8);double s=e&0x8000?-1.0:1.0;e&=0x7fff;
  if(e==0x7fff)return (m<<1)?NAN:s*INFINITY; if(!m)return s*0.0; return s*ldexp((double)m,(int)e-16383-63);}
static inline void wrf80(uint32_t a,double v){uint16_t se=signbit(v)?0x8000:0;uint64_t m=0;int x;
  if(isnan(v)){se|=0x7fff;m=0xc000000000000000ull;}else if(isinf(v)){se|=0x7fff;m=0x8000000000000000ull;}
  else if(v!=0){double f=frexp(fabs(v),&x);m=(uint64_t)ldexp(f,64);se|=(uint16_t)(x-1+16383);}
  wr64(a,m);wr16(a+8,se);}
extern uint32_t rc_features;
static inline void rc_cpuid(CPU *c){uint32_t q=c->r[0];
  if(q==0){c->r[0]=2;c->r[3]=0x756e6547u;c->r[1]=0x6c65746eu;c->r[2]=0x49656e69u;}
  else if(q==1){c->r[0]=0x652;c->r[3]=0x800;c->r[1]=0x80000000u;c->r[2]=rc_features;}
  else {c->r[0]=1;c->r[3]=0;c->r[1]=0;c->r[2]=0x2c307d;}}
static inline void fxam_sw(CPU *c,double v){c->fsw&=~0x4700; if(signbit(v))c->fsw|=0x200;
  switch(fpclassify(v)){case FP_NAN:c->fsw|=0x100;break;case FP_INFINITE:c->fsw|=0x500;break;case FP_ZERO:c->fsw|=0x4000;break;
  case FP_SUBNORMAL:c->fsw|=0x4400;break;default:c->fsw|=0x400;}}
