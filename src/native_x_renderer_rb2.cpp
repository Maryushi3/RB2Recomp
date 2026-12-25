// rb2 - NativeXRenderer for Rock Band 2: the game's D3D entry points and its D3D device and object layouts.
//
// The XDK Direct3D library (XDK 2.0.7645: `lis r3,7645` passed to VdInitializeEngines at 0x826CEF60) is linked into
// default.xex around 0x826F0150-0x8270F170. It is GH Metallica's (XDK 2.0.7978) function for function: 14 of the
// entry points match it instruction for instruction, the others in shape and in the device fields they use. The
// device layout is GH Metallica's up to the flags (+10940); its current objects sit 4 to 8 bytes lower; the resource
// objects are the same (docs/native-x-renderer-rb2.md). The hooks only run the original function unless a
// NativeXRenderer feature is on (--native_x_renderer_trace, --native_x_renderer_verify, --native_x_renderer).

#include "native_x_renderer_rb2.h"

#include "ark.h"

#include <native_x_renderer/hooks.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <vector>

// Draws. DrawVerticesUP (sub_826FD150, 5 engine sites) calls BeginVertices and commits its packets inline
// ([dev+48] = [dev+13444]); EndVertices (sub_826FD6B8) is that same store, called by the engine's own pair after
// BeginVertices (sub_8264AC28) and BeginIndexedVertices (sub_82646650). inline_draw_end commits all of them, so
// EndVertices is not hooked. No DrawIndexedVerticesUP in this executable.
NATIVE_X_RENDERER_HOOK(826FDAB8, DrawIndexedVertices)
NATIVE_X_RENDERER_HOOK(826FD6C8, DrawVertices)
NATIVE_X_RENDERER_HOOK(826FD150, DrawVerticesUP)  // calls BeginVertices, inlines the end
NATIVE_X_RENDERER_HOOK(826FCCB8, BeginVertices)
NATIVE_X_RENDERER_HOOK(826FD198, BeginIndexedVertices)

// Targets, clears, the resolve, tiling. The engine calls SetRenderTarget through 0x826F70C8 (b 0x826F6AA8). The 3D
// scene is drawn first; the final composite is a tiling bracket of two tiles side by side (640x720), which EndTiling
// resolves into the front buffer (NativeXRenderer's D167-D170).
NATIVE_X_RENDERER_HOOK(826F6AA8, SetRenderTarget)
NATIVE_X_RENDERER_HOOK(826F6DF0, SetDepthStencilSurface)
NATIVE_X_RENDERER_HOOK(826FCBF8, Clear)  // calls ClearF
NATIVE_X_RENDERER_HOOK(826FCAD0, ClearF)
NATIVE_X_RENDERER_HOOK(826F7850, Resolve)
NATIVE_X_RENDERER_HOOK(82706060, BeginTiling)
NATIVE_X_RENDERER_HOOK(827063E0, EndTiling)
NATIVE_X_RENDERER_HOOK(82705EF0, SetPredication)
NATIVE_X_RENDERER_HOOK(826F6978, SetViewport)  // D3DVIEWPORT9 (integers), stored as floats at +12648
NATIVE_X_RENDERER_HOOK(826F6148, SetScissorRect)

// Shaders, vertex input, textures, constants. The engine also writes single VS/PS constants and sampler-state patches
// straight into the device and sets their dirty bits itself; no command-buffer packets of its own.
NATIVE_X_RENDERER_HOOK(826FFFC8, SetVertexShader)
NATIVE_X_RENDERER_HOOK(826FFD10, SetPixelShader)
NATIVE_X_RENDERER_HOOK(82700198, SetVertexDeclaration)
NATIVE_X_RENDERER_HOOK(826F6240, SetStreamSource)
NATIVE_X_RENDERER_HOOK(826F6360, SetIndices)
NATIVE_X_RENDERER_HOOK(826F3A08, SetTexture)
NATIVE_X_RENDERER_HOOK(826FF990, SetVertexShaderConstantF)
NATIVE_X_RENDERER_HOOK(826FFA70, SetPixelShaderConstantF)

// Resources the CPU writes.
NATIVE_X_RENDERER_HOOK(826F0EC0, VertexBufferLock)
NATIVE_X_RENDERER_HOOK(826F0F10, VertexBufferUnlock)
NATIVE_X_RENDERER_HOOK(826F0FD0, IndexBufferLock)
NATIVE_X_RENDERER_HOOK(826F1018, IndexBufferUnlock)
NATIVE_X_RENDERER_HOOK(826F1A98, TextureUnlock)
NATIVE_X_RENDERER_HOOK(82708930, FlushCpuRange)
// The common texture lock (kind 14 of the buffers' sub_826F0768): LockRect (sub_826F2D38), a surface's LockRect
// (sub_826F3978) and the cube's (sub_826F2DC8) go through it; r6 the level, r7 the flags. The characters' faces and the
// instruments' finishes are drawn on the GPU and locked with D3DLOCK_READONLY from sub_82644368 (0x82644470) to be
// read: NativeXRenderer copies their resolves back into guest memory first (D171).
NATIVE_X_RENDERER_HOOK(826F2C60, TextureLock)

// Segments, GPR allocation, queries, the frame. Swap is sub_827052C0 (Synchronize, 0x827057A8, is `li r4,0; b Swap`);
// Present (sub_827057B0) calls VdSwap at 0x82705A18.
NATIVE_X_RENDERER_HOOK(82708178, KickSegment)
NATIVE_X_RENDERER_HOOK(82707E98, NewSegment)
NATIVE_X_RENDERER_HOOK(82700328, SetShaderGPRAllocation)
NATIVE_X_RENDERER_HOOK(826F8AA0, QueryIssue)
NATIVE_X_RENDERER_HOOK(826F8D28, QueryGetData)
NATIVE_X_RENDERER_HOOK(827052C0, Swap)
NATIVE_X_RENDERER_HOOK(827057B0, Present)

namespace rb2 {

const native_x_renderer::Profile& NativeXRendererProfile() {
  static const native_x_renderer::Profile profile = [] {
    native_x_renderer::Profile p;
    p.game = "Rock Band 2 (45410869)";
    p.xdk_version = "2.0.7645";
    p.output_width = 1280;  // two tiles of 640x720 side by side (960 wide on a 4:3 non-HD display)
    p.output_height = 720;
    native_x_renderer::DeviceLayout& d = p.device;
    // Six dirty masks from +0, as GH Metallica's: VS constants, PS constants, register groups and the program, fetch
    // slots (slot 0 in bit 31 of +24) and the 0x2280 group, the 0x2300/0x2380 groups with the clip planes and
    // bool/loop constants, the tile-dependent state.
    d.vs_constants_dirty = 0;
    d.ps_constants_dirty = 8;
    d.fetch_constants_dirty = 24;
    d.fetch_dirty_slot0_bit = 31;
    d.command_buffer_write = 48;
    d.fetch_constants = 1152;
    d.vs_float_constants = 1920;
    d.ps_float_constants = 6016;
    d.bool_loop_constants = 10112;
    d.register_groups = {{
        {10368, 0x2000, 16},
        {10444, 0x2100, 21},
        {10528, 0x2180, 5},
        {10548, 0x2200, 12},
        {10596, 0x2280, 21},
        {10680, 0x2300, 38},
        {10832, 0x2380, 8},
    }};
    d.fence_counter = 10908;
    d.write_back_block = 10896;
    d.flags = 10940;
    // The current objects: GH Metallica's less 4 (the vertex declaration) or 8 (the rest).
    d.vertex_declaration = 11820;
    d.index_buffer = 12436;
    d.render_targets = 12440;
    d.depth_stencil = 12456;
    d.vertex_buffers = 12460;  // one pointer per stream
    d.textures = 12544;
    d.viewport = 12648;  // x, y, width, height, min z, max z (floats)
    d.pixel_shader = 12692;
    d.vertex_shader = 12696;
    d.predication_mask = 12708;
    d.tile_count = 12748;
    d.tile_rects = 12752;
    // DrawVerticesUP and EndVertices commit BeginVertices' / BeginIndexedVertices' packets with [dev+48] = [dev+13444].
    d.inline_draw_end = 13444;
    native_x_renderer::ObjectLayout& o = p.objects;
    o.texture_fetch = 28;
    o.surface_info = 24;
    o.surface_color_depth_info = 28;
    o.surface_size = 36;
    o.surface_width_minus_one = {18, 14};
    o.surface_height_minus_one = {3, 15};
    o.buffer_address = 24;
    o.buffer_size = 28;
    // Antialiasing (FXAA, SMAA: D41). The scene renderer (sub_82643D6C's caller chain) draws the 3D scene into the
    // 1280x720 target 0x414255d0 and resolves its depth (0x826406A4) and then its color (0x826406D4, flags 0x300); a
    // full-screen pass (the post-processing with the film grain, which also reads the previous frame's result) draws
    // over it and is resolved at 0x82640724; the tiled composite then draws the HUD, the highway and the menus over that.
    // The color copy before the post-processing is antialiased: the grain is not taken for edges. Once a frame, only in
    // frames with a 3D scene (the loading screens have none).
    p.scene_resolve_caller = 0x826406D4;
    // Ambient occlusion (native_x_renderer_ao, library D178, D184): the main 3D view is found from the draws (D119) and
    // ends at the same copy, once a frame with a scene (436 of 436 in the trace rb2_048); the highway and the HUD are
    // drawn after it, in the tiled composite, so they get none. The scene's depth is D24FS8, 1x, the color's size. The
    // game has no occlusion of its own. The reach in the game's units, inches here (a character is about 72 units
    // tall): 18, about 46 cm (GH Warriors of Rock's 0.5 m). local_docs/evidence/16/ao-dof.md.
    p.upscale_resolve_caller = 0x826406D4;
    p.ao_radius = 18.0f;
    // Ultrawide (src/widescreen.cpp): the game's perspective cameras that draw to the screen are widened by
    // AspectFactor(), so NativeXRenderer fills a wider output (D43) instead of showing 16:9 with bars.
    p.widens_cameras = true;
    // The pipeline list (D129, D136): the game's compiled shaders are one file in its archives, ./xbox_shaders in
    // main_xbox_0.ark, 5.3 MB stored as it is: 4,142 XDK shader containers (2,071 vertex, 2,071 pixel, compiler 0x11).
    // NativeXRenderer does not read ARKs; the game's reader hands it the file (src/ark.cpp).
    p.title_id = 0x45410869;
    p.read_shader_archives = [](const std::filesystem::path& game_data_root,
                                const std::function<void(const uint8_t* data, size_t size)>& add) {
      std::vector<uint8_t> shaders;
      if (rb2::ReadArkFile(game_data_root, "./xbox_shaders", shaders)) add(shaders.data(), shaders.size());
    };
    return p;
  }();
  return profile;
}

}  // namespace rb2
