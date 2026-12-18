/* Touch controls presented to the game as an XInput gamepad. */
#include <stdint.h>
enum {PAD_UP=1,PAD_DOWN=2,PAD_LEFT=4,PAD_RIGHT=8,PAD_START=0x10,PAD_BACK=0x20,PAD_TOGGLE=0x400 /* run/walk switch, never reaches the game */,PAD_RT=0x800 /* not a real XInput bit: sent as the right trigger */,PAD_A=0x1000,PAD_B=0x2000,PAD_X=0x4000,PAD_Y=0x8000};
/* Layout, in units of the screen height; x<0 is measured from the right edge. Everything sits at the edges (on a
   20:9 phone, mostly in the black bars beside the 16:9 picture). */
enum {ICON_LEFT,ICON_RIGHT,ICON_JUMP,ICON_UP,ICON_DOWN,ICON_BACK,ICON_PAUSE,ICON_X,ICON_RUN,NICONS};
typedef struct {float x,y,r; uint16_t bit; int icon;} PadButton;
static const PadButton PAD_BUTTONS[]={
  {0.115f,0.82f,0.078f,PAD_LEFT,ICON_LEFT},{0.335f,0.82f,0.078f,PAD_RIGHT,ICON_RIGHT},
  {-0.17f,0.80f,0.105f,PAD_A,ICON_JUMP},                  /* the whole right half jumps; this only shows where */
  /* small buttons, for menus */
  {0.11f,0.09f,0.048f,PAD_B,ICON_BACK},{-0.11f,0.09f,0.048f,PAD_START,ICON_PAUSE},
  {-0.11f,0.28f,0.048f,PAD_X,ICON_X},                     /* light/dark world, characters */
  {-0.11f,0.46f,0.048f,PAD_TOGGLE,ICON_RUN},              /* tap to switch between running and walking */
  {0.11f,0.32f,0.048f,PAD_UP,ICON_UP},{0.11f,0.49f,0.048f,PAD_DOWN,ICON_DOWN}};
#define NPADBUTTONS 9
#define PAD_FIRST_SMALL 3
extern volatile int pad_gamepad;       /* 1 while a controller is being used: the touch buttons are hidden */
extern volatile int pad_run_on;      /* 1: left/right run (the default), 0: they walk */
extern volatile uint16_t pad_shown;  /* what the fingers are doing now, for the highlight */
#define MOVE_HOME 0.225f             /* left of this goes left, right of it goes right */
#define MOVE_FOLLOW 0.035f           /* the dividing line trails the thumb this closely, so turning needs little travel */
#define MOVE_DEAD 0.012f
/* The game opens on an "SQL server error" box (there is no online service); tap OK for the player during start-up */
static inline uint16_t pad_autoskip(unsigned long frame){return (frame>=100&&frame<104)||(frame>=124&&frame<128)?PAD_A:0;}
/* Fingers are told apart by their pointer id: what a finger does is decided where it lands and kept until it lifts. */
static inline uint16_t pad_from_touches(const int*id,const float*xy,int n,float W,float H){
  static int role[32];static float anchor[32];   /* role: 0 new, -1 nothing, 1 moving, 2 jumping, 3+k button k */
  uint16_t b=0;uint32_t seen=0;float w=W/H;
  for(int i=0;i<n;i++){int f=id[i]&31;float x=xy[2*i]/H,y=xy[2*i+1]/H;seen|=1u<<f;
    if(!role[f]){role[f]=-1;
      for(int k=PAD_FIRST_SMALL;k<NPADBUTTONS;k++){const PadButton*p=&PAD_BUTTONS[k];float ex=x-(p->x<0?w+p->x:p->x),ey=y-p->y,reach=p->r*1.7f;
        if(ex*ex+ey*ey<reach*reach){role[f]=3+k;if(p->bit==PAD_TOGGLE)pad_run_on=!pad_run_on;break;}}
      if(role[f]<0){if(x>w*0.5f)role[f]=2;else if(y>0.58f&&x<w*0.45f){role[f]=1;anchor[f]=MOVE_HOME;}}}
    if(role[f]==1){float d=x-anchor[f];if(d>MOVE_FOLLOW){anchor[f]=x-MOVE_FOLLOW;d=MOVE_FOLLOW;}if(d<-MOVE_FOLLOW){anchor[f]=x+MOVE_FOLLOW;d=-MOVE_FOLLOW;}
      if(d>MOVE_DEAD)b|=PAD_RIGHT;if(d<-MOVE_DEAD)b|=PAD_LEFT;}
    else if(role[f]==2)b|=PAD_A;
    else if(role[f]>=3)b|=PAD_BUTTONS[role[f]-3].bit;}
  for(int f=0;f<32;f++)if(!(seen&(1u<<f)))role[f]=0;
  pad_shown=b;b&=~PAD_TOGGLE;
  if(pad_run_on&&(b&(PAD_LEFT|PAD_RIGHT)))b|=PAD_RT;   /* the trigger runs in a level and does nothing in menus */
  return b;}
