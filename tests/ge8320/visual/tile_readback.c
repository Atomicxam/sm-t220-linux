/* Standalone Vulkan color LOAD/STORE regression. No device access without
 * explicit --software or --confirm-tested-icd; use a single pinned ICD. */
#include <vulkan/vulkan.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <sys/stat.h>

#define VK(call) do { VkResult res_ = (call); if (res_ != VK_SUCCESS) { \
    fprintf(stderr, "%s: VkResult %d\n", #call, res_); exit(2); } } while (0)
#define REQUIRE(x, msg) do { if (!(x)) { fprintf(stderr, "%s\n", msg); exit(2); } } while (0)
#define ST(t) .sType = VK_STRUCTURE_TYPE_##t
#define COUNT(x) ((uint32_t)(sizeof(x)/sizeof((x)[0])))

struct context {
    VkInstance instance;
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue queue;
    VkCommandPool pool;
    uint32_t family;
    bool dynamic;
};
struct testcase {
    const char *name;
    uint32_t w, h;
    VkRect2D area, rect;
    bool clear;
};
#define RECT(x,y,w,h) {{x,y},{w,h}}
static const struct testcase cases[] = {
    {"empty-full", 64,64, RECT(0,0,64,64), RECT(0,0,0,0),false},
    {"empty-offset",128,128,RECT(64,64,64,64),RECT(0,0,0,0),false},
    {"tiny-1-empty",1,1,RECT(0,0,1,1),RECT(0,0,0,0),false},
    {"tiny-1-clear",1,1,RECT(0,0,1,1),RECT(0,0,1,1),true},
    {"15x16-edge",15,16,RECT(0,0,15,16),RECT(14,15,1,1),true},
    {"16x16-edge",16,16,RECT(0,0,16,16),RECT(15,15,1,1),true},
    {"17x17-cross",17,17,RECT(0,0,17,17),RECT(15,15,2,2),true},
    {"31x32-edge",31,32,RECT(0,0,31,32),RECT(30,31,1,1),true},
    {"32x32-cross",32,32,RECT(0,0,32,32),RECT(15,15,3,3),true},
    {"33x33-offset",33,33,RECT(16,16,17,17),RECT(31,31,2,2),true},
    {"tablet-origin",800,1340,RECT(0,0,800,1340),RECT(0,0,200,200),true},
    {"tablet-offset",800,1340,RECT(0,0,800,1340),RECT(17,31,200,200),true},
    {"tablet-far-edge",800,1340,RECT(600,1140,200,200),RECT(601,1141,199,199),true},
};
static const uint8_t clear_pixel[4]={255,0,255,255};
static void initial_pixel(uint32_t x, uint32_t y, uint8_t pixel[4])
{
    pixel[0]=(uint8_t)(x*37+y*13);
    pixel[1]=(uint8_t)(x*23+y*47);
    pixel[2]=(uint8_t)(x*7+y*109);
    pixel[3]=(uint8_t)(x*19+y*3);
}
static bool inside(VkRect2D r, uint32_t x, uint32_t y)
{
    return x >= (uint32_t)r.offset.x && x-(uint32_t)r.offset.x < r.extent.width &&
           y >= (uint32_t)r.offset.y && y-(uint32_t)r.offset.y < r.extent.height;
}
static uint32_t memtype(struct context *c, uint32_t bits, VkMemoryPropertyFlags flags)
{
    VkPhysicalDeviceMemoryProperties p;
    vkGetPhysicalDeviceMemoryProperties(c->physical,&p);
    for (uint32_t i=0;i<p.memoryTypeCount;i++)
        if ((bits&(1u<<i)) && (p.memoryTypes[i].propertyFlags&flags)==flags)
            return i;
    REQUIRE(false,"required memory type unavailable"); return 0;
}
static VkDeviceMemory allocate(struct context *c, VkMemoryRequirements req, VkMemoryPropertyFlags flags)
{
    VkDeviceMemory m;
    VkMemoryAllocateInfo info={ST(MEMORY_ALLOCATE_INFO),.allocationSize=req.size,
        .memoryTypeIndex=memtype(c,req.memoryTypeBits,flags)};
    VK(vkAllocateMemory(c->device,&info,NULL,&m)); return m;
}
static void image_barrier(VkCommandBuffer cmd,VkImage image,VkImageLayout old,VkImageLayout new,
                          VkAccessFlags src,VkAccessFlags dst,VkPipelineStageFlags first,VkPipelineStageFlags last)
{
    VkImageMemoryBarrier b={ST(IMAGE_MEMORY_BARRIER),.oldLayout=old,.newLayout=new,
        .srcAccessMask=src,.dstAccessMask=dst,.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.image=image,
        .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    vkCmdPipelineBarrier(cmd,first,last,0,0,NULL,0,NULL,1,&b);
}
static void initialize(struct context *c,bool software,const char *prefix)
{
    VkApplicationInfo app={ST(APPLICATION_INFO),.pApplicationName="T220 tile readback",
        .apiVersion=VK_API_VERSION_1_3};
    VkInstanceCreateInfo ci={ST(INSTANCE_CREATE_INFO),.pApplicationInfo=&app};
    VK(vkCreateInstance(&ci,NULL,&c->instance));
    uint32_t n=0; VK(vkEnumeratePhysicalDevices(c->instance,&n,NULL));
    REQUIRE(n==1,"require a single isolated ICD/physical device");
    VK(vkEnumeratePhysicalDevices(c->instance,&n,&c->physical));
    VkPhysicalDeviceProperties props; vkGetPhysicalDeviceProperties(c->physical,&props);
    printf("device=%s type=%u api=%u.%u\n",props.deviceName,props.deviceType,
       VK_API_VERSION_MAJOR(props.apiVersion),VK_API_VERSION_MINOR(props.apiVersion));
    REQUIRE(software ? props.deviceType==VK_PHYSICAL_DEVICE_TYPE_CPU :
            (props.deviceType!=VK_PHYSICAL_DEVICE_TYPE_CPU && strncmp(props.deviceName,prefix,strlen(prefix))==0),
            "physical device does not match explicitly requested target");
    REQUIRE(props.apiVersion>=VK_API_VERSION_1_3,"requires Vulkan 1.3");
    VkPhysicalDeviceVulkan13Features f13={ST(PHYSICAL_DEVICE_VULKAN_1_3_FEATURES)};
    VkPhysicalDeviceFeatures2 f={ST(PHYSICAL_DEVICE_FEATURES_2),.pNext=&f13};
    vkGetPhysicalDeviceFeatures2(c->physical,&f);
    c->dynamic=f13.dynamicRendering;
    VkPhysicalDeviceVulkan13Features enable={ST(PHYSICAL_DEVICE_VULKAN_1_3_FEATURES),.dynamicRendering=c->dynamic};
    uint32_t qn=0; vkGetPhysicalDeviceQueueFamilyProperties(c->physical,&qn,NULL);
    REQUIRE(qn>0 && qn<1024,"invalid queue family count");
    VkQueueFamilyProperties *qs=calloc(qn,sizeof *qs); REQUIRE(qs,"allocation failed");
    vkGetPhysicalDeviceQueueFamilyProperties(c->physical,&qn,qs);
    c->family=UINT32_MAX;
    for(uint32_t k=0;k<qn;k++)
        if(qs[k].queueCount && (qs[k].queueFlags&VK_QUEUE_GRAPHICS_BIT)){c->family=k;break;}
    free(qs); REQUIRE(c->family!=UINT32_MAX,"no graphics queue");
    float priority=1;
    VkDeviceQueueCreateInfo qi={ST(DEVICE_QUEUE_CREATE_INFO),.queueFamilyIndex=c->family,
        .queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo di={ST(DEVICE_CREATE_INFO),.pNext=&enable,.queueCreateInfoCount=1,.pQueueCreateInfos=&qi};
    VK(vkCreateDevice(c->physical,&di,NULL,&c->device));
    vkGetDeviceQueue(c->device,c->family,0,&c->queue);
    VkCommandPoolCreateInfo pi={ST(COMMAND_POOL_CREATE_INFO),.queueFamilyIndex=c->family};
    VK(vkCreateCommandPool(c->device,&pi,NULL,&c->pool));
    VkFormatProperties fp; vkGetPhysicalDeviceFormatProperties(c->physical,VK_FORMAT_R8G8B8A8_UNORM,&fp);
    REQUIRE((fp.optimalTilingFeatures&(VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT|VK_FORMAT_FEATURE_TRANSFER_SRC_BIT|
        VK_FORMAT_FEATURE_TRANSFER_DST_BIT))==(VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT|VK_FORMAT_FEATURE_TRANSFER_SRC_BIT|
        VK_FORMAT_FEATURE_TRANSFER_DST_BIT),"RGBA8 format features unavailable");
}
static bool run_case(struct context *c,const struct testcase *t,bool dynamic)
{
    const VkDeviceSize bytes=(VkDeviceSize)t->w*t->h*4;
    VkBuffer buf, readback;
    VkBufferCreateInfo bi={ST(BUFFER_CREATE_INFO),.size=bytes,
        .usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VK(vkCreateBuffer(c->device,&bi,NULL,&buf));
    VkMemoryRequirements br; vkGetBufferMemoryRequirements(c->device,buf,&br);
    VkDeviceMemory bm=allocate(c,br,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK(vkBindBufferMemory(c->device,buf,bm,0));
    uint8_t *pixels;
    VK(vkMapMemory(c->device,bm,0,bytes,0,(void **)&pixels));
    for(uint32_t y=0;y<t->h;y++) for(uint32_t x=0;x<t->w;x++)
        initial_pixel(x,y,pixels+((size_t)y*t->w+x)*4);
    // Separate buffer filled with the inverse of expected output. A missing
    // GPU-to-host copy must fail even for empty LOAD/STORE passes.
    bi.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VK(vkCreateBuffer(c->device,&bi,NULL,&readback));
    VkMemoryRequirements rr; vkGetBufferMemoryRequirements(c->device,readback,&rr);
    VkDeviceMemory rm=allocate(c,rr,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK(vkBindBufferMemory(c->device,readback,rm,0));
    uint8_t *actual_pixels;
    VK(vkMapMemory(c->device,rm,0,bytes,0,(void **)&actual_pixels));
    for(uint32_t y=0;y<t->h;y++) for(uint32_t x=0;x<t->w;x++){
        uint8_t e[4]; initial_pixel(x,y,e);
        if(t->clear && inside(t->rect,x,y)) memcpy(e,clear_pixel,4);
        for(unsigned k=0;k<4;k++) actual_pixels[((size_t)y*t->w+x)*4+k]=(uint8_t)~e[k];
    }
    VkImage image; VkImageCreateInfo ii={ST(IMAGE_CREATE_INFO),.imageType=VK_IMAGE_TYPE_2D,
        .format=VK_FORMAT_R8G8B8A8_UNORM,.extent={t->w,t->h,1},.mipLevels=1,.arrayLayers=1,
        .samples=VK_SAMPLE_COUNT_1_BIT,.tiling=VK_IMAGE_TILING_OPTIMAL,
        .usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT};
    VK(vkCreateImage(c->device,&ii,NULL,&image));
    VkMemoryRequirements ir; vkGetImageMemoryRequirements(c->device,image,&ir);
    VkDeviceMemory im=allocate(c,ir,0); VK(vkBindImageMemory(c->device,image,im,0));
    VkImageView view; VkImageViewCreateInfo vi={ST(IMAGE_VIEW_CREATE_INFO),.image=image,
        .viewType=VK_IMAGE_VIEW_TYPE_2D,.format=VK_FORMAT_R8G8B8A8_UNORM,
        .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    VK(vkCreateImageView(c->device,&vi,NULL,&view));
    VkRenderPass rp=VK_NULL_HANDLE; VkFramebuffer fb=VK_NULL_HANDLE;
    if(!dynamic){
        VkAttachmentDescription a={.format=VK_FORMAT_R8G8B8A8_UNORM,.samples=VK_SAMPLE_COUNT_1_BIT,
            .loadOp=VK_ATTACHMENT_LOAD_OP_LOAD,.storeOp=VK_ATTACHMENT_STORE_OP_STORE,
            .stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE,.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference ref={0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription s={.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS,.colorAttachmentCount=1,.pColorAttachments=&ref};
        VkRenderPassCreateInfo ri={ST(RENDER_PASS_CREATE_INFO),.attachmentCount=1,.pAttachments=&a,.subpassCount=1,.pSubpasses=&s};
        VK(vkCreateRenderPass(c->device,&ri,NULL,&rp));
        VkFramebufferCreateInfo fi={ST(FRAMEBUFFER_CREATE_INFO),.renderPass=rp,.attachmentCount=1,
            .pAttachments=&view,.width=t->w,.height=t->h,.layers=1};
        VK(vkCreateFramebuffer(c->device,&fi,NULL,&fb));
    }
    VkCommandBuffer cmd; VkCommandBufferAllocateInfo ca={ST(COMMAND_BUFFER_ALLOCATE_INFO),
        .commandPool=c->pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    VK(vkAllocateCommandBuffers(c->device,&ca,&cmd));
    VkCommandBufferBeginInfo cb={ST(COMMAND_BUFFER_BEGIN_INFO),.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VK(vkBeginCommandBuffer(cmd,&cb));
    image_barrier(cmd,image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy region={.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.imageExtent={t->w,t->h,1}};
    // Host-coherent writes before submission are visible to the transfer.
    vkCmdCopyBufferToImage(cmd,buf,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
    image_barrier(cmd,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    if(dynamic){
        VkRenderingAttachmentInfo a={ST(RENDERING_ATTACHMENT_INFO),.imageView=view,
            .imageLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD,.storeOp=VK_ATTACHMENT_STORE_OP_STORE};
        VkRenderingInfo ri={ST(RENDERING_INFO),.renderArea=t->area,.layerCount=1,.colorAttachmentCount=1,.pColorAttachments=&a};
        vkCmdBeginRendering(cmd,&ri);
    } else {
        VkRenderPassBeginInfo ri={ST(RENDER_PASS_BEGIN_INFO),.renderPass=rp,.framebuffer=fb,.renderArea=t->area};
        vkCmdBeginRenderPass(cmd,&ri,VK_SUBPASS_CONTENTS_INLINE);
    }
    if(t->clear){
        VkClearAttachment a={.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT,.colorAttachment=0,.clearValue.color.float32={1,0,1,1}};
        VkClearRect r={.rect=t->rect,.baseArrayLayer=0,.layerCount=1};
        vkCmdClearAttachments(cmd,1,&a,1,&r);
    }
    if(dynamic) vkCmdEndRendering(cmd); else vkCmdEndRenderPass(cmd);
    image_barrier(cmd,image,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdCopyImageToBuffer(cmd,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&region);
    VkBufferMemoryBarrier b={ST(BUFFER_MEMORY_BARRIER),.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask=VK_ACCESS_HOST_READ_BIT,.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.buffer=readback,.offset=0,.size=bytes};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,NULL,1,&b,0,NULL);
    VK(vkEndCommandBuffer(cmd));
    VkFence fence; VkFenceCreateInfo fc={ST(FENCE_CREATE_INFO)}; VK(vkCreateFence(c->device,&fc,NULL,&fence));
    VkSubmitInfo submit={ST(SUBMIT_INFO),.commandBufferCount=1,.pCommandBuffers=&cmd};
    printf("RUN %s %s\n",dynamic?"dynamic":"legacy",t->name); fflush(stdout);
    VK(vkQueueSubmit(c->queue,1,&submit,fence));
    VK(vkWaitForFences(c->device,1,&fence,VK_TRUE,UINT64_C(5000000000)));
    size_t wrong=0;
    for(uint32_t y=0;y<t->h;y++) for(uint32_t x=0;x<t->w;x++){
        uint8_t e[4]; initial_pixel(x,y,e);
        if(t->clear && inside(t->rect,x,y)) memcpy(e,clear_pixel,4);
        uint8_t *actual=actual_pixels+((size_t)y*t->w+x)*4;
        if(memcmp(e,actual,4)){
            if(!wrong) fprintf(stderr,"first mismatch (%u,%u) expected %u,%u,%u,%u got %u,%u,%u,%u\n",x,y,
                e[0],e[1],e[2],e[3],actual[0],actual[1],actual[2],actual[3]);
            ++wrong;
        }
    }
    printf("%s %s %s bad_pixels=%zu total=%"PRIu64"\n",wrong?"FAIL":"PASS",dynamic?"dynamic":"legacy",t->name,wrong,(uint64_t)t->w*t->h);
    vkDestroyFence(c->device,fence,NULL); vkFreeCommandBuffers(c->device,c->pool,1,&cmd);
    if(fb) vkDestroyFramebuffer(c->device,fb,NULL);
    if(rp) vkDestroyRenderPass(c->device,rp,NULL);
    vkDestroyImageView(c->device,view,NULL); vkDestroyImage(c->device,image,NULL); vkFreeMemory(c->device,im,NULL);
    vkUnmapMemory(c->device,bm); vkDestroyBuffer(c->device,buf,NULL); vkFreeMemory(c->device,bm,NULL);
    vkUnmapMemory(c->device,rm); vkDestroyBuffer(c->device,readback,NULL); vkFreeMemory(c->device,rm,NULL);
    return wrong==0;
}
int main(int argc,char **argv)
{
    bool software=argc==2 && !strcmp(argv[1],"--software");
    bool hardware=argc==5 && !strcmp(argv[1],"--confirm-tested-icd") && strlen(argv[2])>=4;
    if(!software && !hardware){
        printf("Plan: %u named cases, legacy and dynamic if supported; no Vulkan calls.\n",COUNT(cases));
        for(uint32_t i=0;i<COUNT(cases);i++) printf("%s\n",cases[i].name);
        printf("Execution: --software or --confirm-tested-icd DEVICE_PREFIX legacy|dynamic CASE; pin one ICD manifest.\n");
        return argc==1 ? 0:2;
    }
    uint32_t selected=UINT32_MAX;
    bool selected_dynamic=false;
    if(hardware){
        REQUIRE(!strcmp(argv[3],"legacy") || !strcmp(argv[3],"dynamic"),"unknown API mode");
        selected_dynamic=!strcmp(argv[3],"dynamic");
        for(uint32_t i=0;i<COUNT(cases);i++) if(!strcmp(argv[4],cases[i].name)) selected=i;
        REQUIRE(selected!=UINT32_MAX,"unknown case");
    }
    const char *icd=getenv("VK_DRIVER_FILES");
    if(!icd || !*icd) icd=getenv("VK_ICD_FILENAMES");
    struct stat st;
    REQUIRE(icd && *icd && !strchr(icd,':') && stat(icd,&st)==0 && S_ISREG(st.st_mode),
        "pin exactly one existing ICD manifest file");
    REQUIRE(!getenv("VK_ADD_DRIVER_FILES"),"unset VK_ADD_DRIVER_FILES");
    struct context c={0}; initialize(&c,software,hardware?argv[2]:"");
    unsigned passed=0;
    if(hardware){
        REQUIRE(!selected_dynamic || c.dynamic,"dynamic rendering unavailable");
        if(!run_case(&c,&cases[selected],selected_dynamic)) return 1;
        ++passed;
    } else {
        for(unsigned dynamic=0;dynamic<1u+(unsigned)c.dynamic;dynamic++)
            for(uint32_t i=0;i<COUNT(cases);i++){
                if(!run_case(&c,&cases[i],dynamic!=0)) return 1;
                ++passed;
            }
    }
    printf("%u cases passed; dynamic rendering %s\n",passed,c.dynamic?"supported":"unavailable");
    vkDestroyCommandPool(c.device,c.pool,NULL); vkDestroyDevice(c.device,NULL); vkDestroyInstance(c.instance,NULL);
    return 0;
}
