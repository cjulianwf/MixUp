/* Speed test: runs pcsx2_libretro.dll by itself on saved fight moments and times it.
 * winfe core.dll game.cue sysdir renderer threads warm frames state... */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdbool.h>
#include <GL/gl.h>
#include "libretro.h"
static const char*sysdir,*rend,*thr,*bios; static struct retro_hw_render_callback hw; static int gl; static GLuint fbo;
static HMODULE ogl;
static uintptr_t getfb(void){return fbo;}
static retro_proc_address_t gpa(const char*n){void*p=(void*)wglGetProcAddress(n);if(!p||(intptr_t)p==-1||(uintptr_t)p<4)p=(void*)GetProcAddress(ogl,n);return (retro_proc_address_t)p;}
static void logcb(enum retro_log_level l,const char*f,...){if(l<RETRO_LOG_ERROR)return;va_list a;va_start(a,f);vfprintf(stderr,f,a);va_end(a);}
static bool env(unsigned c,void*d){switch(c){
 case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:*(const char**)d=sysdir;return true;
 case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:((struct retro_log_callback*)d)->log=logcb;return true;
 case RETRO_ENVIRONMENT_GET_VARIABLE:{struct retro_variable*v=d;static char ev[64][128];static int ne;char eb[128];DWORD en=GetEnvironmentVariableA(v->key,eb,128);if(en&&en<128&&ne<64){strcpy(ev[ne],eb);v->value=ev[ne++];return true;}
  if(!strcmp(v->key,"pcsx2_renderer"))v->value=rend;else if(!strcmp(v->key,"pcsx2_sw_renderer_threads"))v->value=thr;else if(!strcmp(v->key,"pcsx2_bios"))v->value=bios;
  else if(!strcmp(v->key,"pcsx2_fastboot")||!strcmp(v->key,"pcsx2_mtvu")||!strcmp(v->key,"pcsx2_shared_memory_cards"))v->value="enabled";
  else if(!strcmp(v->key,"pcsx2_upscale_multiplier"))v->value="1x (Native)"; else{v->value=NULL;return false;} return true;}
 case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:*(bool*)d=false;return true;
 case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:*(unsigned*)d=RETRO_HW_CONTEXT_OPENGL_CORE;return true;
 case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:return true;
 case RETRO_ENVIRONMENT_SET_HW_RENDER:{struct retro_hw_render_callback*q=d;if(!strcmp(rend,"Software (SW)")||(q->context_type!=RETRO_HW_CONTEXT_OPENGL_CORE&&q->context_type!=RETRO_HW_CONTEXT_OPENGL))return false;q->get_current_framebuffer=getfb;q->get_proc_address=gpa;hw=*q;gl=1;return true;}
 case RETRO_ENVIRONMENT_GET_CAN_DUPE:*(bool*)d=true;return true;}return false;}
static int fmt,grab;static unsigned char*fb;static unsigned fw,fh,pad[2];
static void video(const void*d,unsigned w,unsigned h,size_t p){if(!d||!grab)return;fw=w;fh=h;fb=realloc(fb,w*h*4);
 if(d==RETRO_HW_FRAME_BUFFER_VALID){unsigned char*t=malloc(w*h*4);((void(WINAPI*)(unsigned,GLuint))gpa("glBindFramebuffer"))(0x8CA8,fbo);((void(WINAPI*)(unsigned,GLuint))gpa("glBindBuffer"))(0x88EB,0);glPixelStorei(0x0D05,4);glPixelStorei(0x0D02,0);glReadPixels(0,0,w,h,0x80E1,GL_UNSIGNED_BYTE,t);for(unsigned y=0;y<h;y++)memcpy(fb+y*w*4,t+(h-1-y)*w*4,w*4);free(t);}
 else for(unsigned y=0;y<h;y++)memcpy(fb+y*w*4,(char*)d+y*p,w*4);} static void a1(int16_t l,int16_t r){} static size_t ab(const int16_t*d,size_t f){return f;}
static void poll(void){} static int16_t st(unsigned a,unsigned b,unsigned c,unsigned d){if(a>1||(b&255)!=RETRO_DEVICE_JOYPAD)return 0;return d==RETRO_DEVICE_ID_JOYPAD_MASK?pad[a]:(pad[a]>>d)&1;}
static int glinit(void){ogl=GetModuleHandleA("opengl32.dll");WNDCLASSA wc={0};wc.style=CS_OWNDC;wc.lpfnWndProc=DefWindowProcA;wc.hInstance=GetModuleHandleA(0);wc.lpszClassName="winfe";RegisterClassA(&wc);HWND w=CreateWindowA("winfe","winfe",WS_OVERLAPPED,0,0,640,448,0,0,wc.hInstance,0);HDC dc=GetDC(w);PIXELFORMATDESCRIPTOR pf={sizeof pf,1,PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,PFD_TYPE_RGBA,32};SetPixelFormat(dc,ChoosePixelFormat(dc,&pf),&pf);HGLRC a=wglCreateContext(dc);wglMakeCurrent(dc,a);typedef HGLRC(WINAPI*CC)(HDC,HGLRC,const int*);CC cc=(CC)wglGetProcAddress("wglCreateContextAttribsARB");int at[]={0x2091,4,0x2092,5,0x9126,1,0};HGLRC b=cc?cc(dc,0,at):0;if(!b){puts("no GL 4.5");return 0;}wglMakeCurrent(dc,b);
 printf("GL %s, %s\n",glGetString(GL_VERSION),glGetString(GL_RENDERER));GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1280,1024,0,GL_RGBA,GL_UNSIGNED_BYTE,0);
 ((void(WINAPI*)(int,GLuint*))gpa("glGenFramebuffers"))(1,&fbo);((void(WINAPI*)(unsigned,GLuint))gpa("glBindFramebuffer"))(0x8D40,fbo);((void(WINAPI*)(unsigned,unsigned,unsigned,GLuint,int))gpa("glFramebufferTexture2D"))(0x8D40,0x8CE0,GL_TEXTURE_2D,t,0);return 1;}
static double now(void){LARGE_INTEGER a,f;QueryPerformanceCounter(&a);QueryPerformanceFrequency(&f);return a.QuadPart*1e3/f.QuadPart;}
static double cpu(HANDLE h,int p){FILETIME a,b,k,u;if(p)GetProcessTimes(h,&a,&b,&k,&u);else GetThreadTimes(h,&a,&b,&k,&u);return ((((uint64_t)k.dwHighDateTime<<32)|k.dwLowDateTime)+(((uint64_t)u.dwHighDateTime<<32)|u.dwLowDateTime))/1e4;}
static void bmp(const char*n){BITMAPFILEHEADER f={0x4D42,54+fw*fh*4,0,0,54};BITMAPINFOHEADER i={40,(LONG)fw,-(LONG)fh,1,32};FILE*o=fopen(n,"wb");fwrite(&f,14,1,o);fwrite(&i,40,1,o);fwrite(fb,4,fw*fh,o);fclose(o);}
static int cmp(const void*a,const void*b){double x=*(double*)a,y=*(double*)b;return x<y?-1:x>y;}
int main(int c,char**v){setvbuf(stdout,0,_IONBF,0);if(c<8)return 2;sysdir=v[3];rend=v[4];thr=v[5];int warm=atoi(v[6]),N=atoi(v[7]);bios="ps2-0230a-20080220.bin";
 HMODULE h=LoadLibraryA(v[1]);if(!h){printf("dll error %lu\n",GetLastError());return 1;}
#define S(x) typeof(&x) p_##x=(void*)GetProcAddress(h,#x)
 S(retro_set_environment);S(retro_set_video_refresh);S(retro_set_audio_sample);S(retro_set_audio_sample_batch);S(retro_set_input_poll);S(retro_set_input_state);S(retro_init);S(retro_load_game);S(retro_run);S(retro_unserialize);S(retro_serialize);S(retro_serialize_size);S(retro_get_memory_data);S(retro_set_controller_port_device);
 p_retro_set_environment(env);p_retro_init();p_retro_set_video_refresh(video);p_retro_set_audio_sample(a1);p_retro_set_audio_sample_batch(ab);p_retro_set_input_poll(poll);p_retro_set_input_state(st);
 struct retro_game_info g={v[2],0,0,0};if(!p_retro_load_game(&g)){puts("load failed");return 1;}
 p_retro_set_controller_port_device(0,RETRO_DEVICE_JOYPAD);p_retro_set_controller_port_device(1,RETRO_DEVICE_JOYPAD);
 if(gl){if(!glinit())return 1;hw.context_reset();}
 for(int i=0;i<130;i++)p_retro_run();
  if(N==0){ /* commands on stdin */
  char l[600],w[32],a[500];long y,z;while(fgets(l,600,stdin)){y=z=0;if(sscanf(l,"%31s %499s %li %li",w,a,&y,&z)<2)continue;long x=strtol(a,0,0);
   if(!strcmp(w,"run"))for(;x>0;x--)p_retro_run();
   else if(!strcmp(w,"tap")){pad[x&1]=y;for(int i=0;i<(z?z:6);i++)p_retro_run();pad[x&1]=0;for(int i=0;i<10;i++)p_retro_run();}
   else if(!strcmp(w,"pad"))pad[x&1]=y;
   else if(!strcmp(w,"shot")){int k=y?y:1;for(int i=0;i<k;i++){grab=1;p_retro_run();grab=0;char n[540];if(k>1)sprintf(n,"%d-%s",i,a);else strcpy(n,a);bmp(n);}printf("shot %s %ux%u\n",a,fw,fh);}
   else if(!strcmp(w,"load")){FILE*o=fopen(a,"rb");if(!o){printf("no %s\n",a);continue;}fseek(o,0,2);size_t n=ftell(o);rewind(o);void*b=malloc(n);fread(b,1,n,o);fclose(o);printf("load %d\n",p_retro_unserialize(b,n));free(b);}
   else if(!strcmp(w,"save")){size_t n=p_retro_serialize_size();void*b=calloc(1,n);int k=p_retro_serialize(b,n);FILE*o=fopen(a,"wb");fwrite(b,1,n,o);fclose(o);printf("save %d %u bytes\n",k,(unsigned)n);free(b);}
   else if(!strcmp(w,"ram")){void*m=p_retro_get_memory_data(2);if(!m){puts("no ram");continue;}FILE*o=fopen(a,"wb");fwrite(m,1,0x2000000,o);fclose(o);puts("ram saved");}
   else if(!strcmp(w,"time")){double e=0,f=0,ml=0,gl_=0,m0=cpu(GetCurrentThread(),0),s0=now();for(long i=0;i<x;i++){double q=now();p_retro_run();double r=now();if(gl)glFinish();double u=now();e+=r-q;f+=u-r;if(r-q>ml)ml=r-q;if(u-r>gl_)gl_=u-r;}double tt=now()-s0;printf("%s threads %s: %ld frames, %.1f fps; emulator %.2f ms (longest %.1f), graphics card wait %.2f ms (longest %.1f), main thread busy %.0f%%\n",rend,thr,x,1000*x/tt,e/x,ml,f/x,gl_,100*(cpu(GetCurrentThread(),0)-m0)/tt);}
   else if(!strcmp(w,"quit"))break;}
  fflush(0);TerminateProcess(GetCurrentProcess(),0);}
 double*t=malloc(sizeof(double)*N);
 for(int s=8;s<c;s++){FILE*o=fopen(v[s],"rb");if(!o){printf("no %s\n",v[s]);continue;}fseek(o,0,2);size_t n=ftell(o);rewind(o);void*b=malloc(n);fread(b,1,n,o);fclose(o);int ok=p_retro_unserialize(b,n);free(b);
  for(int i=0;i<warm;i++)p_retro_run();
  double a=now(),m=cpu(GetCurrentThread(),0),p=cpu(GetCurrentProcess(),1),q=a;for(int i=0;i<N;i++){p_retro_run();double e=now();t[i]=e-q;q=e;}
  a=now()-a;m=cpu(GetCurrentThread(),0)-m;p=cpu(GetCurrentProcess(),1)-p;qsort(t,N,sizeof(double),cmp);int over=0;for(int i=0;i<N;i++)over+=t[i]>20;
  printf("%s | extra threads %s | %s | loaded %d | %.2f ms/frame (%.0f fps; needs 50) | median %.2f, 99%% %.2f, longest %.2f ms, over 20 ms: %d of %d | main thread %.0f%%, whole program %.0f%%\n",rend,thr,v[s],ok,a/N,1000*N/a,t[N/2],t[N*99/100],t[N-1],over,N,100*m/a,100*p/a);}
 fflush(0);TerminateProcess(GetCurrentProcess(),0);}
