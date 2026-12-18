/* Direct3D 9 (the subset this game uses) on OpenGL ES 3.
   Android draws to the app window; elsewhere it renders off screen and writes screenshots (GFX_SHOTS=dir, GFX_EVERY=n).
   Every target is rendered with Direct3D's top row first in texture memory, so texture coordinates need no changes;
   the back buffer is flipped once when it is shown. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
#include <zlib.h>
#include "gfx.h"
#ifdef __ANDROID__
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/native_window.h>
#ifndef EGL_OPENGL_ES3_BIT
#define EGL_OPENGL_ES3_BIT 0x00000040
#endif
#else
#include "gl_min.h"
#endif
#include "../android/font.h"
#include "pad.h"
#include "touch_ui.h"
volatile int pad_run_on=1;
volatile int pad_gamepad;
volatile uint16_t pad_shown;

#define BW 1280
#define BH 720
#define MAXTEX 8192
typedef struct {int w,h,rt,used,dead; GLuint gl,fbo,depth; uint8_t*pix; int applied[4];} Tex;
static Tex TX[MAXTEX]; static int ntex=1; static int freeq[MAXTEX],nfreeq;

static struct {uint32_t rs[256]; uint32_t ss[16][16]; int tex[16]; int decl,vs,ps,rt; int vp[4]; const uint8_t*verts; uint32_t stride;
  float vsc[64][4],psc[8][4];} S;
static int inited;
static void state_defaults(void){static int done;if(done)return;done=1;
  S.rs[7]=1;S.rs[14]=1;S.rs[19]=2;S.rs[20]=1;S.rs[23]=4;S.rs[25]=8;S.rs[168]=15;S.rs[171]=1;
  for(int i=0;i<16;i++){S.tex[i]=-1;S.ss[i][1]=1;S.ss[i][2]=1;S.ss[i][5]=1;S.ss[i][6]=1;}
  S.vp[2]=BW;S.vp[3]=BH;TX[0].w=BW;TX[0].h=BH;TX[0].rt=1;TX[0].used=1;}

/* ---------------------------------------------------------------- EGL */
static EGLDisplay dpy; static EGLContext ctx; static EGLConfig cfg; static EGLSurface pbuf, wsurf;
static pthread_mutex_t winlock=PTHREAD_MUTEX_INITIALIZER; static void*newwin; static int wingen,surfgen;
static void*curwin; static __thread int have;
void gfx_set_window(void*w){
#ifdef __ANDROID__
  pthread_mutex_lock(&winlock);if(w)ANativeWindow_acquire(w);if(newwin)ANativeWindow_release(newwin);newwin=w;wingen++;pthread_mutex_unlock(&winlock);
#else
  (void)w;
#endif
}
static void die(const char*w){fprintf(stderr,"STOP: graphics: %s (EGL %x)\n",w,eglGetError());exit(7);}
static void acquire(void){
  if(have)return;
  if(!ctx){
#ifdef __ANDROID__
    dpy=eglGetDisplay(EGL_DEFAULT_DISPLAY);
#else
    dpy=eglGetPlatformDisplay(0x31DD /* surfaceless */,0,0);
#endif
    if(!eglInitialize(dpy,0,0))die("cannot initialise EGL");
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint at[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT
#ifdef __ANDROID__
      |EGL_WINDOW_BIT
#endif
      ,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLint n=0;if(!eglChooseConfig(dpy,at,&cfg,1,&n)||!n)die("no usable EGL config");
    EGLint ca[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};ctx=eglCreateContext(dpy,cfg,EGL_NO_CONTEXT,ca);if(ctx==EGL_NO_CONTEXT)die("no OpenGL ES 3 context");
    EGLint pa[]={EGL_WIDTH,4,EGL_HEIGHT,4,EGL_NONE};pbuf=eglCreatePbufferSurface(dpy,cfg,pa);if(pbuf==EGL_NO_SURFACE)die("no pbuffer");
  }
  EGLSurface s=wsurf?wsurf:pbuf;
  if(!eglMakeCurrent(dpy,s,s,ctx)){s=pbuf;if(!eglMakeCurrent(dpy,s,s,ctx))die("cannot make the context current");}
  have=1;
}
void gfx_release(void){if(have){eglMakeCurrent(dpy,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);have=0;}}

#ifdef __ANDROID__
/* returns once there is a window to draw into; the game is paused while the app is in the background */
extern volatile uint64_t port_paused_ns;
static void window_surface(void){
  struct timespec w0;int waited=0;
  for(;;){pthread_mutex_lock(&winlock);
    if(surfgen!=wingen){
      if(wsurf){eglMakeCurrent(dpy,pbuf,pbuf,ctx);eglDestroySurface(dpy,wsurf);wsurf=0;}
      if(curwin){ANativeWindow_release(curwin);curwin=0;}
      surfgen=wingen;
      if(newwin){curwin=newwin;ANativeWindow_acquire(curwin);
        EGLint fmt;eglGetConfigAttrib(dpy,cfg,EGL_NATIVE_VISUAL_ID,&fmt);ANativeWindow_setBuffersGeometry(curwin,0,0,fmt);
        wsurf=eglCreateWindowSurface(dpy,cfg,curwin,0);if(!wsurf)fprintf(stderr,"graphics: cannot create window surface (%x)\n",eglGetError());}
      if(wsurf){eglMakeCurrent(dpy,wsurf,wsurf,ctx);eglSwapInterval(dpy,1);}}
    pthread_mutex_unlock(&winlock);
    if(wsurf){if(waited){struct timespec w1;clock_gettime(CLOCK_MONOTONIC,&w1);
        port_paused_ns+=(uint64_t)(w1.tv_sec-w0.tv_sec)*1000000000ull+(w1.tv_nsec-w0.tv_nsec);}return;}
    if(!waited){waited=1;clock_gettime(CLOCK_MONOTONIC,&w0);}
    usleep(100000);}
}
#endif

/* ---------------------------------------------------------------- PNG */
static uint32_t be32(const uint8_t*p){return (uint32_t)p[0]<<24|p[1]<<16|p[2]<<8|p[3];}
static uint8_t*png_decode(const uint8_t*d,uint32_t n,int*W,int*H){
  if(n<33||memcmp(d,"\x89PNG\r\n\x1a\n",8))return 0;
  uint32_t w=be32(d+16),h=be32(d+20);int depth=d[24],type=d[25],lace=d[28];
  if(!w||!h||w>8192||h>8192||lace>1||depth==16)return 0;
  int ch=type==0?1:type==2?3:type==3?1:type==4?2:type==6?4:0;if(!ch)return 0;
  uint8_t pal[256][4];memset(pal,255,sizeof pal);int key[3]={-1,-1,-1};
  uint8_t*z=malloc(n);uint32_t zn=0;
  for(uint32_t p=8;p+12<=n;){uint32_t len=be32(d+p);if(len>n-p-12)break;const uint8_t*c=d+p+8;const uint8_t*t=d+p+4;
    if(!memcmp(t,"IDAT",4)){memcpy(z+zn,c,len);zn+=len;}
    else if(!memcmp(t,"PLTE",4))for(uint32_t i=0;i<len/3&&i<256;i++){memcpy(pal[i],c+3*i,3);}
    else if(!memcmp(t,"tRNS",4)){if(type==3)for(uint32_t i=0;i<len&&i<256;i++)pal[i][3]=c[i];else if(type==0&&len>=2)key[0]=key[1]=key[2]=c[1];else if(type==2&&len>=6){key[0]=c[1];key[1]=c[3];key[2]=c[5];}}
    else if(!memcmp(t,"IEND",4))break;
    p+=12+len;}
  static const int A7[7][4]={{0,0,8,8},{4,0,8,8},{0,4,4,8},{2,0,4,4},{0,2,2,4},{1,0,2,2},{0,1,1,2}},ONE[1][4]={{0,0,1,1}};   /* x0,y0,dx,dy */
  const int(*pass)[4]=lace?A7:ONE;int npass=lace?7:1;int bpp=(ch*depth+7)/8;
#define PASS_SIZE(i) uint32_t pw=w>(uint32_t)pass[i][0]?(w-pass[i][0]+pass[i][2]-1)/pass[i][2]:0,ph=h>(uint32_t)pass[i][1]?(h-pass[i][1]+pass[i][3]-1)/pass[i][3]:0;size_t row=((size_t)pw*ch*depth+7)/8
  size_t total=0;for(int i=0;i<npass;i++){PASS_SIZE(i);if(pw&&ph)total+=(row+1)*ph;}
  uint8_t*raw=malloc(total);uLongf rn=total;
  int ok=uncompress(raw,&rn,z,zn)==Z_OK&&rn==total;free(z);
  if(!ok){free(raw);return 0;}
  uint8_t*out=malloc((size_t)w*h*4),*prev=calloc(((size_t)w*ch*depth+7)/8,1),*src=raw;
  for(int i=0;i<npass;i++){PASS_SIZE(i);if(!pw||!ph)continue;memset(prev,0,row);
  for(uint32_t y=0;y<ph;y++,src+=row+1){uint8_t*line=src+1;int f=src[0];
    for(size_t x=0;x<row;x++){int a=x>=(size_t)bpp?line[x-bpp]:0,b=prev[x],c=x>=(size_t)bpp?prev[x-bpp]:0,v=0;
      if(f==1)v=a;else if(f==2)v=b;else if(f==3)v=(a+b)/2;else if(f==4){int p=a+b-c,pa=abs(p-a),pb=abs(p-b),pc=abs(p-c);v=pa<=pb&&pa<=pc?a:pb<=pc?b:c;}
      line[x]+=v;}
    memcpy(prev,line,row);
    for(uint32_t x=0;x<pw;x++){uint8_t*o=out+((size_t)(pass[i][1]+y*pass[i][3])*w+pass[i][0]+x*pass[i][2])*4;
      if(depth<8){int v=(line[x*depth/8]>>(8-depth-(x*depth)%8))&((1<<depth)-1);
        if(type==3)memcpy(o,pal[v],4);else{int g=v*255/((1<<depth)-1);o[0]=o[1]=o[2]=g;o[3]=v==key[0]?0:255;}continue;}
      const uint8_t*s=line+x*ch;
      if(type==6)memcpy(o,s,4);
      else if(type==2){memcpy(o,s,3);o[3]=(s[0]==key[0]&&s[1]==key[1]&&s[2]==key[2])?0:255;}
      else if(type==3)memcpy(o,pal[s[0]],4);
      else if(type==4){o[0]=o[1]=o[2]=s[0];o[3]=s[1];}
      else{o[0]=o[1]=o[2]=s[0];o[3]=s[0]==key[0]?0:255;}}}}
#undef PASS_SIZE
  free(prev);free(raw);*W=w;*H=h;return out;}

/* ---------------------------------------------------------------- textures */
int gfx_tex_new(int w,int h,int rt){state_defaults();int id;
  pthread_mutex_lock(&winlock);
  for(id=1;id<ntex;id++)if(!TX[id].used)break;
  if(id==ntex){if(ntex>=MAXTEX){pthread_mutex_unlock(&winlock);fprintf(stderr,"STOP: too many textures\n");exit(7);}ntex++;}
  memset(&TX[id],0,sizeof(Tex));TX[id].used=1;TX[id].w=w;TX[id].h=h;TX[id].rt=rt;
  pthread_mutex_unlock(&winlock);return id;}
void gfx_tex_image(int id,const uint8_t*data,uint32_t n,uint32_t key){
  if(id<=0)return;int w,h;uint8_t*p=png_decode(data,n,&w,&h);
  if(!p){static int warn;if(warn++<10)fprintf(stderr,"graphics: texture not supported (%02x %02x, %u bytes, depth %d type %d interlace %d, %ux%u)\n",data[0],data[1],n,data[24],data[25],data[28],be32(data+16),be32(data+20));return;}
  if(key)for(size_t i=0;i<(size_t)w*h;i++){uint8_t*o=p+4*i;if(((uint32_t)o[3]<<24|o[0]<<16|o[1]<<8|o[2])==key)memset(o,0,4);}
  free(TX[id].pix);TX[id].pix=p;TX[id].w=w;TX[id].h=h;}
void gfx_tex_free(int id){if(id>0&&TX[id].used&&!TX[id].dead){TX[id].dead=1;freeq[nfreeq++]=id;}}
static void reap(void){while(nfreeq){int id=freeq[--nfreeq];Tex*t=&TX[id];if(t->gl)glDeleteTextures(1,&t->gl);if(t->fbo)glDeleteFramebuffers(1,&t->fbo);if(t->depth)glDeleteRenderbuffers(1,&t->depth);free(t->pix);memset(t,0,sizeof *t);}}
static Tex*tex_gl(int id){Tex*t=&TX[id];
  if(!t->gl){glGenTextures(1,&t->gl);glActiveTexture(GL_TEXTURE15);glBindTexture(GL_TEXTURE_2D,t->gl);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,t->w,t->h,0,GL_RGBA,GL_UNSIGNED_BYTE,t->pix);
    free(t->pix);t->pix=0;memset(t->applied,0,sizeof t->applied);}
  else if(t->pix){glActiveTexture(GL_TEXTURE15);glBindTexture(GL_TEXTURE_2D,t->gl);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,t->w,t->h,0,GL_RGBA,GL_UNSIGNED_BYTE,t->pix);free(t->pix);t->pix=0;}
  return t;}
static void bind_target(int id){Tex*t=&TX[id];
  if(!t->fbo){tex_gl(id);glGenFramebuffers(1,&t->fbo);glBindFramebuffer(GL_FRAMEBUFFER,t->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t->gl,0);
    if(id==0){glGenRenderbuffers(1,&t->depth);glBindRenderbuffer(GL_RENDERBUFFER,t->depth);glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,t->w,t->h);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,t->depth);}
    if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)fprintf(stderr,"graphics: render target %dx%d is incomplete\n",t->w,t->h);
    glClearColor(0,0,0,1);glDisable(GL_SCISSOR_TEST);glDepthMask(1);glClearDepthf(1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);}
  glBindFramebuffer(GL_FRAMEBUFFER,t->fbo);}
void gfx_set_rt(int id){state_defaults();S.rt=id;S.vp[0]=S.vp[1]=0;S.vp[2]=TX[id].w;S.vp[3]=TX[id].h;}

/* ---------------------------------------------------------------- shaders: HLSL fragments -> GLSL */
typedef struct {char*src; int vertex; GLuint gl; int failed;} Shader;
static Shader SH[512];
typedef struct {int vs,ps; GLuint p; GLint c_vs,c_ps,vpsize,atest,s[16]; unsigned vsver,psver;} Prog;
static Prog PR[256]; static int npr;

static const char*PS_LIB=
"vec4 cFinal,cColor1,cColor2,cVertexColor,cOutColor,vPos;vec2 vTexCoord;\n"
"void _fragPosIn(vec4 p){vPos=p;}\nvoid _fragColorIn(vec4 k){cVertexColor=k;}\nvoid _fragTexCoordToRegister(vec2 t){vTexCoord=t;}\n"
"void _fragChannel1FromVertexColor(vec4 k){cColor1=k;}\nvoid _fragChannel2FromVertexColor(vec4 k){cColor2=k;}\n"
"void _fragChannel1FromOutColor(){cColor1=cOutColor;}\nvoid _fragChannel2FromOutColor(){cColor2=cOutColor;}\n"
"void _fragChannel1FromConstant(vec4 k){cColor1=k;}\nvoid _fragChannel2FromConstant(vec4 k){cColor2=k;}\n"
"void _fragChannel1FromTexture(sampler2D t){cColor1=texture(t,vTexCoord);}\nvoid _fragChannel2FromTexture(sampler2D t){cColor2=texture(t,vTexCoord);}\n"
"void _fragChannel1ToOpRegister(){cOutColor=cColor1;}\nvoid _fragChannel2ToOpRegister(){cOutColor=cColor2;}\n"
"void _fragModulateColors(){cOutColor=cColor1*cColor2;}\nvoid _fragAddColors(){cOutColor=cColor1+cColor2;}\n"
"void _fragMulAddChannel1(){cOutColor=cColor1*c[0]+c[2];}\n"
"void _fragLerpColors(float a){cOutColor=vec4(mix(cColor1.rgb,cColor2.rgb,a),cColor1.a);}\n"
"void _fragLerpColorsKeepAlpha1(float a){cOutColor=vec4(mix(cColor1.rgb,cColor2.rgb,a),cColor1.a);}\n"
"void _fragLerpColorsKeepAlpha2(float a){cOutColor=vec4(mix(cColor1.rgb,cColor2.rgb,a),cColor2.a);}\n"
"void _fragOutputColor(){cFinal=cOutColor;}\nvoid _fragOutputChannel1(){cFinal=cColor1;}\nvoid _fragOutputChannel2(){cFinal=cColor2;}\n"
"void _fragChannel1FogLinear(){cOutColor*=1.0-clamp(c[5].y*c[5].x,0.0,1.0);}\nvoid _fragChannel2FogLinear(){cOutColor*=1.0-clamp(c[5].y*c[5].x,0.0,1.0);}\n";

typedef struct {char*p;size_t n,cap;} Str;
static void sadd(Str*s,const char*t){size_t l=strlen(t);if(s->n+l+1>s->cap){s->cap=(s->n+l+1)*2;s->p=realloc(s->p,s->cap);}memcpy(s->p+s->n,t,l+1);s->n+=l;}
static char*trim(char*a){while(isspace((unsigned char)*a))a++;char*e=a+strlen(a);while(e>a&&isspace((unsigned char)e[-1]))*--e=0;return a;}

static struct {char name[48],glsl[24];} VAR[16]; static int nvar;
static const char*arg_glsl(const char*a,char*buf){
  for(int i=0;i<nvar;i++)if(!strcmp(a,VAR[i].name))return VAR[i].glsl;
  int k;
  if(sscanf(a,"texture%d",&k)==1){sprintf(buf,"s%d",k);return buf;}
  if(sscanf(a,"cColorConstant%d",&k)==1){sprintf(buf,"c[%d]",k-1);return buf;}
  if(!strncmp(a,"vShaderParams",13)){sprintf(buf,"c[3].%c",a[13]=='.'?a[14]:'x');return buf;}
  if(!strcmp(a,"cFogColor"))return "c[4]";
  if(isdigit((unsigned char)*a)){sprintf(buf,"%g",atof(a));if(!strchr(buf,'.')&&!strchr(buf,'e'))strcat(buf,".0");return buf;}
  return 0;}

/* turns the composed _fragMain into GLSL; returns malloc'd text or NULL */
static char*translate(const char*src,int*vertex){
  const char*m=0,*q=src;while((q=strstr(q,"void _fragMain("))){m=q;q++;}
  if(!m)return 0;
  const char*po=strchr(m,'('),*pc=strchr(m,')'),*bo=pc?strchr(pc,'{'):0,*bc=bo?strchr(bo,'}'):0;
  if(!bc)return 0;
  char*sig=strndup(po+1,pc-po-1),*body=strndup(bo+1,bc-bo-1);
  *vertex=strstr(sig,"out float4 cFinalColor")==0;
  nvar=0;char*save=0;
  for(char*p=strtok_r(sig,",",&save);p&&nvar<16;p=strtok_r(0,",",&save)){
    char dir[8],type[16],name[48],sem[32]="";p=trim(p);
    if(sscanf(p,"%7s %15s %47[A-Za-z0-9_] : %31s",dir,type,name,sem)<3)continue;
    int k=0;char*d=sem+strlen(sem);while(d>sem&&isdigit((unsigned char)d[-1]))d--;k=atoi(d);
    const char*g=0;int out=!strcmp(dir,"out");
    if(!strncmp(sem,"POSITION",8))g=*vertex?(out?"o_pos":"a_pos"):"v_pos";
    else if(!strncmp(sem,"TEXCOORD",8))g=*vertex?(out?(k?"v_uv1":"v_uv0"):"a_uv"):(k?"v_uv1":"v_uv0");
    else if(!strncmp(sem,"COLOR",5))g=*vertex?(out?"v_col":"a_col.bgra"):(out?"o_color":"v_col");
    if(g){strcpy(VAR[nvar].name,name);strcpy(VAR[nvar].glsl,g);nvar++;}}
  Str s={0,0,0};
  sadd(&s,"#version 300 es\nprecision highp float;\nprecision highp int;\nprecision mediump sampler2D;\n");
  if(*vertex)sadd(&s,"uniform vec4 c[64];uniform vec2 u_vp;\nin vec4 a_pos;in vec2 a_uv;in vec4 a_col;\nout vec2 v_uv0;out vec2 v_uv1;out vec4 v_col;\nvoid main(){vec4 o_pos=a_pos;v_uv0=a_uv;v_uv1=a_uv;v_col=a_col.bgra;\n");
  else{sadd(&s,"uniform vec4 c[8];uniform vec2 u_atest;\n");
    for(int i=0;i<16;i++){char t[64];sprintf(t,"uniform sampler2D s%d;",i);sadd(&s,t);}
    sadd(&s,"\nin vec2 v_uv0;in vec2 v_uv1;in vec4 v_col;out vec4 o_color;\n");sadd(&s,PS_LIB);
    sadd(&s,"void main(){vec4 v_pos=vec4(0.0);cFinal=cColor1=cColor2=cOutColor=vec4(0.0);cVertexColor=v_col;vTexCoord=v_uv0;\n");}
  /* statements */
  int ok=1;char*save2=0;
  /* drop comments */
  for(char*p=body;(p=strstr(p,"//"));){while(*p&&*p!='\n')*p++=' ';}
  for(char*st=strtok_r(body,";",&save2);st&&ok;st=strtok_r(0,";",&save2)){
    st=trim(st);if(!*st)continue;
    if(!strncmp(st,"cFinalColor",11)){sadd(&s,"o_color=cFinal;\n");continue;}
    char*o=strchr(st,'('),*e=strrchr(st,')');
    if(!o||!e){ok=0;fprintf(stderr,"graphics: shader statement not supported: %s\n",st);break;}
    *o=0;*e=0;char*fn=trim(st);char*args[6];int na=0;char*save3=0;
    for(char*a=strtok_r(o+1,",",&save3);a&&na<6;a=strtok_r(0,",",&save3))args[na++]=trim(a);
    char b[6][32];const char*g[6];
    if(*vertex){
      char line[256];int k;
      if(!strcmp(fn,"_fragPosTrans")&&na==2){sadd(&s,"o_pos=vec4(dot(a_pos,c[0]),dot(a_pos,c[1]),dot(a_pos,c[2]),dot(a_pos,c[3]));\n");continue;}
      if((!strcmp(fn,"_fragTexCoordOut")||!strcmp(fn,"_fragColor"))&&na==2){g[0]=arg_glsl(args[0],b[0]);g[1]=arg_glsl(args[1],b[1]);
        if(g[0]&&g[1]){snprintf(line,sizeof line,"%s=%s;\n",g[1],g[0]);sadd(&s,line);continue;}}
      int two=!strcmp(fn,"_fragTransformTexCoordMat2x4");
      if((two||!strcmp(fn,"_fragTransformTexCoordMat3x4"))&&na==3&&sscanf(args[2],two?"mat2x4TexGen%d":"mat3x4TexGen%d",&k)==1){
        g[0]=arg_glsl(args[0],b[0]);g[1]=arg_glsl(args[1],b[1]);int r=two?28+2*k:4+3*k;
        if(g[0]&&g[1]){snprintf(line,sizeof line,"%s=vec2(dot(vec3(%s,1.0),c[%d].xyz),dot(vec3(%s,1.0),c[%d].xyz));\n",g[1],g[0],r,g[0],r+1);sadd(&s,line);continue;}}
      ok=0;fprintf(stderr,"graphics: vertex shader step not supported: %s\n",fn);break;}
    else{
      if(!strstr(PS_LIB,fn)){ok=0;fprintf(stderr,"graphics: pixel shader step not supported: %s\n",fn);break;}
      sadd(&s,fn);sadd(&s,"(");
      for(int i=0;i<na;i++){g[i]=arg_glsl(args[i],b[i]);if(!g[i]){ok=0;fprintf(stderr,"graphics: shader argument not supported: %s\n",args[i]);g[i]="0.0";}if(i)sadd(&s,",");sadd(&s,g[i]);}
      sadd(&s,");\n");}}
  if(*vertex)sadd(&s,"o_pos.x+=o_pos.w/u_vp.x;o_pos.y-=o_pos.w/u_vp.y;\n" /* D3D9 pixel centres */
                     "gl_Position=vec4(o_pos.x,-o_pos.y,2.0*o_pos.z-o_pos.w,o_pos.w);}\n");
  else sadd(&s,"if(u_atest.x>0.0){float a=o_color.a,r=u_atest.y;int f=int(u_atest.x);\n"
               "bool pass=f==8||(f==5&&a>r)||(f==7&&a>=r)||(f==2&&a<r)||(f==4&&a<=r)||(f==3&&a==r)||(f==6&&a!=r);if(!pass)discard;}}\n");
  free(sig);free(body);
  if(!ok){free(s.p);return 0;}
  return s.p;}

/* vertex and pixel constants are both called c in HLSL; the two stages need distinct uniform names in GL */
static void rename_ps_constants(char*src){for(char*p=src;(p=strstr(p,"c["));p+=2)if(p==src||!(isalnum((unsigned char)p[-1])||p[-1]=='_'))*p='k';}

void gfx_shader(int id,const char*hlsl,uint32_t len){
  if(id<0||id>=512)return;char*t=strndup(hlsl,len);int v=0;free(SH[id].src);SH[id].src=translate(t,&v);if(SH[id].src&&!v)rename_ps_constants(SH[id].src);SH[id].vertex=v;SH[id].failed=!SH[id].src;free(t);
  if(getenv("GFX_DUMP")&&SH[id].src){char f[256];snprintf(f,sizeof f,"%s/%02d.%s",getenv("GFX_DUMP"),id,v?"vert":"frag");FILE*o=fopen(f,"w");if(o){fputs(SH[id].src,o);fclose(o);}}}
static GLuint compile(int id){Shader*s=&SH[id];
  if(s->gl||s->failed||!s->src)return s->gl;
  GLuint h=glCreateShader(s->vertex?GL_VERTEX_SHADER:GL_FRAGMENT_SHADER);const char*p=s->src;glShaderSource(h,1,&p,0);glCompileShader(h);
  GLint ok;glGetShaderiv(h,GL_COMPILE_STATUS,&ok);
  if(!ok){char log[800];glGetShaderInfoLog(h,sizeof log,0,log);fprintf(stderr,"graphics: shader %d does not compile: %s\n",id,log);s->failed=1;return 0;}
  return s->gl=h;}
static Prog*program(int vs,int ps){
  for(int i=0;i<npr;i++)if(PR[i].vs==vs&&PR[i].ps==ps)return PR[i].p?&PR[i]:0;
  if(npr>=256)return 0;Prog*r=&PR[npr++];r->vs=vs;r->ps=ps;
  GLuint v=compile(vs),f=compile(ps);if(!v||!f)return 0;
  GLuint p=glCreateProgram();glAttachShader(p,v);glAttachShader(p,f);
  glBindAttribLocation(p,0,"a_pos");glBindAttribLocation(p,1,"a_uv");glBindAttribLocation(p,2,"a_col");glLinkProgram(p);
  GLint ok;glGetProgramiv(p,GL_LINK_STATUS,&ok);
  if(!ok){char log[800];glGetProgramInfoLog(p,sizeof log,0,log);fprintf(stderr,"graphics: shaders %d+%d do not link: %s\n",vs,ps,log);return 0;}
  r->p=p;glUseProgram(p);
  r->c_vs=glGetUniformLocation(p,"c[0]");r->c_ps=glGetUniformLocation(p,"k[0]");r->vpsize=glGetUniformLocation(p,"u_vp");r->atest=glGetUniformLocation(p,"u_atest");
  for(int i=0;i<16;i++){char n[8];sprintf(n,"s%d",i);r->s[i]=glGetUniformLocation(p,n);if(r->s[i]>=0)glUniform1i(r->s[i],i);}
  return r;}

/* ---------------------------------------------------------------- state */
typedef struct {int off,type,usage;} Elem; static struct {int n;Elem e[8];} DECL[64]; static int ndecl=1;
int gfx_decl(const uint8_t*p){if(ndecl>=64)return 0;int n=0;
  for(;n<8&&!(p[0]==0xff&&p[1]==0);p+=8){DECL[ndecl].e[n].off=p[2]|p[3]<<8;DECL[ndecl].e[n].type=p[4];DECL[ndecl].e[n].usage=p[6]|p[7]<<8;n++;}
  DECL[ndecl].n=n;return ndecl++;}
void gfx_set_decl(int d){S.decl=d;} void gfx_set_vs(int s){S.vs=s;} void gfx_set_ps(int s){S.ps=s;}
void gfx_set_texture(int st,int id){state_defaults();if(st>=0&&st<16)S.tex[st]=id;}
void gfx_viewport(int x,int y,int w,int h){state_defaults();S.vp[0]=x;S.vp[1]=y;S.vp[2]=w;S.vp[3]=h;}
void gfx_rs(uint32_t s,uint32_t v){state_defaults();if(s<256)S.rs[s]=v;}
void gfx_ss(uint32_t st,uint32_t t,uint32_t v){state_defaults();if(st<16&&t<16)S.ss[st][t]=v;}
static unsigned vsver=1,psver=1;
void gfx_const(int pix,uint32_t reg,const void*p,uint32_t n){uint32_t max=pix?8:64;if(reg>=max)return;if(n>max-reg)n=max-reg;
  float(*d)[4]=pix?S.psc:S.vsc;if(memcmp(d[reg],p,16*n)){memcpy(d[reg],p,16*n);if(pix)psver++;else vsver++;}}
void gfx_stream(const uint8_t*v,uint32_t stride){S.verts=v;S.stride=stride;}

static void scissor_to_viewport(void){glViewport(S.vp[0],S.vp[1],S.vp[2],S.vp[3]);glScissor(S.vp[0],S.vp[1],S.vp[2],S.vp[3]);}
void gfx_clear(uint32_t flags,uint32_t argb,float z){
  state_defaults();acquire();bind_target(S.rt);scissor_to_viewport();glEnable(GL_SCISSOR_TEST);
  GLbitfield m=0;
  if(flags&1){glColorMask(1,1,1,1);glClearColor((argb>>16&255)/255.f,(argb>>8&255)/255.f,(argb&255)/255.f,(argb>>24)/255.f);m|=GL_COLOR_BUFFER_BIT;}
  if(flags&2){glDepthMask(1);glClearDepthf(z);m|=GL_DEPTH_BUFFER_BIT;}
  glClear(m);}

static GLenum blend_factor(uint32_t f){static const GLenum t[]={GL_ONE,GL_ZERO,GL_ONE,GL_SRC_COLOR,GL_ONE_MINUS_SRC_COLOR,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,
  GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA,GL_DST_COLOR,GL_ONE_MINUS_DST_COLOR,GL_SRC_ALPHA_SATURATE};return f<12?t[f]:GL_ONE;}
static GLuint black;
static unsigned long ndraw, nskipped;
void gfx_draw(uint32_t type,uint32_t start,uint32_t count){
  state_defaults();acquire();
  if(!S.stride||!S.verts||!count){nskipped++;return;}
  Prog*p=program(S.vs,S.ps);if(!p){nskipped++;return;}
  bind_target(S.rt);scissor_to_viewport();glDisable(GL_SCISSOR_TEST);
  glUseProgram(p->p);
  for(int i=0;i<16;i++)if(p->s[i]>=0){
    int id=S.tex[i];
    if(id>=0&&TX[id].used&&id!=S.rt){Tex*t=tex_gl(id);glActiveTexture(GL_TEXTURE0+i);glBindTexture(GL_TEXTURE_2D,t->gl);
      int want[4]={S.ss[i][1]==3?GL_CLAMP_TO_EDGE:S.ss[i][1]==2?GL_MIRRORED_REPEAT:GL_REPEAT,
                   S.ss[i][2]==3?GL_CLAMP_TO_EDGE:S.ss[i][2]==2?GL_MIRRORED_REPEAT:GL_REPEAT,
                   S.ss[i][5]>=2?GL_LINEAR:GL_NEAREST,S.ss[i][6]>=2?GL_LINEAR:GL_NEAREST};
      static const GLenum pn[4]={GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_MAG_FILTER,GL_TEXTURE_MIN_FILTER};
      for(int k=0;k<4;k++)if(t->applied[k]!=want[k]){glTexParameteri(GL_TEXTURE_2D,pn[k],want[k]);t->applied[k]=want[k];}}
    else{if(!black){static const uint8_t px[4]={0,0,0,255};glGenTextures(1,&black);glActiveTexture(GL_TEXTURE15);glBindTexture(GL_TEXTURE_2D,black);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,px);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);}
      glActiveTexture(GL_TEXTURE0+i);glBindTexture(GL_TEXTURE_2D,black);}}
  if(p->c_vs>=0&&p->vsver!=vsver){glUniform4fv(p->c_vs,64,&S.vsc[0][0]);p->vsver=vsver;}
  if(p->c_ps>=0&&p->psver!=psver){glUniform4fv(p->c_ps,8,&S.psc[0][0]);p->psver=psver;}
  glUniform2f(p->vpsize,S.vp[2],S.vp[3]);
  if(p->atest>=0)glUniform2f(p->atest,S.rs[15]?S.rs[25]:0,(S.rs[24]&255)/255.f);
  if(S.rs[27]){glEnable(GL_BLEND);glBlendFunc(blend_factor(S.rs[19]),blend_factor(S.rs[20]));
    glBlendEquation(S.rs[171]==2?GL_FUNC_SUBTRACT:S.rs[171]==3?GL_FUNC_REVERSE_SUBTRACT:S.rs[171]==4?GL_MIN:S.rs[171]==5?GL_MAX:GL_FUNC_ADD);}
  else glDisable(GL_BLEND);
  if(S.rs[7]&&S.rt==0){glEnable(GL_DEPTH_TEST);glDepthFunc(0x1FF+(S.rs[23]>=1&&S.rs[23]<=8?S.rs[23]:8));glDepthMask(S.rs[14]!=0);}else glDisable(GL_DEPTH_TEST);
  glColorMask(S.rs[168]&1,S.rs[168]>>1&1,S.rs[168]>>2&1,S.rs[168]>>3&1);
  glDisable(GL_CULL_FACE);
  glDisableVertexAttribArray(0);glDisableVertexAttribArray(1);glDisableVertexAttribArray(2);
  glVertexAttrib4f(0,0,0,0,1);glVertexAttrib4f(1,0,0,0,1);glVertexAttrib4f(2,1,1,1,1);
  const uint8_t*base=S.verts+(size_t)start*S.stride;
  for(int i=0;i<DECL[S.decl].n;i++){Elem*e=&DECL[S.decl].e[i];int loc=(e->usage&255)==0?0:(e->usage&255)==5?1:(e->usage&255)==10?2:-1;if(loc<0)continue;
    glEnableVertexAttribArray(loc);
    if(e->type==4)glVertexAttribPointer(loc,4,GL_UNSIGNED_BYTE,1,S.stride,base+e->off);
    else glVertexAttribPointer(loc,(e->type&3)+1,GL_FLOAT,0,S.stride,base+e->off);}
  GLenum mode=type==1?GL_POINTS:type==2?GL_LINES:type==3?GL_LINE_STRIP:type==4?GL_TRIANGLES:type==5?GL_TRIANGLE_STRIP:GL_TRIANGLE_FAN;
  int nv=type==1?count:type==2?count*2:type==3?count+1:type==4?count*3:count+2;
  glDrawArrays(mode,0,nv);ndraw++;}

/* ---------------------------------------------------------------- showing frames */
static GLuint quad_prog,img_tex,fps_tex;
static float quad_opacity=1.0f;
static void quad(GLuint tex,int x,int y,int w,int h,int linear,int alpha){
  if(!quad_prog){
    const char*vs="#version 300 es\nout vec2 uv;void main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1);uv=vec2(p.x,p.y);gl_Position=vec4(p.x*2.0-1.0,1.0-p.y*2.0,0.0,1.0);}";
    const char*fs="#version 300 es\nprecision mediump float;in vec2 uv;uniform sampler2D t;uniform float opaque;uniform float shade;out vec4 o;void main(){vec4 k=texture(t,uv);o=vec4(k.rgb,max(k.a*shade,opaque));}";
    GLuint v=glCreateShader(GL_VERTEX_SHADER),f=glCreateShader(GL_FRAGMENT_SHADER);glShaderSource(v,1,&vs,0);glShaderSource(f,1,&fs,0);glCompileShader(v);glCompileShader(f);
    quad_prog=glCreateProgram();glAttachShader(quad_prog,v);glAttachShader(quad_prog,f);glLinkProgram(quad_prog);}
  glUseProgram(quad_prog);glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,tex);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,linear?GL_LINEAR:GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,linear?GL_LINEAR:GL_NEAREST);
  if(tex==TX[0].gl)TX[0].applied[2]=TX[0].applied[3]=0;
  glUniform1f(glGetUniformLocation(quad_prog,"opaque"),alpha?0.0f:1.0f);glUniform1f(glGetUniformLocation(quad_prog,"shade"),quad_opacity);
  glViewport(x,y,w,h);if(alpha){glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);}else glDisable(GL_BLEND);glDisable(GL_DEPTH_TEST);glDisable(GL_SCISSOR_TEST);glColorMask(1,1,1,1);
  glDisableVertexAttribArray(0);glDisableVertexAttribArray(1);glDisableVertexAttribArray(2);
  glDrawArrays(GL_TRIANGLE_STRIP,0,4);}
static void upload(GLuint*t,const uint32_t*rgba,int w,int h){
  if(!*t){glGenTextures(1,t);}glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,*t);
  glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);}
#ifdef __ANDROID__
/* 16:9 image centred in the window */
static void present_texture(GLuint tex,int linear){
  EGLint W=BW,H=BH;eglQuerySurface(dpy,wsurf,EGL_WIDTH,&W);eglQuerySurface(dpy,wsurf,EGL_HEIGHT,&H);
  int w=W,h=W*9/16;if(h>H){h=H;w=H*16/9;}
  glBindFramebuffer(GL_FRAMEBUFFER,0);glDisable(GL_SCISSOR_TEST);glColorMask(1,1,1,1);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
  quad(tex,(W-w)/2,(H-h)/2,w,h,linear,0);}
#endif
static void overlay(const char*s){
  static uint32_t buf[FW*24*FH];for(int i=0;i<FW*24*FH;i++)buf[i]=0xff000000;
  for(int c=0;s[c]&&c<23;c++){int ch=(unsigned char)s[c];if(ch<32||ch>126)ch='?';
    for(int r=0;r<FH;r++)for(int k=0;k<FW;k++)if(font[ch-32][r]&(1u<<k))buf[r*FW*24+2+c*FW+k]=0xff40ff40;}
  upload(&fps_tex,buf,FW*24,FH);}
/* one translucent disc with a centred label */
#ifdef __ANDROID__
static void draw_controls(void){
  if(pad_gamepad)return;
  static GLuint tex[NICONS];static uint32_t px[UI_D*UI_D];
  if(!tex[0])for(int k=0;k<NICONS;k++){ui_icon(k,px);upload(&tex[k],px,UI_D,UI_D);}
  EGLint W=BW,H=BH;eglQuerySurface(dpy,wsurf,EGL_WIDTH,&W);eglQuerySurface(dpy,wsurf,EGL_HEIGHT,&H);
  uint16_t down=pad_shown;
  for(int k=0;k<NPADBUTTONS;k++){const PadButton*p=&PAD_BUTTONS[k];int on=(down&p->bit)!=0;
    float cx=(p->x<0?(float)W/H+p->x:p->x)*H,cy=p->y*H,r=p->r*H*(on?1.08f:1.0f);
    quad_opacity=on?0.90f:p->bit==PAD_TOGGLE?(pad_run_on?0.60f:0.22f):k<PAD_FIRST_SMALL?0.34f:0.30f;
    quad(tex[p->icon],cx-r,H-cy-r,2*r,2*r,1,1);}
  quad_opacity=1.0f;}
#endif
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}

void gfx_present(unsigned long frame){
  state_defaults();acquire();reap();bind_target(0);
#ifdef __ANDROID__
  window_surface();present_texture(tex_gl(0)->gl,1);
  draw_controls();
  eglSwapBuffers(dpy,wsurf);
#else
  const char*dir=getenv("GFX_SHOTS"),*ev=getenv("GFX_EVERY");int every=ev?atoi(ev):60;
  if(dir&&every>0&&frame%every==0){uint8_t*px=malloc(BW*BH*4);bind_target(0);glReadPixels(0,0,BW,BH,GL_RGBA,GL_UNSIGNED_BYTE,px);
    char f[256];snprintf(f,sizeof f,"%s/%05lu.ppm",dir,frame);FILE*o=fopen(f,"wb");if(o){fprintf(o,"P6 %d %d 255\n",BW,BH);for(int i=0;i<BW*BH;i++)fwrite(px+4*i,1,3,o);fclose(o);}free(px);
    fprintf(stderr,"shot %lu: %lu draws done, %lu skipped, glerr %x\n",frame,ndraw,nskipped,glGetError());}
#endif
}
void gfx_show_image(const uint32_t*rgba,int w,int h){
  state_defaults();acquire();
#ifdef __ANDROID__
  window_surface();upload(&img_tex,rgba,w,h);present_texture(img_tex,0);eglSwapBuffers(dpy,wsurf);
#else
  (void)rgba;(void)w;(void)h;
#endif
}
