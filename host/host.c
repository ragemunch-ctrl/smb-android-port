/* Stand-ins for the Windows functions the translated game imports. */
#include <sys/mman.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <signal.h>
#include <pthread.h>
#ifdef __GLIBC__
#include <execinfo.h>
#endif
#ifdef __ANDROID__
void port_present(unsigned long frame); void port_exit(int code) __attribute__((noreturn));
#define exit(n) port_exit(n)
#else
#include <stdint.h>
void guest_sleep_until(uint64_t ns); static uint64_t now_ns(void);
#define port_present(f) guest_sleep_until(now_ns()+1000000)
#endif
#include "runtime.h"
#include "pad.h"
typedef void (*fn)(CPU*);
extern const struct {uint32_t a; fn f;} rc_table[]; extern const int rc_count;
uint8_t *MEM;
#define IMPBASE 0xf0000000u
#define IAT_LO 0x57b000u
#define IAT_HI 0x57b400u
static const char *GAMEDIR;
static CPU *G;
/* ---- diagnostics */
static const char *last_imp="";
static void backtrace_guest(CPU *c){fprintf(stderr,"  guest stack:");int n=0;for(uint32_t p=c->r[4];n<14&&p<c->r[4]+0x1000;p+=4){uint32_t v=rd32(p);if(v>=0x401000&&v<0x57b000){fprintf(stderr," %x",v);n++;}}fprintf(stderr,"\n  last import: %s\n",last_imp);
#ifdef __GLIBC__
  void*bt[24];int k=backtrace(bt,24);char**sy=backtrace_symbols(bt,k);fprintf(stderr,"  call chain:");for(int i=0;i<k;i++){char*p=strstr(sy[i],"(f_");if(p)fprintf(stderr," %.*s",(int)strcspn(p+1,"+)"),p+1);}fprintf(stderr,"\n");
#endif
}
void rc_trap(CPU *c,uint32_t at,const char *w){fprintf(stderr,"STOP: %s at %08x\n",w,at);backtrace_guest(c);exit(2);}
static void report(void);
static void crash(int s){fprintf(stderr,"STOP: host signal %d\n",s);if(G)backtrace_guest(G);exit(3);}
/* ---- guest heap */
static uint32_t heap_top=0x20000000u, freelist[32];
static int klass(uint32_t n){int k=4;while((1u<<k)<n)k++;return k;}
static uint32_t galloc(uint32_t n){int k=klass(n?n:1);uint32_t p;
  if(freelist[k]){p=freelist[k];freelist[k]=rd32(p);}else{p=heap_top+16;heap_top+=16+((1u<<k)+15&~15u);if(heap_top>0x60000000u){fprintf(stderr,"STOP: guest heap full\n");exit(2);}}
  wr32(p-8,n);wr32(p-4,k);memset(MEM+p,0,n);return p;}
static void gfree(uint32_t p){if(!p)return;int k=rd32(p-4);wr32(p,freelist[k]);freelist[k]=p;}
static uint32_t gstr(const char *s){uint32_t p=galloc(strlen(s)+1);strcpy((char*)MEM+p,s);return p;}
#define S(p) ((char*)MEM+(p))
static uint32_t virt_top=0x60000000u;
/* ---- files */
static FILE *files[256];
static void hostpath(const char *w,char *out){char t[1024];snprintf(t,sizeof t,"%s",w);for(char*p=t;*p;p++)if(*p=='\\')*p='/';
  const char *r=t; if(r[0]&&r[1]==':')r+=2; if(!strncmp(r,"/game/",6))r+=6; else if(!strcmp(r,"/game"))r+=5; while(r[0]=='.'&&r[1]=='/')r+=2; if(*r=='/')r++;
  /* saves never go into the game folder: SAVEDIR, or /tmp/rc/saves */
  if(!strncasecmp(r,"UserData",8)&&(r[8]=='/'||!r[8])){const char*s=getenv("SAVEDIR");if(!s){s="/tmp/rc/saves";mkdir(s,0700);}const char*q=r+8;while(*q=='/')q++;snprintf(out,1024,"%s/%s",s,q);return;}
  snprintf(out,1024,"%s/%s",GAMEDIR,r);
  if(access(out,F_OK)){ /* Windows paths ignore case */ char cur[1024];snprintf(cur,sizeof cur,"%s",GAMEDIR);char rest[1024];snprintf(rest,sizeof rest,"%s",r);
    for(char*seg=strtok(rest,"/");seg;seg=strtok(0,"/")){DIR*d=opendir(cur);struct dirent*e;const char*use=seg;while(d&&(e=readdir(d)))if(!strcasecmp(e->d_name,seg)){use=e->d_name;break;}
      size_t n=strlen(cur);snprintf(cur+n,sizeof cur-n,"/%s",use);if(d)closedir(d);} snprintf(out,1024,"%s",cur);} }
static uint32_t lasterr;
static uint32_t tls[1100], ntls=1;
/* time the app spent paused or in the background is not game time */
volatile uint64_t port_paused_ns;
static uint64_t now_ns(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000000000ull+t.tv_nsec-port_paused_ns;}
static void wr64p(uint32_t p,uint64_t v){wr64(p,v);}
/* ---- imports: A(i) is the i-th argument */
#define A(i) rd32(c->r[4]+4+4*(i))
#define F(name) static uint32_t imp_##name(CPU *c)
#define RET(name,val) F(name){(void)c;return (val);}
F(HeapCreate){return 0x1000;} RET(GetProcessHeap,0x1000) RET(HeapDestroy,1)
F(HeapAlloc){return galloc(A(2));}
F(HeapFree){gfree(A(2));return 1;}
F(HeapSize){return rd32(A(2)-8);}
F(HeapReAlloc){uint32_t o=A(2),n=A(3),p=galloc(n);if(o){uint32_t old=rd32(o-8);memcpy(MEM+p,MEM+o,old<n?old:n);gfree(o);}return p;}
F(VirtualAlloc){uint32_t at=A(0),n=(A(1)+0xfff)&~0xfffu;if(at)return at;uint32_t p=virt_top;virt_top+=(n+0xffff)&~0xffffu;return p;}
RET(VirtualFree,1)
F(InterlockedIncrement){uint32_t v=rd32(A(0))+1;wr32(A(0),v);return v;}
F(InterlockedDecrement){uint32_t v=rd32(A(0))-1;wr32(A(0),v);return v;}
F(InterlockedExchange){uint32_t v=rd32(A(0));wr32(A(0),A(1));return v;}
F(GetLastError){return lasterr;}
F(SetLastError){lasterr=A(0);return 0;}
RET(GetCurrentProcessId,1000) RET(GetCurrentProcess,0xffffffff) RET(GetCurrentThread,0xfffffffe)
F(GetModuleHandleA){uint32_t n=A(0);if(!n)return 0x400000;if(strcasestr(S(n),"mscoree"))return 0;return 0x7e000000;}
F(GetModuleHandleW){uint32_t n=A(0);if(!n)return 0x400000;if(rd16(n)=='m'&&rd16(n+2)=='s')return 0;return 0x7e000000;}
F(LoadLibraryA){fprintf(stderr,"LoadLibraryA(%s)\n",S(A(0)));return 0;}
RET(LoadLibraryW,0) RET(FreeLibrary,1)
F(GetProcAddress){if(A(1)>0xffff)fprintf(stderr,"GetProcAddress(%s)\n",S(A(1)));return 0;}
F(GetStartupInfoA){memset(MEM+A(0),0,68);wr32(A(0),68);return 0;}
F(GetCommandLineA){static uint32_t p;if(!p)p=gstr("\"C:\\game\\SuperMeatBoy.exe\"");return p;}
F(GetEnvironmentStrings){static uint32_t p;if(!p)p=galloc(4);return p;}
F(GetEnvironmentStringsW){static uint32_t p;if(!p)p=galloc(8);return p;}
RET(FreeEnvironmentStringsA,1) RET(FreeEnvironmentStringsW,1) RET(SetEnvironmentVariableA,1) RET(SetEnvironmentVariableW,1)
F(SetHandleCount){return A(0);}
F(GetStdHandle){return 0;} RET(SetStdHandle,1) RET(GetFileType,2) RET(SetConsoleCtrlHandler,1) RET(GetConsoleMode,0) RET(GetConsoleCP,1252) RET(GetConsoleOutputCP,1252)
RET(SetUnhandledExceptionFilter,0) RET(IsDebuggerPresent,0) RET(UnhandledExceptionFilter,0)
F(GetACP){return 1252;} RET(GetOEMCP,437) RET(IsValidCodePage,1) RET(GetUserDefaultLCID,0x409) RET(IsValidLocale,1) RET(EnumSystemLocalesA,1)
F(GetCPInfo){memset(MEM+A(1),0,20);wr32(A(1),1);wr8(A(1)+4,'?');return 1;}
F(MultiByteToWideChar){uint32_t s=A(2),d=A(4);int n=A(3),cap=A(5);if(n<0)n=strlen(S(s))+1;if(!cap)return n;if(n>cap)n=cap;for(int i=0;i<n;i++)wr16(d+2*i,rd8(s+i));return n;}
F(WideCharToMultiByte){uint32_t s=A(2),d=A(4);int n=A(3),cap=A(5);if(n<0){n=0;while(rd16(s+2*n))n++;n++;}if(!cap)return n;if(n>cap)n=cap;for(int i=0;i<n;i++){uint16_t w=rd16(s+2*i);wr8(d+i,w<256?w:'?');}return n;}
static uint16_t ctype1(int ch){uint16_t t=0;if(ch>255)return 0x100;if(isupper(ch))t|=1;if(islower(ch))t|=2;if(isdigit(ch))t|=4;if(isspace(ch))t|=8;if(ispunct(ch))t|=16;if(iscntrl(ch))t|=32;if(ch==' '||ch=='\t')t|=64;if(isxdigit(ch))t|=128;if(isalpha(ch))t|=256;return t;}
F(GetStringTypeW){uint32_t s=A(1),d=A(3);int n=A(2);if(n<0){n=0;while(rd16(s+2*n))n++;n++;}for(int i=0;i<n;i++)wr16(d+2*i,ctype1(rd16(s+2*i)));return 1;}
F(GetStringTypeA){uint32_t s=A(2),d=A(4);int n=A(3);if(n<0)n=strlen(S(s))+1;for(int i=0;i<n;i++)wr16(d+2*i,ctype1(rd8(s+i)));return 1;}
F(LCMapStringW){uint32_t fl=A(1),s=A(2),d=A(4);int n=A(3),cap=A(5);if(n<0){n=0;while(rd16(s+2*n))n++;n++;}if(!cap)return n;if(n>cap)n=cap;for(int i=0;i<n;i++){uint16_t w=rd16(s+2*i);if(w<128&&(fl&0x100))w=tolower(w);if(w<128&&(fl&0x200))w=toupper(w);wr16(d+2*i,w);}return n;}
F(LCMapStringA){uint32_t fl=A(1),s=A(2),d=A(4);int n=A(3),cap=A(5);if(n<0)n=strlen(S(s))+1;if(!cap)return n;if(n>cap)n=cap;for(int i=0;i<n;i++){uint8_t w=rd8(s+i);if(fl&0x100)w=tolower(w);if(fl&0x200)w=toupper(w);wr8(d+i,w);}return n;}
static int cmpres(int v){return v<0?1:v>0?3:2;}
F(CompareStringA){int n1=A(3),n2=A(5);const char*a=S(A(2)),*b=S(A(4));if(n1<0)n1=strlen(a);if(n2<0)n2=strlen(b);int v=(A(1)&1)?strncasecmp(a,b,n1<n2?n1:n2):strncmp(a,b,n1<n2?n1:n2);return cmpres(v?v:n1-n2);}
F(CompareStringW){uint32_t a=A(2),b=A(4);int n1=A(3),n2=A(5),ic=A(1)&1;if(n1<0){n1=0;while(rd16(a+2*n1))n1++;}if(n2<0){n2=0;while(rd16(b+2*n2))n2++;}for(int i=0;i<n1&&i<n2;i++){int x=rd16(a+2*i),y=rd16(b+2*i);if(ic&&x<128&&y<128){x=tolower(x);y=tolower(y);}if(x!=y)return cmpres(x-y);}return cmpres(n1-n2);}
F(GetLocaleInfoA){uint32_t d=A(2);if(A(3)){wr8(d,'1');wr8(d+1,0);}return 2;}
F(GetLocaleInfoW){uint32_t d=A(2);if(A(3)){wr16(d,'1');wr16(d+2,0);}return 2;}
F(QueryPerformanceFrequency){wr64p(A(0),1000000000ull);return 1;}
/* what the game reads as time. Test builds can set VCLOCK so that each frame is exactly 1/60 s however slow drawing is */
#ifdef __ANDROID__
#define game_ns() now_ns()
#else
static unsigned long frames_now(void);
static uint64_t game_ns(void){static int v=-1;static uint64_t n;if(v<0)v=getenv("VCLOCK")!=0;if(!v)return now_ns();
  uint64_t t=(uint64_t)frames_now()*16666667ull;n=t>n?t:n+1000;return n;}
#endif
F(QueryPerformanceCounter){wr64p(A(0),game_ns());return 1;}
F(GetTickCount){return game_ns()/1000000;}
F(timeGetTime){return game_ns()/1000000;}
F(GetSystemTimeAsFileTime){wr64p(A(0),(uint64_t)time(0)*10000000ull+116444736000000000ull);return 0;}
F(GetTimeZoneInformation){memset(MEM+A(0),0,172);return 0;}
F(OutputDebugStringA){fprintf(stderr,"debug: %s\n",S(A(0)));return 0;}
F(GlobalMemoryStatusEx){uint32_t p=A(0);wr32(p+4,30);for(int i=0;i<7;i++)wr64p(p+8+8*i,0x40000000ull);return 1;}
F(GetProcessAffinityMask){wr32(A(1),1);wr32(A(2),1);return 1;}
F(GetCurrentDirectoryA){strcpy(S(A(1)),"C:\\game");return 7;}
F(SetCurrentDirectoryA){return 1;}
F(GetModuleFileNameA){strcpy(S(A(1)),"C:\\game\\SuperMeatBoy.exe");return strlen(S(A(1)));}
F(GetModuleFileNameW){const char*s="C:\\game\\SuperMeatBoy.exe";uint32_t d=A(1);int i=0;for(;s[i];i++)wr16(d+2*i,s[i]);wr16(d+2*i,0);return i;}
F(GetWindowsDirectoryA){strcpy(S(A(0)),"C:\\Windows");return 10;}
F(GetSystemDirectoryA){strcpy(S(A(0)),"C:\\Windows\\System32");return 19;}
F(GetFullPathNameA){char t[1024];const char*s=S(A(0));if(s[0]&&s[1]==':')snprintf(t,sizeof t,"%s",s);else snprintf(t,sizeof t,"C:\\game\\%s",s);if(strlen(t)<A(1))strcpy(S(A(2)),t);if(A(3))wr32(A(3),0);return strlen(t);}
F(CreateFileA){char h[1024];hostpath(S(A(0)),h);uint32_t acc=A(1),disp=A(4);int wrt=acc&0x40000000;
  const char*m=!wrt?"rb":(disp==2||disp==1)?"w+b":"r+b";FILE*f=fopen(h,m);if(!f&&wrt&&disp==4)f=fopen(h,"w+b");
  fprintf(stderr,"open %s %s -> %s\n",S(A(0)),m,f?"ok":"missing");if(!f){lasterr=2;return 0xffffffff;}
  for(int i=4;i<256;i++)if(!files[i]){files[i]=f;lasterr=0;return i*4;}return 0xffffffff;}
static FILE *fh(uint32_t h){return (h%4==0&&h/4<256)?files[h/4]:0;}
F(ReadFile){FILE*f=fh(A(0));if(!f)return 0;size_t n=fread(MEM+A(1),1,A(2),f);if(A(3))wr32(A(3),n);return 1;}
F(WriteFile){FILE*f=fh(A(0));size_t n=A(2);if(f)n=fwrite(MEM+A(1),1,n,f);else fwrite(MEM+A(1),1,n,stderr);if(A(3))wr32(A(3),n);return 1;}
F(CloseHandle){FILE*f=fh(A(0));if(f){fclose(f);files[A(0)/4]=0;}return 1;}
F(SetFilePointer){FILE*f=fh(A(0));if(!f)return 0xffffffff;int64_t off=(int32_t)A(1);if(A(2))off=((uint64_t)rd32(A(2))<<32)|A(1);fseeko(f,off,A(3));int64_t p=ftello(f);if(A(2))wr32(A(2),p>>32);return p;}
F(SetFilePointerEx){FILE*f=fh(A(0));if(!f)return 0;int64_t off=((uint64_t)A(2)<<32)|A(1);fseeko(f,off,A(4));if(A(3))wr64p(A(3),ftello(f));return 1;}
static uint64_t fsize(FILE*f){off_t p=ftello(f);fseeko(f,0,SEEK_END);off_t n=ftello(f);fseeko(f,p,SEEK_SET);return n;}
F(GetFileSize){FILE*f=fh(A(0));if(!f)return 0xffffffff;uint64_t n=fsize(f);if(A(1))wr32(A(1),n>>32);return n;}
F(GetFileSizeEx){FILE*f=fh(A(0));if(!f)return 0;wr64p(A(1),fsize(f));return 1;}
F(FlushFileBuffers){FILE*f=fh(A(0));if(f)fflush(f);return 1;}
F(SetEndOfFile){FILE*f=fh(A(0));if(!f)return 0;fflush(f);return !ftruncate(fileno(f),ftello(f));}
F(GetFileAttributesA){char h[1024];hostpath(S(A(0)),h);struct stat s;if(stat(h,&s)){lasterr=2;return 0xffffffff;}return S_ISDIR(s.st_mode)?0x10:0x80;}
F(GetFileAttributesExA){char h[1024];hostpath(S(A(0)),h);struct stat s;if(stat(h,&s)){lasterr=2;return 0;}uint32_t d=A(2);memset(MEM+d,0,36);wr32(d,S_ISDIR(s.st_mode)?0x10:0x80);wr32(d+32,s.st_size);return 1;}
F(FindFirstFileA){fprintf(stderr,"find %s (none)\n",S(A(0)));lasterr=2;return 0xffffffff;}
RET(FindNextFileA,0) RET(FindClose,1)
F(MessageBoxA){fprintf(stderr,"MESSAGE BOX: %s: %s\n",A(2)?S(A(2)):"",A(1)?S(A(1)):"");return 1;}
F(ExitProcess){fprintf(stderr,"game called ExitProcess(%u)\n",A(0));backtrace_guest(c);exit(A(0));}
RET(RegOpenKeyExA,2) RET(RegCloseKey,0)
/* ---- window, display, input (one fixed 1280x720 screen for now) */
#define SCRW 1280
#define SCRH 720
F(EnumDisplaySettingsA){int i=A(1);uint32_t d=A(2);if(i!=0&&i!=-1&&i!=-2)return 0;memset(MEM+d+40,0,84);wr32(d+40,0x5c0000);wr32(d+104,32);wr32(d+108,SCRW);wr32(d+112,SCRH);wr32(d+120,60);return 1;}
F(GetSystemMetrics){int i=A(0);return i==0?SCRW:i==1?SCRH:i==80?1:0;}
RET(LoadCursorA,0x2001) RET(RegisterClassExA,0xc001) RET(UnregisterClassA,1) RET(AdjustWindowRectEx,1)
F(CreateWindowExA){fprintf(stderr,"window \"%s\" %dx%d wndproc ready\n",A(2)?S(A(2)):"",(int)A(6),(int)A(7));return 0x1001;}
RET(ShowWindow,0) RET(UpdateWindow,1) RET(ShowCursor,0) RET(GetForegroundWindow,0x1001) RET(BringWindowToTop,1) RET(SetWindowPos,1) RET(InvalidateRect,1) RET(SetWindowLongA,0) RET(DestroyWindow,1)
RET(DispatchMessageA,0) RET(TranslateMessage,0) RET(PostQuitMessage,0) RET(PeekMessageA,0) RET(ChangeDisplaySettingsA,0) RET(DefWindowProcA,0)
F(GetCursorPos){wr32(A(0),0);wr32(A(0)+4,0);return 1;}
F(SetRect){for(int i=0;i<4;i++)wr32(A(0)+4*i,A(1+i));return 1;}
F(GetWindowRect){wr32(A(1),0);wr32(A(1)+4,0);wr32(A(1)+8,SCRW);wr32(A(1)+12,SCRH);return 1;}
RET(CoInitialize,0) RET(CoInitializeEx,0) RET(CoUninitialize,0) RET(CoSetProxyBlanket,0)
static uint32_t audio_new(void);
F(CoCreateInstance){if(rd32(A(0))==0x3eda9b49){wr32(A(4),audio_new());return 0;}fprintf(stderr,"CoCreateInstance clsid %08x (not available)\n",rd32(A(0)));wr32(A(4),0);return 0x80040154;}
F(OLEAUT32_ord2){return galloc(64);} F(OLEAUT32_ord6){return 0;}
static uint32_t input_new(void);
F(DirectInput8Create){wr32(A(3),input_new());return 0;} 
#ifdef __ANDROID__
uint16_t port_pad(void);                     /* from the touch screen and controllers */
void port_analog(int*lx,int*ly,int*lt,int*rt); /* controller sticks (-32767..32767) and triggers (0..255) */
#else
static void port_analog(int*lx,int*ly,int*lt,int*rt){*lx=*ly=*lt=*rt=0;}
/* test input: PAD="frame:hexbuttons:frames,..." */
static unsigned long frames_now(void);
static uint16_t port_pad(void){const char*s=getenv("PAD");unsigned long f=frames_now();unsigned b=0;
  while(s&&*s){unsigned long at,len;unsigned v;int n;if(sscanf(s,"%lu:%x:%lu%n",&at,&v,&len,&n)<3)break;if(f>=at&&f<at+len)b|=v;s+=n;if(*s==',')s++;}if(getenv("AUTOSKIP"))b|=pad_autoskip(f);return b;}
#endif
F(XInputGetState){if(A(0))return 1167;static uint32_t packet;static uint64_t last=~0ull;uint16_t b=port_pad();int lx,ly,lt,rt;port_analog(&lx,&ly,&lt,&rt);
  uint64_t sig=b|(uint64_t)(uint16_t)lx<<16|(uint64_t)(uint16_t)ly<<32|(uint64_t)lt<<48|(uint64_t)rt<<56;if(sig!=last){packet++;last=sig;}
  uint32_t p=A(1);memset(MEM+p,0,16);wr32(p,packet);wr16(p+4,b&~(PAD_RT|PAD_TOGGLE));
  wr8(p+6,lt);wr8(p+7,(b&PAD_RT)?255:rt);   /* right trigger runs */
  if(!lx)lx=(b&8)?32767:(b&4)?-32767:0;if(!ly)ly=(b&1)?32767:(b&2)?-32767:0;
  wr16(p+8,(uint16_t)lx);wr16(p+10,(uint16_t)ly);return 0;}
F(GetProcessMemoryInfo){memset(MEM+A(1),0,A(2));return 1;}
F(CryptAcquireContextA){wr32(A(0),0x3001);return 1;} RET(CryptReleaseContext,1)
F(CryptGenRandom){for(uint32_t i=0;i<A(1);i++)wr8(A(2)+i,rand()>>7);return 1;}
RET(RegEnumValueA,259)
static fn find(uint32_t);
#include "gfx.h"
#include "audio.h"
#include "d3d9_null.h"
static uint32_t input_new(void){return com_new(I_DI);}
static void audio_thread_start(void);
static uint32_t audio_new(void){fprintf(stderr,"XAudio2 2.6 created\n");au_open();audio_thread_start();return com_new(I_XA);}
void rc_dispatch(CPU *c,uint32_t t);
#include "threads.h"
/* what every guest thread is doing and the last Windows function the game called, for the hang report in app.c */
void port_describe(char*b,int n){int k=snprintf(b,n,"last call %s;",last_imp);
  for(int t=0;t<nthreads&&k<n-40;t++)k+=snprintf(b+k,n-k," thread %d state %d wait %d;",t,T[t].state,T[t].why);}
#ifndef __ANDROID__
static unsigned long frames_now(void){return frames;}
#endif
/* Steam is not part of the port */
RET(SteamAPI_Init,0) RET(SteamAPI_IsSteamRunning,0) RET(SteamAPI_RunCallbacks,0) RET(SteamAPI_RegisterCallback,0) RET(SteamAPI_UnregisterCallback,0) RET(SteamAPI_SetMiniDumpComment,0)
RET(SteamApps,0) RET(SteamUtils,0) RET(SteamFriends,0) RET(SteamUser,0) RET(SteamUserStats,0)
/* name, number of stack arguments the callee removes (0 for cdecl) */
F(WS2_32_ord12){(void)c;return 0;}
F(WS2_32_ord52){(void)c;return 0;}
F(WS2_32_ord111){(void)c;return 10050;}
F(WS2_32_ord11){(void)c;return 0xffffffff;}
F(WS2_32_ord8){return __builtin_bswap32(A(0));}
F(WS2_32_ord55){(void)c;return 0;}
F(WS2_32_ord9){return __builtin_bswap16(A(0));}
F(WS2_32_ord51){(void)c;return 0;}
F(WS2_32_ord15){return __builtin_bswap16(A(0));}
F(WS2_32_ord112){(void)c;return 0;}
F(WS2_32_ord4){(void)c;return 0xffffffff;}
F(WS2_32_ord3){(void)c;return 0xffffffff;}
F(WS2_32_ord151){(void)c;return 0;}
F(WS2_32_ord23){(void)c;return 0xffffffff;}
F(WS2_32_ord10){(void)c;return 0xffffffff;}
F(WS2_32_ord5){(void)c;return 0xffffffff;}
F(WS2_32_ord22){(void)c;return 0xffffffff;}
F(WS2_32_ord21){(void)c;return 0xffffffff;}
F(WS2_32_ord19){(void)c;return 0xffffffff;}
F(WS2_32_ord16){(void)c;return 0xffffffff;}
F(WS2_32_ord18){(void)c;return 0xffffffff;}
F(WS2_32_ord56){(void)c;return 0;}
#define IMPS(X) X(WS2_32_ord12,1) X(WS2_32_ord52,1) X(WS2_32_ord111,0) X(WS2_32_ord11,1) X(WS2_32_ord8,1) X(WS2_32_ord55,2) X(WS2_32_ord9,1) X(WS2_32_ord51,3) X(WS2_32_ord15,1) X(WS2_32_ord112,1) X(WS2_32_ord4,3) X(WS2_32_ord3,1) X(WS2_32_ord151,2) X(WS2_32_ord23,3) X(WS2_32_ord10,3) X(WS2_32_ord5,3) X(WS2_32_ord22,2) X(WS2_32_ord21,5) X(WS2_32_ord19,4) X(WS2_32_ord16,4) X(WS2_32_ord18,5) X(WS2_32_ord56,2) X(HeapCreate,3) X(GetProcessHeap,0) X(HeapDestroy,1) X(HeapAlloc,3) X(HeapFree,3) X(HeapSize,3) X(HeapReAlloc,4) X(VirtualAlloc,4) X(VirtualFree,3) \
 X(TlsAlloc,0) X(TlsFree,1) X(TlsGetValue,1) X(TlsSetValue,2) X(InitializeCriticalSection,1) X(InitializeCriticalSectionAndSpinCount,2) X(EnterCriticalSection,1) X(LeaveCriticalSection,1) X(DeleteCriticalSection,1) X(TryEnterCriticalSection,1) \
 X(InterlockedIncrement,1) X(InterlockedDecrement,1) X(InterlockedExchange,2) X(GetLastError,0) X(SetLastError,1) X(GetCurrentThreadId,0) X(GetCurrentProcessId,0) X(GetCurrentProcess,0) X(GetCurrentThread,0) \
 X(GetModuleHandleA,1) X(GetModuleHandleW,1) X(LoadLibraryA,1) X(LoadLibraryW,1) X(FreeLibrary,1) X(GetProcAddress,2) X(GetStartupInfoA,1) X(GetCommandLineA,0) X(GetEnvironmentStrings,0) X(GetEnvironmentStringsW,0) \
 X(FreeEnvironmentStringsA,1) X(FreeEnvironmentStringsW,1) X(SetEnvironmentVariableA,2) X(SetEnvironmentVariableW,2) X(SetHandleCount,1) X(GetStdHandle,1) X(SetStdHandle,2) X(GetFileType,1) X(SetConsoleCtrlHandler,2) X(GetConsoleMode,2) X(GetConsoleCP,0) X(GetConsoleOutputCP,0) \
 X(SetUnhandledExceptionFilter,1) X(IsDebuggerPresent,0) X(UnhandledExceptionFilter,1) X(GetACP,0) X(GetOEMCP,0) X(IsValidCodePage,1) X(GetUserDefaultLCID,0) X(IsValidLocale,2) X(EnumSystemLocalesA,2) X(GetCPInfo,2) \
 X(MultiByteToWideChar,6) X(WideCharToMultiByte,8) X(GetStringTypeW,4) X(GetStringTypeA,5) X(LCMapStringW,6) X(LCMapStringA,6) X(CompareStringA,6) X(CompareStringW,6) X(GetLocaleInfoA,4) X(GetLocaleInfoW,4) \
 X(QueryPerformanceFrequency,1) X(QueryPerformanceCounter,1) X(GetTickCount,0) X(timeGetTime,0) X(GetSystemTimeAsFileTime,1) X(Sleep,1) X(GetTimeZoneInformation,1) X(OutputDebugStringA,1) X(GlobalMemoryStatusEx,1) X(GetProcessAffinityMask,3) \
 X(GetCurrentDirectoryA,2) X(SetCurrentDirectoryA,1) X(GetModuleFileNameA,3) X(GetModuleFileNameW,3) X(GetWindowsDirectoryA,2) X(GetSystemDirectoryA,2) X(GetFullPathNameA,4) \
 X(CreateFileA,7) X(ReadFile,5) X(WriteFile,5) X(CloseHandle,1) X(SetFilePointer,4) X(SetFilePointerEx,5) X(GetFileSize,2) X(GetFileSizeEx,2) X(FlushFileBuffers,1) X(SetEndOfFile,1) X(GetFileAttributesA,1) X(GetFileAttributesExA,3) \
 X(FindFirstFileA,2) X(FindNextFileA,2) X(FindClose,1) X(CreateEventA,4) X(SetEvent,1) X(ResetEvent,1) X(WaitForSingleObject,2) X(MessageBoxA,4) X(ExitProcess,1) X(RegOpenKeyExA,5) X(RegCloseKey,1) \
 X(EnumDisplaySettingsA,3) X(GetSystemMetrics,1) X(LoadCursorA,2) X(RegisterClassExA,1) X(UnregisterClassA,2) X(AdjustWindowRectEx,4) X(CreateWindowExA,12) X(ShowWindow,2) X(UpdateWindow,1) X(ShowCursor,1) X(GetForegroundWindow,0) X(BringWindowToTop,1) X(SetWindowPos,7) X(InvalidateRect,3) X(SetWindowLongA,3) X(DestroyWindow,1) \
 X(DispatchMessageA,1) X(TranslateMessage,1) X(PostQuitMessage,1) X(PeekMessageA,5) X(ChangeDisplaySettingsA,2) X(DefWindowProcA,4) X(GetCursorPos,1) X(SetRect,5) X(GetWindowRect,2) X(CoInitialize,1) X(CoInitializeEx,2) X(CoUninitialize,0) X(CoSetProxyBlanket,8) X(CoCreateInstance,5) X(OLEAUT32_ord2,1) X(OLEAUT32_ord6,1) X(DirectInput8Create,5) X(XInputGetState,2) X(GetProcessMemoryInfo,3) X(CryptAcquireContextA,5) X(CryptReleaseContext,2) X(CryptGenRandom,3) X(RegEnumValueA,8) \
 X(Direct3DCreate9,1) X(D3DXCreateTextureFromFileInMemoryEx,15) X(D3DXCreateTextureFromFileExA,14) X(D3DXGetPixelShaderProfile,1) X(D3DXGetVertexShaderProfile,1) X(D3DXCompileShader,10) X(D3DXCompileShaderFromFileA,9) X(D3DXCreateRenderToSurface,7) \
 X(CreateThread,6) X(ResumeThread,1) X(SuspendThread,1) X(SetThreadPriority,2) X(WaitForMultipleObjects,4) X(GetFileTime,4) X(FileTimeToLocalFileTime,2) X(FileTimeToSystemTime,2) X(DeleteFileA,1) X(GetFileInformationByHandle,2) X(GetDriveTypeA,1) X(GetDateFormatA,6) X(GetTimeFormatA,6) X(OpenEventA,3) X(OpenFileMappingA,3) X(MapViewOfFile,5) X(UnmapViewOfFile,1) X(PeekNamedPipe,6) X(SetNamedPipeHandleState,4) X(WaitNamedPipeA,2) X(DuplicateHandle,7) X(RaiseException,4) X(TerminateProcess,2) X(FatalAppExitA,2) X(RtlUnwind,4) X(WriteConsoleA,5) X(WriteConsoleW,5) X(SteamAPI_RegisterCallResult,0) X(SteamAPI_UnregisterCallResult,0) X(SteamAPI_WriteMiniDump,0) X(WS2_32_ord115,2) X(WS2_32_ord116,0) \
 X(SteamAPI_Init,0) X(SteamAPI_IsSteamRunning,0) X(SteamAPI_RunCallbacks,0) X(SteamAPI_RegisterCallback,0) X(SteamAPI_UnregisterCallback,0) X(SteamAPI_SetMiniDumpComment,0) X(SteamApps,0) X(SteamUtils,0) X(SteamFriends,0) X(SteamUser,0) X(SteamUserStats,0)
static const struct {const char*n;uint32_t(*f)(CPU*);int args;} impl[]={
#define X(n,a) {#n,imp_##n,a},
 IMPS(X)
#undef X
};
static char *impname[400]; static int impidx[400], nimp;
static fn find(uint32_t a){int lo=0,hi=rc_count-1;while(lo<=hi){int m=(lo+hi)/2;if(rc_table[m].a==a)return rc_table[m].f;if(rc_table[m].a<a)lo=m+1;else hi=m-1;}return 0;}
void rc_dispatch(CPU *c,uint32_t t){
  if(t>=COMBASE && t<COMBASE+4*(NIFACE<<8)){com_call(c,t);return;}
  if(t>=IMPBASE && t<IMPBASE+4*nimp){int i=(t-IMPBASE)/4,k=impidx[i];last_imp=impname[i];
    if(k<0){fprintf(stderr,"STOP: need import %s\n",impname[i]);backtrace_guest(c);exit(4);}
    c->r[0]=impl[k].f(c);c->r[4]+=4+4*impl[k].args;return;}
  fn f=find(t);if(!f){fprintf(stderr,"STOP: no function at %x\n",t);backtrace_guest(c);exit(5);}f(c);}
int game_main(const char*image,const char*imports,const char*dir){
  MEM=mmap(0,0x100010000ull,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE,-1,0);
  if(MEM==MAP_FAILED){fprintf(stderr,"STOP: cannot reserve the 4 GB guest memory window\n");exit(2);}
  FILE*f=fopen(image,"rb");size_t n=fread(MEM+0x400000,1,0x400000,f);fclose(f);(void)n;
  f=fopen(imports,"r");char name[128];unsigned slot;
  while(fscanf(f,"%x %127s",&slot,name)==2){impname[nimp]=strdup(name);impidx[nimp]=-1;for(unsigned k=0;k<sizeof impl/sizeof *impl;k++)if(!strcmp(impl[k].n,name))impidx[nimp]=k;wr32(slot,IMPBASE+4*nimp);nimp++;}
  fclose(f);GAMEDIR=dir;com_init();
#ifndef __ANDROID__
  signal(SIGSEGV,crash);signal(SIGFPE,crash);signal(SIGBUS,crash);
#endif
  pthread_mutex_lock(&baton);new_cpu(&T[0].cpu,0);T[0].state=1;CPU *cp=&T[0].cpu;G=cp;
  push32(cp,0x0fff0000u);
  rc_dispatch(cp,0x5227bcu);
  fprintf(stderr,"entry returned\n");return 0;}

#ifndef __ANDROID__
/* usage: smb image.bin imports.txt gamedir */
int main(int argc,char**argv){(void)argc;return game_main(argv[1],argv[2],argv[3]);}
#endif
