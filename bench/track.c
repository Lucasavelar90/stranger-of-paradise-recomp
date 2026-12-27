#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef struct Mod {unsigned long header;void *id,*name,*author;struct {int(*open)(void*,const char*,void**);} *func;} Mod;
typedef struct {unsigned long pad[15];PFN_vkEnumerateInstanceExtensionProperties ext;PFN_vkCreateInstance create;PFN_vkGetInstanceProcAddr get;} Hal;
static Hal *hal;
static PFN_vkGetDeviceProcAddr gd;
static PFN_vkCmdBeginRendering begin;
static PFN_vkCmdDrawIndexed draw;
static PFN_vkCmdDispatch dispatch;
static PFN_vkCmdSetViewport vp;
static PFN_vkCmdSetViewportWithCount vpc;
static PFN_vkCreateDevice create;
typedef struct {int kind,w,h,n;long long verts;} Count;
static _Thread_local Count tab[128];
static _Thread_local int N,W,H;
static _Thread_local long sec;
static void count(int k,int w,int h,long long vertices){
 struct timespec tm;clock_gettime(CLOCK_MONOTONIC,&tm);
 if(tm.tv_sec>=sec+2){
   if(N){char s[4096];int n=0;for(int i=0;i<N && n<3990;i++){Count t=tab[i]; if(t.n>=5)n+=snprintf(s+n,sizeof(s)-n," %c%dx%d:%d/%lld",t.kind,t.w,t.h,t.n,t.verts/1000);}s[n]=0;if(n)fprintf(stderr,"VKM %ld%s\n",tm.tv_sec,s);}
   N=0;sec=tm.tv_sec;
 }
 int i=0;for(;i<N;i++)if(tab[i].kind==k&&tab[i].w==w&&tab[i].h==h)break;
 if(i>=128)return;
 if(i==N)tab[N++]=(Count){k,w,h,0,0};
 tab[i].n++;tab[i].verts+=vertices;
}
static void mybegin(VkCommandBuffer b,const VkRenderingInfo *p){
 W=p->renderArea.extent.width;H=p->renderArea.extent.height;
 count('R',W,H,0);begin(b,p);
}
static void mydraw(VkCommandBuffer b,uint32_t v,uint32_t n,uint32_t i,int32_t j,uint32_t f){count('D',W,H,(long long)v*n);draw(b,v,n,i,j,f);}
static void mydispatch(VkCommandBuffer b,uint32_t x,uint32_t y,uint32_t z){count('C',x,y,z);dispatch(b,x,y,z);}
static void myvp(VkCommandBuffer b,uint32_t i,uint32_t n,const VkViewport *p){if(n)count('V',p->width,p->height,0);vp(b,i,n,p);}
static void myvpc(VkCommandBuffer b,uint32_t n,const VkViewport *p){if(n)count('V',p->width,p->height,0);vpc(b,n,p);}
static VkInstance inst;
static VkResult mycreate(VkPhysicalDevice dev,const VkDeviceCreateInfo *ci,const VkAllocationCallbacks* a,VkDevice *d){
 PFN_vkEnumerateDeviceExtensionProperties e=(void*)hal->get(inst,"vkEnumerateDeviceExtensionProperties");
 uint32_t n=0;e(dev,NULL,&n,NULL);VkExtensionProperties *arr=calloc(n,sizeof(*arr));e(dev,NULL,&n,arr);
 for(int i=0;i<n;i++)if(strstr(arr[i].extensionName,"shading_rate")||strstr(arr[i].extensionName,"density_map"))fprintf(stderr,"CAPS %s\n",arr[i].extensionName);
 free(arr);return create(dev,ci,a,d);
}
#define WRAP(n,v) if(!strcmp(s,"vk"#n)){v=(void*)f;return (void*)my##v;}
static PFN_vkVoidFunction wrap(const char*s,PFN_vkVoidFunction f){
 if(!f)return 0;
 WRAP(CmdBeginRendering,begin) WRAP(CmdBeginRenderingKHR,begin)
 WRAP(CmdDrawIndexed,draw) WRAP(CmdDispatch,dispatch)
 WRAP(CmdSetViewport,vp) WRAP(CmdSetViewportWithCount,vpc) WRAP(CmdSetViewportWithCountEXT,vpc)
 return f;
}
static PFN_vkVoidFunction mygd(VkDevice d,const char*s){return wrap(s,gd(d,s));}
static VkResult empty(uint32_t *n,VkLayerProperties *p){*n=0;return 0;}
PFN_vkVoidFunction vkGetInstanceProcAddr(VkInstance i,const char*s){
 if(!hal){void *lib=dlopen(getenv("REAL_DRIVER"),RTLD_NOW|RTLD_LOCAL);Mod *m=dlsym(lib,"HMI");if(!m||m->func->open(m,"vk0",(void**)&hal))return NULL;}
 if(i)inst=i;
 PFN_vkVoidFunction f=hal->get(i,s);
 if(!i&&!f){
  if(!strcmp(s,"vkCreateInstance"))return (void*)hal->create;
  if(!strcmp(s,"vkEnumerateInstanceExtensionProperties"))return (void*)hal->ext;
  if(!strcmp(s,"vkEnumerateInstanceLayerProperties"))return (void*)empty;
 }
 if(f){WRAP(GetDeviceProcAddr,gd) WRAP(CreateDevice,create)}
 return wrap(s,f);
}
