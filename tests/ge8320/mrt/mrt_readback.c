/* Independent offscreen two-render-target tests. Reuse the already verified
 * context, allocation helpers and vertex shader from visual-v2. */
#define main tile_readback_v2_main
#include "../visual-v2/tile_readback_v2.c"
#undef main
#include "mrt_shader.inc"

struct mrt_case {
    const char *name;
    uint32_t w,h;
    VkRect2D area,rect;
    VkAttachmentLoadOp loads[2];
    bool draw,masked;
};
#define LOAD VK_ATTACHMENT_LOAD_OP_LOAD
#define CLR VK_ATTACHMENT_LOAD_OP_CLEAR
#define DONT VK_ATTACHMENT_LOAD_OP_DONT_CARE
static const struct mrt_case mcases[]={
    {"load-load-empty",64,64,RECT(0,0,64,64),RECT(0,0,0,0),{LOAD,LOAD},false,false},
    {"load-load-offset-empty",128,128,RECT(64,64,64,64),RECT(0,0,0,0),{LOAD,LOAD},false,false},
    {"load-load-draw",64,64,RECT(0,0,64,64),RECT(15,17,19,23),{LOAD,LOAD},true,false},
    {"load-load-masked",64,64,RECT(0,0,64,64),RECT(15,17,19,23),{LOAD,LOAD},true,true},
    {"load-clear-empty",128,128,RECT(64,64,64,64),RECT(0,0,0,0),{LOAD,CLR},false,false},
    {"load-clear-draw",128,128,RECT(64,64,64,64),RECT(81,85,15,17),{LOAD,CLR},true,false},
    {"load-clear-masked",64,64,RECT(0,0,64,64),RECT(15,17,19,23),{LOAD,CLR},true,true},
    {"clear-load-draw",33,33,RECT(16,16,17,17),RECT(31,31,2,2),{CLR,LOAD},true,false},
    {"load-dontcare-draw",64,64,RECT(0,0,64,64),RECT(15,17,19,23),{LOAD,DONT},true,false},
    {"load-dontcare-offset",128,128,RECT(64,64,64,64),RECT(81,85,15,17),{LOAD,DONT},true,false},
    {"load-load-tiny",1,1,RECT(0,0,1,1),RECT(0,0,1,1),{LOAD,LOAD},true,false},
    {"load-load-tablet",800,1340,RECT(0,0,800,1340),RECT(17,31,200,200),{LOAD,LOAD},true,false},
};
static const uint8_t shader_colors[2][4]={{255,0,255,255},{0,255,0,255}};
static const uint8_t pass_clear[2][4]={{0,0,255,255},{255,255,0,255}};
static VkClearValue clear_value(unsigned a)
{
    VkClearValue out={0};
    for(unsigned k=0;k<4;k++) out.color.float32[k]=pass_clear[a][k]?1.0f:0.0f;
    return out;
}
static void source_pixel(unsigned a,uint32_t x,uint32_t y,uint8_t e[4])
{
    initial_pixel(x,y,e);
    if(a) for(unsigned k=0;k<4;k++) e[k]=(uint8_t)~e[k];
}
static bool expected_pixel(const struct mrt_case *t,unsigned a,uint32_t x,uint32_t y,uint8_t e[4])
{
    bool drawn=t->draw&&inside(t->rect,x,y);
    // Conservative: no assertion on undefined DONT_CARE pixels, anywhere
    // on that attachment except fully overwritten fragments.
    if(t->loads[a]==DONT && !drawn) return false;
    source_pixel(a,x,y,e);
    if(t->loads[a]==CLR && inside(t->area,x,y)) memcpy(e,pass_clear[a],4);
    if(drawn) for(unsigned k=0;k<4;k++)
        if(!t->masked || k==0 || k==3) e[k]=shader_colors[a][k];
    return true;
}
struct target {
    VkImage image;
    VkImageView view;
    VkDeviceMemory im,um,rm;
    VkBuffer upload,readback;
    uint8_t *src,*dst;
};
static void make_buffer(struct context *c,VkDeviceSize bytes,VkBufferUsageFlags usage,
                        VkBuffer *buffer,VkDeviceMemory *memory,uint8_t **map)
{
    VkBufferCreateInfo bi={ST(BUFFER_CREATE_INFO),.size=bytes,.usage=usage};
    VK(vkCreateBuffer(c->device,&bi,NULL,buffer));
    VkMemoryRequirements req; vkGetBufferMemoryRequirements(c->device,*buffer,&req);
    *memory=allocate(c,req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK(vkBindBufferMemory(c->device,*buffer,*memory,0));
    void *mapped=NULL;
    VK(vkMapMemory(c->device,*memory,0,bytes,0,&mapped)); *map=mapped;
}
static void make_target(struct context *c,const struct mrt_case *t,unsigned a,struct target *g)
{
    VkDeviceSize bytes=(VkDeviceSize)t->w*t->h*4;
    make_buffer(c,bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,&g->upload,&g->um,&g->src);
    make_buffer(c,bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,&g->readback,&g->rm,&g->dst);
    for(uint32_t y=0;y<t->h;y++) for(uint32_t x=0;x<t->w;x++){
        size_t i=((size_t)y*t->w+x)*4;
        source_pixel(a,x,y,g->src+i);
        uint8_t e[4]={0};
        if(expected_pixel(t,a,x,y,e)) for(unsigned k=0;k<4;k++) g->dst[i+k]=(uint8_t)~e[k];
        else memset(g->dst+i,0xa5,4);
    }
    VkImageCreateInfo ii={ST(IMAGE_CREATE_INFO),.imageType=VK_IMAGE_TYPE_2D,.format=VK_FORMAT_R8G8B8A8_UNORM,
        .extent={t->w,t->h,1},.mipLevels=1,.arrayLayers=1,.samples=VK_SAMPLE_COUNT_1_BIT,
        .tiling=VK_IMAGE_TILING_OPTIMAL,.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
    VK(vkCreateImage(c->device,&ii,NULL,&g->image));
    VkMemoryRequirements ir; vkGetImageMemoryRequirements(c->device,g->image,&ir);
    g->im=allocate(c,ir,0); VK(vkBindImageMemory(c->device,g->image,g->im,0));
    VkImageViewCreateInfo vi={ST(IMAGE_VIEW_CREATE_INFO),.image=g->image,.viewType=VK_IMAGE_VIEW_TYPE_2D,
        .format=VK_FORMAT_R8G8B8A8_UNORM,.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    VK(vkCreateImageView(c->device,&vi,NULL,&g->view));
}
static void destroy_target(struct context *c,struct target *g)
{
    vkDestroyImageView(c->device,g->view,NULL); vkDestroyImage(c->device,g->image,NULL); vkFreeMemory(c->device,g->im,NULL);
    vkUnmapMemory(c->device,g->um); vkDestroyBuffer(c->device,g->upload,NULL); vkFreeMemory(c->device,g->um,NULL);
    vkUnmapMemory(c->device,g->rm); vkDestroyBuffer(c->device,g->readback,NULL); vkFreeMemory(c->device,g->rm,NULL);
}
static VkPipeline make_mrt_pipeline(struct context *c,const struct mrt_case *t,bool dynamic,VkRenderPass rp,VkPipelineLayout *layout)
{
    VkShaderModule vs=shader_module(c,shader_vert,sizeof shader_vert);
    VkShaderModule fs=shader_module(c,shader_mrt_frag,sizeof shader_mrt_frag);
    VkPushConstantRange push={.stageFlags=VK_SHADER_STAGE_VERTEX_BIT,.size=sizeof(float)};
    VkPipelineLayoutCreateInfo li={ST(PIPELINE_LAYOUT_CREATE_INFO),.pushConstantRangeCount=1,.pPushConstantRanges=&push};
    VK(vkCreatePipelineLayout(c->device,&li,NULL,layout));
    VkPipelineShaderStageCreateInfo stages[]={
        {ST(PIPELINE_SHADER_STAGE_CREATE_INFO),.stage=VK_SHADER_STAGE_VERTEX_BIT,.module=vs,.pName="main"},
        {ST(PIPELINE_SHADER_STAGE_CREATE_INFO),.stage=VK_SHADER_STAGE_FRAGMENT_BIT,.module=fs,.pName="main"}};
    VkPipelineVertexInputStateCreateInfo vi={ST(PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO)};
    VkPipelineInputAssemblyStateCreateInfo ia={ST(PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO),.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkViewport vp={.x=(float)t->rect.offset.x,.y=(float)t->rect.offset.y,.width=(float)t->rect.extent.width,
        .height=(float)t->rect.extent.height,.minDepth=0,.maxDepth=1};
    VkPipelineViewportStateCreateInfo vpi={ST(PIPELINE_VIEWPORT_STATE_CREATE_INFO),
        .viewportCount=1,.pViewports=&vp,.scissorCount=1,.pScissors=&t->rect};
    VkPipelineRasterizationStateCreateInfo rs={ST(PIPELINE_RASTERIZATION_STATE_CREATE_INFO),
        .polygonMode=VK_POLYGON_MODE_FILL,.cullMode=VK_CULL_MODE_NONE,.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE,.lineWidth=1};
    VkPipelineMultisampleStateCreateInfo ms={ST(PIPELINE_MULTISAMPLE_STATE_CREATE_INFO),.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT};
    VkColorComponentFlags mask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_A_BIT;
    if(!t->masked) mask|=VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    // Same masks avoid requiring independentBlend.
    VkPipelineColorBlendAttachmentState colors[2]={{.colorWriteMask=mask},{.colorWriteMask=mask}};
    VkPipelineColorBlendStateCreateInfo cb={ST(PIPELINE_COLOR_BLEND_STATE_CREATE_INFO),.attachmentCount=2,.pAttachments=colors};
    VkFormat formats[2]={VK_FORMAT_R8G8B8A8_UNORM,VK_FORMAT_R8G8B8A8_UNORM};
    VkPipelineRenderingCreateInfo dr={ST(PIPELINE_RENDERING_CREATE_INFO),.colorAttachmentCount=2,.pColorAttachmentFormats=formats};
    VkGraphicsPipelineCreateInfo pi={ST(GRAPHICS_PIPELINE_CREATE_INFO),.pNext=dynamic?&dr:NULL,.stageCount=2,.pStages=stages,
        .pVertexInputState=&vi,.pInputAssemblyState=&ia,.pViewportState=&vpi,.pRasterizationState=&rs,.pMultisampleState=&ms,
        .pColorBlendState=&cb,.layout=*layout,.renderPass=rp};
    VkPipeline pipeline; VK(vkCreateGraphicsPipelines(c->device,VK_NULL_HANDLE,1,&pi,NULL,&pipeline));
    vkDestroyShaderModule(c->device,fs,NULL); vkDestroyShaderModule(c->device,vs,NULL);
    return pipeline;
}
static bool run_mrt(struct context *c,const struct mrt_case *t,bool dynamic)
{
    struct target g[2]={0};
    for(unsigned a=0;a<2;a++) make_target(c,t,a,&g[a]);
    VkRenderPass rp=VK_NULL_HANDLE; VkFramebuffer fb=VK_NULL_HANDLE;
    VkClearValue clears[2]={clear_value(0),clear_value(1)};
    if(!dynamic){
        VkAttachmentDescription att[2];
        VkAttachmentReference refs[2];
        VkImageView views[2];
        for(unsigned a=0;a<2;a++){
            att[a]=(VkAttachmentDescription){.format=VK_FORMAT_R8G8B8A8_UNORM,.samples=VK_SAMPLE_COUNT_1_BIT,
                .loadOp=t->loads[a],.storeOp=VK_ATTACHMENT_STORE_OP_STORE,.stencilLoadOp=DONT,
                .stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE,
                .initialLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
            refs[a]=(VkAttachmentReference){a,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}; views[a]=g[a].view;
        }
        VkSubpassDescription s={.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS,.colorAttachmentCount=2,.pColorAttachments=refs};
        VkRenderPassCreateInfo ri={ST(RENDER_PASS_CREATE_INFO),.attachmentCount=2,.pAttachments=att,.subpassCount=1,.pSubpasses=&s};
        VK(vkCreateRenderPass(c->device,&ri,NULL,&rp));
        VkFramebufferCreateInfo fi={ST(FRAMEBUFFER_CREATE_INFO),.renderPass=rp,.attachmentCount=2,.pAttachments=views,
            .width=t->w,.height=t->h,.layers=1};
        VK(vkCreateFramebuffer(c->device,&fi,NULL,&fb));
    }
    VkPipelineLayout layout=VK_NULL_HANDLE; VkPipeline pipeline=VK_NULL_HANDLE;
    if(t->draw) pipeline=make_mrt_pipeline(c,t,dynamic,rp,&layout);
    VkCommandBuffer cmd; VkCommandBufferAllocateInfo ca={ST(COMMAND_BUFFER_ALLOCATE_INFO),
        .commandPool=c->pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    VK(vkAllocateCommandBuffers(c->device,&ca,&cmd));
    VkCommandBufferBeginInfo cb={ST(COMMAND_BUFFER_BEGIN_INFO),.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VK(vkBeginCommandBuffer(cmd,&cb));
    VkBufferImageCopy region={.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.imageExtent={t->w,t->h,1}};
    for(unsigned a=0;a<2;a++){
        image_barrier(cmd,g[a].image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,
            VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdCopyBufferToImage(cmd,g[a].upload,g[a].image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
        image_barrier(cmd,g[a].image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    }
    if(dynamic){
        VkRenderingAttachmentInfo at[2];
        for(unsigned a=0;a<2;a++) at[a]=(VkRenderingAttachmentInfo){ST(RENDERING_ATTACHMENT_INFO),
            .imageView=g[a].view,.imageLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp=t->loads[a],.storeOp=VK_ATTACHMENT_STORE_OP_STORE,.clearValue=clears[a]};
        VkRenderingInfo ri={ST(RENDERING_INFO),.renderArea=t->area,.layerCount=1,.colorAttachmentCount=2,.pColorAttachments=at};
        vkCmdBeginRendering(cmd,&ri);
    } else {
        VkRenderPassBeginInfo ri={ST(RENDER_PASS_BEGIN_INFO),.renderPass=rp,.framebuffer=fb,.renderArea=t->area,
            .clearValueCount=2,.pClearValues=clears};
        vkCmdBeginRenderPass(cmd,&ri,VK_SUBPASS_CONTENTS_INLINE);
    }
    if(t->draw){
        float zero=0;
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        vkCmdPushConstants(cmd,layout,VK_SHADER_STAGE_VERTEX_BIT,0,sizeof zero,&zero);
        vkCmdDraw(cmd,3,1,0,0);
    }
    if(dynamic) vkCmdEndRendering(cmd); else vkCmdEndRenderPass(cmd);
    for(unsigned a=0;a<2;a++){
        image_barrier(cmd,g[a].image,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdCopyImageToBuffer(cmd,g[a].image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,g[a].readback,1,&region);
        VkBufferMemoryBarrier b={ST(BUFFER_MEMORY_BARRIER),.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask=VK_ACCESS_HOST_READ_BIT,.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
            .buffer=g[a].readback,.offset=0,.size=(VkDeviceSize)t->w*t->h*4};
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,NULL,1,&b,0,NULL);
    }
    VK(vkEndCommandBuffer(cmd));
    VkFence fence; VkFenceCreateInfo fc={ST(FENCE_CREATE_INFO)}; VK(vkCreateFence(c->device,&fc,NULL,&fence));
    VkSubmitInfo submit={ST(SUBMIT_INFO),.commandBufferCount=1,.pCommandBuffers=&cmd};
    printf("RUN %s %s\n",dynamic?"dynamic":"legacy",t->name); fflush(stdout);
    VK(vkQueueSubmit(c->queue,1,&submit,fence));
    VK(vkWaitForFences(c->device,1,&fence,VK_TRUE,UINT64_C(5000000000)));
    uint64_t checked=0,skipped=0,bad=0;
    for(unsigned a=0;a<2;a++) for(uint32_t y=0;y<t->h;y++) for(uint32_t x=0;x<t->w;x++){
        uint8_t e[4];
        if(!expected_pixel(t,a,x,y,e)){++skipped;continue;}
        ++checked;
        const uint8_t *actual=g[a].dst+((size_t)y*t->w+x)*4;
        if(memcmp(e,actual,4)){
            if(!bad) fprintf(stderr,"first mismatch MRT%u (%u,%u) expected %u,%u,%u,%u got %u,%u,%u,%u\n",a,x,y,
                e[0],e[1],e[2],e[3],actual[0],actual[1],actual[2],actual[3]);
            ++bad;
        }
    }
    printf("%s %s %s bad=%"PRIu64" undefined_skipped=%"PRIu64" defined_checked=%"PRIu64"\n",
        bad?"FAIL":"PASS",dynamic?"dynamic":"legacy",t->name,bad,skipped,checked);
    vkDestroyFence(c->device,fence,NULL); vkFreeCommandBuffers(c->device,c->pool,1,&cmd);
    if(pipeline) vkDestroyPipeline(c->device,pipeline,NULL);
    if(layout) vkDestroyPipelineLayout(c->device,layout,NULL);
    if(fb) vkDestroyFramebuffer(c->device,fb,NULL);
    if(rp) vkDestroyRenderPass(c->device,rp,NULL);
    for(unsigned a=0;a<2;a++) destroy_target(c,&g[a]);
    return bad==0;
}
int main(int argc,char **argv)
{
    bool software=argc==2&&!strcmp(argv[1],"--software");
    bool hardware=argc==5&&!strcmp(argv[1],"--confirm-tested-icd")&&strlen(argv[2])>=4;
    if(!software&&!hardware){
        printf("Plan: %u named MRT cases, legacy and dynamic if supported; no Vulkan calls.\n",COUNT(mcases));
        for(uint32_t i=0;i<COUNT(mcases);i++) puts(mcases[i].name);
        printf("Execution: --software or --confirm-tested-icd DEVICE_PREFIX legacy|dynamic CASE; pin one ICD manifest.\n");
        return argc==1?0:2;
    }
    uint32_t selected=UINT32_MAX; bool selected_dynamic=false;
    if(hardware){
        REQUIRE(!strcmp(argv[3],"legacy")||!strcmp(argv[3],"dynamic"),"unknown API mode");
        selected_dynamic=!strcmp(argv[3],"dynamic");
        for(uint32_t i=0;i<COUNT(mcases);i++) if(!strcmp(argv[4],mcases[i].name)) selected=i;
        REQUIRE(selected!=UINT32_MAX,"unknown case");
    }
    const char *icd=getenv("VK_DRIVER_FILES"); if(!icd||!*icd) icd=getenv("VK_ICD_FILENAMES");
    struct stat st;
    REQUIRE(icd&&*icd&&!strchr(icd,':')&&stat(icd,&st)==0&&S_ISREG(st.st_mode),"pin exactly one existing ICD manifest file");
    REQUIRE(!getenv("VK_ADD_DRIVER_FILES"),"unset VK_ADD_DRIVER_FILES");
    struct context c={0}; initialize(&c,software,hardware?argv[2]:"");
    VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(c.physical,&p);
    REQUIRE(p.limits.maxColorAttachments>=2,"two color attachments unsupported");
    unsigned passed=0;
    if(hardware){
        REQUIRE(!selected_dynamic||c.dynamic,"dynamic rendering unavailable");
        if(!run_mrt(&c,&mcases[selected],selected_dynamic)) return 1;
        ++passed;
    } else for(unsigned dynamic=0;dynamic<1u+(unsigned)c.dynamic;dynamic++)
        for(uint32_t i=0;i<COUNT(mcases);i++){
            if(!run_mrt(&c,&mcases[i],dynamic!=0)) return 1;
            ++passed;
        }
    printf("%u MRT cases passed; dynamic rendering %s\n",passed,c.dynamic?"supported":"unavailable");
    vkDestroyCommandPool(c.device,c.pool,NULL); vkDestroyDevice(c.device,NULL); vkDestroyInstance(c.instance,NULL);
    return 0;
}
