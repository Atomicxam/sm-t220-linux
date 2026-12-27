/* Offline harness. Types deliberately minimal; actual predicate is extracted
 * from the pinned source by run_predicate.py. Not a Vulkan or GPU emulator. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#define VK_ATTACHMENT_UNUSED UINT32_MAX
#define VK_ATTACHMENT_LOAD_OP_LOAD 0
#define VK_ATTACHMENT_LOAD_OP_CLEAR 1
#define VK_ATTACHMENT_LOAD_OP_DONT_CARE 2
struct color_init { uint32_t index, op; };
struct eot_surface { uint32_t attachment_idx; bool need_resolve; };
struct pvr_renderpass_hwsetup_render {
    bool requires_frag_pr;
    uint32_t view_mask, sample_count, color_init_count, eot_surface_count;
    bool load_op_state;
    struct color_init color_init[4];
    struct eot_surface eot_surfaces[4];
    uint32_t ds_attach_idx;
    bool depth_store, stencil_store;
};
struct rstate { uint32_t layers; };
struct pvr_render_pass_info {
    struct rstate *rstate;
    const struct pvr_renderpass_hwsetup_render *hw;
    bool suspend, resume;
};
struct pvr_cmd_buffer { struct { struct pvr_render_pass_info render_pass_info; } state; };
struct pvr_sub_cmd_gfx { unsigned hw_render_idx; bool barrier_store, barrier_load; };
static const struct pvr_renderpass_hwsetup_render *
pvr_arch_pass_info_get_hw_render(const struct pvr_render_pass_info *info, unsigned idx)
{
    (void)idx;
    return info->hw;
}
#include "predicate.inc"

static unsigned count, failures;
#define CASE(label, expected, ...) do { \
    struct pvr_renderpass_hwsetup_render h = base; \
    struct rstate r = { .layers = 1 }; \
    struct pvr_cmd_buffer c = { .state.render_pass_info = { .rstate = &r, .hw = &h } }; \
    struct pvr_sub_cmd_gfx s = {0}; \
    __VA_ARGS__; \
    const bool actual = pvr_sub_cmd_gfx_skips_empty_tiles(&c, &s); \
    ++count; \
    if (actual != (expected)) ++failures; \
    printf("%s\t%s\t%s\n", actual == (expected) ? "PASS" : "FAIL", label, actual ? "skip" : "keep"); \
} while (0)

int main(void)
{
    const struct pvr_renderpass_hwsetup_render base = {
        .view_mask = 1, .sample_count = 1, .color_init_count = 1,
        .eot_surface_count = 1, .load_op_state = true,
        .color_init = {{.index = 0, .op = VK_ATTACHMENT_LOAD_OP_LOAD}},
        .eot_surfaces = {{.attachment_idx = 0}}, .ds_attach_idx = VK_ATTACHMENT_UNUSED,
    };
    CASE("LOAD/STORE single color", true, (void)0);
    CASE("scratch partial render", false, h.requires_frag_pr = true);
    CASE("barrier store", false, s.barrier_store = true);
    CASE("barrier load", false, s.barrier_load = true);
    CASE("suspend", false, c.state.render_pass_info.suspend = true);
    CASE("resume", false, c.state.render_pass_info.resume = true);
    CASE("two layers", false, r.layers = 2);
    CASE("multiple views", false, h.view_mask = 3);
    CASE("view 1 only", false, h.view_mask = 2);
    CASE("MSAA", false, h.sample_count = 4);
    CASE("no color initialization", false, h.color_init_count = 0);
    CASE("no load state", false, h.load_op_state = false);
    CASE("CLEAR", false, h.color_init[0].op = VK_ATTACHMENT_LOAD_OP_CLEAR);
    CASE("DONT_CARE listed", false, h.color_init[0].op = VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    CASE("two LOAD/STORE attachments", true,
         h.color_init_count = h.eot_surface_count = 2; h.color_init[1].index = h.eot_surfaces[1].attachment_idx = 1);
    CASE("second color CLEAR", false, h.color_init_count = 2; h.color_init[1].op = VK_ATTACHMENT_LOAD_OP_CLEAR);
    CASE("color resolve", false, h.eot_surfaces[0].need_resolve = true);
    CASE("second color resolve", false, h.eot_surface_count = 2; h.eot_surfaces[1].need_resolve = true);
    CASE("depth retained", false, h.ds_attach_idx = 1; h.depth_store = true);
    CASE("stencil retained", false, h.ds_attach_idx = 1; h.stencil_store = true);
    CASE("transient depth/stencil", true, h.ds_attach_idx = 1);
    /* These document what the function actually accepts, not bugs: unmapped
     * init -> store may be undefined contents or initialized by other geometry. */
    CASE("EOT attachment missing from LOAD list (audit)", true,
         h.eot_surface_count = 2; h.eot_surfaces[1].attachment_idx = 1);
    CASE("EOT count zero (audit)", true, h.eot_surface_count = 0);
    printf("%u/%u predicate cases passed\n", count - failures, count);
    return failures != 0;
}
