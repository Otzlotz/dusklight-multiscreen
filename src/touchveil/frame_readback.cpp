#include "frame_readback.hpp"

#include "../canvas_layout.hpp"

#include "mods/service.hpp"
#include "mods/svc/gfx.h"
#include "mods/svc/log.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>

namespace dsc::readback {
namespace {

// One invocation per output pixel: sample the dashboard where the pixel falls inside the
// letterboxed picture (black outside it), dim, and pack as RGBA8 (bytes R, G, B, A).
constexpr const char* kShader = R"(
struct Params {
    viewport: vec4<f32>,   // the picture inside the output, in output pixels: x, y, w, h
    out_size: vec2<u32>,
    keep: f32,             // 1 - dim
    srgb: u32,             // the source is an sRGB format: sampling decoded it, encode again
};

@group(0) @binding(0) var src_texture: texture_2d<f32>;
@group(0) @binding(1) var src_sampler: sampler;
@group(0) @binding(2) var<uniform> params: Params;
@group(0) @binding(3) var<storage, read_write> dst: array<u32>;

fn encode_srgb(c: vec3<f32>) -> vec3<f32> {
    let lo = c * 12.92;
    let hi = 1.055 * pow(c, vec3<f32>(1.0 / 2.4)) - 0.055;
    return select(hi, lo, c <= vec3<f32>(0.0031308));
}

@compute @workgroup_size(8, 8)
fn cs_main(@builtin(global_invocation_id) id: vec3<u32>) {
    if (id.x >= params.out_size.x || id.y >= params.out_size.y) {
        return;
    }
    let pos = vec2<f32>(id.xy) + vec2<f32>(0.5);
    let rel = (pos - params.viewport.xy) / params.viewport.zw;
    var color = vec3<f32>(0.0);
    if (all(rel >= vec2<f32>(0.0)) && all(rel < vec2<f32>(1.0))) {
        color = textureSampleLevel(src_texture, src_sampler, rel, 0.0).rgb;
        if (params.srgb != 0u) {
            color = encode_srgb(clamp(color, vec3<f32>(0.0), vec3<f32>(1.0)));
        }
    }
    color = clamp(color * params.keep, vec3<f32>(0.0), vec3<f32>(1.0));
    dst[id.y * params.out_size.x + id.x] = pack4x8unorm(vec4<f32>(color, 1.0));
}
)";

struct Params {
    float viewport[4];
    uint32_t outSize[2];
    float keep;
    uint32_t srgb;
};
static_assert(sizeof(Params) == 32);

struct Payload {
    WGPUTextureView source;
    uint32_t sourceW;
    uint32_t sourceH;
    uint32_t outW;
    uint32_t outH;
    float dim;
};
static_assert(sizeof(Payload) <= GFX_INLINE_DRAW_PAYLOAD_SIZE);

enum class SlotState {
    Free,      // ready to record into
    Recorded,  // copy recorded on a frame encoder that may not be submitted yet
    Mapping,   // map requested: the frame was submitted, waiting for the GPU
};

struct Slot {
    WGPUBuffer readback = nullptr;  // MapRead | CopyDst
    WGPUBuffer uniform = nullptr;   // Params for the pass that filled it
    uint32_t width = 0;
    uint32_t height = 0;
    SlotState state = SlotState::Free;
    uint64_t recordedIn = 0;  // which compute callback recorded it
};

// Three in flight: one being recorded, one on the GPU, one being mapped. If all three are busy
// the frame is dropped (the output repeats the previous picture).
constexpr size_t kSlots = 3;

// ---- game-thread state ----
GfxComputeTypeHandle g_computeType = 0;
WGPUInstance g_instance = nullptr;
bool g_srgbSource = false;
// Source views stay referenced for a few pushes, so the render worker never records a pass with
// a view whose last reference was just dropped (same as present.cpp).
constexpr size_t kRetire = kSlots + 1;
WGPUTextureView g_retire[kRetire] = {};
size_t g_retireIndex = 0;

// ---- shared with the render worker and the map callback (g_mutex) ----
std::mutex g_mutex;
std::array<Slot, kSlots> g_slots;
std::vector<uint8_t> g_latest;
uint32_t g_latestW = 0;
uint32_t g_latestH = 0;
bool g_latestNew = false;
bool g_shuttingDown = false;
std::atomic<uint64_t> g_recorded{0};
std::atomic<uint64_t> g_completed{0};
std::atomic<uint64_t> g_dropped{0};

// ---- render-worker state ----
uint64_t g_callbackSerial = 0;
WGPUComputePipeline g_pipeline = nullptr;
WGPUBindGroupLayout g_layout = nullptr;
WGPUSampler g_sampler = nullptr;
WGPUBuffer g_storage = nullptr;  // Storage | CopySrc, the packed picture
uint64_t g_storageSize = 0;
bool g_pipelineFailed = false;

WGPUStringView sv(const char* s) {
    return WGPUStringView{s, WGPU_STRLEN};
}

bool is_srgb(WGPUTextureFormat format) {
    return format == WGPUTextureFormat_RGBA8UnormSrgb ||
           format == WGPUTextureFormat_BGRA8UnormSrgb;
}

void release_buffer(WGPUBuffer& buffer) {
    if (buffer != nullptr) {
        wgpuBufferRelease(buffer);
        buffer = nullptr;
    }
}

bool ensure_pipeline(WGPUDevice device) {
    if (g_pipeline != nullptr) {
        return true;
    }
    if (g_pipelineFailed) {
        return false;
    }
    WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
    wgsl.code = sv(kShader);
    WGPUShaderModuleDescriptor moduleDesc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    moduleDesc.nextInChain = &wgsl.chain;
    moduleDesc.label = sv("Companion readback");
    WGPUShaderModule module = wgpuDeviceCreateShaderModule(device, &moduleDesc);
    if (module == nullptr) {
        g_pipelineFailed = true;
        return false;
    }
    WGPUComputePipelineDescriptor desc = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    desc.label = sv("Companion readback pipeline");
    desc.compute.module = module;
    desc.compute.entryPoint = sv("cs_main");
    g_pipeline = wgpuDeviceCreateComputePipeline(device, &desc);
    wgpuShaderModuleRelease(module);
    if (g_pipeline == nullptr) {
        g_pipelineFailed = true;
        return false;
    }
    g_layout = wgpuComputePipelineGetBindGroupLayout(g_pipeline, 0);

    WGPUSamplerDescriptor samplerDesc = WGPU_SAMPLER_DESCRIPTOR_INIT;
    samplerDesc.label = sv("Companion readback sampler");
    samplerDesc.addressModeU = WGPUAddressMode_ClampToEdge;
    samplerDesc.addressModeV = WGPUAddressMode_ClampToEdge;
    samplerDesc.addressModeW = WGPUAddressMode_ClampToEdge;
    samplerDesc.magFilter = WGPUFilterMode_Linear;
    samplerDesc.minFilter = WGPUFilterMode_Linear;
    samplerDesc.mipmapFilter = WGPUMipmapFilterMode_Nearest;
    samplerDesc.maxAnisotropy = 1;
    g_sampler = wgpuDeviceCreateSampler(device, &samplerDesc);
    if (g_layout == nullptr || g_sampler == nullptr) {
        g_pipelineFailed = true;
        return false;
    }
    return true;
}

WGPUBuffer create_buffer(WGPUDevice device, const char* label, uint64_t size, WGPUBufferUsage usage) {
    WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
    desc.label = sv(label);
    desc.size = size;
    desc.usage = usage;
    return wgpuDeviceCreateBuffer(device, &desc);
}

// Map callback: whichever thread processes WebGPU events (AllowSpontaneous). Copies the picture
// out and unmaps right away, as Aurora's depth peek does.
void on_mapped(WGPUMapAsyncStatus status, WGPUStringView message, void* userdata1, void*) {
    const auto index = reinterpret_cast<uintptr_t>(userdata1);
    std::lock_guard lock(g_mutex);
    Slot& slot = g_slots[index];
    if (status == WGPUMapAsyncStatus_Success && !g_shuttingDown) {
        const size_t bytes = static_cast<size_t>(slot.width) * slot.height * 4;
        const void* mapped = wgpuBufferGetConstMappedRange(slot.readback, 0, bytes);
        if (mapped != nullptr) {
            g_latest.resize(bytes);
            std::memcpy(g_latest.data(), mapped, bytes);
            g_latestW = slot.width;
            g_latestH = slot.height;
            g_latestNew = true;
            g_completed.fetch_add(1, std::memory_order_relaxed);
        }
        wgpuBufferUnmap(slot.readback);
    } else if (status != WGPUMapAsyncStatus_CallbackCancelled &&
               status != WGPUMapAsyncStatus_Aborted && !g_shuttingDown)
    {
        mods::log::warn("readback: mapping failed ({}): {}", static_cast<int>(status),
            std::string(message.data != nullptr ? message.data : "",
                message.data != nullptr && message.length != WGPU_STRLEN ? message.length : 0));
    }
    slot.state = SlotState::Free;
}

// Render worker, once per pushed frame, on the frame encoder between two render passes.
void on_compute(ModContext*, const GfxComputeContext* ctx, const void* payloadRaw,
    size_t payloadSize, void*) {
    if (payloadSize != sizeof(Payload)) {
        return;
    }
    Payload payload;
    std::memcpy(&payload, payloadRaw, sizeof(payload));
    ++g_callbackSerial;

    std::unique_lock lock(g_mutex);
    if (g_shuttingDown) {
        return;
    }
    // Copies recorded by an earlier callback were on an earlier frame's encoder, which has been
    // submitted by now (the worker encodes and submits one frame after the other): map them.
    for (size_t i = 0; i < kSlots; ++i) {
        Slot& slot = g_slots[i];
        if (slot.state == SlotState::Recorded && slot.recordedIn < g_callbackSerial) {
            slot.state = SlotState::Mapping;
            WGPUBufferMapCallbackInfo info = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
            info.mode = WGPUCallbackMode_AllowSpontaneous;
            info.callback = on_mapped;
            info.userdata1 = reinterpret_cast<void*>(static_cast<uintptr_t>(i));
            const size_t bytes = static_cast<size_t>(slot.width) * slot.height * 4;
            // The callback takes g_mutex; with AllowSpontaneous it may run inside this call.
            WGPUBuffer buffer = slot.readback;
            lock.unlock();
            wgpuBufferMapAsync(buffer, WGPUMapMode_Read, 0, bytes, info);
            lock.lock();
            if (g_shuttingDown) {
                return;
            }
        }
    }

    if (payload.source == nullptr || payload.sourceW == 0 || payload.sourceH == 0 ||
        payload.outW == 0 || payload.outH == 0)
    {
        return;
    }
    Slot* slot = nullptr;
    size_t slotIndex = 0;
    for (size_t i = 0; i < kSlots; ++i) {
        if (g_slots[i].state == SlotState::Free) {
            slot = &g_slots[i];
            slotIndex = i;
            break;
        }
    }
    if (slot == nullptr) {
        g_dropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    (void)slotIndex;
    if (!ensure_pipeline(ctx->device)) {
        return;
    }

    const uint64_t bytes = static_cast<uint64_t>(payload.outW) * payload.outH * 4;
    if (g_storage == nullptr || g_storageSize < bytes) {
        release_buffer(g_storage);
        g_storage = create_buffer(ctx->device, "Companion readback storage", bytes,
            WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc);
        g_storageSize = g_storage != nullptr ? bytes : 0;
    }
    if (slot->readback == nullptr || slot->width != payload.outW || slot->height != payload.outH) {
        release_buffer(slot->readback);
        slot->readback = create_buffer(ctx->device, "Companion readback",
            bytes, WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst);
        slot->width = payload.outW;
        slot->height = payload.outH;
    }
    if (slot->uniform == nullptr) {
        slot->uniform = create_buffer(ctx->device, "Companion readback params", sizeof(Params),
            WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
    }
    if (g_storage == nullptr || slot->readback == nullptr || slot->uniform == nullptr) {
        return;
    }

    // The same fit as the window (present.cpp), so touches map back the same way.
    const layout::Viewport view = layout::letterbox(static_cast<float>(payload.sourceW),
        static_cast<float>(payload.sourceH), static_cast<float>(payload.outW),
        static_cast<float>(payload.outH));
    Params params{};
    params.viewport[0] = view.x;
    params.viewport[1] = view.y;
    params.viewport[2] = std::max(view.w, 1.0f);
    params.viewport[3] = std::max(view.h, 1.0f);
    params.outSize[0] = payload.outW;
    params.outSize[1] = payload.outH;
    params.keep = 1.0f - std::clamp(payload.dim, 0.0f, 1.0f);
    params.srgb = g_srgbSource ? 1u : 0u;
    // Queue writes land before the frame's command buffer, which is submitted after this.
    wgpuQueueWriteBuffer(ctx->queue, slot->uniform, 0, &params, sizeof(params));

    WGPUBindGroupEntry entries[4] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT,
        WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
    entries[0].binding = 0;
    entries[0].textureView = payload.source;
    entries[1].binding = 1;
    entries[1].sampler = g_sampler;
    entries[2].binding = 2;
    entries[2].buffer = slot->uniform;
    entries[2].size = sizeof(Params);
    entries[3].binding = 3;
    entries[3].buffer = g_storage;
    entries[3].size = bytes;
    WGPUBindGroupDescriptor bindDesc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bindDesc.layout = g_layout;
    bindDesc.entryCount = 4;
    bindDesc.entries = entries;
    WGPUBindGroup bindGroup = wgpuDeviceCreateBindGroup(ctx->device, &bindDesc);
    if (bindGroup == nullptr) {
        return;
    }

    WGPUComputePassDescriptor passDesc = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    passDesc.label = sv("Companion readback");
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(ctx->encoder, &passDesc);
    wgpuComputePassEncoderSetPipeline(pass, g_pipeline);
    wgpuComputePassEncoderSetBindGroup(pass, 0, bindGroup, 0, nullptr);
    wgpuComputePassEncoderDispatchWorkgroups(pass, (payload.outW + 7) / 8, (payload.outH + 7) / 8, 1);
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
    wgpuBindGroupRelease(bindGroup);
    wgpuCommandEncoderCopyBufferToBuffer(ctx->encoder, g_storage, 0, slot->readback, 0, bytes);

    slot->state = SlotState::Recorded;
    slot->recordedIn = g_callbackSerial;
    g_recorded.fetch_add(1, std::memory_order_relaxed);
}

void retire(WGPUTextureView view) {
    WGPUTextureView& slot = g_retire[g_retireIndex];
    if (slot != nullptr) {
        wgpuTextureViewRelease(slot);
    }
    slot = view;
    g_retireIndex = (g_retireIndex + 1) % kRetire;
}

}  // namespace

bool init() {
    if (g_computeType != 0) {
        return true;
    }
    {
        std::lock_guard lock(g_mutex);
        g_shuttingDown = false;
    }
    GfxDeviceInfo info = GFX_DEVICE_INFO_INIT;
    if (svc_gfx->get_device_info(mod_ctx, &info) == MOD_OK) {
        g_instance = info.instance;
        g_srgbSource = is_srgb(info.color_format);
    }
    if (svc_gfx->register_compute_type == nullptr) {
        mods::log::warn("readback: GfxService has no compute tasks");
        return false;
    }
    GfxComputeTypeDesc desc = GFX_COMPUTE_TYPE_DESC_INIT;
    desc.label = "Companion readback";
    desc.callback = on_compute;
    if (svc_gfx->register_compute_type(mod_ctx, &desc, &g_computeType) != MOD_OK) {
        mods::log::warn("readback: could not register the compute task");
        g_computeType = 0;
        return false;
    }
    return true;
}

bool push(WGPUTextureView source, uint32_t sourceW, uint32_t sourceH, uint32_t outW,
    uint32_t outH, float dim) {
    if (g_computeType == 0 || source == nullptr) {
        return false;
    }
    wgpuTextureViewAddRef(source);
    retire(source);
    const Payload payload{source, sourceW, sourceH, outW, outH, dim};
    return svc_gfx->push_compute(mod_ctx, g_computeType, &payload, sizeof(payload)) == MOD_OK;
}

bool take(std::vector<uint8_t>& pixels, uint32_t& width, uint32_t& height) {
    std::lock_guard lock(g_mutex);
    if (!g_latestNew) {
        return false;
    }
    g_latestNew = false;
    pixels.swap(g_latest);
    width = g_latestW;
    height = g_latestH;
    return true;
}

Stats stats() {
    return Stats{g_recorded.load(), g_completed.load(), g_dropped.load()};
}

void shutdown() {
    if (g_computeType != 0) {
        svc_gfx->unregister_compute_type(mod_ctx, g_computeType);
        g_computeType = 0;
    }
    {
        std::lock_guard lock(g_mutex);
        g_shuttingDown = true;
    }
    // Pending maps end (aborted) when their buffer is destroyed; process the events so their
    // callbacks run now, while the mod's code is still loaded.
    for (Slot& slot : g_slots) {
        if (slot.readback != nullptr) {
            wgpuBufferDestroy(slot.readback);
        }
    }
    if (g_instance != nullptr) {
        wgpuInstanceProcessEvents(g_instance);
    }
    std::lock_guard lock(g_mutex);
    for (Slot& slot : g_slots) {
        release_buffer(slot.readback);
        release_buffer(slot.uniform);
        slot = Slot{};
    }
    release_buffer(g_storage);
    g_storageSize = 0;
    if (g_pipeline != nullptr) {
        wgpuComputePipelineRelease(g_pipeline);
        g_pipeline = nullptr;
    }
    if (g_layout != nullptr) {
        wgpuBindGroupLayoutRelease(g_layout);
        g_layout = nullptr;
    }
    if (g_sampler != nullptr) {
        wgpuSamplerRelease(g_sampler);
        g_sampler = nullptr;
    }
    g_pipelineFailed = false;
    for (WGPUTextureView& view : g_retire) {
        if (view != nullptr) {
            wgpuTextureViewRelease(view);
            view = nullptr;
        }
    }
    g_latest.clear();
    g_latestNew = false;
    g_callbackSerial = 0;
}

}  // namespace dsc::readback
