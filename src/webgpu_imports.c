// WebGPU imports.  Every wgpu*/emwgpu* entry point forwards its raw wasm ABI
// arguments to webgpu_dispatch(), which owns Dawn handle/descriptor translation.
// Without Dawn the facade logs once and returns the documented zero value,
// rather than each import silently doing nothing.
#include "host.h"
#include "webgpu.h"

#include <stdint.h>
#include <string.h>

u32 w2c_env_emwgpuBufferGetConstMappedRange(struct w2c_env* a0, u32 a1, u32 a2, u32 a3) {
  (void)a0;
  u64 args[3];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  return (u32)webgpu_dispatch("emwgpuBufferGetConstMappedRange", args, 3);
}

void w2c_env_emwgpuBufferMapAsync(struct w2c_env* a0, u32 a1, u64 a2, u64 a3, u32 a4, u32 a5) {
  (void)a0;
  u64 args[5];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  webgpu_dispatch("emwgpuBufferMapAsync", args, 5);
}

void w2c_env_emwgpuBufferUnmap(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  webgpu_dispatch("emwgpuBufferUnmap", args, 1);
}

void w2c_env_emwgpuDelete(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  webgpu_dispatch("emwgpuDelete", args, 1);
}

u32 w2c_env_emwgpuDeviceCreateBuffer(struct w2c_env* a0, u32 a1, u32 a2, u32 a3) {
  (void)a0;
  u64 args[3];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  return (u32)webgpu_dispatch("emwgpuDeviceCreateBuffer", args, 3);
}

void w2c_env_emwgpuDeviceCreateShaderModule(struct w2c_env* a0, u32 a1, u32 a2, u32 a3) {
  (void)a0;
  u64 args[3];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  webgpu_dispatch("emwgpuDeviceCreateShaderModule", args, 3);
}

void w2c_env_emwgpuDeviceDestroy(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  webgpu_dispatch("emwgpuDeviceDestroy", args, 1);
}

u32 w2c_env_emwgpuGetPreferredFormat(struct w2c_env* a0) {
  (void)a0;
  return (u32)webgpu_dispatch("emwgpuGetPreferredFormat", NULL, 0);
}

void w2c_env_emwgpuShaderModuleGetCompilationInfo(struct w2c_env* a0, u32 a1, u64 a2, u32 a3) {
  (void)a0;
  u64 args[3];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  webgpu_dispatch("emwgpuShaderModuleGetCompilationInfo", args, 3);
}

u64 w2c_env_wgpuBufferGetSize(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  return (u64)webgpu_dispatch("wgpuBufferGetSize", args, 1);
}

u32 w2c_env_wgpuCommandEncoderBeginComputePass(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuCommandEncoderBeginComputePass", args, 2);
}

u32 w2c_env_wgpuCommandEncoderBeginRenderPass(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuCommandEncoderBeginRenderPass", args, 2);
}

void w2c_env_wgpuCommandEncoderCopyBufferToBuffer(struct w2c_env* a0, u32 a1, u32 a2, u64 a3, u32 a4, u64 a5, u64 a6) {
  (void)a0;
  u64 args[6];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  args[5] = (u64)a6;
  webgpu_dispatch("wgpuCommandEncoderCopyBufferToBuffer", args, 6);
}

void w2c_env_wgpuCommandEncoderCopyTextureToBuffer(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u32 a4) {
  (void)a0;
  u64 args[4];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  webgpu_dispatch("wgpuCommandEncoderCopyTextureToBuffer", args, 4);
}

void w2c_env_wgpuCommandEncoderCopyTextureToTexture(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u32 a4) {
  (void)a0;
  u64 args[4];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  webgpu_dispatch("wgpuCommandEncoderCopyTextureToTexture", args, 4);
}

u32 w2c_env_wgpuCommandEncoderFinish(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuCommandEncoderFinish", args, 2);
}

void w2c_env_wgpuCommandEncoderPopDebugGroup(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  webgpu_dispatch("wgpuCommandEncoderPopDebugGroup", args, 1);
}

void w2c_env_wgpuCommandEncoderPushDebugGroup(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  webgpu_dispatch("wgpuCommandEncoderPushDebugGroup", args, 2);
}

void w2c_env_wgpuCommandEncoderResolveQuerySet(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u64 a6) {
  (void)a0;
  u64 args[6];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  args[5] = (u64)a6;
  webgpu_dispatch("wgpuCommandEncoderResolveQuerySet", args, 6);
}

void w2c_env_wgpuComputePassEncoderDispatchWorkgroups(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u32 a4) {
  (void)a0;
  u64 args[4];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  webgpu_dispatch("wgpuComputePassEncoderDispatchWorkgroups", args, 4);
}

void w2c_env_wgpuComputePassEncoderEnd(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  webgpu_dispatch("wgpuComputePassEncoderEnd", args, 1);
}

void w2c_env_wgpuComputePassEncoderPopDebugGroup(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  webgpu_dispatch("wgpuComputePassEncoderPopDebugGroup", args, 1);
}

void w2c_env_wgpuComputePassEncoderPushDebugGroup(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  webgpu_dispatch("wgpuComputePassEncoderPushDebugGroup", args, 2);
}

void w2c_env_wgpuComputePassEncoderSetBindGroup(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5) {
  (void)a0;
  u64 args[5];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  webgpu_dispatch("wgpuComputePassEncoderSetBindGroup", args, 5);
}

void w2c_env_wgpuComputePassEncoderSetPipeline(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  webgpu_dispatch("wgpuComputePassEncoderSetPipeline", args, 2);
}

u32 w2c_env_wgpuDeviceCreateBindGroup(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuDeviceCreateBindGroup", args, 2);
}

u32 w2c_env_wgpuDeviceCreateBindGroupLayout(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuDeviceCreateBindGroupLayout", args, 2);
}

u32 w2c_env_wgpuDeviceCreateCommandEncoder(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuDeviceCreateCommandEncoder", args, 2);
}

u32 w2c_env_wgpuDeviceCreateComputePipeline(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuDeviceCreateComputePipeline", args, 2);
}

u32 w2c_env_wgpuDeviceCreatePipelineLayout(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuDeviceCreatePipelineLayout", args, 2);
}

u32 w2c_env_wgpuDeviceCreateQuerySet(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuDeviceCreateQuerySet", args, 2);
}

u32 w2c_env_wgpuDeviceCreateRenderPipeline(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuDeviceCreateRenderPipeline", args, 2);
}

u32 w2c_env_wgpuDeviceCreateSampler(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuDeviceCreateSampler", args, 2);
}

u32 w2c_env_wgpuDeviceCreateTexture(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuDeviceCreateTexture", args, 2);
}

u32 w2c_env_wgpuDeviceGetLimits(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuDeviceGetLimits", args, 2);
}

u32 w2c_env_wgpuDeviceHasFeature(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuDeviceHasFeature", args, 2);
}

u32 w2c_env_wgpuInstanceCreateSurface(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuInstanceCreateSurface", args, 2);
}

void w2c_env_wgpuQueueSubmit(struct w2c_env* a0, u32 a1, u32 a2, u32 a3) {
  (void)a0;
  u64 args[3];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  webgpu_dispatch("wgpuQueueSubmit", args, 3);
}

void w2c_env_wgpuQueueWriteBuffer(struct w2c_env* a0, u32 a1, u32 a2, u64 a3, u32 a4, u32 a5) {
  (void)a0;
  u64 args[5];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  webgpu_dispatch("wgpuQueueWriteBuffer", args, 5);
}

void w2c_env_wgpuQueueWriteTexture(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6) {
  (void)a0;
  u64 args[6];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  args[5] = (u64)a6;
  webgpu_dispatch("wgpuQueueWriteTexture", args, 6);
}

void w2c_env_wgpuRenderPassEncoderDraw(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5) {
  (void)a0;
  u64 args[5];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  webgpu_dispatch("wgpuRenderPassEncoderDraw", args, 5);
}

void w2c_env_wgpuRenderPassEncoderDrawIndexed(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6) {
  (void)a0;
  u64 args[6];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  args[5] = (u64)a6;
  webgpu_dispatch("wgpuRenderPassEncoderDrawIndexed", args, 6);
}

void w2c_env_wgpuRenderPassEncoderEnd(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  webgpu_dispatch("wgpuRenderPassEncoderEnd", args, 1);
}

void w2c_env_wgpuRenderPassEncoderPopDebugGroup(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  webgpu_dispatch("wgpuRenderPassEncoderPopDebugGroup", args, 1);
}

void w2c_env_wgpuRenderPassEncoderPushDebugGroup(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  webgpu_dispatch("wgpuRenderPassEncoderPushDebugGroup", args, 2);
}

void w2c_env_wgpuRenderPassEncoderSetBindGroup(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5) {
  (void)a0;
  u64 args[5];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  webgpu_dispatch("wgpuRenderPassEncoderSetBindGroup", args, 5);
}

void w2c_env_wgpuRenderPassEncoderSetIndexBuffer(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u64 a4, u64 a5) {
  (void)a0;
  u64 args[5];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  webgpu_dispatch("wgpuRenderPassEncoderSetIndexBuffer", args, 5);
}

void w2c_env_wgpuRenderPassEncoderSetPipeline(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  webgpu_dispatch("wgpuRenderPassEncoderSetPipeline", args, 2);
}

void w2c_env_wgpuRenderPassEncoderSetScissorRect(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5) {
  (void)a0;
  u64 args[5];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  webgpu_dispatch("wgpuRenderPassEncoderSetScissorRect", args, 5);
}

void w2c_env_wgpuRenderPassEncoderSetStencilReference(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  webgpu_dispatch("wgpuRenderPassEncoderSetStencilReference", args, 2);
}

void w2c_env_wgpuRenderPassEncoderSetVertexBuffer(struct w2c_env* a0, u32 a1, u32 a2, u32 a3, u64 a4, u64 a5) {
  (void)a0;
  u64 args[5];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  args[2] = (u64)a3;
  args[3] = (u64)a4;
  args[4] = (u64)a5;
  webgpu_dispatch("wgpuRenderPassEncoderSetVertexBuffer", args, 5);
}

void w2c_env_wgpuRenderPassEncoderSetViewport(struct w2c_env* a0, u32 a1, f32 a2, f32 a3, f32 a4, f32 a5, f32 a6, f32 a7) {
  (void)a0;
  u64 args[7];
  args[0] = (u64)a1;
  memcpy(&args[1], &a2, sizeof a2);
  memcpy(&args[2], &a3, sizeof a3);
  memcpy(&args[3], &a4, sizeof a4);
  memcpy(&args[4], &a5, sizeof a5);
  memcpy(&args[5], &a6, sizeof a6);
  memcpy(&args[6], &a7, sizeof a7);
  webgpu_dispatch("wgpuRenderPassEncoderSetViewport", args, 7);
}

void w2c_env_wgpuSurfaceConfigure(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  webgpu_dispatch("wgpuSurfaceConfigure", args, 2);
}

u32 w2c_env_wgpuTextureCreateView(struct w2c_env* a0, u32 a1, u32 a2) {
  (void)a0;
  u64 args[2];
  args[0] = (u64)a1;
  args[1] = (u64)a2;
  return (u32)webgpu_dispatch("wgpuTextureCreateView", args, 2);
}

u32 w2c_env_wgpuTextureGetDepthOrArrayLayers(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  return (u32)webgpu_dispatch("wgpuTextureGetDepthOrArrayLayers", args, 1);
}

u32 w2c_env_wgpuTextureGetDimension(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  return (u32)webgpu_dispatch("wgpuTextureGetDimension", args, 1);
}

u64 w2c_env_wgpuTextureGetUsage(struct w2c_env* a0, u32 a1) {
  (void)a0;
  u64 args[1];
  args[0] = (u64)a1;
  return (u64)webgpu_dispatch("wgpuTextureGetUsage", args, 1);
}
