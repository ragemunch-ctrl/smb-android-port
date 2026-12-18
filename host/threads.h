/* Guest threads run one at a time and switch only when they wait (matches how the translation treats lock prefixes). */
#include <pthread.h>
#define MAXT 64   /* guest stacks: 0x10000000 + n*4 MB, below the heap */
typedef struct {CPU cpu; uint32_t tls[1100]; int state; uint32_t start,param,handle,suspend;
  int why; uint32_t n,list,one; int all; uint64_t until;} Thread;   /* why: 0 runnable, 1 objects, 2 sleeping, 3 critical section, 4 audio callbacks */
static Thread T[MAXT]; static int cur, nthreads=1;
typedef struct {uint32_t h; int signaled, manual;} Event; static Event EV[512]; static int nev;
/* one host thread per guest thread; only the holder of the baton (cur) runs */
static pthread_mutex_t baton=PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t turn=PTHREAD_COND_INITIALIZER;
static Event*ev(uint32_t h){for(int i=0;i<nev;i++)if(EV[i].h==h)return &EV[i];return 0;}
static int peek(uint32_t h){Event*e=ev(h);if(e)return e->signaled;for(int n=1;n<nthreads;n++)if(T[n].handle==h)return T[n].state==2;return 1;}
static int can_run(int n){Thread*t=&T[n];if(n&&t->state!=1)return 0;if(t->suspend)return 0;
  if(t->why==1){if(now_ns()>=t->until)return 1;if(!t->list)return peek(t->one);
    uint32_t i=0;if(t->all){while(i<t->n&&peek(rd32(t->list+4*i)))i++;return i==t->n;}for(;i<t->n;i++)if(peek(rd32(t->list+4*i)))return 1;return 0;}
  if(t->why==2)return now_ns()>=t->until;
  if(t->why==4)return au_pending();
  if(t->why==3){uint32_t o=rd32(t->one+8);return !o||o==(uint32_t)n+1;}
  return 1;}
/* round robin over threads that can make progress; the current one comes last */
static int next_thread(int me){for(int k=1;k<=nthreads;k++){int n=(me+k)%nthreads;if(can_run(n))return n;}return -1;}
static void wait_turn(int me){while(cur!=me)pthread_cond_wait(&turn,&baton);G=&T[me].cpu;}
static void switch_to(int n){int me=cur;if(n==me)return;gfx_release();cur=n;pthread_cond_broadcast(&turn);wait_turn(me);}
/* give up the baton until this thread's wait condition (T[cur].why) is met */
static void block(void){int me=cur;for(;;){int n=next_thread(me);if(n==me)break;if(n<0){usleep(200);continue;}switch_to(n);if(can_run(me))break;}T[me].why=0;}
static void yield(void){int n=next_thread(cur);if(n>=0)switch_to(n);}
/* host code that wants to idle (frame pacing) lets the other guest threads work meanwhile */
void guest_sleep_until(uint64_t ns){T[cur].why=2;T[cur].until=ns;block();}
/* XAudio2 calls the game back on a thread of its own; this guest thread stands in for it */
#define AUDIO_THREAD 1u
static void audio_run(int me){CPU*c=&T[me].cpu;uint32_t top=c->r[4],cb,ctx;
  for(;;){for(int k=0;k<16&&au_take(&cb,&ctx);k++){c->r[4]=top;push32(c,ctx);push32(c,cb);push32(c,0x0fff0000u);rc_dispatch(c,rd32(rd32(cb)+16));} /* OnBufferEnd */
    T[me].why=4;block();}}
static void*tstart(void*arg){int me=(int)(intptr_t)arg;pthread_mutex_lock(&baton);wait_turn(me);
  Thread*t=&T[me];CPU*c=&t->cpu;if(t->start==AUDIO_THREAD)audio_run(me);push32(c,t->param);push32(c,0x0fff0000u);rc_dispatch(c,t->start);t->state=2;fprintf(stderr,"thread %d finished\n",me);
  int n;while((n=next_thread(me))<0){int live=0;for(int k=0;k<nthreads;k++)if(k!=me&&(!k||T[k].state==1)&&!T[k].suspend)live=1;if(!live)exit(0);usleep(200);}gfx_release();cur=n;pthread_cond_broadcast(&turn);pthread_mutex_unlock(&baton);return 0;}
static void new_cpu(CPU*c,int n){uint32_t base=0x10000000u+n*0x400000u,teb=base+0x300000u;memset(c,0,sizeof *c);c->r[4]=base+0x1ff000u;c->fcw=0x27f;c->mxcsr=0x1f80;c->fs_base=teb;
  wr32(teb,0xffffffff);wr32(teb+4,base+0x200000u);wr32(teb+8,base);wr32(teb+0x18,teb);wr32(teb+0x30,teb+0x1000);}
F(CreateThread){static uint32_t made;int n=1;while(n<nthreads&&T[n].state!=2)n++;if(n>=MAXT){fprintf(stderr,"STOP: too many guest threads\n");return 0;}if(n==nthreads)nthreads++;Thread*t=&T[n];memset(t,0,sizeof *t);new_cpu(&t->cpu,n);t->start=A(2);t->param=A(3);t->suspend=(A(4)&4)?1:0;t->state=1;t->handle=0x6000+4*++made;
  pthread_attr_t at;pthread_attr_init(&at);pthread_attr_setstacksize(&at,8<<20);pthread_attr_setdetachstate(&at,PTHREAD_CREATE_DETACHED);
  pthread_t pt;if(pthread_create(&pt,&at,tstart,(void*)(intptr_t)n)){fprintf(stderr,"STOP: cannot create host thread\n");exit(2);}if(A(5))wr32(A(5),n+1);fprintf(stderr,"thread %d created, entry %x\n",n,t->start);return t->handle;}
static void audio_thread_start(void){static int made;if(made)return;int n=nthreads;if(n>=MAXT)return;made=1;nthreads++;Thread*t=&T[n];memset(t,0,sizeof *t);new_cpu(&t->cpu,n);t->start=AUDIO_THREAD;t->state=1;t->why=4;t->handle=0x5ff0;
  pthread_attr_t at;pthread_attr_init(&at);pthread_attr_setstacksize(&at,8<<20);pthread_attr_setdetachstate(&at,PTHREAD_CREATE_DETACHED);pthread_t pt;
  if(pthread_create(&pt,&at,tstart,(void*)(intptr_t)n)){fprintf(stderr,"audio: cannot create the callback thread\n");t->state=2;}}
F(ResumeThread){for(int n=1;n<nthreads;n++)if(T[n].handle==A(0)){uint32_t o=T[n].suspend;if(T[n].suspend)T[n].suspend--;return o;}return 0;}
F(SuspendThread){for(int n=1;n<nthreads;n++)if(T[n].handle==A(0)){uint32_t o=T[n].suspend++;if(n==cur)block();return o;}return 0;}
RET(SetThreadPriority,1)
F(CreateEventA){if(nev>=512)return 0;Event*e=&EV[nev];e->h=0x8000+4*nev++;e->manual=A(1);e->signaled=A(2);return e->h;}
F(SetEvent){Event*e=ev(A(0));if(e)e->signaled=1;return 1;}
F(ResetEvent){Event*e=ev(A(0));if(e)e->signaled=0;return 1;}
static int ready(uint32_t h){Event*e=ev(h);if(e){if(!e->signaled)return 0;if(!e->manual)e->signaled=0;return 1;}return peek(h);}
static uint32_t waitfor(uint32_t n,uint32_t list,uint32_t one,int all,uint32_t ms){uint64_t end=ms==0xffffffff?~0ull:now_ns()+(uint64_t)ms*1000000;
  for(int tries=0;;tries++){if(!list){if(ready(one))return 0;}else if(all){uint32_t i=0;while(i<n&&peek(rd32(list+4*i)))i++;if(i==n){for(i=0;i<n;i++)ready(rd32(list+4*i));return 0;}}else for(uint32_t i=0;i<n;i++)if(ready(rd32(list+4*i)))return i;
    if(ms!=0xffffffff&&now_ns()>=end){if(!tries)yield();return 258;}
    Thread*t=&T[cur];t->why=1;t->n=n;t->list=list;t->one=one;t->all=all;t->until=end;block();}}
F(WaitForSingleObject){return waitfor(1,0,A(0),0,A(1));}
F(WaitForMultipleObjects){return waitfor(A(0),A(1),0,A(2),A(3));}
F(Sleep){if(!A(0))yield();else guest_sleep_until(now_ns()+(uint64_t)A(0)*1000000);return 0;}
/* CRITICAL_SECTION: +4 recursion count, +8 owner */
F(EnterCriticalSection){uint32_t p=A(0);while(rd32(p+8)&&rd32(p+8)!=(uint32_t)cur+1){T[cur].why=3;T[cur].one=p;block();}wr32(p+8,cur+1);wr32(p+4,rd32(p+4)+1);return 0;}
F(TryEnterCriticalSection){uint32_t p=A(0);if(rd32(p+8)&&rd32(p+8)!=(uint32_t)cur+1){yield();if(rd32(p+8))return 0;}wr32(p+8,cur+1);wr32(p+4,rd32(p+4)+1);return 1;}
/* hand a released section to a waiter at once, or a thread that re-enters without yielding would starve it */
F(LeaveCriticalSection){uint32_t p=A(0),n=rd32(p+4);if(n){wr32(p+4,n-1);if(n==1){wr32(p+8,0);for(int k=1;k<nthreads;k++){int w=(cur+k)%nthreads;if(T[w].why==3&&T[w].one==p&&can_run(w)){switch_to(w);break;}}}}return 0;}
F(InitializeCriticalSection){memset(MEM+A(0),0,24);return 0;}
F(InitializeCriticalSectionAndSpinCount){memset(MEM+A(0),0,24);return 1;}
F(GetCurrentThreadId){return cur+1;}
F(TlsAlloc){return ntls++;} RET(TlsFree,1)
F(TlsGetValue){lasterr=0;return T[cur].tls[A(0)%1100];}
F(TlsSetValue){T[cur].tls[A(0)%1100]=A(1);return 1;}
/* ---- remaining KERNEL32 */
static uint64_t ftime(time_t t){return (uint64_t)t*10000000ull+116444736000000000ull;}
F(GetFileTime){FILE*f=fh(A(0));if(!f)return 0;struct stat s;fstat(fileno(f),&s);uint64_t v=ftime(s.st_mtime);for(int i=1;i<4;i++)if(A(i))wr64(A(i),v);return 1;}
F(FileTimeToLocalFileTime){wr64(A(1),rd64(A(0)));return 1;}
F(FileTimeToSystemTime){time_t t=(rd64(A(0))-116444736000000000ull)/10000000ull;struct tm m;gmtime_r(&t,&m);uint16_t v[8]={m.tm_year+1900,m.tm_mon+1,m.tm_wday,m.tm_mday,m.tm_hour,m.tm_min,m.tm_sec,0};memcpy(MEM+A(1),v,16);return 1;}
F(DeleteFileA){char h[1024];hostpath(S(A(0)),h);return !unlink(h);}
F(GetFileInformationByHandle){FILE*f=fh(A(0));if(!f)return 0;struct stat s;fstat(fileno(f),&s);memset(MEM+A(1),0,52);wr32(A(1),0x80);wr32(A(1)+36,s.st_size);return 1;}
RET(GetDriveTypeA,3) RET(GetDateFormatA,0) RET(GetTimeFormatA,0) RET(OpenEventA,0) RET(OpenFileMappingA,0) RET(MapViewOfFile,0) RET(UnmapViewOfFile,1) RET(PeekNamedPipe,0) RET(SetNamedPipeHandleState,0) RET(WaitNamedPipeA,0) RET(DuplicateHandle,0)
F(RaiseException){fprintf(stderr,"STOP: the game raised exception %08x (needs exception support)\n",A(0));backtrace_guest(c);exit(6);}
F(TerminateProcess){fprintf(stderr,"game called TerminateProcess\n");backtrace_guest(c);exit(0);}
F(FatalAppExitA){fprintf(stderr,"fatal: %s\n",S(A(1)));exit(1);}
RET(RtlUnwind,0) RET(WriteConsoleA,1) RET(WriteConsoleW,1)
RET(SteamAPI_RegisterCallResult,0) RET(SteamAPI_UnregisterCallResult,0) RET(SteamAPI_WriteMiniDump,0)
RET(WS2_32_ord115,10091) RET(WS2_32_ord116,0)
RET(DeleteCriticalSection,0)
