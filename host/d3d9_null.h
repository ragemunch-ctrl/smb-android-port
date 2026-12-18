/* Direct3D 9, D3DX, XAudio2 and DirectInput stand-ins. Drawing goes to gfx.c; sound to audio.c; DirectInput is idle. */
#define COMBASE 0xf1000000u
enum {I_D3D,I_DEV,I_TEX,I_SURF,I_VB,I_IB,I_DECL,I_VS,I_PS,I_QUERY,I_STATE,I_XBUF,I_CTAB,I_R2S,I_XA,I_VOICE,I_DI,I_DIDEV,NIFACE};
static const char *iname[]={"IDirect3D9","Device","Texture","Surface","VertexBuffer","IndexBuffer","VertexDecl","VertexShader","PixelShader","Query","StateBlock","D3DXBuffer","ConstantTable","RenderToSurface","XAudio2","Voice","DirectInput","InputDevice"};
/* number of stack arguments (including this) per vtable slot */
static const char *args[]={
 "3 1 1 2 1 4 3 5 3 6 7 7 6 5 4 2 7",
 "3 1 1 1 1 1 2 2 3 2 4 4 2 3 3 1 2 5 5 3 2 4 3 9 10 8 7 7 9 9 5 3 3 3 6 4 7 3 3 2 2 1 1 7 3 3 3 2 2 2 2 3 3 3 3 3 3 3 3 3 1 2 2 2 3 3 4 4 4 4 2 3 3 2 2 2 2 2 1 2 1 4 7 5 9 7 3 2 2 2 2 3 2 2 4 4 4 4 4 4 5 5 3 3 2 2 3 2 2 4 4 4 4 4 4 4 4 2 3",
 "3 1 1 2 5 4 2 2 1 1 1 2 1 1 2 1 1 3 3 5 2 2",
 "3 1 1 2 5 4 2 2 1 1 1 3 2 4 1 2 2",
 "3 1 1 2 5 4 2 2 1 1 1 5 1 2","3 1 1 2 5 4 2 2 1 1 1 5 1 2",
 "3 1 1 2 3","3 1 1 2 3","3 1 1 2 3","3 1 1 2 1 1 2 4","3 1 1 2 1 1","3 1 1 1 1",
 "3 1 1 1 1 2 4 2 3 3 3 2 5 4 5 4 5 4 5 4 5 4 5 5 4 5 5","3 1 1 2 2 3 2 1 1",
 "3 1 1 2 3 3 2 2 8 8 7 1 1 2 2 3",
 "2 2 2 3 3 3 5 4 3 2 4 3 3 2 4 3 6 5 1 3 3 3 1 1 2 2 3 2 2",
 "3 1 1 4 5 2 3 3 4 6 5",
 "3 1 1 2 4 3 3 1 1 3 5 2 2 3 4 2 3 4 5 4 3 2 2 4 2 1 5 5 5 4 4 2"};
static const char *devname[]={"QueryInterface","AddRef","Release","TestCooperativeLevel","GetAvailableTextureMem","EvictManagedResources","GetDirect3D","GetDeviceCaps","GetDisplayMode","GetCreationParameters","SetCursorProperties","SetCursorPosition","ShowCursor","CreateAdditionalSwapChain","GetSwapChain","GetNumberOfSwapChains","Reset","Present","GetBackBuffer","GetRasterStatus","SetDialogBoxMode","SetGammaRamp","GetGammaRamp","CreateTexture","CreateVolumeTexture","CreateCubeTexture","CreateVertexBuffer","CreateIndexBuffer","CreateRenderTarget","CreateDepthStencilSurface","UpdateSurface","UpdateTexture","GetRenderTargetData","GetFrontBufferData","StretchRect","ColorFill","CreateOffscreenPlainSurface","SetRenderTarget","GetRenderTarget","SetDepthStencilSurface","GetDepthStencilSurface","BeginScene","EndScene","Clear","SetTransform","GetTransform","MultiplyTransform","SetViewport","GetViewport","SetMaterial","GetMaterial","SetLight","GetLight","LightEnable","GetLightEnable","SetClipPlane","GetClipPlane","SetRenderState","GetRenderState","CreateStateBlock","BeginStateBlock","EndStateBlock","SetClipStatus","GetClipStatus","GetTexture","SetTexture","GetTextureStageState","SetTextureStageState","GetSamplerState","SetSamplerState","ValidateDevice","SetPaletteEntries","GetPaletteEntries","SetCurrentTexturePalette","GetCurrentTexturePalette","SetScissorRect","GetScissorRect","SetSoftwareVertexProcessing","GetSoftwareVertexProcessing","SetNPatchMode","GetNPatchMode","DrawPrimitive","DrawIndexedPrimitive","DrawPrimitiveUP","DrawIndexedPrimitiveUP","ProcessVertices","CreateVertexDeclaration","SetVertexDeclaration","GetVertexDeclaration","SetFVF","GetFVF","CreateVertexShader","SetVertexShader","GetVertexShader","SetVertexShaderConstantF","GetVertexShaderConstantF","SetVertexShaderConstantI","GetVertexShaderConstantI","SetVertexShaderConstantB","GetVertexShaderConstantB","SetStreamSource","GetStreamSource","SetStreamSourceFreq","GetStreamSourceFreq","SetIndices","GetIndices","CreatePixelShader","SetPixelShader","GetPixelShader","SetPixelShaderConstantF","GetPixelShaderConstantF","SetPixelShaderConstantI","GetPixelShaderConstantI","SetPixelShaderConstantB","GetPixelShaderConstantB","DrawRectPatch","DrawTriPatch","DeletePatch","CreateQuery"};
static int nargs[NIFACE][128], nslots[NIFACE]; static uint32_t vtbl[NIFACE]; static unsigned long used[NIFACE][128];
static unsigned long frames, draws; static uint32_t backbuf, depthsurf, curRT, curDS;
static void com_init(void){for(int i=0;i<NIFACE;i++){const char*p=args[i];int n=0,v,k;while(sscanf(p,"%d%n",&v,&k)==1){nargs[i][n++]=v;p+=k;}nslots[i]=n;
  vtbl[i]=galloc(4*n);for(int m=0;m<n;m++)wr32(vtbl[i]+4*m,COMBASE+4*((i<<8)|m));}}
/* object: vtable, refs, iface, w, h, format, levels, data, size, level-surfaces[16] */
enum {O_VT=0,O_REF=4,O_IF=8,O_W=12,O_H=16,O_FMT=20,O_LV=24,O_DATA=28,O_SIZE=32,O_SURF=36,O_HOST=100,OSIZE=104};
static uint32_t com_new(int i){uint32_t o=galloc(OSIZE);wr32(o,vtbl[i]);wr32(o+O_REF,1);wr32(o+O_IF,i);return o;}
static int bpp(uint32_t f){switch(f){case 20:case 21:case 22:case 32:case 33:case 75:case 77:case 80:case 114:return 4;case 23:case 24:case 25:case 26:case 51:case 70:return 2;case 28:case 41:case 50:return 1;case 113:return 8;case 116:return 16;default:return 4;}}
static uint32_t surf_new(uint32_t w,uint32_t h,uint32_t f){uint32_t s=com_new(I_SURF);wr32(s+O_W,w);wr32(s+O_H,h);wr32(s+O_FMT,f);return s;}
static uint32_t surf_data(uint32_t s){if(!rd32(s+O_DATA)){uint32_t w=rd32(s+O_W),h=rd32(s+O_H);wr32(s+O_DATA,galloc((w+4)*(h+4)*bpp(rd32(s+O_FMT))));}return rd32(s+O_DATA);}
static uint32_t tex_new(uint32_t w,uint32_t h,uint32_t lv,uint32_t f){uint32_t t=com_new(I_TEX);if(!w)w=1;if(!h)h=1;if(!lv||lv>16){lv=1;}wr32(t+O_W,w);wr32(t+O_H,h);wr32(t+O_FMT,f?f:21);wr32(t+O_LV,lv);return t;}
static uint32_t tex_level(uint32_t t,uint32_t l){if(l>15)l=0;uint32_t s=rd32(t+O_SURF+4*l);if(!s){uint32_t w=rd32(t+O_W)>>l,h=rd32(t+O_H)>>l;s=surf_new(w?w:1,h?h:1,rd32(t+O_FMT));wr32(s+O_HOST,rd32(t+O_HOST));wr32(t+O_SURF+4*l,s);}return s;}
static void desc(uint32_t d,uint32_t o,int type){wr32(d,rd32(o+O_FMT));wr32(d+4,type);wr32(d+8,0);wr32(d+12,1);wr32(d+16,0);wr32(d+20,0);wr32(d+24,rd32(o+O_W));wr32(d+28,rd32(o+O_H));}
static void caps(uint32_t p){memset(MEM+p,0,304);wr32(p,1);wr32(p+12,0x20000);wr32(p+28,0x1b1a0);wr32(p+32,0xfffff);wr32(p+36,0xffff);wr32(p+88,4096);wr32(p+92,4096);wr32(p+152,8);wr32(p+156,8);wr32(p+160,16);
  wr32(p+196,0xfffe0300);wr32(p+200,256);wr32(p+204,0xffff0300);wrf32(p+208,8.0f);wr32(p+240,4);wr32(p+176,0xffffff);wr32(p+180,0xffffff);wr32(p+184,16);wr32(p+188,256);}
static void mode(uint32_t p){wr32(p,SCRW);wr32(p+4,SCRH);wr32(p+8,60);wr32(p+12,22);}
static void report(void){fprintf(stderr,"\n== graphics: %lu frames presented, %lu draw calls\n",frames,draws);for(int i=0;i<NIFACE;i++)for(int m=0;m<nslots[i];m++)if(used[i][m]){if(i==I_DEV)fprintf(stderr,"  %s x%lu\n",devname[m],used[i][m]);else fprintf(stderr,"  %s[%d] x%lu\n",iname[i],m,used[i][m]);}}
static void com_call(CPU *c,uint32_t t){
  int i=(t-COMBASE)/4>>8,m=(t-COMBASE)/4&255;uint32_t self=A(0),r=0;used[i][m]++;
  if(i==I_VOICE){
    int v=(int)rd32(self+O_HOST)-1;                            /* -1: master or submix voice */
    int master=rd32(self+O_SIZE)==1;
    switch(m){
    case 0:{uint32_t p=A(1);wr32(p,0);wr32(p+4,2);wr32(p+8,AU_RATE);}break;
    case 12:{if(master)au_master_volume(rdf32(c->r[4]+8));else au_volume(v,rdf32(c->r[4]+8));}break;
    case 13:wrf32(A(1),1.0f);break;
    case 16:au_matrix(v,A(2),A(3),(const float*)(MEM+A(4)));break;
    case 18:au_voice_free(v);wr32(self+O_HOST,0);break;
    case 19:au_start(v);break; case 20:au_stop(v);break;
    case 21:{uint32_t b=A(1);AuBuffer x={rd32(b),rd32(b+4),(const uint8_t*)MEM+rd32(b+8),rd32(b+12),rd32(b+16),rd32(b+20),rd32(b+24),rd32(b+28),rd32(b+32)};au_submit(v,&x);}break;
    case 22:au_flush(v);break; case 24:au_exit_loop(v);break;
    case 25:{uint32_t p=A(1);memset(MEM+p,0,16);wr32(p+4,au_queued(v));wr64(p+8,au_played(v));}break;
    case 26:au_ratio(v,rdf32(c->r[4]+8));break;
    case 28:au_rate(v,A(1));break;
  }}
  else if(i==I_XA&&m>2){ switch(m){
    case 3:wr32(A(1),1);break;
    case 4:{uint32_t p=A(2);memset(MEM+p,0,1068);wr32(p+1024,0);wr16(p+1028,1);wr16(p+1030,2);wr32(p+1032,44100);wr32(p+1036,176400);wr16(p+1040,4);wr16(p+1042,16);wr32(p+1046,3);}break;
    case 8:{uint32_t o=com_new(I_VOICE),w=A(2);wr32(o+O_HOST,au_voice_new(rd16(w),rd16(w+2),rd32(w+4),rd16(w+12),rd16(w+14),A(5))+1);wr32(A(1),o);}break;
    case 9:wr32(A(1),com_new(I_VOICE));break;
    case 10:{uint32_t o=com_new(I_VOICE);wr32(o+O_SIZE,1);wr32(A(1),o);}break;
    case 14:memset(MEM+A(1),0,64);break;
  }}
  else if(m==2){uint32_t n=rd32(self+O_REF);if(n){n--;if(!n&&i==I_TEX)gfx_tex_free(rd32(self+O_HOST));}wr32(self+O_REF,n);r=n;}
  else if(m==1){uint32_t n=rd32(self+O_REF)+1;wr32(self+O_REF,n);r=n;}
  else if(m==0){r=0x80004002;wr32(A(2),0);}
  else if(i==I_DI){ if(m==3)wr32(A(2),com_new(I_DIDEV)); }
  else if(i==I_DIDEV){ if(m==9)memset(MEM+A(2),0,A(1)); if(m==10)wr32(A(3),0); }
  else if(i==I_D3D){ switch(m){
    case 4:r=1;break; case 5:{uint32_t p=A(3);memset(MEM+p,0,1100);strcpy(S(p),"null");strcpy(S(p+512),"Placeholder GPU");wr32(p+1064,0x10de);}break;
    case 6:r=1;break; case 7:mode(A(4));break; case 8:mode(A(2));break; case 14:caps(A(3));break; case 16:{uint32_t d=com_new(I_DEV);wr32(A(6),d);uint32_t pp=A(5);uint32_t w=rd32(pp),h=rd32(pp+4);if(!w)w=SCRW;if(!h)h=SCRH;backbuf=surf_new(w,h,22);depthsurf=surf_new(w,h,75);curRT=backbuf;curDS=depthsurf;fprintf(stderr,"graphics device created, back buffer %ux%u\n",w,h);}break;
  }}
  else if(i==I_DEV){ switch(m){
    case 4:r=0x20000000;break; case 7:caps(A(1));break; case 8:mode(A(2));break;
    case 17:frames++; gfx_present(frames); au_frame(); port_present(frames); if(frames==1||frames%100==0)fprintf(stderr,"frame %lu\n",frames); {const char*lim=getenv("FRAMES");if(frames>=(lim?atol(lim):300)){report();exit(0);}} break;
    case 18:wr32(A(4),backbuf);break;
    case 23:{uint32_t o=tex_new(A(1),A(2),A(3),A(5));wr32(o+O_HOST,gfx_tex_new(rd32(o+O_W),rd32(o+O_H),A(4)&1));wr32(A(7),o);}break;
    case 26:{uint32_t o=com_new(I_VB);wr32(o+O_SIZE,A(1));wr32(o+O_DATA,galloc(A(1)));wr32(A(5),o);}break;
    case 27:{uint32_t o=com_new(I_IB);wr32(o+O_SIZE,A(1));wr32(o+O_DATA,galloc(A(1)));wr32(A(5),o);}break;
    case 28:case 29:wr32(A(7),surf_new(A(1),A(2),A(3)));break;
    case 36:wr32(A(5),surf_new(A(1),A(2),A(3)));break;
    case 37:curRT=A(2);gfx_set_rt(rd32(curRT+O_HOST));break; case 38:wr32(A(2),curRT);break; case 39:curDS=A(1);break; case 40:wr32(A(1),curDS);break;
    case 48:{uint32_t p=A(1);memset(MEM+p,0,24);wr32(p+8,rd32(curRT+O_W));wr32(p+12,rd32(curRT+O_H));wrf32(p+20,1.0f);}break;
    case 59:{uint32_t o=com_new(I_STATE);wr32(A(2),o);}break; case 61:{wr32(A(1),com_new(I_STATE));}break;
    case 70:wr32(A(1),1);break;
    case 81:draws++;gfx_draw(A(1),A(2),A(3));break;
    case 83:draws++;gfx_stream(MEM+A(3),A(4));gfx_draw(A(1),0,A(2));break;
    case 82:case 84:{static int w;if(!w++)fprintf(stderr,"graphics: indexed drawing is not supported yet\n");}break;
    case 43:{float z;uint32_t zb=A(5);memcpy(&z,&zb,4);gfx_clear(A(3),A(4),z);}break;
    case 47:{uint32_t p=A(1);gfx_viewport(rd32(p),rd32(p+4),rd32(p+8),rd32(p+12));}break;
    case 57:gfx_rs(A(1),A(2));break; case 69:gfx_ss(A(1),A(2),A(3));break;
    case 65:gfx_set_texture(A(1),A(2)?(int)rd32(A(2)+O_HOST):-1);break;
    case 87:if(A(1))gfx_set_decl(rd32(A(1)+O_HOST));break;
    case 92:if(A(1))gfx_set_vs(rd32(A(1)+O_HOST));break; case 107:if(A(1))gfx_set_ps(rd32(A(1)+O_HOST));break;
    case 94:gfx_const(0,A(1),MEM+A(2),A(3));break; case 109:gfx_const(1,A(1),MEM+A(2),A(3));break;
    case 100:if(A(1)==0)gfx_stream(A(2)?MEM+rd32(A(2)+O_DATA)+A(3):0,A(4));break;
    case 86:{uint32_t o=com_new(I_DECL);wr32(o+O_HOST,gfx_decl(MEM+A(1)));wr32(A(2),o);}break;
    case 91:case 106:{uint32_t o=com_new(m==91?I_VS:I_PS);wr32(o+O_HOST,rd32(A(1)+4));wr32(A(2),o);}break;
    case 118:if(A(2))wr32(A(2),com_new(I_QUERY));break;
  }}
  else if(i==I_TEX){ switch(m){
    case 10:r=3;break; case 13:r=rd32(self+O_LV);break;
    case 17:desc(A(2),tex_level(self,A(1)),1);break; case 18:wr32(A(2),tex_level(self,A(1)));break;
    case 19:{uint32_t s=tex_level(self,A(1));wr32(A(2),rd32(s+O_W)*bpp(rd32(s+O_FMT)));wr32(A(2)+4,surf_data(s));}break;
  }}
  else if(i==I_SURF){ switch(m){ case 10:r=1;break; case 12:desc(A(1),self,1);break; case 13:wr32(A(1),rd32(self+O_W)*bpp(rd32(self+O_FMT)));wr32(A(1)+4,surf_data(self));break; }}
  else if(i==I_VB||i==I_IB){ if(m==11)wr32(A(3),rd32(self+O_DATA)+A(1)); }
  else if(i==I_QUERY){ if(m==7&&A(1))wr32(A(1),1); }
  else if(i==I_XBUF){ if(m==3)r=rd32(self+O_DATA); if(m==4)r=rd32(self+O_SIZE); }
  else if(i==I_CTAB){ if(m==9)r=A(2); /* a handle is the constant's name */ if(m==7)r=0; }
  c->r[0]=r;c->r[4]+=4+4*nargs[i][m];}
/* ---- D3DX helpers */
F(Direct3DCreate9){return com_new(I_D3D);}
static uint32_t image_tex(const uint8_t*data,uint32_t n,uint32_t fmt,uint32_t lv,uint32_t key,uint32_t info,uint32_t out){uint32_t w=4,h=4;
  if(n>24&&data[1]=='P'&&data[2]=='N'){w=(uint32_t)data[16]<<24|data[17]<<16|data[18]<<8|data[19];h=(uint32_t)data[20]<<24|data[21]<<16|data[22]<<8|data[23];}
  else if(n>20&&!memcmp(data,"DDS ",4)){memcpy(&h,data+12,4);memcpy(&w,data+16,4);}
  else if(n>18){w=data[12]|data[13]<<8;h=data[14]|data[15]<<8;}
  if(info){wr32(info,w);wr32(info+4,h);wr32(info+8,1);wr32(info+12,1);wr32(info+16,21);wr32(info+20,3);wr32(info+24,3);}
  uint32_t t=tex_new(w,h,lv==0||lv==0xffffffff?1:lv,(fmt==0||fmt==0xffffffff)?21:fmt);
  int id=gfx_tex_new(w,h,0);wr32(t+O_HOST,id);gfx_tex_image(id,data,n,key);wr32(out,t);return 0;}
F(D3DXCreateTextureFromFileInMemoryEx){return image_tex(MEM+A(1),A(2),A(7),A(5),A(11),A(12),A(14));}
F(D3DXCreateTextureFromFileExA){char h[1024];hostpath(S(A(1)),h);FILE*f=fopen(h,"rb");fprintf(stderr,"texture file %s -> %s\n",S(A(1)),f?"ok":"missing");if(!f)return 0x88760b59;
  fseek(f,0,SEEK_END);long n=ftell(f);fseek(f,0,SEEK_SET);uint8_t*p=malloc(n+32);memset(p,0,n+32);if(fread(p,1,n,f)!=(size_t)n)n=0;fclose(f);
  uint32_t r=image_tex(p,n,A(6),A(4),A(10),A(11),A(13));free(p);return r;}
F(D3DXGetPixelShaderProfile){static uint32_t p;if(!p)p=gstr("ps_3_0");return p;}
F(D3DXGetVertexShaderProfile){static uint32_t p;if(!p)p=gstr("vs_3_0");return p;}
static uint32_t xbuf(uint32_t n){uint32_t b=com_new(I_XBUF);wr32(b+O_SIZE,n);wr32(b+O_DATA,galloc(n));return b;}
static uint32_t shader_id;
static uint32_t shader(const char*what,const char*entry,const char*prof,uint32_t out,uint32_t err,uint32_t tab){fprintf(stderr,"compile shader %s %s %s\n",what,entry,prof);uint32_t b=xbuf(16);wr32(rd32(b+O_DATA),prof[0]=='v'?0xfffe0300:0xffff0300);wr32(rd32(b+O_DATA)+4,shader_id);wr32(out,b);if(err)wr32(err,0);if(tab)wr32(tab,com_new(I_CTAB));return 0;}
F(D3DXCompileShader){gfx_shader(++shader_id,S(A(0)),A(1));return shader("(memory)",S(A(4)),S(A(5)),A(7),A(8),A(9));}
F(D3DXCompileShaderFromFileA){return shader(S(A(0)),S(A(3)),S(A(4)),A(6),A(7),A(8));}
F(D3DXCreateRenderToSurface){wr32(A(6),com_new(I_R2S));return 0;}
