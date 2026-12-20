// Xbox 360 (xsdk) renderer and window for sm64coopdx: struct GfxRenderingAPI gfx_xsdk_api and
// struct GfxWindowManagerAPI gfx_xsdk_wapi.
//
// Adapted from libultraship-xenon's gfx_xsdk backend (xenosworks/libultraship-xenon, MIT,
// src/graphic/Fast3D/backends/gfx_xsdk*.cpp), cut down to sm64coopdx's smaller API (no framebuffers, no ImGui).
// The shaders are sm64coopdx's own gfx_opengl.c programs, written as GLSL 450 for glslang, compiled on the console
// by glslang and xsdk's xost compiler the first time a combiner is used, and kept under the save folder.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include <sys/stat.h>
#include <cerrno>
#include <cstdarg>

#include <SPIRV/GlslangToSpv.h>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>

extern "C" {
#include "xsdk/gpu.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/shader.h"
#include "xsdk/splash.h"
#include "xsdk/texture.h"
#include "xsdk/xam.h"
#include "xsdk/xsc.h"
void xsdk_mem_report(void); // xsdk_platform.c
#include "xsdk_prof.h"

#ifndef _LANGUAGE_C
#define _LANGUAGE_C
#endif
#include <PR/gbi.h>
#include "../gfx/gfx_cc.h"
#include "../gfx/gfx_rendering_api.h"
#include "../gfx/gfx_window_manager_api.h"
#include "../gfx/gfx_pc.h"
#include "../configfile.h"
#include "../platform.h"


extern struct GfxRenderingAPI gfx_xsdk_api;
extern struct GfxWindowManagerAPI gfx_xsdk_wapi;
}

// Raised whenever the GLSL written below changes, so programs kept from before aren't read back.
static const char *const GENERATOR_REVISION = "sm64coopdx gfx_xsdk 1";

static constexpr uint32_t XSCREEN_WIDTH = 1280;
static constexpr uint32_t XSCREEN_HEIGHT = 720;
static constexpr uint32_t FENCE_TIMEOUT_MS = 5000;
// A flush is at most MAX_BUFFERED (256) triangles of at most 4+2+4+2+8*4 = 44 floats: 135 KB.
static constexpr uint32_t RING_SEGMENTS = 8;
static constexpr uint32_t SEGMENT_BYTES = 512 * 1024;
static constexpr uint32_t RING_BYTES = RING_SEGMENTS * SEGMENT_BYTES;
// Each draw's vertices start on a page of their own, the unit xsdk invalidates.
static constexpr uint32_t DRAW_BYTES_ALIGN = 4096;
// Textures share 1 MB blocks of 4 KB pages, the alignment xsdk_texture_attach takes.
static constexpr uint32_t PAGE_BYTES = 4096;
static constexpr uint32_t BLOCK_PAGES = 256;
// The pixel shader's uniform block: texture sizes, filter flags/frame/filter mode, lightmap colour.
static constexpr uint32_t BLOCK_FLOATS = 12;
static constexpr uint32_t BLOCK_REGISTERS = BLOCK_FLOATS / 4;
// D3D11's SlopeScaledDepthBias for decals (gfx_direct3d11.cpp), DepthBias 0.
static constexpr float DECAL_SLOPE_BIAS = -2.0f;
static constexpr uint32_t CLEAR_ARGB = 0xFF000000;

enum : uint32_t {
    DIRTY_DEPTH = 1 << 0,
    DIRTY_BLEND = 1 << 1,
    DIRTY_RASTER = 1 << 2,
    DIRTY_VIEWPORT = 1 << 3,
    DIRTY_TARGET = DIRTY_DEPTH | DIRTY_BLEND | DIRTY_RASTER | DIRTY_VIEWPORT,
};

struct ConstantRun {
    uint32_t first;
    uint32_t count;
    std::vector<float> values;
};

struct ShaderProgram {
    uint64_t hash;
    uint8_t num_inputs;
    bool used_textures[2];
    bool drawable;
    uint32_t vertex_floats;
    int8_t fetch_slots[2];
    int32_t block;
    XsdkShader vertex;
    XsdkShader pixel;
    std::vector<uint32_t> vertex_container;
    std::vector<uint32_t> pixel_container;
    std::vector<ConstantRun> vertex_literals;
    std::vector<ConstantRun> pixel_literals;
};

struct Memory {
    volatile uint32_t *texels;
    int32_t block;
    uint32_t first_page;
    uint32_t pages;
    uint32_t bytes;
};

struct GpuTexture {
    XsdkTexture texture;
    XsdkSamplerState sampler;
    Memory memory;
    uint32_t generation;
    bool linear;
    float size[2];
};

struct PageBlock {
    volatile uint32_t *memory;
    uint8_t used[BLOCK_PAGES];
};

struct PendingFree {
    Memory memory;
    uint32_t fence;
};

struct Rect {
    int x, y, width, height;
};

struct FetchBinding {
    const GpuTexture *texture;
    uint32_t generation;
};

// ---- state ----------------------------------------------------------------------------------------------------

static std::unordered_map<uint64_t, ShaderProgram *> sShaders;
static ShaderProgram sClearProgram;
static ShaderProgram *sShader;
static const ShaderProgram *sAppliedShader;
static std::string sShaderFolder;
// GpuTexture 0 is opaque black, sampled where a texture has no texels.
static std::vector<GpuTexture *> sTextures;
static std::vector<PageBlock> sBlocks;
static std::vector<PendingFree> sPendingFrees;
static uint32_t sCurrentTextureIds[2];
static int sCurrentTile;
static bool sDepthTest, sDepthMask, sDecal, sUseAlpha;
static Rect sViewport, sScissor;
static uint32_t sDirty = DIRTY_TARGET;
static FetchBinding sBound[32];
static float sBlock[BLOCK_FLOATS];
static int32_t sBlockRegister = -1;
static bool sBlockValid;
static uint32_t sFrameCount;
static bool sTargetSet;
static bool sCleared;

static XsdkDepthStencilState sDepthStates[8];
static XsdkBlendState sBlendOpaque, sBlendAlpha;
static XsdkRasterState sRasterPlain, sRasterDecal;

static volatile uint32_t *sRing;
static uint32_t sRingAddress, sRingSegment, sRingOffset;
static uint32_t sRingFences[RING_SEGMENTS];

static bool sGpuOpen, sPresenting, sPresented, sSplash;
static uint32_t sPresents;

// counts for the 10 s report
static uint32_t sDraws, sSkipped, sTriangles, sCompiled, sRead, sUploads, sFrames;
static uint64_t sUploadBytes;
static double sReportTime;
static bool sLoggedLayout;

static double NowSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static bool WaitFence(uint32_t fence, const char *what) {
    if (fence == 0) {
        return true;
    }
    const NTSTATUS status = xsdk_gpu_wait(fence, FENCE_TIMEOUT_MS);
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gfx_xsdk: xsdk_gpu_wait for %s failed: 0x%08X", what, (unsigned)status);
    }
    return NT_SUCCESS(status);
}

// ---- GPU memory for textures ----------------------------------------------------------------------------------

// Texel bytes allocated (including frees still waiting for their fence), and the budget above which
// gfx_pc is asked to drop every texture (gfx_xsdk_textures_over_budget).
static constexpr uint64_t TEXTURE_BUDGET_BYTES = 40ull << 20;
static uint64_t sTexelBytes;
static uint64_t sPendingBytes;           // part of sTexelBytes already waiting for a fence to be freed
static bool sFlushRequested;             // DynOS unloaded a model: its textures' cache keys are stale
static std::vector<uint32_t> sFreeIds;   // texture ids free for x_new_texture after a flush
static bool sTrimBlocks;                 // after a flush: give empty blocks back to the system
static uint32_t sFlushes;

static Memory TakePages(uint32_t b, uint32_t pages) {
    PageBlock &block = sBlocks[b];
    uint32_t run = 0;
    for (uint32_t page = 0; page < BLOCK_PAGES; page++) {
        run = block.used[page] ? 0 : run + 1;
        if (run == pages) {
            const uint32_t first = page + 1 - pages;
            for (uint32_t p = first; p <= page; p++) {
                block.used[p] = 1;
            }
            sTexelBytes += pages * PAGE_BYTES;
            return { block.memory + first * PAGE_BYTES / 4, (int32_t)b, first, pages, pages * PAGE_BYTES };
        }
    }
    return {};
}

static Memory Allocate(uint32_t bytes) {
    const uint32_t pages = (bytes + PAGE_BYTES - 1) / PAGE_BYTES;
    if (pages > BLOCK_PAGES) {
        volatile uint32_t *const texels = xsdk_gpu_alloc(bytes);
        if (texels == nullptr) {
            return {};
        }
        sTexelBytes += bytes;
        return { texels, -1, 0, 0, bytes };
    }
    // a block with room, else a given-back block slot again, else a new block
    size_t empty_slot = sBlocks.size();
    for (size_t b = 0; b < sBlocks.size(); b++) {
        if (sBlocks[b].memory == nullptr) {
            empty_slot = b;
            continue;
        }
        const Memory memory = TakePages((uint32_t)b, pages);
        if (memory.texels != nullptr) {
            return memory;
        }
    }
    volatile uint32_t *const memory = xsdk_gpu_alloc(BLOCK_PAGES * PAGE_BYTES);
    if (memory == nullptr) {
        return {};
    }
    PageBlock block = {};
    block.memory = memory;
    if (empty_slot == sBlocks.size()) {
        sBlocks.push_back(block);
    } else {
        sBlocks[empty_slot] = block;
    }
    return TakePages((uint32_t)empty_slot, pages);
}

static void FreeNow(Memory &memory) {
    if (memory.texels == nullptr) {
        return;
    }
    sTexelBytes -= memory.bytes;
    if (memory.block < 0) {
        xsdk_gpu_free(memory.texels);
    } else {
        for (uint32_t p = memory.first_page; p < memory.first_page + memory.pages; p++) {
            sBlocks[memory.block].used[p] = 0;
        }
    }
    memory = {};
}

// Draws queued this frame may still read it: it goes once the GPU is past the frame's fence.
static void FreeAfterFrame(Memory &memory) {
    if (memory.texels != nullptr) {
        sPendingFrees.push_back({ memory, 0 });
        sPendingBytes += memory.bytes;
    }
    memory = {};
}

static void ReleasePassed() {
    size_t kept = 0;
    for (size_t i = 0; i < sPendingFrees.size(); i++) {
        PendingFree &pending = sPendingFrees[i];
        if (pending.fence != 0 && xsdk_gpu_fence_done(pending.fence)) {
            sPendingBytes -= pending.memory.bytes;
            FreeNow(pending.memory);
        } else {
            sPendingFrees[kept++] = pending;
        }
    }
    sPendingFrees.resize(kept);

    // After a flush, blocks left empty go back to the system (models and Lua need that memory too).
    if (sTrimBlocks) {
        for (PageBlock &block : sBlocks) {
            if (block.memory == nullptr) {
                continue;
            }
            bool empty = true;
            for (uint32_t p = 0; p < BLOCK_PAGES && empty; p++) {
                empty = !block.used[p];
            }
            if (empty) {
                xsdk_gpu_free(block.memory);
                block.memory = nullptr;
            }
        }
        if (sPendingFrees.empty()) {
            sTrimBlocks = false;
        }
    }
}

static bool ReplaceTexels(GpuTexture &texture, uint32_t width, uint32_t height) {
    XsdkTexture layout;
    NTSTATUS status = xsdk_texture_init(&layout, XSDK_FORMAT_R8G8B8A8, width, height, 1, true);
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gfx_xsdk: xsdk_texture_init(%ux%u) failed: 0x%08X", (unsigned)width, (unsigned)height,
                       (unsigned)status);
        return false;
    }
    const Memory memory = Allocate(layout.size_bytes);
    if (memory.texels == nullptr) {
        xsdk_log_write("gfx_xsdk: no GPU memory for a %ux%u texture", (unsigned)width, (unsigned)height);
        return false;
    }
    FreeAfterFrame(texture.memory);
    xsdk_texture_attach(&layout, memory.texels);
    texture.texture = layout;
    texture.size[0] = (float)width;
    texture.size[1] = (float)height;
    texture.memory = memory;
    texture.generation++;
    return true;
}

static const GpuTexture &TextureFor(uint32_t id) {
    return id < sTextures.size() && sTextures[id]->memory.texels != nullptr ? *sTextures[id] : *sTextures[0];
}

// ---- GLSL: sm64coopdx's gfx_opengl.c programs, for glslang and xost --------------------------------------------
// xost takes no function calls, so the helpers are macros; uniforms are one block at set 0 binding 0, samplers at
// bindings 1 and 2. Attribute i after the position is at location i + 2 (TEXCOORD i) and interpolator i.

static const char *ItemToStr(uint32_t item, bool with_alpha, bool only_alpha, bool inputs_have_alpha,
                             bool hint_single_element) {
    static const char *const inputs[8] = { "vInput1", "vInput2", "vInput3", "vInput4",
                                           "vInput5", "vInput6", "vInput7", "vInput8" };
    static const char *const inputsRgb[8] = { "vInput1.rgb", "vInput2.rgb", "vInput3.rgb", "vInput4.rgb",
                                              "vInput5.rgb", "vInput6.rgb", "vInput7.rgb", "vInput8.rgb" };
    static const char *const inputsA[8] = { "vInput1.a", "vInput2.a", "vInput3.a", "vInput4.a",
                                            "vInput5.a", "vInput6.a", "vInput7.a", "vInput8.a" };
    if (item >= SHADER_INPUT_1 && item <= SHADER_INPUT_8) {
        const int i = item - SHADER_INPUT_1;
        if (only_alpha) {
            return inputsA[i];
        }
        return with_alpha || !inputs_have_alpha ? inputs[i] : inputsRgb[i];
    }
    if (!only_alpha) {
        switch (item) {
            case SHADER_0: return with_alpha ? "vec4(0.0)" : "vec3(0.0)";
            case SHADER_1: return with_alpha ? "vec4(1.0)" : "vec3(1.0)";
            case SHADER_TEXEL0: return with_alpha ? "texVal0" : "texVal0.rgb";
            case SHADER_TEXEL0A:
                return hint_single_element ? "texVal0.a" : (with_alpha ? "vec4(texVal0.a)" : "vec3(texVal0.a)");
            case SHADER_TEXEL1: return with_alpha ? "texVal1" : "texVal1.rgb";
            case SHADER_TEXEL1A:
                return hint_single_element ? "texVal1.a" : (with_alpha ? "vec4(texVal1.a)" : "vec3(texVal1.a)");
            case SHADER_COMBINED: return with_alpha ? "texel" : "texel.rgb";
            case SHADER_COMBINEDA:
                return hint_single_element ? "texel.a" : (with_alpha ? "vec4(texel.a)" : "vec3(texel.a)");
            case SHADER_NOISE: return with_alpha ? "vec4(noise)" : "vec3(noise)";
        }
    } else {
        switch (item) {
            case SHADER_0: return "0.0";
            case SHADER_1: return "1.0";
            case SHADER_TEXEL0:
            case SHADER_TEXEL0A: return "texVal0.a";
            case SHADER_TEXEL1:
            case SHADER_TEXEL1A: return "texVal1.a";
            case SHADER_COMBINED:
            case SHADER_COMBINEDA: return "texel.a";
            case SHADER_NOISE: return "noise";
        }
    }
    return with_alpha && !only_alpha ? "vec4(0.0)" : (only_alpha ? "0.0" : "vec3(0.0)");
}

static void AppendFormula(std::string &out, const uint8_t *cmd, bool do_single, bool do_multiply, bool do_mix,
                          bool with_alpha, bool only_alpha, bool opt_alpha) {
    const int a = only_alpha ? 4 : 0;
    if (do_single) {
        out += ItemToStr(cmd[a + 3], with_alpha, only_alpha, opt_alpha, false);
    } else if (do_multiply) {
        out += ItemToStr(cmd[a + 0], with_alpha, only_alpha, opt_alpha, false);
        out += " * ";
        out += ItemToStr(cmd[a + 2], with_alpha, only_alpha, opt_alpha, true);
    } else if (do_mix) {
        out += "mix(";
        out += ItemToStr(cmd[a + 1], with_alpha, only_alpha, opt_alpha, false);
        out += ", ";
        out += ItemToStr(cmd[a + 0], with_alpha, only_alpha, opt_alpha, false);
        out += ", ";
        out += ItemToStr(cmd[a + 2], with_alpha, only_alpha, opt_alpha, true);
        out += ")";
    } else {
        out += "(";
        out += ItemToStr(cmd[a + 0], with_alpha, only_alpha, opt_alpha, false);
        out += " - ";
        out += ItemToStr(cmd[a + 1], with_alpha, only_alpha, opt_alpha, false);
        out += ") * ";
        out += ItemToStr(cmd[a + 2], with_alpha, only_alpha, opt_alpha, true);
        out += " + ";
        out += ItemToStr(cmd[a + 3], with_alpha, only_alpha, opt_alpha, false);
    }
}

struct Attribute {
    uint32_t offset_floats;
    uint32_t floats;
};

struct Glsl {
    std::string vertex;
    std::string fragment;
    std::vector<Attribute> attributes;
    uint32_t vertex_floats;
};

static void Line(std::string &s, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void Line(std::string &s, const char *format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    s += buffer;
    s += '\n';
}

static Glsl BuildGlsl(struct ColorCombiner *cc, const CCFeatures &ccf) {
    Glsl g;
    const bool opt_alpha = cc->cm.use_alpha;
    const bool opt_fog = cc->cm.use_fog;
    const bool opt_texture_edge = cc->cm.texture_edge;
    const bool opt_2cycle = cc->cm.use_2cycle;
    const bool opt_light_map = cc->cm.light_map;
    const bool opt_dither = cc->cm.use_dither;
    const bool any_texture = ccf.used_textures[0] || ccf.used_textures[1];
    const bool noise = (opt_alpha && opt_dither) || ccf.do_noise;

    // gfx_pc's vertex order: position, texture coordinates, fog, light map, the combiner's inputs.
    uint32_t offset = 4;
    auto add = [&](uint32_t floats) {
        g.attributes.push_back({ offset, floats });
        offset += floats;
        return (int)g.attributes.size() - 1;
    };
    const int lTex = any_texture ? add(2) : -1;
    const int lFog = opt_fog ? add(4) : -1;
    const int lMap = opt_light_map ? add(2) : -1;
    int lInput[8];
    for (int i = 0; i < ccf.num_inputs; i++) {
        lInput[i] = add(opt_alpha ? 4 : 3);
    }
    g.vertex_floats = offset;
    const int n = opt_alpha ? 4 : 3;

    std::string &vs = g.vertex;
    Line(vs, "#version 450");
    Line(vs, "layout(location = 0) in vec4 aVtxPos;");
    if (lTex >= 0) {
        Line(vs, "layout(location = %d) in vec2 aTexCoord;", lTex + 2);
        Line(vs, "layout(location = %d) out vec2 vTexCoord;", lTex);
    }
    if (lFog >= 0) {
        Line(vs, "layout(location = %d) in vec4 aFog;", lFog + 2);
        Line(vs, "layout(location = %d) out vec4 vFog;", lFog);
    }
    if (lMap >= 0) {
        Line(vs, "layout(location = %d) in vec2 aLightMap;", lMap + 2);
        Line(vs, "layout(location = %d) out vec2 vLightMap;", lMap);
    }
    for (int i = 0; i < ccf.num_inputs; i++) {
        Line(vs, "layout(location = %d) in vec%d aInput%d;", lInput[i] + 2, n, i + 1);
        Line(vs, "layout(location = %d) out vec%d vInput%d;", lInput[i], n, i + 1);
    }
    Line(vs, "void main() {");
    if (lTex >= 0) Line(vs, "    vTexCoord = aTexCoord;");
    if (lFog >= 0) Line(vs, "    vFog = aFog;");
    if (lMap >= 0) Line(vs, "    vLightMap = aLightMap;");
    for (int i = 0; i < ccf.num_inputs; i++) {
        Line(vs, "    vInput%d = aInput%d;", i + 1, i + 1);
    }
    Line(vs, "    gl_Position = aVtxPos;");
    Line(vs, "}");

    std::string &fs = g.fragment;
    Line(fs, "#version 450");
    if (lTex >= 0) Line(fs, "layout(location = %d) in vec2 vTexCoord;", lTex);
    if (lFog >= 0) Line(fs, "layout(location = %d) in vec4 vFog;", lFog);
    if (lMap >= 0) Line(fs, "layout(location = %d) in vec2 vLightMap;", lMap);
    for (int i = 0; i < ccf.num_inputs; i++) {
        Line(fs, "layout(location = %d) in vec%d vInput%d;", lInput[i], n, i + 1);
    }
    Line(fs, "layout(location = 0) out vec4 vOutColor;");
    // texSize: texture 0's width and height, then texture 1's; misc: texture 0's and 1's filter flag, the frame
    // count, configFiltering; lightmap: the light map colour.
    Line(fs, "layout(set = 0, binding = 0, std140) uniform Uniforms { vec4 texSize; vec4 misc; vec4 lightmap; };");
    if (ccf.used_textures[0]) Line(fs, "layout(set = 0, binding = 1) uniform sampler2D uTex0;");
    if (ccf.used_textures[1]) Line(fs, "layout(set = 0, binding = 2) uniform sampler2D uTex1;");
    // xost's sin is close only from -pi to pi.
    Line(fs, "#define SIN(x) sin((x) - 6.2831853 * floor((x) * 0.15915494 + 0.5))");
    // 3-point texture filtering: original author ArthurCarvalho, GLSL by twinaphex (mupen64plus-libretro).
    Line(fs, "#define FILTER_3POINT(result, tex, uv, size) { \\");
    Line(fs, "    vec2 o = fract((uv) * (size) - vec2(0.5)); \\");
    Line(fs, "    o -= step(1.0, o.x + o.y); \\");
    Line(fs, "    vec4 c0 = texture(tex, (uv) - o / (size)); \\");
    Line(fs, "    vec4 c1 = texture(tex, (uv) - vec2(o.x - sign(o.x), o.y) / (size)); \\");
    Line(fs, "    vec4 c2 = texture(tex, (uv) - vec2(o.x, o.y - sign(o.y)) / (size)); \\");
    Line(fs, "    result = c0 + abs(o.x) * (c1 - c0) + abs(o.y) * (c2 - c0); }");
    Line(fs, "#define SAMPLE(result, flag, tex, uv, size) "
             "if ((flag) > 0.5 && misc.w > 1.5) FILTER_3POINT(result, tex, uv, size) else { result = texture(tex, uv); }");
    Line(fs, "void main() {");
    if (noise) {
        Line(fs, "    vec2 fragCoord = gl_FragCoord.xy;");
        Line(fs, "    vec3 nv = floor(vec3(fragCoord, misc.z));");
        Line(fs, "    float nr = dot(SIN(nv), vec3(12.9898, 78.233, 37.719));");
        Line(fs, "    float noise = floor(fract(SIN(nr) * 143758.5453) + 0.5);");
    }
    if (ccf.used_textures[0]) {
        Line(fs, "    vec4 texVal0;");
        Line(fs, "    SAMPLE(texVal0, misc.x, uTex0, vTexCoord, texSize.xy)");
    }
    if (ccf.used_textures[1]) {
        Line(fs, "    vec4 texVal1;");
        if (opt_light_map) {
            Line(fs, "    SAMPLE(texVal1, misc.y, uTex1, vLightMap, texSize.zw)");
            if (ccf.used_textures[0]) Line(fs, "    texVal0.rgb *= lightmap.rgb;");
            Line(fs, "    texVal1.rgb = texVal1.rgb * texVal1.rgb + texVal1.rgb;");
        } else {
            Line(fs, "    SAMPLE(texVal1, misc.y, uTex1, vTexCoord, texSize.zw)");
        }
    }
    std::string texel = opt_alpha ? "    vec4 texel = " : "    vec3 texel = ";
    for (int i = 0; i < (opt_2cycle ? 2 : 1); i++) {
        const uint8_t *cmd = &cc->shader_commands[i * 8];
        if (!ccf.color_alpha_same[i] && opt_alpha) {
            texel += "vec4(";
            AppendFormula(texel, cmd, ccf.do_single[i * 2 + 0], ccf.do_multiply[i * 2 + 0], ccf.do_mix[i * 2 + 0],
                          false, false, true);
            texel += ", ";
            AppendFormula(texel, cmd, ccf.do_single[i * 2 + 1], ccf.do_multiply[i * 2 + 1], ccf.do_mix[i * 2 + 1],
                          true, true, true);
            texel += ")";
        } else {
            AppendFormula(texel, cmd, ccf.do_single[i * 2 + 0], ccf.do_multiply[i * 2 + 0], ccf.do_mix[i * 2 + 0],
                          opt_alpha, false, opt_alpha);
        }
        texel += ";\n";
        if (i == 0 && opt_2cycle) {
            texel += "    texel = ";
        }
    }
    fs += texel;
    if (opt_texture_edge && opt_alpha) {
        Line(fs, "    if (texel.a > 0.3) texel.a = 1.0; else discard;");
    }
    if (opt_fog) {
        Line(fs, opt_alpha ? "    texel = vec4(mix(texel.rgb, vFog.rgb, vFog.a), texel.a);"
                           : "    texel = mix(texel, vFog.rgb, vFog.a);");
    }
    if (opt_alpha && opt_dither) {
        Line(fs, "    texel.a *= noise;");
    }
    Line(fs, opt_alpha ? "    vOutColor = texel;" : "    vOutColor = vec4(texel, 1.0);");
    Line(fs, "}");
    return g;
}

static const char *const CLEAR_VERTEX = "#version 450\n"
                                        "layout(location = 0) in vec4 aPos;\n"
                                        "void main() { gl_Position = aPos; }\n";
static const char *const CLEAR_FRAGMENT = "#version 450\n"
                                          "layout(location = 0) out vec4 vOutColor;\n"
                                          "void main() { vOutColor = vec4(0.0, 0.0, 0.0, 1.0); }\n";

// ---- compiling and keeping programs (libultraship-xenon gfx_xsdk_shader.cpp) -----------------------------------

struct Literal {
    uint32_t reg;
    float value[4];
};

struct Layout {
    int32_t block;
    uint32_t block_registers;
    int8_t samplers[8];
};

struct Compiled {
    std::vector<uint32_t> vertex;
    std::vector<uint32_t> pixel;
    std::vector<Literal> vertex_literals;
    std::vector<Literal> pixel_literals;
    Layout layout;
    bool read;
};

static constexpr uint32_t CACHE_MAGIC = 0x53363458; // "S64X"
static constexpr uint32_t CACHE_LAYOUT = 1;
static constexpr uint32_t MAX_CACHED_BYTES = 1024 * 1024;

struct CacheHeader {
    uint32_t magic;
    uint32_t layout;
    uint32_t vertex_bytes;
    uint32_t pixel_bytes;
    uint32_t vertex_literals;
    uint32_t pixel_literals;
    Layout program;
};

static uint64_t Fnv1a(uint64_t hash, const std::string &text) {
    for (unsigned char c : text) {
        hash = (hash ^ c) * 0x100000001B3ull;
    }
    return hash;
}

static bool MakeFolder(const std::string &path) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 || mkdir(path.c_str(), 0777) == 0 || errno == EEXIST;
}

static std::string CacheOpen(const std::string &root) {
    const glslang::Version version = glslang::GetVersion();
    char glslang[64];
    snprintf(glslang, sizeof(glslang), "glslang %d.%d.%d%s", version.major, version.minor, version.patch,
             version.flavor);
    const std::string templates = std::string(GENERATOR_REVISION) + CLEAR_VERTEX + CLEAR_FRAGMENT;
    const uint64_t hash = Fnv1a(Fnv1a(Fnv1a(0xCBF29CE484222325ull, templates), glslang), xsdk_xsc_version());
    char name[17];
    snprintf(name, sizeof(name), "%016llX", (unsigned long long)hash);
    const std::string shaders = root + "/shaders";
    const std::string folder = shaders + "/" + name;
    return MakeFolder(shaders) && MakeFolder(folder) ? folder : std::string{};
}

static bool CompileGlsl(const std::string &source, bool fragment, std::vector<uint32_t> &spirv, std::string &error) {
    static bool started = false;
    if (!started) {
        glslang::InitializeProcess();
        started = true;
    }
    const EShLanguage stage = fragment ? EShLangFragment : EShLangVertex;
    const auto messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);
    glslang::TShader shader(stage);
    const char *const text = source.c_str();
    shader.setStrings(&text, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    if (!shader.parse(GetDefaultResources(), 100, false, messages)) {
        error = std::string("glslang refused the ") + (fragment ? "fragment" : "vertex") + " shader: " +
                shader.getInfoLog();
        return false;
    }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(messages)) {
        error = std::string("glslang didn't link: ") + program.getInfoLog();
        return false;
    }
    glslang::SpvOptions options;
    options.disableOptimizer = false;
    std::vector<unsigned int> words;
    glslang::GlslangToSpv(*program.getIntermediate(stage), words, &options);
    spirv.assign(words.begin(), words.end());
    return true;
}

static bool CompileSpirv(const std::vector<uint32_t> &spirv, bool fragment, Compiled &program, std::string &error) {
    XsdkXscOptions options;
    xsdk_xsc_default_options(&options);
    options.optimize = true;
    XsdkXscShader compiled;
    const XsdkXscStatus status = xsdk_xsc_compile(spirv.data(), spirv.size(), &options, &compiled);
    const char *const stage = fragment ? "fragment" : "vertex";
    if (status != XSDK_XSC_OK) {
        error = std::string("xost refused the ") + stage + " shader (" + std::to_string(status) + "): " +
                compiled.message;
        return false;
    }
    bool taken = true;
    std::vector<Literal> &literals = fragment ? program.pixel_literals : program.vertex_literals;
    for (size_t i = 0; i < compiled.need_count && taken; i++) {
        const XsdkXscNeed &need = compiled.needs[i];
        taken = need.kind == XSDK_XSC_LITERAL;
        if (taken) {
            literals.push_back({ need.reg,
                                 { (float)need.value[0], (float)need.value[1], (float)need.value[2],
                                   (float)need.value[3] } });
        }
    }
    for (size_t i = 0; i < compiled.resource_count && taken; i++) {
        const XsdkXscResource &resource = compiled.resources[i];
        if (!fragment || resource.set != 0) {
            taken = false;
        } else if (resource.kind == XSDK_XSC_UNIFORM_BUFFER && resource.binding == 0) {
            program.layout.block = (int32_t)resource.reg;
            program.layout.block_registers = resource.regs;
        } else if (resource.kind == XSDK_XSC_SAMPLER && resource.binding >= 1 && resource.binding <= 8) {
            program.layout.samplers[resource.binding - 1] = (int8_t)resource.reg;
        } else {
            taken = false;
        }
    }
    if (taken) {
        const uint32_t *const words = reinterpret_cast<const uint32_t *>(compiled.container);
        (fragment ? program.pixel : program.vertex).assign(words, words + compiled.container_bytes / 4);
    } else {
        error = std::string("the ") + stage + " shader needs what the backend doesn't set";
    }
    xsdk_xsc_free(&compiled);
    return taken;
}

static bool ReadKept(const std::string &path, Compiled &program) {
    FILE *const file = fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return false;
    }
    std::vector<uint8_t> bytes;
    uint8_t chunk[4096];
    size_t got;
    while (bytes.size() <= MAX_CACHED_BYTES * 3 && (got = fread(chunk, 1, sizeof(chunk), file)) > 0) {
        bytes.insert(bytes.end(), chunk, chunk + got);
    }
    fclose(file);
    CacheHeader header;
    if (bytes.size() < sizeof(header)) {
        return false;
    }
    memcpy(&header, bytes.data(), sizeof(header));
    if (header.magic != CACHE_MAGIC || header.layout != CACHE_LAYOUT || header.vertex_bytes >= MAX_CACHED_BYTES ||
        header.pixel_bytes >= MAX_CACHED_BYTES || header.vertex_literals >= MAX_CACHED_BYTES ||
        header.pixel_literals >= MAX_CACHED_BYTES || header.vertex_bytes % 4 != 0 || header.pixel_bytes % 4 != 0 ||
        bytes.size() != sizeof(header) + header.vertex_bytes + header.pixel_bytes +
                            (header.vertex_literals + header.pixel_literals) * sizeof(Literal)) {
        return false;
    }
    program.vertex.resize(header.vertex_bytes / 4);
    program.pixel.resize(header.pixel_bytes / 4);
    program.vertex_literals.resize(header.vertex_literals);
    program.pixel_literals.resize(header.pixel_literals);
    program.layout = header.program;
    const uint8_t *at = bytes.data() + sizeof(header);
    auto take = [&at](void *to, size_t count) {
        memcpy(to, at, count);
        at += count;
    };
    take(program.vertex.data(), header.vertex_bytes);
    take(program.pixel.data(), header.pixel_bytes);
    take(program.vertex_literals.data(), program.vertex_literals.size() * sizeof(Literal));
    take(program.pixel_literals.data(), program.pixel_literals.size() * sizeof(Literal));
    return true;
}

static bool Keep(const std::string &path, const Compiled &program) {
    const CacheHeader header = { CACHE_MAGIC,
                                 CACHE_LAYOUT,
                                 (uint32_t)program.vertex.size() * 4,
                                 (uint32_t)program.pixel.size() * 4,
                                 (uint32_t)program.vertex_literals.size(),
                                 (uint32_t)program.pixel_literals.size(),
                                 program.layout };
    const std::string written = path + ".new";
    FILE *const file = fopen(written.c_str(), "wb");
    if (file == nullptr) {
        return false;
    }
    bool kept = fwrite(&header, sizeof(header), 1, file) == 1 &&
                fwrite(program.vertex.data(), 4, program.vertex.size(), file) == program.vertex.size() &&
                fwrite(program.pixel.data(), 4, program.pixel.size(), file) == program.pixel.size() &&
                fwrite(program.vertex_literals.data(), sizeof(Literal), program.vertex_literals.size(), file) ==
                    program.vertex_literals.size() &&
                fwrite(program.pixel_literals.data(), sizeof(Literal), program.pixel_literals.size(), file) ==
                    program.pixel_literals.size();
    kept = fclose(file) == 0 && kept;
    remove(path.c_str());
    kept = kept && rename(written.c_str(), path.c_str()) == 0;
    if (!kept) {
        remove(written.c_str());
    }
    return kept;
}

static void ResetCompiled(Compiled &program) {
    program = {};
    program.layout.block = -1;
    memset(program.layout.samplers, -1, sizeof(program.layout.samplers));
}

static bool GetProgram(const std::string &name, const std::string &vertexGlsl, const std::string &fragmentGlsl,
                       Compiled &program, std::string &error) {
    ResetCompiled(program);
    const std::string path = sShaderFolder.empty() ? std::string{} : sShaderFolder + "/" + name + ".s64x";
    if (!path.empty() && ReadKept(path, program)) {
        program.read = true;
        return true;
    }
    ResetCompiled(program);
    std::vector<uint32_t> vertexSpirv, pixelSpirv;
    const double start = NowSeconds();
    if (!CompileGlsl(vertexGlsl, false, vertexSpirv, error) || !CompileGlsl(fragmentGlsl, true, pixelSpirv, error)) {
        return false;
    }
    const double glslangDone = NowSeconds();
    if (!CompileSpirv(vertexSpirv, false, program, error) || !CompileSpirv(pixelSpirv, true, program, error)) {
        return false;
    }
    if (program.layout.block >= 0 && program.layout.block_registers != BLOCK_REGISTERS) {
        error = "the uniform block takes " + std::to_string(program.layout.block_registers) + " registers";
        return false;
    }
    xsdk_log_write("gfx_xsdk: compiled program %s: glslang %.1f ms, xost %.1f ms", name.c_str(),
                   (glslangDone - start) * 1000.0, (NowSeconds() - glslangDone) * 1000.0);
    if (!path.empty() && !Keep(path, program)) {
        xsdk_log_write("gfx_xsdk: %s wasn't kept", path.c_str());
    }
    return true;
}

static bool FinishProgram(ShaderProgram &prg, const std::string &name, const std::string &vertexGlsl,
                          const std::string &fragmentGlsl, const XsdkVertexElement *elements, uint32_t elementCount) {
    prg.drawable = false;
    prg.block = -1;
    prg.fetch_slots[0] = prg.fetch_slots[1] = -1;
    Compiled compiled;
    std::string error;
    if (!GetProgram(name, vertexGlsl, fragmentGlsl, compiled, error)) {
        xsdk_log_write("gfx_xsdk: program %s isn't drawn: %s", name.c_str(), error.c_str());
        xsdk_log_write("gfx_xsdk: its fragment shader:\n%s", fragmentGlsl.c_str());
        return false;
    }
    if (compiled.read) {
        sRead++;
    } else {
        sCompiled++;
    }
    prg.vertex_container = std::move(compiled.vertex);
    prg.pixel_container = std::move(compiled.pixel);
    const uint32_t stride = prg.vertex_floats * 4;
    NTSTATUS status =
        xsdk_shader_load(&prg.vertex, prg.vertex_container.data(), (uint32_t)prg.vertex_container.size() * 4);
    if (NT_SUCCESS(status)) {
        status = xsdk_shader_load(&prg.pixel, prg.pixel_container.data(), (uint32_t)prg.pixel_container.size() * 4);
        if (!NT_SUCCESS(status)) {
            xsdk_shader_free(&prg.vertex);
        }
    }
    if (NT_SUCCESS(status)) {
        status = xsdk_shader_set_vertex_layout(&prg.vertex, elements, elementCount, &stride);
        status = NT_SUCCESS(status) ? xsdk_shader_link(&prg.vertex, &prg.pixel) : status;
        if (!NT_SUCCESS(status)) {
            xsdk_shader_free(&prg.pixel);
            xsdk_shader_free(&prg.vertex);
        }
    }
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gfx_xsdk: loading program %s failed: 0x%08X", name.c_str(), (unsigned)status);
        return false;
    }
    auto runs = [](std::vector<Literal> literals, std::vector<ConstantRun> &out) {
        std::sort(literals.begin(), literals.end(), [](const Literal &a, const Literal &b) { return a.reg < b.reg; });
        for (const Literal &literal : literals) {
            if (out.empty() || out.back().first + out.back().count != literal.reg) {
                out.push_back({ literal.reg, 0, {} });
            }
            out.back().count++;
            out.back().values.insert(out.back().values.end(), literal.value, literal.value + 4);
        }
    };
    runs(compiled.vertex_literals, prg.vertex_literals);
    runs(compiled.pixel_literals, prg.pixel_literals);
    prg.block = compiled.layout.block;
    prg.fetch_slots[0] = compiled.layout.samplers[0];
    prg.fetch_slots[1] = compiled.layout.samplers[1];
    prg.drawable = true;
    return true;
}

// ---- GfxRenderingAPI --------------------------------------------------------------------------------------------

static bool x_z_is_from_0_to_1(void) {
    // Xenos takes D3D's clip space: z from 0 to w.
    return true;
}

static void x_unload_shader(struct ShaderProgram *old_prg) {
    (void)old_prg;
}

static void x_load_shader(struct ShaderProgram *new_prg) {
    sShader = new_prg;
}

static struct ShaderProgram *x_create_and_load_new_shader(struct ColorCombiner *cc) {
    CCFeatures ccf = {};
    gfx_cc_get_features(cc, &ccf);
    ShaderProgram *prg = new ShaderProgram();
    prg->hash = cc->hash;
    prg->num_inputs = ccf.num_inputs;
    prg->used_textures[0] = ccf.used_textures[0];
    prg->used_textures[1] = ccf.used_textures[1];
    prg->drawable = false;
    sShaders[cc->hash] = prg;
    sShader = prg;
    if (sRing == nullptr) {
        return prg;
    }
    const Glsl glsl = BuildGlsl(cc, ccf);
    char name[24];
    snprintf(name, sizeof(name), "%016llX",
             (unsigned long long)Fnv1a(Fnv1a(0xCBF29CE484222325ull, glsl.vertex), glsl.fragment));
    std::vector<XsdkVertexElement> elements(glsl.attributes.size() + 1);
    elements[0] = { XSDK_USAGE_POSITION, 0, XSDK_VERTEX_FLOAT4, 0, 0, {}, false };
    for (size_t i = 0; i < glsl.attributes.size(); i++) {
        elements[i + 1] = { XSDK_USAGE_TEXCOORD,
                            (uint32_t)i,
                            (uint32_t)(XSDK_VERTEX_FLOAT1 + glsl.attributes[i].floats - 1),
                            0,
                            glsl.attributes[i].offset_floats * 4,
                            {},
                            false };
    }
    // x47: each vertex padded to a multiple of 4 floats (gfx_pc.c writes it so, for 16-byte vector stores)
    prg->vertex_floats = (glsl.vertex_floats + 3) & ~3u;
    FinishProgram(*prg, name, glsl.vertex, glsl.fragment, elements.data(), (uint32_t)elements.size());
    return prg;
}

static struct ShaderProgram *x_lookup_shader(struct ColorCombiner *cc) {
    auto it = sShaders.find(cc->hash);
    return it == sShaders.end() ? nullptr : it->second;
}

static void x_shader_get_info(struct ShaderProgram *prg, uint8_t *num_inputs, bool used_textures[2]) {
    *num_inputs = prg->num_inputs;
    used_textures[0] = prg->used_textures[0];
    used_textures[1] = prg->used_textures[1];
}

static uint32_t x_new_texture(void) {
    if (!sFreeIds.empty()) {
        const uint32_t id = sFreeIds.back();
        sFreeIds.pop_back();
        GpuTexture &texture = *sTextures[id];
        const uint32_t generation = texture.generation + 1;
        texture = GpuTexture();
        texture.generation = generation;
        return id;
    }
    sTextures.push_back(new GpuTexture());
    return (uint32_t)sTextures.size() - 1;
}

// gfx_pc asks at the start of a frame, before anything is drawn. When textures take more than the budget,
// it calls gfx_xsdk_free_textures and empties its own texture cache, so what is still in use uploads again.
extern "C" bool gfx_xsdk_textures_over_budget(void) {
    return sFlushRequested || sTexelBytes - sPendingBytes > TEXTURE_BUDGET_BYTES;
}

extern "C" void gfx_xsdk_request_texture_flush(void) {
    sFlushRequested = true;
}

extern "C" void gfx_xsdk_free_textures(void) {
    const uint64_t before = sTexelBytes - sPendingBytes;
    const bool requested = sFlushRequested;
    sFlushRequested = false;
    sFreeIds.clear();
    for (uint32_t id = (uint32_t)sTextures.size() - 1; id >= 1; id--) {
        GpuTexture &texture = *sTextures[id];
        FreeAfterFrame(texture.memory);   // draws already queued may still read it
        texture.generation++;
        sFreeIds.push_back(id);
    }
    sCurrentTextureIds[0] = sCurrentTextureIds[1] = 0;
    sTrimBlocks = true;
    sFlushes++;
    xsdk_log_write("gfx_xsdk: %s (%llu MB): all %u textures freed, in-use ones upload again",
                   requested ? "a model was unloaded" : "textures over budget", (unsigned long long)(before >> 20),
                   (unsigned)sFreeIds.size());
}

static void x_select_texture(int tile, uint32_t texture_id) {
    sCurrentTile = tile;
    sCurrentTextureIds[tile] = texture_id;
}

static void x_upload_texture(const uint8_t *rgba32_buf, int width, int height) {
    const uint32_t id = sCurrentTextureIds[sCurrentTile];
    sUploads++;
    sUploadBytes += (uint64_t)width * height * 4;
    if (sRing == nullptr || id == 0 || id >= sTextures.size() || width <= 0 || height <= 0) {
        return;
    }
    // Draws queued since its last upload may still read it, so it takes new memory.
    GpuTexture &texture = *sTextures[id];
    if (!ReplaceTexels(texture, (uint32_t)width, (uint32_t)height)) {
        return;
    }
    xsdk_texture_upload(&texture.texture, 0, rgba32_buf, (uint32_t)width * 4);
    xsdk_gpu_invalidate(texture.texture.address, texture.texture.size_bytes);
}

// gfx_opengl's wrap modes: clamp wins over mirror.
static uint32_t AddressMode(uint32_t cm) {
    if (cm & G_TX_CLAMP) {
        return XSDK_ADDRESS_CLAMP;
    }
    return (cm & G_TX_MIRROR) ? XSDK_ADDRESS_MIRROR : XSDK_ADDRESS_WRAP;
}

static void SetSampler(GpuTexture &texture, bool linear_filter, uint32_t cms, uint32_t cmt) {
    const uint32_t filter = linear_filter ? XSDK_FILTER_LINEAR : XSDK_FILTER_POINT;
    XsdkSampler setting = {};
    setting.mag_filter = filter;
    setting.min_filter = filter;
    setting.mip_filter = XSDK_FILTER_POINT;
    setting.address_u = AddressMode(cms);
    setting.address_v = AddressMode(cmt);
    setting.address_w = XSDK_ADDRESS_WRAP;
    xsdk_texture_sampler_state(&texture.sampler, &setting);
    texture.linear = linear_filter;
    texture.generation++;
}

static void x_set_sampler_parameters(int sampler, bool linear_filter, uint32_t cms, uint32_t cmt) {
    sCurrentTile = sampler;
    const uint32_t id = sCurrentTextureIds[sampler];
    if (id != 0 && id < sTextures.size()) {
        SetSampler(*sTextures[id], linear_filter, cms, cmt);
    }
}

static void x_set_depth_test(bool depth_test) {
    sDepthTest = depth_test;
    sDirty |= DIRTY_DEPTH;
}

static void x_set_depth_mask(bool z_upd) {
    sDepthMask = z_upd;
    sDirty |= DIRTY_DEPTH;
}

static void x_set_zmode_decal(bool zmode_decal) {
    sDecal = zmode_decal;
    sDirty |= DIRTY_RASTER;
}

static void x_set_viewport(int x, int y, int width, int height) {
    sViewport = { x, y, width, height };
    sDirty |= DIRTY_VIEWPORT;
}

static void x_set_scissor(int x, int y, int width, int height) {
    sScissor = { x, y, width, height };
    sDirty |= DIRTY_VIEWPORT;
}

static void x_set_use_alpha(bool use_alpha) {
    sUseAlpha = use_alpha;
    sDirty |= DIRTY_BLEND;
}

// Depth as D3D11 sets it; GL's lower-left viewport and scissor as rows from the top.
static void ApplyState(void) {
    if (sDirty & DIRTY_DEPTH) {
        xsdk_gpu_set_depth_stencil(&sDepthStates[(sDepthTest ? 1 : 0) | (sDepthMask ? 2 : 0)]);
    }
    if (sDirty & DIRTY_RASTER) {
        xsdk_gpu_set_raster(sDecal ? &sRasterDecal : &sRasterPlain);
    }
    if (sDirty & DIRTY_BLEND) {
        xsdk_gpu_set_blend(sUseAlpha ? &sBlendAlpha : &sBlendOpaque);
    }
    if (sDirty & DIRTY_VIEWPORT) {
        const int height = (int)XSCREEN_HEIGHT;
        const int width = (int)XSCREEN_WIDTH;
        const int top = height - sViewport.y - sViewport.height;
        // D3D9's pixel centres are on whole numbers: GL's are half a pixel up and left.
        xsdk_gpu_set_viewport((float)sViewport.x - 0.5f, (float)top - 0.5f, (float)sViewport.width,
                              (float)sViewport.height, 0.0f, 1.0f);
        // Xenos draws past the viewport as far as the scissor, so the scissor stops at the viewport.
        const int left = std::max({ sScissor.x, sViewport.x, 0 });
        const int right = std::min({ sScissor.x + sScissor.width, sViewport.x + sViewport.width, width });
        const int upper = std::max({ height - sScissor.y - sScissor.height, top, 0 });
        const int lower = std::min({ height - sScissor.y, top + sViewport.height, height });
        xsdk_gpu_set_scissor((uint32_t)std::min(left, width), (uint32_t)std::min(upper, height),
                             (uint32_t)std::max(right - left, 0), (uint32_t)std::max(lower - upper, 0));
    }
    sDirty = 0;
}

static void ApplyProgram(const ShaderProgram &prg) {
    if (&prg == sAppliedShader) {
        return;
    }
    xsdk_gpu_set_shaders(&prg.vertex, &prg.pixel);
    for (const ConstantRun &run : prg.vertex_literals) {
        xsdk_gpu_set_vertex_constants(run.first, run.values.data(), run.count);
    }
    for (const ConstantRun &run : prg.pixel_literals) {
        xsdk_gpu_set_pixel_constants(run.first, run.values.data(), run.count);
        const int32_t first = (int32_t)run.first;
        if (sBlockRegister >= 0 && first < sBlockRegister + (int32_t)BLOCK_REGISTERS &&
            first + (int32_t)run.count > sBlockRegister) {
            sBlockValid = false;
        }
    }
    sAppliedShader = &prg;
}

static void ApplyTextures(const ShaderProgram &prg) {
    for (uint32_t t = 0; t < 2; t++) {
        const int slot = prg.fetch_slots[t];
        if (slot < 0) {
            continue;
        }
        const GpuTexture &texture = TextureFor(sCurrentTextureIds[t]);
        FetchBinding &bound = sBound[slot];
        if (bound.texture != &texture || bound.generation != texture.generation) {
            xsdk_gpu_set_texture((uint32_t)slot, &texture.texture, &texture.sampler);
            bound = { &texture, texture.generation };
        }
    }
}

static void ApplyBlock(const ShaderProgram &prg) {
    if (prg.block < 0) {
        return;
    }
    float block[BLOCK_FLOATS] = {};
    for (uint32_t i = 0; i < 2; i++) {
        if (prg.used_textures[i]) {
            const GpuTexture &texture = TextureFor(sCurrentTextureIds[i]);
            block[i * 2 + 0] = texture.size[0];
            block[i * 2 + 1] = texture.size[1];
            block[4 + i] = texture.linear ? 1.0f : 0.0f;
        }
    }
    block[6] = (float)sFrameCount;
    block[7] = (float)configFiltering;
    block[8] = gVertexColor[0] / 255.0f;
    block[9] = gVertexColor[1] / 255.0f;
    block[10] = gVertexColor[2] / 255.0f;
    if (sBlockValid && prg.block == sBlockRegister && memcmp(block, sBlock, sizeof(block)) == 0) {
        return;
    }
    xsdk_gpu_set_pixel_constants((uint32_t)prg.block, block, BLOCK_REGISTERS);
    memcpy(sBlock, block, sizeof(block));
    sBlockRegister = prg.block;
    sBlockValid = true;
}

static void NextSegment(void) {
    sRingFences[sRingSegment] = xsdk_gpu_fence();
    sRingSegment = (sRingSegment + 1) % RING_SEGMENTS;
    sRingOffset = 0;
    WaitFence(sRingFences[sRingSegment], "the vertex ring's next segment");
}

// A segment's GPU caches are dropped once, as it's first written; each draw's vertices are on pages of their own.
static uint32_t WriteVertices(const float *floats, uint32_t bytes) {
    if (sRingOffset + bytes > SEGMENT_BYTES) {
        NextSegment();
    }
    if (sRingOffset == 0) {
        xsdk_gpu_invalidate(sRingAddress + sRingSegment * SEGMENT_BYTES, SEGMENT_BYTES);
    }
    const uint32_t offset = sRingSegment * SEGMENT_BYTES + sRingOffset;
    memcpy((void *)((uintptr_t)sRing + offset), floats, bytes);
    sRingOffset += (bytes + DRAW_BYTES_ALIGN - 1) & ~(DRAW_BYTES_ALIGN - 1);
    return sRingAddress + offset;
}

static void SetTarget(void) {
    if (sTargetSet) {
        return;
    }
    xsdk_gpu_set_target(XSCREEN_WIDTH, XSCREEN_HEIGHT);
    sTargetSet = true;
    sDirty |= DIRTY_TARGET;
}

// A triangle over the whole screen at the far plane, writing depth, as gfx_opengl's start_frame clears.
static void Clear(void) {
    if (!sClearProgram.drawable) {
        return;
    }
    static const float corners[12] = { -1.0f, -1.0f, 1.0f, 1.0f, 3.0f, -1.0f, 1.0f, 1.0f, -1.0f, 3.0f, 1.0f, 1.0f };
    xsdk_gpu_set_viewport(0.0f, 0.0f, (float)XSCREEN_WIDTH, (float)XSCREEN_HEIGHT, 0.0f, 1.0f);
    xsdk_gpu_set_scissor(0, 0, XSCREEN_WIDTH, XSCREEN_HEIGHT);
    // Depth test always, and written (index 2: mask without test is index 2, see Init).
    xsdk_gpu_set_depth_stencil(&sDepthStates[4]);
    xsdk_gpu_set_blend(&sBlendOpaque);
    xsdk_gpu_set_raster(&sRasterPlain);
    ApplyProgram(sClearProgram);
    const uint32_t address = WriteVertices(corners, sizeof(corners));
    xsdk_gpu_set_vertices(0, address, sizeof(corners));
    xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, 3);
    sDirty |= DIRTY_TARGET;
}

static void x_draw_triangles_timed(float buf_vbo[], size_t buf_vbo_len, size_t buf_vbo_num_tris);
static void x_draw_triangles(float buf_vbo[], size_t buf_vbo_len, size_t buf_vbo_num_tris) {
    xsdk_prof_begin(XP_DRAW);
    x_draw_triangles_timed(buf_vbo, buf_vbo_len, buf_vbo_num_tris);
    xsdk_prof_end(XP_DRAW);
}

static void x_draw_triangles_timed(float buf_vbo[], size_t buf_vbo_len, size_t buf_vbo_num_tris) {
    sDraws++;
    sTriangles += buf_vbo_num_tris;
    const ShaderProgram *const prg = sShader;
    if (sRing == nullptr || prg == nullptr || !prg->drawable) {
        sSkipped++;
        return;
    }
    if (buf_vbo_len != buf_vbo_num_tris * 3 * prg->vertex_floats) {
        if (!sLoggedLayout) {
            xsdk_log_write("gfx_xsdk: a draw's vertices (%u floats, %u triangles) aren't the %u floats a vertex its "
                           "program reads; such draws are skipped",
                           (unsigned)buf_vbo_len, (unsigned)buf_vbo_num_tris, (unsigned)prg->vertex_floats);
            sLoggedLayout = true;
        }
        sSkipped++;
        return;
    }
    SetTarget();
    if (!sCleared) {
        Clear();
        sCleared = true;
    }
    if (sDirty != 0) {
        ApplyState();
    }
    ApplyProgram(*prg);
    ApplyTextures(*prg);
    ApplyBlock(*prg);
    const uint32_t bytes = (uint32_t)buf_vbo_len * 4;
    const uint32_t address = WriteVertices(buf_vbo, bytes);
    xsdk_gpu_set_vertices(0, address, bytes);
    xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, (uint32_t)buf_vbo_num_tris * 3);
}

// Measuring (test runs only): with game:/xsdk-measure.txt present, the triangles drawn a frame are logged every
// second, for scripts/test-mods/xsdk-measure-chars.
static bool sMeasure;
static uint32_t sMeasureTriangles, sMeasureFrames, sMeasureSum;
static double sMeasureTime;

static void x_init(void) {
    sReportTime = NowSeconds();
    if (FILE *f = fopen("game:/xsdk-measure.txt", "rb")) {
        fclose(f);
        sMeasure = true;
        sMeasureTime = sReportTime;
        xsdk_log_write("gfx_xsdk: measuring, triangles a frame logged every second");
    }
    sTextures.push_back(new GpuTexture());
    if (!sGpuOpen) {
        return;
    }
    sRing = xsdk_gpu_alloc(RING_BYTES);
    if (sRing == nullptr) {
        xsdk_log_write("gfx_xsdk: no GPU memory for the vertex ring; nothing draws");
        return;
    }
    sRingAddress = xsdk_gpu_address(sRing);
    static const uint8_t black[4] = { 0, 0, 0, 255 };
    if (ReplaceTexels(*sTextures[0], 1, 1)) {
        xsdk_texture_upload(&sTextures[0]->texture, 0, black, sizeof(black));
        xsdk_gpu_invalidate(sTextures[0]->texture.address, sTextures[0]->texture.size_bytes);
    }
    XsdkSampler point = {};
    xsdk_texture_sampler_state(&sTextures[0]->sampler, &point);

    // index: test 1, mask 2; 4 = the clear's (always, written)
    for (uint32_t i = 0; i < 5; i++) {
        const bool test = i & 1, mask = i & 2;
        XsdkDepthStencil depth = {};
        if (i == 4) {
            depth.depth_test = true;
            depth.depth_write = true;
            depth.depth_compare = XSDK_COMPARE_ALWAYS;
        } else {
            // D3D11's: no test means no writes either.
            depth.depth_test = test;
            depth.depth_write = test && mask;
            depth.depth_compare = XSDK_COMPARE_LESS_EQUAL;
        }
        xsdk_gpu_depth_stencil_state(&sDepthStates[i], &depth);
    }
    XsdkBlend blend = {};
    blend.color_source = XSDK_BLEND_ONE;
    blend.color_dest = XSDK_BLEND_ZERO;
    blend.alpha_source = XSDK_BLEND_ONE;
    blend.alpha_dest = XSDK_BLEND_ZERO;
    blend.write_mask = XSDK_WRITE_ALL;
    xsdk_gpu_blend_state(&sBlendOpaque, &blend);
    blend.color_source = XSDK_BLEND_SRC_ALPHA;
    blend.color_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA;
    blend.alpha_source = XSDK_BLEND_SRC_ALPHA;
    blend.alpha_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA;
    xsdk_gpu_blend_state(&sBlendAlpha, &blend);
    XsdkRaster raster = {};
    raster.cull = XSDK_CULL_NONE;
    raster.fill = XSDK_FILL_SOLID;
    xsdk_gpu_raster_state(&sRasterPlain, &raster);
    raster.depth_bias_slope = DECAL_SLOPE_BIAS;
    xsdk_gpu_raster_state(&sRasterDecal, &raster);

    sShaderFolder = CacheOpen(sys_user_path());
    if (sShaderFolder.empty()) {
        xsdk_log_write("gfx_xsdk: the shader folder couldn't be made; compiled programs aren't kept");
    } else {
        xsdk_log_write("gfx_xsdk: programs are kept in %s", sShaderFolder.c_str());
    }
    const XsdkVertexElement position = { XSDK_USAGE_POSITION, 0, XSDK_VERTEX_FLOAT4, 0, 0, {}, false };
    sClearProgram.vertex_floats = 4;
    FinishProgram(sClearProgram, "clear", CLEAR_VERTEX, CLEAR_FRAGMENT, &position, 1);
    xsdk_log_write("gfx_xsdk: renderer ready, %ux%u", (unsigned)XSCREEN_WIDTH, (unsigned)XSCREEN_HEIGHT);
}

static void x_on_resize(void) {
}

static void Report(void) {
    const double now = NowSeconds();
    if (now - sReportTime < 10.0) {
        return;
    }
    const double seconds = now - sReportTime;
    const uint32_t frames = sFrames ? sFrames : 1;
    xsdk_log_write("gfx_xsdk: %u frames in %.1f s (%.1f fps); a frame: %.1f draws (%.1f skipped), %.0f triangles; "
                   "%u programs compiled, %u read; %u texture uploads, %llu KB; %u textures, %llu MB, %u flushes",
                   (unsigned)sFrames, seconds, sFrames / seconds, (double)sDraws / frames,
                   (double)sSkipped / frames, (double)sTriangles / frames, (unsigned)sCompiled, (unsigned)sRead,
                   (unsigned)sUploads, (unsigned long long)(sUploadBytes / 1024),
                   (unsigned)(sTextures.size() - sFreeIds.size()), (unsigned long long)(sTexelBytes >> 20),
                   (unsigned)sFlushes);
    sDraws = sSkipped = sTriangles = sCompiled = sRead = sUploads = sFrames = 0;
    sUploadBytes = 0;
    sReportTime = now;
    xsdk_mem_report();
    xsdk_prof_report();
}

static void x_start_frame(void) {
    sFrameCount++;
    if (sRing == nullptr) {
        return;
    }
    ReleasePassed();
    SetTarget();
    if (!sCleared) {
        Clear();
        sCleared = true;
    }
}

static void x_end_frame(void) {
    sFrames++;
    if (sMeasure) {
        const double now = NowSeconds();
        sMeasureFrames++;
        sMeasureSum += sTriangles - sMeasureTriangles;  // this frame's
        if (now - sMeasureTime >= 1.0) {
            xsdk_log_write("measure: %.0f triangles a frame, %.1f fps", (double)sMeasureSum / sMeasureFrames,
                           sMeasureFrames / (now - sMeasureTime));
            sMeasureFrames = sMeasureSum = 0;
            sMeasureTime = now;
        }
    }
    Report();
    sMeasureTriangles = sTriangles;
}

// After the window's present, which resolved the screen and cleared its eDRAM to black (colour and depth).
static void x_finish_render(void) {
    if (sRing == nullptr) {
        return;
    }
    // The resolve undoes the target and the state it set.
    sTargetSet = false;
    sDirty = DIRTY_TARGET;
    sAppliedShader = nullptr;
    sBlockValid = false;
    for (FetchBinding &bound : sBound) {
        bound = {};
    }
    // x49: clear eDRAM (colour and depth) ourselves at the start of every frame. Until x48 this relied on the
    // present's resolve having cleared it, and cleared only while the Guide was open; but the console's screen
    // dimming (after ~10 minutes without input) also uses eDRAM, and its leftover tiles broke the depth test:
    // a grid of blocks in the sky and on walls while dimmed (user screenshots, 2026-12-14).
    sCleared = false;
    const uint32_t fence = xsdk_gpu_fence();
    for (PendingFree &pending : sPendingFrees) {
        if (pending.fence == 0) {
            pending.fence = fence;
        }
    }
}

static void x_shutdown(void) {
    if (sRing == nullptr) {
        return;
    }
    if (!WaitFence(xsdk_gpu_fence(), "the GPU before shutting down")) {
        return;
    }
    for (auto &entry : sShaders) {
        if (entry.second->drawable) {
            xsdk_shader_free(&entry.second->pixel);
            xsdk_shader_free(&entry.second->vertex);
        }
    }
    sShaders.clear();
    for (PendingFree &pending : sPendingFrees) {
        FreeNow(pending.memory);
    }
    sPendingFrees.clear();
    for (GpuTexture *texture : sTextures) {
        FreeNow(texture->memory);
    }
    for (PageBlock &block : sBlocks) {
        if (block.memory != nullptr) {
            xsdk_gpu_free(block.memory);
        }
    }
    sBlocks.clear();
    xsdk_gpu_free(sRing);
    sRing = nullptr;
}

struct GfxRenderingAPI gfx_xsdk_api = {
    x_z_is_from_0_to_1,      x_unload_shader,     x_load_shader,     x_create_and_load_new_shader,
    x_lookup_shader,         x_shader_get_info,   x_new_texture,     x_select_texture,
    x_upload_texture,        x_set_sampler_parameters, x_set_depth_test, x_set_depth_mask,
    x_set_zmode_decal,       x_set_viewport,      x_set_scissor,     x_set_use_alpha,
    x_draw_triangles,        x_init,              x_on_resize,       x_start_frame,
    x_end_frame,             x_finish_render,     x_shutdown,
};

// ---- GfxWindowManagerAPI: one 1280x720 screen, always full screen, no keyboard or mouse -------------------------

static void w_init(const char *window_title) {
    (void)window_title;
    NTSTATUS status = xsdk_gpu_open();
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gfx_xsdk: xsdk_gpu_open failed: 0x%08X", (unsigned)status);
        return;
    }
    sGpuOpen = true;
    // The logo stays up while the game starts, until the first present.
    sSplash = NT_SUCCESS(xsdk_splash_begin());
    uint32_t width = XSCREEN_WIDTH, height = XSCREEN_HEIGHT;
    status = xsdk_present_open(XSDK_DISPLAY_720P, 2, 1, &width, &height);
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gfx_xsdk: xsdk_present_open failed: 0x%08X", (unsigned)status);
        if (sSplash) {
            xsdk_splash_end();
        }
        return;
    }
    sPresenting = true;
    xsdk_log_write("gfx_xsdk: screen %ux%u", (unsigned)width, (unsigned)height);
}

// x79: USB keyboard / chatpad keys (src/xsdk_keyboard.c).
extern "C" void xsdk_keyboard_set_callbacks(bool (*on_key_down)(int), bool (*on_key_up)(int), void (*on_text_input)(char *));
extern "C" void xsdk_keyboard_poll(void);

static void w_set_keyboard_callbacks(kb_callback_t on_key_down, kb_callback_t on_key_up, void (*on_all_keys_up)(void),
                                     void (*on_text_input)(char *), void (*on_text_editing)(char *, int)) {
    (void)on_all_keys_up;
    (void)on_text_editing;
    xsdk_keyboard_set_callbacks(on_key_down, on_key_up, on_text_input);
}

static void w_set_scroll_callback(void (*on_scroll)(float, float)) {
    (void)on_scroll;
}

static void w_main_loop(void (*run_one_game_iter)(void)) {
    while (1) {
        run_one_game_iter();
    }
}

static void w_get_dimensions(uint32_t *width, uint32_t *height) {
    *width = XSCREEN_WIDTH;
    *height = XSCREEN_HEIGHT;
}

static void w_handle_events(void) {
    xsdk_keyboard_poll();
}

static bool w_start_frame(void) {
    return true;
}

static void w_swap_buffers_begin(void) {
    sPresented = false;
    if (!sPresenting) {
        return;
    }
    uint32_t address;
    const NTSTATUS status = xsdk_present_begin(&address, FENCE_TIMEOUT_MS);
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gfx_xsdk: xsdk_present_begin failed: 0x%08X", (unsigned)status);
        return;
    }
    if (!sTargetSet) {
        // Nothing drew this frame: the resolve needs a target to read.
        xsdk_gpu_set_target(XSCREEN_WIDTH, XSCREEN_HEIGHT);
    }
    xsdk_gpu_resolve(address, XSCREEN_WIDTH, XSCREEN_HEIGHT, CLEAR_ARGB);
    xsdk_present_end();
    sPresented = true;
    if (sPresents++ == 0) {
        xsdk_log_write("gfx_xsdk: first frame presented");
    }
}

static void w_swap_buffers_end(void) {
}

static double w_get_time(void) {
    return NowSeconds();
}

static void w_shutdown(void) {
    x_shutdown();
    if (sPresenting) {
        xsdk_present_close();
        sPresenting = false;
    }
    if (sGpuOpen) {
        xsdk_gpu_close();
        sGpuOpen = false;
    }
}

static void w_start_text_input(void) {
}

static void w_stop_text_input(void) {
}

static char *w_get_clipboard_text(void) {
    static char empty[1] = "";
    return empty;
}

static void w_set_clipboard_text(const char *text) {
    (void)text;
}

static void w_set_cursor_visible(bool visible) {
    (void)visible;
}

static void w_delay(unsigned int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

static int w_get_max_msaa(void) {
    return 1;
}

static void w_set_window_title(const char *title) {
    (void)title;
}

static void w_reset_window_title(void) {
}

static bool w_has_focus(void) {
    return true;
}

struct GfxWindowManagerAPI gfx_xsdk_wapi = {
    w_init,          w_set_keyboard_callbacks, w_set_scroll_callback, w_main_loop,
    w_get_dimensions, w_handle_events,         w_start_frame,         w_swap_buffers_begin,
    w_swap_buffers_end, w_get_time,            w_shutdown,            w_start_text_input,
    w_stop_text_input, w_get_clipboard_text,   w_set_clipboard_text,  w_set_cursor_visible,
    w_delay,         w_get_max_msaa,           w_set_window_title,    w_reset_window_title,
    w_has_focus,
};
