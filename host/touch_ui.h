/* The on-screen control icons, drawn from shapes: white strokes with a soft dark edge so they read on any background. */
#include <stdint.h>
#include <math.h>
#define UI_D 192
typedef struct {float x0,y0,x1,y1;} UiLine;
static const UiLine UI_GLYPH[][7]={
  {{.14f,-.36f,-.22f,0},{-.22f,0,.14f,.36f}},                                   /* left */
  {{-.14f,-.36f,.22f,0},{.22f,0,-.14f,.36f}},                                   /* right */
  {{-.34f,.02f,0,-.32f},{0,-.32f,.34f,.02f},{-.30f,.32f,.30f,.32f}},            /* jump: up off the ground */
  {{-.36f,.14f,0,-.22f},{0,-.22f,.36f,.14f}},                                   /* up */
  {{-.36f,-.14f,0,.22f},{0,.22f,.36f,-.14f}},                                   /* down */
  {{-.10f,-.38f,-.34f,-.14f},{-.34f,-.14f,-.10f,.10f},{-.34f,-.14f,.14f,-.14f},{.14f,-.14f,.34f,.06f},{.34f,.06f,.34f,.16f},{.34f,.16f,.14f,.34f},{.14f,.34f,-.12f,.34f}}, /* back */
  {{-.16f,-.28f,-.16f,.28f},{.16f,-.28f,.16f,.28f}},                            /* pause */
  {{-.26f,-.28f,.26f,.28f},{.26f,-.28f,-.26f,.28f}},                            /* X */
  {{-.34f,-.28f,-.04f,0},{-.04f,0,-.34f,.28f},{.06f,-.28f,.36f,0},{.36f,0,.06f,.28f}}, /* run */
};
static float ui_seg(float x,float y,const UiLine*l){float vx=l->x1-l->x0,vy=l->y1-l->y0,wx=x-l->x0,wy=y-l->y0,L=vx*vx+vy*vy,t=L>0?(wx*vx+wy*vy)/L:0;
  t=t<0?0:t>1?1:t;wx-=t*vx;wy-=t*vy;return sqrtf(wx*wx+wy*wy);}
static float ui_clamp(float v){return v<0?0:v>1?1:v;}
/* RGBA, straight alpha, UI_D x UI_D */
static inline void ui_icon(int kind,uint32_t*px){
  float unit=2.0f/UI_D;
  for(int j=0;j<UI_D;j++)for(int i=0;i<UI_D;i++){
    float x=(i+.5f)*unit-1,y=(j+.5f)*unit-1,r=sqrtf(x*x+y*y),g=1e9f;
    for(int k=0;k<7;k++){const UiLine*l=&UI_GLYPH[kind][k];if(l->x0==0&&l->y0==0&&l->x1==0&&l->y1==0)continue;float d=ui_seg(x,y,l);if(d<g)g=d;}
    float ring=fabsf(r-.90f)-.028f,glyph=g-.062f,d=ring<glyph?ring:glyph;
    float core=ui_clamp(.5f-d/unit),halo=ui_clamp(1-d/.09f)*.45f,fill=ui_clamp(.5f+(.90f-r)/unit)*.16f;
    float under=halo>fill?halo:fill,a=core+under*(1-core);
    uint32_t v=a>0?(uint32_t)(255*core/a+.5f):0;
    px[j*UI_D+i]=(uint32_t)(a*255+.5f)<<24|v<<16|v<<8|v;}}
