/* The game hands XAudio2 MS-ADPCM buffers and refills its music from OnBufferEnd. Buffers are decoded to PCM as
   they are submitted (the game may reuse its memory), and OnBufferEnd is reported a little before a buffer runs
   out, so the next chunk is queued in time even though the game's threads take turns. */
#include "audio.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NV 1024
#define NQ 64
#define EARLY 0.5            /* seconds before the end of a buffer at which its end is reported */
typedef struct {int16_t*pcm; uint32_t frames,begin,end,loop_begin,loop_end,loops,context; int told;} Chunk;
typedef struct {int used,playing,tag,ch,rate,align,bits; float vol,ratio,m[2][2],gl,gr; int fresh;
  uint32_t cb; Chunk q[NQ]; int head,count; double pos; uint64_t played;
  uint32_t done[NQ]; int ndone;
  uint8_t rest[2048]; int nrest;} Voice;            /* start of an ADPCM block cut off at the end of a buffer */
static Voice V[NV]; static int top; static float master=1.0f;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;

static int clamp16(int v){return v<-32768?-32768:v>32767?32767:v;}
static uint32_t decode_adpcm(const uint8_t*in,uint32_t bytes,int ch,int align,int16_t*out){
  static const int adapt[16]={230,230,230,230,307,409,512,614,768,614,512,409,307,230,230,230};
  static const int c1[7]={256,512,0,192,240,460,392},c2[7]={0,-256,0,64,0,-208,-232};
  uint32_t n=0;
  for(uint32_t at=0;at<bytes;at+=align){
    const uint8_t*p=in+at;uint32_t len=bytes-at<(uint32_t)align?bytes-at:(uint32_t)align;
    if(len<7u*ch)break;
    int k1[2],k2[2],delta[2],s1[2],s2[2];
    for(int c=0;c<ch;c++){int k=p[c]>6?6:p[c];k1[c]=c1[k];k2[c]=c2[k];}
    p+=ch;
    for(int c=0;c<ch;c++,p+=2)delta[c]=(int16_t)(p[0]|p[1]<<8);
    for(int c=0;c<ch;c++,p+=2)s1[c]=(int16_t)(p[0]|p[1]<<8);
    for(int c=0;c<ch;c++,p+=2)s2[c]=(int16_t)(p[0]|p[1]<<8);
    for(int c=0;c<ch;c++)out[n*ch+c]=s2[c];
    n++;for(int c=0;c<ch;c++)out[n*ch+c]=s1[c];
    n++;
    uint32_t nib=(len-7u*ch)*2;int c=0;
    for(uint32_t i=0;i<nib;i++){
      int v=i&1?p[i>>1]&15:p[i>>1]>>4;
      int s=clamp16((s1[c]*k1[c]+s2[c]*k2[c])/256+(v&8?v-16:v)*delta[c]);
      s2[c]=s1[c];s1[c]=s;
      delta[c]=(adapt[v]*delta[c])>>8;if(delta[c]<16)delta[c]=16;else if(delta[c]>0x200000)delta[c]=0x200000;
      out[n*ch+c]=s;
      if(++c==ch){c=0;n++;}}}
  return n;}

static Voice*get(int v){return v>=0&&v<NV&&V[v].used?&V[v]:0;}
static void drop_all(Voice*s){for(int i=0;i<s->count;i++)free(s->q[(s->head+i)%NQ].pcm);s->count=0;s->head=0;s->pos=0;s->nrest=0;}

int au_voice_new(int tag,int channels,int rate,int block_align,int bits,uint32_t cb){
  if((tag!=1&&tag!=2)||channels<1||channels>2||rate<1000||(tag==2&&(block_align<7*channels||block_align>2048))){
    fprintf(stderr,"audio: unsupported format tag %d, %d channels, %d Hz\n",tag,channels,rate);return -1;}
  pthread_mutex_lock(&lock);int i=0;while(i<NV&&V[i].used)i++;
  if(i<NV){Voice*s=&V[i];memset(s,0,sizeof *s);s->used=1;s->tag=tag;s->ch=channels;s->rate=rate;s->align=block_align;s->bits=bits;s->cb=cb;
    s->vol=s->ratio=1.0f;s->fresh=1;s->m[0][0]=1;s->m[1][channels-1]=1;if(i>=top)top=i+1;}
  else i=-1;
  pthread_mutex_unlock(&lock);return i;}
void au_voice_free(int v){pthread_mutex_lock(&lock);Voice*s=get(v);if(s){drop_all(s);s->used=0;s->ndone=0;}pthread_mutex_unlock(&lock);}

void au_submit(int v,const AuBuffer*b){
  pthread_mutex_lock(&lock);Voice*s=get(v);
  if(!s||s->count>=NQ||!b->bytes||b->bytes>(64u<<20)){pthread_mutex_unlock(&lock);return;}
  int tag=s->tag,ch=s->ch,align=s->align,bits=s->bits;
  /* music arrives in 100 KB pieces that split blocks: join each cut block with the next piece */
  const uint8_t*data=b->data;uint32_t bytes=b->bytes;uint8_t*joined=0;
  if(tag==2){if(s->nrest){joined=malloc((size_t)s->nrest+bytes);if(joined){memcpy(joined,s->rest,s->nrest);memcpy(joined+s->nrest,data,bytes);data=joined;bytes+=s->nrest;}}
    uint32_t cut=bytes%align;s->nrest=cut;memcpy(s->rest,data+bytes-cut,cut);bytes-=cut;}
  pthread_mutex_unlock(&lock);
  /* decode outside the lock so the sound thread is never kept waiting */
  Chunk c;memset(&c,0,sizeof c);
  if(tag==2){size_t per=(size_t)(align-7*ch)*2/ch+2;c.pcm=malloc((bytes/align+1)*per*ch*2);if(!c.pcm){free(joined);return;}c.frames=decode_adpcm(data,bytes,ch,align,c.pcm);}
  else{c.frames=b->bytes/(ch*(bits==8?1:2));c.pcm=malloc((size_t)c.frames*ch*2+2);if(!c.pcm)return;
    if(bits==8)for(uint32_t i=0;i<c.frames*ch;i++)c.pcm[i]=(b->data[i]-128)<<8;else memcpy(c.pcm,b->data,(size_t)c.frames*ch*2);}
  c.begin=b->play_begin<c.frames?b->play_begin:0;
  c.end=b->play_length&&b->play_length<=c.frames-c.begin?c.begin+b->play_length:c.frames;
  c.loops=b->loop_count;c.loop_begin=b->loop_begin<c.end?b->loop_begin:0;
  c.loop_end=b->loop_length&&b->loop_length<=c.end-c.loop_begin?c.loop_begin+b->loop_length:c.end;
  c.context=b->context;free(joined);
  pthread_mutex_lock(&lock);s=get(v);
  if(s&&s->count<NQ&&c.end>c.begin){if(!s->count)s->pos=c.begin;s->q[(s->head+s->count)%NQ]=c;s->count++;}else free(c.pcm);
  pthread_mutex_unlock(&lock);}

#define WITH(v,code) do{pthread_mutex_lock(&lock);Voice*s=get(v);if(s){code;}pthread_mutex_unlock(&lock);}while(0)
void au_start(int v){WITH(v,s->playing=1);}
void au_stop(int v){WITH(v,s->playing=0);}
void au_flush(int v){WITH(v,drop_all(s));}
void au_exit_loop(int v){WITH(v,if(s->count)s->q[s->head].loops=0);}
void au_volume(int v,float x){WITH(v,s->vol=x>=0&&x<16?x:s->vol);}
void au_master_volume(float x){if(x>=0&&x<16)master=x;}
void au_ratio(int v,float x){WITH(v,s->ratio=x>0.001f&&x<16?x:s->ratio);}
void au_rate(int v,int r){WITH(v,s->rate=r>=1000?r:s->rate);}
void au_matrix(int v,int src,int dst,const float*m){
  WITH(v,if(src==s->ch&&dst>=2){for(int o=0;o<2;o++){s->m[o][0]=m[o*src];s->m[o][1]=src>1?m[o*src+1]:0;}});}
unsigned au_queued(int v){unsigned n=0;WITH(v,n=s->count);return n;}
uint64_t au_played(int v){uint64_t n=0;WITH(v,n=s->played);return n;}

static void mix(int16_t*out,int frames){
  static float acc[2*1024];
  while(frames>0){int n=frames>1024?1024:frames;memset(acc,0,sizeof(float)*2*n);
    for(int i=0;i<top;i++){Voice*s=&V[i];if(!s->used||!s->playing||!s->count)continue;
      double step=(double)s->rate*s->ratio/AU_RATE;
      float tl=s->vol*master,tr=tl;if(s->fresh){s->gl=tl;s->gr=tr;s->fresh=0;}
      float gl=s->gl,gr=s->gr,dl=(tl-gl)/n,dr=(tr-gr)/n;
      for(int k=0;k<n&&s->count;k++){
        Chunk*c=&s->q[s->head];uint32_t end=c->loops?c->loop_end:c->end,a=(uint32_t)s->pos,b=a+1<end?a+1:(c->loops?c->loop_begin:a);
        float f=(float)(s->pos-a),x[2];
        for(int ch=0;ch<s->ch;ch++)x[ch]=c->pcm[a*s->ch+ch]+(c->pcm[b*s->ch+ch]-c->pcm[a*s->ch+ch])*f;
        if(s->ch==1)x[1]=0;
        acc[2*k]+=(x[0]*s->m[0][0]+x[1]*s->m[0][1])*gl;
        acc[2*k+1]+=(x[0]*s->m[1][0]+x[1]*s->m[1][1])*gr;
        gl+=dl;gr+=dr;
        s->pos+=step;s->played+=(uint64_t)(s->pos)-a;
        if(s->pos>=end){
          if(c->loops){s->pos=c->loop_begin+(s->pos-end);if(s->pos>=end)s->pos=c->loop_begin;if(c->loops!=255)c->loops--;}
          else{double over=s->pos-end;if(!c->told&&s->ndone<NQ)s->done[s->ndone++]=c->context;
            free(c->pcm);s->head=(s->head+1)%NQ;s->count--;s->pos=s->count?s->q[s->head].begin+over:0;}}}
      s->gl=tl;s->gr=tr;}
    for(int k=0;k<2*n;k++)out[k]=clamp16((int)acc[k]);
    out+=2*n;frames-=n;}}

/* the next buffer end the game should hear about: one already passed, or one less than EARLY seconds away */
static int find(uint32_t*cb,uint32_t*ctx,int take){
  for(int i=0;i<top;i++){Voice*s=&V[i];if(!s->used||!s->cb)continue;
    if(s->ndone){if(take){*cb=s->cb;*ctx=s->done[0];memmove(s->done,s->done+1,4*--s->ndone);}return 1;}
    if(!s->playing)continue;
    double left=0;
    for(int k=0;k<s->count;k++){Chunk*c=&s->q[(s->head+k)%NQ];
      if(c->loops==255)break;
      left+=(c->end-(k?c->begin:s->pos))/((double)s->rate*s->ratio);
      if(left>=EARLY)break;
      if(!c->told&&(c->end-c->begin)>=(uint32_t)(1.5*s->rate*s->ratio)){if(take){c->told=1;*cb=s->cb;*ctx=c->context;}return 1;}}}
  return 0;}
static void device_check(void);
int au_pending(void){device_check();pthread_mutex_lock(&lock);uint32_t a,b;int r=find(&a,&b,0);pthread_mutex_unlock(&lock);return r;}
int au_take(uint32_t*cb,uint32_t*ctx){pthread_mutex_lock(&lock);int r=find(cb,ctx,1);pthread_mutex_unlock(&lock);return r;}

#ifdef __ANDROID__
#include <aaudio/AAudio.h>
static AAudioStream*stream; static volatile int lost,paused;
static aaudio_data_callback_result_t feed(AAudioStream*st,void*user,void*data,int32_t frames){
  (void)st;(void)user;pthread_mutex_lock(&lock);mix(data,frames);pthread_mutex_unlock(&lock);return AAUDIO_CALLBACK_RESULT_CONTINUE;}
static void on_error(AAudioStream*st,void*user,aaudio_result_t e){(void)st;(void)user;(void)e;lost=1;}
static void open_stream(void){
  AAudioStreamBuilder*b;if(AAudio_createStreamBuilder(&b)!=AAUDIO_OK)return;
  AAudioStreamBuilder_setFormat(b,AAUDIO_FORMAT_PCM_I16);AAudioStreamBuilder_setChannelCount(b,2);
  AAudioStreamBuilder_setSampleRate(b,AU_RATE);AAudioStreamBuilder_setPerformanceMode(b,AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
  AAudioStreamBuilder_setUsage(b,AAUDIO_USAGE_GAME);
  AAudioStreamBuilder_setDataCallback(b,feed,0);AAudioStreamBuilder_setErrorCallback(b,on_error,0);
  aaudio_result_t r=AAudioStreamBuilder_openStream(b,&stream);AAudioStreamBuilder_delete(b);
  if(r!=AAUDIO_OK){fprintf(stderr,"audio: cannot open output (%s)\n",AAudio_convertResultToText(r));stream=0;return;}
  /* two bursts of headroom: the lowest setting crackles on many phones */
  AAudioStream_setBufferSizeInFrames(stream,AAudioStream_getFramesPerBurst(stream)*3);
  if(!paused)AAudioStream_requestStart(stream);
  fprintf(stderr,"audio: output at %d Hz\n",AAudioStream_getSampleRate(stream));}
static pthread_mutex_t devlock=PTHREAD_MUTEX_INITIALIZER;
void au_open(void){pthread_mutex_lock(&devlock);if(!stream)open_stream();pthread_mutex_unlock(&devlock);}
/* plugging in or removing headphones disconnects the stream: open a new one */
static void device_check(void){if(!lost)return;pthread_mutex_lock(&devlock);lost=0;if(stream){AAudioStream_close(stream);stream=0;}open_stream();pthread_mutex_unlock(&devlock);}
void au_pause(int p){pthread_mutex_lock(&devlock);paused=p;if(stream){if(p)AAudioStream_requestPause(stream);else AAudioStream_requestStart(stream);}pthread_mutex_unlock(&devlock);}
void au_frame(void){}
#else
static FILE*dump;
void au_open(void){const char*p=getenv("AUDIODUMP");if(p&&!dump)dump=fopen(p,"wb");}
static void device_check(void){}
void au_pause(int p){(void)p;}
void au_frame(void){static int16_t b[2*800];pthread_mutex_lock(&lock);mix(b,AU_RATE/60);pthread_mutex_unlock(&lock);if(dump){fwrite(b,4,AU_RATE/60,dump);fflush(dump);}}
#endif
