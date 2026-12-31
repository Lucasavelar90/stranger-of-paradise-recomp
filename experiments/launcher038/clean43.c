#define _GNU_SOURCE
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <pthread.h>
#include <time.h>
#include <inttypes.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct { unsigned long header; void *id, *name, *author; struct { int (*open)(void*, const char*, void**); } *func; } Mod;
typedef struct { unsigned long pad[15]; PFN_vkEnumerateInstanceExtensionProperties ext; PFN_vkCreateInstance create; PFN_vkGetInstanceProcAddr get; } Hal;

static Hal *hal = NULL;
static VkInstance g_inst = VK_NULL_HANDLE;
static PFN_vkGetDeviceProcAddr real_gd = NULL;
static PFN_vkCreateDevice real_create_dev = NULL;
static PFN_vkCreateShaderModule real_csm = NULL;
static PFN_vkCreateGraphicsPipelines real_cgfx = NULL;
enum { TAB = 16384, NQ = 1792 };
typedef struct { uint64_t key, h0, h1; void *spv; uint32_t bytes; uint8_t dumped; } ShEnt;
static ShEnt mod_tab[TAB], pipe_tab[TAB];
static pthread_mutex_t sh_mu = PTHREAD_MUTEX_INITIALIZER;

static uint64_t fnv1a(const uint32_t *p, size_t n) {
    uint64_t h = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * UINT64_C(1099511628211);
    return h ? h : 1ULL;
}
static void put_ent(ShEnt *tab, uint64_t key, uint64_t h0, uint64_t h1, void *spv, uint32_t bytes) {
    if (!key) return;
    uint32_t i = (uint32_t)(((key >> 4) ^ (key >> 17)) & (TAB - 1u));
    for (uint32_t k = 0; k < TAB; ++k) {
        ShEnt *e = &tab[(i + k) & (TAB - 1u)];
        if (!e->key || e->key == key) { e->key = key; e->h0 = h0; e->h1 = h1; if (spv) { e->spv = spv; e->bytes = bytes; } return; }
    }
}
static int get_ent(ShEnt *tab, uint64_t key, uint64_t *h0, uint64_t *h1) {
    if (!key) return 0;
    uint32_t i = (uint32_t)(((key >> 4) ^ (key >> 17)) & (TAB - 1u));
    for (uint32_t k = 0; k < TAB; ++k) {
        ShEnt *e = &tab[(i + k) & (TAB - 1u)];
        if (!e->key) return 0;
        if (e->key == key) { *h0 = e->h0; *h1 = e->h1; return 1; }
    }
    return 0;
}

static int enablevrs;
static VkResult enable_rate(VkPhysicalDevice dev,const VkDeviceCreateInfo *ci,const VkAllocationCallbacks* a,VkDevice *d){
 PFN_vkGetPhysicalDeviceFeatures2 feat=(void*)hal->get(g_inst,"vkGetPhysicalDeviceFeatures2");
 PFN_vkGetPhysicalDeviceFragmentShadingRatesKHR rates=(void*)hal->get(g_inst,"vkGetPhysicalDeviceFragmentShadingRatesKHR");
 VkPhysicalDeviceFragmentShadingRateFeaturesKHR fs={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR};
 VkPhysicalDeviceFeatures2 features={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,.pNext=&fs};
 if(!feat||!rates)return real_create_dev(dev,ci,a,d);
 feat(dev,&features);
 uint32_t n=0;rates(dev,&n,NULL);VkPhysicalDeviceFragmentShadingRateKHR list[32]={0};
 if(!n||n>32)return real_create_dev(dev,ci,a,d);
 for(int i=0;i<n;i++)list[i].sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_KHR;
 if(rates(dev,&n,list)!=VK_SUCCESS)return real_create_dev(dev,ci,a,d);int ok=0;
 for(int i=0;i<n;i++){fprintf(stderr,"VRS available %ux%u flags %x\n",list[i].fragmentSize.width,list[i].fragmentSize.height,list[i].sampleCounts);if(list[i].fragmentSize.width==2&&list[i].fragmentSize.height==2&&(list[i].sampleCounts&1))ok=1;}
 if(!ok||!fs.pipelineFragmentShadingRate||ci->enabledExtensionCount>=255)return real_create_dev(dev,ci,a,d);
 for (uint32_t j=0;j<ci->enabledExtensionCount;j++)
        if(!strcmp(ci->ppEnabledExtensionNames[j],VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME))return real_create_dev(dev,ci,a,d);
    for(const VkBaseInStructure *f=ci->pNext;f;f=f->pNext)
        if(f->sType==VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR)return real_create_dev(dev,ci,a,d);
    VkDeviceCreateInfo alt=*ci;const char *ext[256];memcpy(ext,ci->ppEnabledExtensionNames,ci->enabledExtensionCount*sizeof(char*));
 ext[alt.enabledExtensionCount++]=VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME;
 alt.ppEnabledExtensionNames=ext;fs.pNext=(void*)ci->pNext;fs.primitiveFragmentShadingRate=fs.attachmentFragmentShadingRate=VK_FALSE;alt.pNext=&fs;
 VkResult ret=real_create_dev(dev,&alt,a,d);
 if(!ret){enablevrs=1;fprintf(stderr,"VRS enabled\n");return ret;}
 return real_create_dev(dev,ci,a,d);
}

static VkResult my_csm(VkDevice d, const VkShaderModuleCreateInfo *ci, const VkAllocationCallbacks *a, VkShaderModule *out) {

    VkResult r=real_csm(d,ci,a,out);
    if(r==VK_SUCCESS && out && ci && ci->pCode && ci->codeSize>=20){
        uint64_t h=fnv1a(ci->pCode,ci->codeSize/4);
        pthread_mutex_lock(&sh_mu);
        put_ent(mod_tab,(uintptr_t)*out,h,0,NULL,0);
        pthread_mutex_unlock(&sh_mu);
    }
    return r;
}
static VkResult my_cgfx(VkDevice d, VkPipelineCache c, uint32_t cnt, const VkGraphicsPipelineCreateInfo *ci, const VkAllocationCallbacks *a, VkPipeline *out) {
    const VkGraphicsPipelineCreateInfo *use=ci;
    VkGraphicsPipelineCreateInfo copies[12];

    VkPipelineMultisampleStateCreateInfo samples[12];
    VkPipelineShaderStageCreateInfo stages[12][8];
    VkPipelineFragmentShadingRateStateCreateInfoKHR rates[12]={0};
    VkShaderModule temp[12]={0};
    PFN_vkDestroyShaderModule destroy=NULL;
    PFN_vkGetDeviceProcAddr gd42=real_gd?real_gd:(PFN_vkGetDeviceProcAddr)hal->get(g_inst,"vkGetDeviceProcAddr");

    if(cnt==1 && ci && !ci->flags && !a && gd42 && real_csm && enablevrs){
        destroy=(PFN_vkDestroyShaderModule)gd42(d,"vkDestroyShaderModule");
        memcpy(copies,ci,cnt*sizeof(*ci));use=copies;
        for(unsigned i=0;destroy && i<cnt;i++){
            const VkGraphicsPipelineCreateInfo *x=ci+i;
            const VkPipelineMultisampleStateCreateInfo *m=x->pMultisampleState;
            if(!m || m->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT || m->alphaToCoverageEnable || m->alphaToOneEnable ||
               !x->pColorBlendState || (x->pColorBlendState->attachmentCount!=6 && x->pColorBlendState->attachmentCount!=1) || x->stageCount!=2 || !x->pStages) continue;
            int dyn=0;
            for(const VkBaseInStructure *ptr=m->pNext;ptr;ptr=ptr->pNext)
                if(ptr->sType==VK_STRUCTURE_TYPE_PIPELINE_SAMPLE_LOCATIONS_STATE_CREATE_INFO_EXT && ((const VkPipelineSampleLocationsStateCreateInfoEXT*)ptr)->sampleLocationsEnable)dyn=1;
            if(x->pDynamicState)for(unsigned j=0;j<x->pDynamicState->dynamicStateCount;j++)
                if(x->pDynamicState->pDynamicStates[j]==VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT)dyn=1;

            for(const VkBaseInStructure *q=x->pNext;q;q=q->pNext)
                if(q->sType==VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR)dyn=1;
            if (x->pDynamicState) for(unsigned k=0;k<x->pDynamicState->dynamicStateCount;k++)
                if(x->pDynamicState->pDynamicStates[k]==VK_DYNAMIC_STATE_FRAGMENT_SHADING_RATE_KHR)dyn=1;
            if(dyn || !enablevrs)continue;
            for(unsigned k=0;k<x->stageCount;k++){
                if(x->pStages[k].stage!=VK_SHADER_STAGE_FRAGMENT_BIT || (x->pStages[k].pSpecializationInfo && x->pStages[k].pSpecializationInfo->mapEntryCount))continue;
                uint64_t h=0,z=0;
                pthread_mutex_lock(&sh_mu);
                get_ent(mod_tab,(uintptr_t)x->pStages[k].module,&h,&z);
                pthread_mutex_unlock(&sh_mu);

                int light=h==UINT64_C(0x63ea84acb06192f6)||h==UINT64_C(0xb4b833b8e13132e3);
                if(light && (x->pColorBlendState->attachmentCount!=1))continue;
                if(!light && (x->pColorBlendState->attachmentCount!=6))continue;
                if(!light){
                VkShaderModuleCreateInfo info={.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
                switch(h){
#include "special42.h"
                default:continue;
                }
                VkShaderModule fresh=VK_NULL_HANDLE;
                if(real_csm(d,&info,NULL,&fresh)!=VK_SUCCESS)continue;
                temp[i]=fresh;
                samples[i]=*m;samples[i].sampleShadingEnable=VK_FALSE;samples[i].minSampleShading=0;
                copies[i].pMultisampleState=samples+i;
                memcpy(stages[i],x->pStages,sizeof(stages[i][0])*x->stageCount);
                stages[i][k].module=fresh;copies[i].pStages=stages[i];
                }else{
                    samples[i]=*m;samples[i].sampleShadingEnable=VK_FALSE;samples[i].minSampleShading=0;
                    copies[i].pMultisampleState=samples+i;
                }
                rates[i]=(VkPipelineFragmentShadingRateStateCreateInfoKHR){
                   .sType=VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR,
                   .pNext=x->pNext,.fragmentSize={2,getenv("LIGHT_HALF43") && light?1:2},
                   .combinerOps={VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR,VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR}};
                copies[i].pNext=rates+i;
                fprintf(stderr,"SOP43 VRS %016"PRIx64"\n",h);
                break;
            }
        }
    }

    VkResult r=real_cgfx(d,c,cnt,use,a,out);
    if(destroy)for(unsigned i=0;i<cnt;i++)if(temp[i])destroy(d,temp[i],NULL);
    if(r!=VK_SUCCESS && cnt==1 && rates[0].sType && r!=VK_ERROR_DEVICE_LOST){
        fprintf(stderr,"SOP43 fallback %d\n",r);
        r=real_cgfx(d,c,cnt,ci,a,out);
    }
    return r;
}
#define WRAP(n, fn) if (!strcmp(s, "vk" #n)) { real_##fn = (void*)f; return (PFN_vkVoidFunction)my_##fn; }
static PFN_vkVoidFunction wrap(const char *s, PFN_vkVoidFunction f) {
    if (!f) return NULL;
    WRAP(CreateShaderModule, csm)
    WRAP(CreateGraphicsPipelines, cgfx)
    return f;
}
static PFN_vkVoidFunction my_gd(VkDevice d, const char *s) { return wrap(s, real_gd(d, s)); }
static VkResult empty_layers(uint32_t *n, VkLayerProperties *p) { (void)p; *n = 0; return VK_SUCCESS; }

PFN_vkVoidFunction vkGetInstanceProcAddr(VkInstance i, const char *s) {
    if (!hal) {
        const char *drv = getenv("REAL_DRIVER");
        void *lib = dlopen(drv ? drv : "libturnip_stablev2.so", RTLD_NOW | RTLD_LOCAL);
        Mod *m = lib ? (Mod *)dlsym(lib, "HMI") : NULL;
        if (!m || m->func->open(m, "vk0", (void **)&hal)) return NULL;

    }
    if (i) g_inst = i;
    PFN_vkVoidFunction f = hal->get(i, s);
    if (!i && !f) {
        if (!strcmp(s, "vkCreateInstance")) return (PFN_vkVoidFunction)hal->create;
        if (!strcmp(s, "vkEnumerateInstanceExtensionProperties")) return (PFN_vkVoidFunction)hal->ext;
        if (!strcmp(s, "vkEnumerateInstanceLayerProperties")) return (PFN_vkVoidFunction)empty_layers;
    }
    if (f) {
        if (!strcmp(s, "vkGetDeviceProcAddr")) { real_gd = (PFN_vkGetDeviceProcAddr)f; return (PFN_vkVoidFunction)my_gd; }
        if (!strcmp(s, "vkCreateDevice")) { real_create_dev = (PFN_vkCreateDevice)f; return (PFN_vkVoidFunction)enable_rate; }
    }
    return wrap(s, f);
}
