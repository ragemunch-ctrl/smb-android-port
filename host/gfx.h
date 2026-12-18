/* Renderer interface used by the Direct3D 9 stand-in. */
#include <stdint.h>
#ifdef NOGFX
static inline int gfx_tex_new(int w,int h,int rt){(void)w;(void)h;(void)rt;return 0;}
static inline void gfx_tex_image(int id,const uint8_t*d,uint32_t n,uint32_t key){(void)id;(void)d;(void)n;(void)key;}
static inline void gfx_tex_free(int id){(void)id;}
static inline void gfx_shader(int id,const char*src,uint32_t len){(void)id;(void)src;(void)len;}
static inline int gfx_decl(const uint8_t*e){(void)e;return 0;}
static inline void gfx_set_decl(int d){(void)d;} static inline void gfx_set_vs(int s){(void)s;} static inline void gfx_set_ps(int s){(void)s;}
static inline void gfx_set_texture(int stage,int id){(void)stage;(void)id;}
static inline void gfx_set_rt(int id){(void)id;}
static inline void gfx_viewport(int x,int y,int w,int h){(void)x;(void)y;(void)w;(void)h;}
static inline void gfx_clear(uint32_t f,uint32_t c,float z){(void)f;(void)c;(void)z;}
static inline void gfx_rs(uint32_t s,uint32_t v){(void)s;(void)v;} static inline void gfx_ss(uint32_t s,uint32_t t,uint32_t v){(void)s;(void)t;(void)v;}
static inline void gfx_const(int pixel,uint32_t reg,const void*p,uint32_t n){(void)pixel;(void)reg;(void)p;(void)n;}
static inline void gfx_stream(const uint8_t*v,uint32_t stride){(void)v;(void)stride;}
static inline void gfx_draw(uint32_t type,uint32_t start,uint32_t count){(void)type;(void)start;(void)count;}
static inline void gfx_present(unsigned long frame){(void)frame;}
static inline void gfx_release(void){}
#else
int  gfx_tex_new(int w,int h,int rt);                       /* 0 is the back buffer */
void gfx_tex_image(int id,const uint8_t*data,uint32_t n,uint32_t colorkey); /* PNG file in memory */
void gfx_tex_free(int id);
void gfx_shader(int id,const char*hlsl,uint32_t len);
int  gfx_decl(const uint8_t*elements);
void gfx_set_decl(int d); void gfx_set_vs(int s); void gfx_set_ps(int s);
void gfx_set_texture(int stage,int id);                     /* -1 unbinds */
void gfx_set_rt(int id);
void gfx_viewport(int x,int y,int w,int h);
void gfx_clear(uint32_t flags,uint32_t argb,float z);
void gfx_rs(uint32_t state,uint32_t value);
void gfx_ss(uint32_t stage,uint32_t type,uint32_t value);
void gfx_const(int pixel,uint32_t reg,const void*vec4s,uint32_t count);
void gfx_stream(const uint8_t*verts,uint32_t stride);
void gfx_draw(uint32_t primtype,uint32_t start,uint32_t primcount);
void gfx_present(unsigned long frame);
void gfx_release(void);                                     /* before another host thread may draw */
/* platform side */
void gfx_set_window(void*native_window);                    /* Android: NULL when the window goes away */
void gfx_show_image(const uint32_t*rgba,int w,int h);       /* status screen */
#endif
