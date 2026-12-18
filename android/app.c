/* NativeActivity shell: unpacks the game data, runs the translated game on its own thread, turns touches into
   gamepad buttons and shows a status screen while unpacking or after a stop. */
#include <android/native_activity.h>
#include <android/native_window.h>
#include <android/window.h>
#include <android/asset_manager.h>
#include <android/input.h>
#include <android/looper.h>
#include <android/log.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "font.h"
#include "../host/gfx.h"
#include "../host/pad.h"
#include "../host/audio.h"

int game_main(const char *image,const char *imports,const char *dir);

#define NL 24
#define LW 104
static ANativeActivity *act;
static ANativeWindow *win; static pthread_mutex_t winlock=PTHREAD_MUTEX_INITIALIZER;
static char lines[NL][LW]; static unsigned nline; static pthread_mutex_t loglock=PTHREAD_MUTEX_INITIALIZER;
static int logfd=-1, started;
static volatile unsigned long frames; static volatile int ended,failed_before;
static char dir[512], extdir[512];

static void screen_line(const char *s){pthread_mutex_lock(&loglock);snprintf(lines[nline%NL],LW,"%s",s);nline++;pthread_mutex_unlock(&loglock);}

/* everything the port prints on stderr goes to logcat, log.txt and (without the noisy lines) the screen */
static void *log_reader(void *arg){FILE *f=fdopen((int)(intptr_t)arg,"r");char s[512];
  while(f&&fgets(s,sizeof s,f)){size_t n=strlen(s);if(logfd>=0&&write(logfd,s,n)<0){}
    s[strcspn(s,"\r\n")]=0;if(!*s)continue;__android_log_write(ANDROID_LOG_INFO,"smbport",s);
    if(!strstr(s,"GetProcAddress")&&!strstr(s,"audio/sfx/"))screen_line(s);}
  return 0;}

static struct sigaction oldact[32];
static void on_crash(int sig,siginfo_t *si,void *u){(void)u;char s[96];
  int n=snprintf(s,sizeof s,"CRASH signal %d address %p frame %lu\n",sig,si->si_addr,frames);
  if(logfd>=0&&write(logfd,s,n)<0){} usleep(200000);
  sigaction(sig,&oldact[sig],0);}   /* returning faults again and Android reports it */

static void open_log(void){char a[600],b[600],s[256];
  snprintf(a,sizeof a,"%s/log.txt",extdir);snprintf(b,sizeof b,"%s/log_previous.txt",extdir);rename(a,b);
  FILE *f=fopen(b,"r");if(f){while(fgets(s,sizeof s,f))if(!strncmp(s,"CRASH",5)||!strncmp(s,"STOP",4)){failed_before=1;s[strcspn(s,"\n")]=0;char t[300];snprintf(t,sizeof t,"last run: %s",s);screen_line(t);}fclose(f);}
  logfd=open(a,O_WRONLY|O_CREAT|O_TRUNC,0600);
  int p[2];if(pipe(p))return;dup2(p[1],2);close(p[1]);setvbuf(stderr,0,_IOLBF,0);
  pthread_t t;pthread_create(&t,0,log_reader,(void*)(intptr_t)p[0]);pthread_detach(t);}

static void parents(char *p){for(char *q=p+1;*q;q++)if(*q=='/'){*q=0;mkdir(p,0700);*q='/';}}

/* assets/files.txt lists "size path". The large game files are copied when missing or of the wrong size; the port's own
   files are copied every time, because a new build can change them without changing their size */
static void show_status(void);
static int unpack(void){
  AAsset *l=AAssetManager_open(act->assetManager,"files.txt",AASSET_MODE_BUFFER);
  if(!l){fprintf(stderr,"STOP: files.txt is not in the APK\n");return 0;}
  size_t len=AAsset_getLength(l);char *txt=calloc(len+1,1);AAsset_read(l,txt,len);AAsset_close(l);
  static char buf[1<<20];char *save=0;int copied=0;
  for(char *ln=strtok_r(txt,"\r\n",&save);ln;ln=strtok_r(0,"\r\n",&save)){
    long long size;char name[400];if(sscanf(ln,"%lld %399[^\n]",&size,name)!=2)continue;
    char out[1024];snprintf(out,sizeof out,"%s/%s",dir,name);struct stat st;
    if(!strncmp(name,"game/",5)&&!stat(out,&st)&&st.st_size==size)continue;
    parents(out);AAsset *a=AAssetManager_open(act->assetManager,name,AASSET_MODE_STREAMING);
    if(!a){fprintf(stderr,"STOP: missing asset %s\n",name);return 0;}
    fprintf(stderr,"unpacking %s (%lld bytes)\n",name,size);usleep(20000);show_status();
    FILE *f=fopen(out,"wb");int n,ok=f!=0;while(ok&&(n=AAsset_read(a,buf,sizeof buf))>0)ok=fwrite(buf,1,n,f)==(size_t)n;
    if(f&&fclose(f))ok=0;AAsset_close(a);if(!ok){fprintf(stderr,"STOP: could not write %s (storage full?)\n",name);return 0;}
    copied++;}
  free(txt);fprintf(stderr,"game data ready (%d files copied)\n",copied);return 1;}

void guest_sleep_until(uint64_t ns);
static void show_status(void);
extern volatile uint64_t port_paused_ns;
static uint64_t raw_ns(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000000000ull+t.tv_nsec;}
static volatile int app_paused,app_resumed=1,app_focused=1,started_game;
/* paused while the app is not in front: another app, the notification shade, a call, the lock screen */
static void update_pause(void){int p=!app_resumed||!app_focused;app_paused=p;au_pause(p);}
void port_present(unsigned long f){static uint64_t next;frames=f;
  if(app_paused){uint64_t t0=raw_ns();while(app_paused)guest_sleep_until(raw_ns()-port_paused_ns+20000000);
    port_paused_ns+=raw_ns()-t0;next=0;}
  uint64_t now=raw_ns()-port_paused_ns;
  guest_sleep_until(next>now?next:now+1000000);next=(next>now?next:now)+16666667;}

/* the game asked to quit or hit something unsupported: keep the app open so the log can be read */
void port_exit(int code){fprintf(stderr,"port: game stopped (code %d) at frame %lu\n",code,frames);
  if(code==0){ANativeActivity_finish(act);for(;;)usleep(500000);}   /* the game was quit from its own menu: close the app */
  ended=code+1;
  for(;;){usleep(500000);show_status();}}

void port_describe(char *b,int n);
/* if the game stops presenting frames for a while (and the app is in front), say so in the log with what each thread was doing */
static void *watchdog(void *arg){(void)arg;unsigned long last=0;int still=0;
  for(;;){sleep(3);unsigned long f=frames;
    if(!started_game||app_paused||f!=last){last=f;still=0;continue;}
    if(++still==3||(still>3&&still%10==0)){char s[600];port_describe(s,sizeof s);fprintf(stderr,"HANG? no frame presented for %d s at frame %lu: %s\n",still*3,f,s);}}
  return 0;}
static void *game_thread(void *arg){(void)arg;
  show_status();
  if(!unpack()){ended=1;for(;;){usleep(500000);show_status();}}
  usleep(200000);show_status();
  char image[600],imports[600],game[600],saves[600];
  snprintf(image,sizeof image,"%s/image.bin",dir);snprintf(imports,sizeof imports,"%s/imports.txt",dir);
  snprintf(game,sizeof game,"%s/game",dir);snprintf(saves,sizeof saves,"%s/saves",dir);mkdir(saves,0700);
  {char p[600];snprintf(p,sizeof p,"%s/runmode",dir);FILE*f=fopen(p,"r");if(f){int c=fgetc(f);if(c=='0'||c=='1')pad_run_on=c=='1';fclose(f);}}
  setenv("SAVEDIR",saves,1);setenv("FRAMES","2000000000",1);
  struct sigaction sa;memset(&sa,0,sizeof sa);sa.sa_sigaction=on_crash;sa.sa_flags=SA_SIGINFO;
  sigaction(SIGSEGV,&sa,&oldact[SIGSEGV]);sigaction(SIGBUS,&sa,&oldact[SIGBUS]);sigaction(SIGFPE,&sa,&oldact[SIGFPE]);
  fprintf(stderr,"starting game\n");started_game=1;{pthread_t w;pthread_create(&w,0,watchdog,0);pthread_detach(w);}game_main(image,imports,game);port_exit(0);return 0;}

#define SW 640
#define SH 360
static void text(uint32_t *px,int x,int y,const char *s,uint32_t color){
  for(;*s;s++,x+=FW){int c=(unsigned char)*s;if(c<32||c>126)c='?';
    if(x+FW>SW||y+FH>SH)return;
    for(int r=0;r<FH;r++){uint32_t *row=px+(size_t)(y+r)*SW;
      for(int k=0;k<FW;k++)if(font[c-32][r]&(1u<<k))row[x+k]=color;}}}

/* only called from the thread that is running the game, which owns the graphics context at that moment */
static void show_status(void){static uint32_t px[SW*SH];
  if(!ended){   /* normal start-up: a plain dark screen, no log */
    for(int i=0;i<SW*SH;i++)px[i]=0xff000000;text(px,SW/2-4*FW,SH/2-FH/2,"LOADING",0xff808080);gfx_show_image(px,SW,SH);return;}
  for(int i=0;i<SW*SH;i++)px[i]=0xff201810;
  char s[128];text(px,8,6,"SUPER MEAT BOY port",0xff40c0ff);
  snprintf(s,sizeof s,"STOPPED after %lu frames - send a screenshot of this",frames);text(px,8,20,s,0xff4040ff);
  pthread_mutex_lock(&loglock);unsigned first=nline>NL?nline-NL:0;
  for(unsigned i=first;i<nline;i++)text(px,8,40+(i-first)*(FH+1),lines[i%NL],0xffe0e0e0);
  pthread_mutex_unlock(&loglock);gfx_show_image(px,SW,SH);}

static void window_created(ANativeActivity *a,ANativeWindow *w){(void)a;pthread_mutex_lock(&winlock);win=w;pthread_mutex_unlock(&winlock);gfx_set_window(w);}
static void window_destroyed(ANativeActivity *a,ANativeWindow *w){(void)a;pthread_mutex_lock(&winlock);if(win==w)win=0;pthread_mutex_unlock(&winlock);gfx_set_window(0);}

/* touch: the buttons held now, plus taps shorter than a frame so the game still sees them */
static uint16_t held,tapped; static unsigned long tap_frame;
/* controller: buttons held, stick, triggers (set by on_input, read by the game) */
static volatile uint16_t gp_keys,gp_hat; static volatile int gp_lx,gp_ly,gp_lt,gp_rt;     /* sticks in -1000..1000 */
static uint16_t gp_stick_bits(void){uint16_t b=0;int x=gp_lx,y=gp_ly;
  if(x>500)b|=PAD_RIGHT;if(x<-500)b|=PAD_LEFT;if(y>500)b|=PAD_UP;if(y<-500)b|=PAD_DOWN;return b;}
void port_analog(int*lx,int*ly,int*lt,int*rt){
  int x=gp_lx,y=gp_ly;*lx=(x>200||x<-200)?x*32767/1000:0;*ly=(y>200||y<-200)?y*32767/1000:0;
  *lt=gp_lt;*rt=gp_rt;}
uint16_t port_pad(void){
  uint16_t t=__atomic_load_n(&tapped,__ATOMIC_RELAXED);
  if(t&&frames>__atomic_load_n(&tap_frame,__ATOMIC_RELAXED)+2){__atomic_store_n(&tapped,0,__ATOMIC_RELAXED);t=0;}
  return __atomic_load_n(&held,__ATOMIC_RELAXED)|t|pad_autoskip(frames)|gp_keys|gp_hat|gp_stick_bits()|(gp_rt>60?PAD_RT:0);}

static void touch(const AInputEvent *e){
  int action=AMotionEvent_getAction(e),kind=action&AMOTION_EVENT_ACTION_MASK;
  size_t lifted=(size_t)((action&AMOTION_EVENT_ACTION_POINTER_INDEX_MASK)>>AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
  float xy[20];int id[10];int n=0;
  if(kind!=AMOTION_EVENT_ACTION_UP&&kind!=AMOTION_EVENT_ACTION_CANCEL)
    for(size_t i=0;i<AMotionEvent_getPointerCount(e)&&n<10;i++){
      if(kind==AMOTION_EVENT_ACTION_POINTER_UP&&i==lifted)continue;
      id[n]=AMotionEvent_getPointerId(e,i);xy[2*n]=AMotionEvent_getX(e,i);xy[2*n+1]=AMotionEvent_getY(e,i);n++;}
  float W=0,H=0;pthread_mutex_lock(&winlock);if(win){W=ANativeWindow_getWidth(win);H=ANativeWindow_getHeight(win);}pthread_mutex_unlock(&winlock);
  if(W<=0||H<=0)return;
  uint16_t b=pad_from_touches(id,xy,n,W,H),was=__atomic_load_n(&held,__ATOMIC_RELAXED);
  static int saved_run=-1;if(pad_run_on!=saved_run){if(saved_run>=0){char p[600];snprintf(p,sizeof p,"%s/runmode",dir);FILE*f=fopen(p,"w");if(f){fputc(pad_run_on?'1':'0',f);fclose(f);}}saved_run=pad_run_on;}
  if(b&~was){__atomic_store_n(&tap_frame,frames,__ATOMIC_RELAXED);__atomic_store_n(&tapped,(uint16_t)(b&~was),__ATOMIC_RELAXED);}
  __atomic_store_n(&held,b,__ATOMIC_RELAXED);}

/* hide Android's navigation and status bars (sticky immersive mode); they come back after a swipe from the edge */
static void hide_bars(ANativeActivity *a){
  JNIEnv *e=a->env;jclass ac=(*e)->GetObjectClass(e,a->clazz);
  jobject w=(*e)->CallObjectMethod(e,a->clazz,(*e)->GetMethodID(e,ac,"getWindow","()Landroid/view/Window;"));
  if(w){jclass wc=(*e)->GetObjectClass(e,w);
    jobject v=(*e)->CallObjectMethod(e,w,(*e)->GetMethodID(e,wc,"getDecorView","()Landroid/view/View;"));
    if(v){jclass vc=(*e)->GetObjectClass(e,v);
      (*e)->CallVoidMethod(e,v,(*e)->GetMethodID(e,vc,"setSystemUiVisibility","(I)V"),(jint)0x1706);
      (*e)->DeleteLocalRef(e,vc);(*e)->DeleteLocalRef(e,v);}
    (*e)->DeleteLocalRef(e,wc);(*e)->DeleteLocalRef(e,w);}
  (*e)->DeleteLocalRef(e,ac);
  if((*e)->ExceptionCheck(e))(*e)->ExceptionClear(e);}
static void focus_changed(ANativeActivity *a,int focused){if(focused)hide_bars(a);app_focused=focused;update_pause();}
static void paused(ANativeActivity *a){(void)a;app_resumed=0;update_pause();}
static void resumed(ANativeActivity *a){(void)a;app_resumed=1;update_pause();}

/* every event is taken so Android does not report the app as not responding; Back pauses instead of closing */
/* Android key codes of a Bluetooth controller (or keyboard) and the XInput button each one is */
static uint16_t key_bit(int k){switch(k){
  case 19:return PAD_UP; case 20:return PAD_DOWN; case 21:return PAD_LEFT; case 22:return PAD_RIGHT;
  case 23:case 66:case 62:case 96:case 54:return PAD_A;          /* centre, Enter, Space, A, Z */
  case 97:return PAD_B; case 99:case 52:return PAD_X; case 100:return PAD_Y;
  case 102:return 0x100; case 103:return 0x200;                  /* shoulders */
  case 106:return 0x40; case 107:return 0x80;                    /* stick clicks */
  case 108:return PAD_START; case 109:return PAD_BACK; default:return 0;}}
static int is_pad_source(int src){return (src&0x401)==0x401||(src&0x201)==0x201||(src&0x01000010)==0x01000010;}
/* every event is taken so Android does not report the app as not responding; Back pauses instead of closing */
static int on_input(int fd,int events,void *data){(void)fd;(void)events;AInputQueue *q=data;AInputEvent *e=0;
  while(AInputQueue_getEvent(q,&e)>=0){if(AInputQueue_preDispatchEvent(q,e))continue;int handled=0;
    int type=AInputEvent_getType(e),src=AInputEvent_getSource(e);
    if(type==AINPUT_EVENT_TYPE_MOTION&&(src&AINPUT_SOURCE_TOUCHSCREEN)==AINPUT_SOURCE_TOUCHSCREEN){pad_gamepad=0;touch(e);handled=1;}
    else if(type==AINPUT_EVENT_TYPE_MOTION&&(src&0x01000010)==0x01000010){   /* controller sticks, triggers, d-pad hat */
      float x=AMotionEvent_getAxisValue(e,0,0),y=AMotionEvent_getAxisValue(e,1,0),hx=AMotionEvent_getAxisValue(e,15,0),hy=AMotionEvent_getAxisValue(e,16,0);
      float lt=AMotionEvent_getAxisValue(e,17,0),rt=AMotionEvent_getAxisValue(e,18,0),br=AMotionEvent_getAxisValue(e,23,0),gs=AMotionEvent_getAxisValue(e,22,0);
      if(br>lt)lt=br;if(gs>rt)rt=gs;
      gp_lx=(int)(x*1000);gp_ly=(int)(-y*1000);gp_lt=(int)(lt*255);gp_rt=(int)(rt*255);
      gp_hat=(hx>0.5f?PAD_RIGHT:0)|(hx<-0.5f?PAD_LEFT:0)|(hy>0.5f?PAD_DOWN:0)|(hy<-0.5f?PAD_UP:0);
      if(x>0.3f||x<-0.3f||y>0.3f||y<-0.3f||gp_hat||rt>0.3f)pad_gamepad=1;
      handled=1;}
    else if(type==AINPUT_EVENT_TYPE_KEY){int k=AKeyEvent_getKeyCode(e),down=AKeyEvent_getAction(e)==AKEY_EVENT_ACTION_DOWN;
      if(k==AKEYCODE_BACK){
        if(down){__atomic_store_n(&tap_frame,frames,__ATOMIC_RELAXED);__atomic_store_n(&tapped,(uint16_t)PAD_START,__ATOMIC_RELAXED);}
        handled=1;}
      else if(k==104||k==105){if(k==105)gp_rt=down?255:0;else gp_lt=down?255:0;handled=1;if(is_pad_source(src))pad_gamepad=1;}
      else if(key_bit(k)){uint16_t bit=key_bit(k);
        if(down){__atomic_store_n(&tap_frame,frames,__ATOMIC_RELAXED);__atomic_store_n(&tapped,(uint16_t)bit,__ATOMIC_RELAXED);gp_keys|=bit;if(is_pad_source(src))pad_gamepad=1;}
        else gp_keys&=~bit;
        handled=1;}}
    AInputQueue_finishEvent(q,e,handled);}
  return 1;}
static void queue_created(ANativeActivity *a,AInputQueue *q){(void)a;AInputQueue_attachLooper(q,ALooper_forThread(),ALOOPER_POLL_CALLBACK,on_input,q);}
static void queue_destroyed(ANativeActivity *a,AInputQueue *q){(void)a;AInputQueue_detachLooper(q);}

void ANativeActivity_onCreate(ANativeActivity *a,void *state,size_t size){(void)state;(void)size;
  act=a;
  a->callbacks->onNativeWindowCreated=window_created;a->callbacks->onNativeWindowDestroyed=window_destroyed;
  a->callbacks->onWindowFocusChanged=focus_changed;
  a->callbacks->onPause=paused;a->callbacks->onResume=resumed;
  a->callbacks->onInputQueueCreated=queue_created;a->callbacks->onInputQueueDestroyed=queue_destroyed;
  ANativeActivity_setWindowFlags(a,AWINDOW_FLAG_KEEP_SCREEN_ON|AWINDOW_FLAG_FULLSCREEN,0);
  if(started)return;started=1;
  snprintf(dir,sizeof dir,"%s",a->internalDataPath);
  snprintf(extdir,sizeof extdir,"%s",a->externalDataPath?a->externalDataPath:a->internalDataPath);
  mkdir(dir,0700);mkdir(extdir,0700);open_log();
  pthread_t t;
  pthread_attr_t at;pthread_attr_init(&at);pthread_attr_setstacksize(&at,16<<20);
  pthread_create(&t,&at,game_thread,0);pthread_detach(t);}
