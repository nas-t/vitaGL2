/*
 * This file is part of vitaGL
 * Copyright 2017, 2018, 2019, 2020 Rinnegatamante
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published
 * by the Free Software Foundation, version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * backend.h:
 * Everything the library asks the GPU to do goes through these functions, see docs/architecture.md.
 *
 * The only backend is sceGxm. It is chosen when the library is compiled and every function is inlined, so the layer costs
 * nothing. Types and constants are still those of sceGxm. What needs more than one
 * call is in gxm.c and utils/gxm_utils.c.
 */

#ifndef _BACKEND_H_
#define _BACKEND_H_

#include <psp2/gxm.h>
#include <psp2/kernel/processmgr.h>
#include "vitaGL.h"

extern SceGxmContext *gxm_context; // sceGxm context instance
extern SceGxmShaderPatcher *gxm_shader_patcher; // sceGxmShaderPatcher shader patcher instance

#define BACKEND_CALL static inline __attribute__((always_inline))

/* ---- State of the pipeline ---- */

#ifdef HAVE_SOFTFP_ABI
extern __attribute__((naked)) void sceGxmSetViewport_sfp(SceGxmContext *context, float xOffset, float xScale, float yOffset, float yScale, float zOffset, float zScale);
#define vglSetViewport sceGxmSetViewport_sfp
#else
#define vglSetViewport sceGxmSetViewport
#endif

BACKEND_CALL void backend_set_back_depth_bias(int factor, int units) {
	sceGxmSetBackDepthBias(gxm_context, factor, units);
}

BACKEND_CALL void backend_set_back_depth_func(SceGxmDepthFunc depthFunc) {
	sceGxmSetBackDepthFunc(gxm_context, depthFunc);
}

BACKEND_CALL void backend_set_back_depth_write_enable(SceGxmDepthWriteMode enable) {
	sceGxmSetBackDepthWriteEnable(gxm_context, enable);
}

BACKEND_CALL void backend_set_back_fragment_program_enable(SceGxmFragmentProgramMode enable) {
	sceGxmSetBackFragmentProgramEnable(gxm_context, enable);
}

BACKEND_CALL void backend_set_back_point_line_width(unsigned int width) {
	sceGxmSetBackPointLineWidth(gxm_context, width);
}

BACKEND_CALL void backend_set_back_polygon_mode(SceGxmPolygonMode mode) {
	sceGxmSetBackPolygonMode(gxm_context, mode);
}

BACKEND_CALL void backend_set_back_stencil_func(SceGxmStencilFunc func, SceGxmStencilOp stencilFail, SceGxmStencilOp depthFail, SceGxmStencilOp depthPass, unsigned char compareMask, unsigned char writeMask) {
	sceGxmSetBackStencilFunc(gxm_context, func, stencilFail, depthFail, depthPass, compareMask, writeMask);
}

BACKEND_CALL void backend_set_back_stencil_ref(unsigned int sref) {
	sceGxmSetBackStencilRef(gxm_context, sref);
}

BACKEND_CALL void backend_set_back_visibility_test_enable(SceGxmVisibilityTestMode enable) {
	sceGxmSetBackVisibilityTestEnable(gxm_context, enable);
}

BACKEND_CALL void backend_set_back_visibility_test_index(unsigned int index) {
	sceGxmSetBackVisibilityTestIndex(gxm_context, index);
}

BACKEND_CALL void backend_set_back_visibility_test_op(SceGxmVisibilityTestOp op) {
	sceGxmSetBackVisibilityTestOp(gxm_context, op);
}

BACKEND_CALL void backend_set_cull_mode(SceGxmCullMode mode) {
	sceGxmSetCullMode(gxm_context, mode);
}

BACKEND_CALL void backend_set_front_depth_bias(int factor, int units) {
	sceGxmSetFrontDepthBias(gxm_context, factor, units);
}

BACKEND_CALL void backend_set_front_depth_func(SceGxmDepthFunc depthFunc) {
	sceGxmSetFrontDepthFunc(gxm_context, depthFunc);
}

BACKEND_CALL void backend_set_front_depth_write_enable(SceGxmDepthWriteMode enable) {
	sceGxmSetFrontDepthWriteEnable(gxm_context, enable);
}

BACKEND_CALL void backend_set_front_fragment_program_enable(SceGxmFragmentProgramMode enable) {
	sceGxmSetFrontFragmentProgramEnable(gxm_context, enable);
}

BACKEND_CALL void backend_set_front_point_line_width(unsigned int width) {
	sceGxmSetFrontPointLineWidth(gxm_context, width);
}

BACKEND_CALL void backend_set_front_polygon_mode(SceGxmPolygonMode mode) {
	sceGxmSetFrontPolygonMode(gxm_context, mode);
}

BACKEND_CALL void backend_set_front_stencil_func(SceGxmStencilFunc func, SceGxmStencilOp stencilFail, SceGxmStencilOp depthFail, SceGxmStencilOp depthPass, unsigned char compareMask, unsigned char writeMask) {
	sceGxmSetFrontStencilFunc(gxm_context, func, stencilFail, depthFail, depthPass, compareMask, writeMask);
}

BACKEND_CALL void backend_set_front_stencil_ref(unsigned int sref) {
	sceGxmSetFrontStencilRef(gxm_context, sref);
}

BACKEND_CALL void backend_set_front_visibility_test_enable(SceGxmVisibilityTestMode enable) {
	sceGxmSetFrontVisibilityTestEnable(gxm_context, enable);
}

BACKEND_CALL void backend_set_front_visibility_test_index(unsigned int index) {
	sceGxmSetFrontVisibilityTestIndex(gxm_context, index);
}

BACKEND_CALL void backend_set_front_visibility_test_op(SceGxmVisibilityTestOp op) {
	sceGxmSetFrontVisibilityTestOp(gxm_context, op);
}

BACKEND_CALL void backend_set_region_clip(SceGxmRegionClipMode mode, unsigned int xMin, unsigned int yMin, unsigned int xMax, unsigned int yMax) {
	sceGxmSetRegionClip(gxm_context, mode, xMin, yMin, xMax, yMax);
}

BACKEND_CALL void backend_set_two_sided_enable(SceGxmTwoSidedMode enable) {
	sceGxmSetTwoSidedEnable(gxm_context, enable);
}

BACKEND_CALL void backend_set_viewport(float xOffset, float xScale, float yOffset, float yScale, float zOffset, float zScale) {
	vglSetViewport(gxm_context, xOffset, xScale, yOffset, yScale, zOffset, zScale);
}

/* ---- Where the time goes, see vglGetCallTimes ---- */

#ifdef HAVE_TIMING
extern vglCallTime vgl_call_times[VGL_TIME_NUM];
#define BACKEND_TIMED(what, call) ({ \
	const uint32_t start_ = sceKernelGetProcessTimeLow(); \
	const int result_ = (call); \
	vgl_call_times[what].us += sceKernelGetProcessTimeLow() - start_; \
	vgl_call_times[what].calls++; \
	result_; \
})
#else
#define BACKEND_TIMED(what, call) (call)
#endif

/* ---- Programs and resources for the next draws ---- */

BACKEND_CALL int backend_reserve_fragment_default_uniforms(void **uniformBuffer) {
	return BACKEND_TIMED(VGL_TIME_FRAGMENT_UNIFORMS, sceGxmReserveFragmentDefaultUniformBuffer(gxm_context, uniformBuffer));
}

BACKEND_CALL int backend_reserve_vertex_default_uniforms(void **uniformBuffer) {
	return BACKEND_TIMED(VGL_TIME_VERTEX_UNIFORMS, sceGxmReserveVertexDefaultUniformBuffer(gxm_context, uniformBuffer));
}

BACKEND_CALL void backend_set_fragment_program(const SceGxmFragmentProgram *fragmentProgram) {
	sceGxmSetFragmentProgram(gxm_context, fragmentProgram);
}

BACKEND_CALL int backend_set_fragment_texture(unsigned int textureIndex, const SceGxmTexture *texture) {
	return sceGxmSetFragmentTexture(gxm_context, textureIndex, texture);
}

BACKEND_CALL int backend_set_fragment_uniform_buffer(unsigned int bufferIndex, const void *bufferData) {
	return sceGxmSetFragmentUniformBuffer(gxm_context, bufferIndex, bufferData);
}

BACKEND_CALL void backend_set_precomputed_vertex_state(const SceGxmPrecomputedVertexState *precomputedState) {
	sceGxmSetPrecomputedVertexState(gxm_context, precomputedState);
}

BACKEND_CALL int backend_set_uniform_data_f(void *uniformBuffer, const SceGxmProgramParameter *parameter, unsigned int componentOffset, unsigned int componentCount, const float *sourceData) {
	return sceGxmSetUniformDataF(uniformBuffer, parameter, componentOffset, componentCount, sourceData);
}

BACKEND_CALL void backend_set_vertex_program(const SceGxmVertexProgram *vertexProgram) {
	sceGxmSetVertexProgram(gxm_context, vertexProgram);
}

BACKEND_CALL int backend_set_vertex_stream(unsigned int streamIndex, const void *streamData) {
	return sceGxmSetVertexStream(gxm_context, streamIndex, streamData);
}

BACKEND_CALL int backend_set_vertex_texture(unsigned int textureIndex, const SceGxmTexture *texture) {
	return sceGxmSetVertexTexture(gxm_context, textureIndex, texture);
}

BACKEND_CALL int backend_set_vertex_uniform_buffer(unsigned int bufferIndex, const void *bufferData) {
	return sceGxmSetVertexUniformBuffer(gxm_context, bufferIndex, bufferData);
}

BACKEND_CALL int backend_set_visibility_buffer(void *bufferBase, unsigned int stridePerCore) {
	return sceGxmSetVisibilityBuffer(gxm_context, bufferBase, stridePerCore);
}

/* ---- Draws ---- */

BACKEND_CALL int backend_draw(SceGxmPrimitiveType primType, SceGxmIndexFormat indexType, const void *indexData, unsigned int indexCount) {
	return BACKEND_TIMED(VGL_TIME_DRAW, sceGxmDraw(gxm_context, primType, indexType, indexData, indexCount));
}

BACKEND_CALL int backend_draw_instanced(SceGxmPrimitiveType primType, SceGxmIndexFormat indexType, const void *indexData, unsigned int indexCount, unsigned int indexWrap) {
	return BACKEND_TIMED(VGL_TIME_DRAW, sceGxmDrawInstanced(gxm_context, primType, indexType, indexData, indexCount, indexWrap));
}

BACKEND_CALL int backend_draw_precomputed(const SceGxmPrecomputedDraw *precomputedDraw) {
	return BACKEND_TIMED(VGL_TIME_DRAW, sceGxmDrawPrecomputed(gxm_context, precomputedDraw));
}

BACKEND_CALL unsigned int backend_get_precomputed_draw_size(const SceGxmVertexProgram *vertexProgram) {
	return sceGxmGetPrecomputedDrawSize(vertexProgram);
}

BACKEND_CALL unsigned int backend_get_precomputed_vertex_state_size(const SceGxmVertexProgram *vertexProgram) {
	return sceGxmGetPrecomputedVertexStateSize(vertexProgram);
}

BACKEND_CALL int backend_precomputed_draw_init(SceGxmPrecomputedDraw *precomputedDraw, const SceGxmVertexProgram *vertexProgram, void *memBlock) {
	return sceGxmPrecomputedDrawInit(precomputedDraw, vertexProgram, memBlock);
}

BACKEND_CALL void backend_precomputed_draw_set_params(SceGxmPrecomputedDraw *precomputedDraw, SceGxmPrimitiveType primType, SceGxmIndexFormat indexType, const void *indexData, unsigned int indexCount) {
	sceGxmPrecomputedDrawSetParams(precomputedDraw, primType, indexType, indexData, indexCount);
}

BACKEND_CALL int backend_precomputed_vertex_state_init(SceGxmPrecomputedVertexState *precomputedState, const SceGxmVertexProgram *vertexProgram, void *memBlock) {
	return sceGxmPrecomputedVertexStateInit(precomputedState, vertexProgram, memBlock);
}

BACKEND_CALL void backend_precomputed_vertex_state_set_default_uniforms(SceGxmPrecomputedVertexState *precomputedState, void *defaultBuffer) {
	sceGxmPrecomputedVertexStateSetDefaultUniformBuffer(precomputedState, defaultBuffer);
}

/* ---- Creating programs ---- */

BACKEND_CALL int backend_create_fragment_program(SceGxmShaderPatcherId programId, SceGxmOutputRegisterFormat outputFormat, SceGxmMultisampleMode multisampleMode, const SceGxmBlendInfo *blendInfo, const SceGxmProgram *vertexProgram, SceGxmFragmentProgram **fragmentProgram) {
	return sceGxmShaderPatcherCreateFragmentProgram(gxm_shader_patcher, programId, outputFormat, multisampleMode, blendInfo, vertexProgram, fragmentProgram);
}

BACKEND_CALL int backend_create_mask_update_fragment_program(SceGxmFragmentProgram **fragmentProgram) {
	return sceGxmShaderPatcherCreateMaskUpdateFragmentProgram(gxm_shader_patcher, fragmentProgram);
}

BACKEND_CALL int backend_register_program(const SceGxmProgram *programHeader, SceGxmShaderPatcherId *programId) {
	return sceGxmShaderPatcherRegisterProgram(gxm_shader_patcher, programHeader, programId);
}

/* ---- Contents of programs ---- */

BACKEND_CALL int backend_program_check(const SceGxmProgram *program) {
	return sceGxmProgramCheck(program);
}

BACKEND_CALL const SceGxmProgramParameter *backend_program_find_parameter_by_name(const SceGxmProgram *program, const char *name) {
	return sceGxmProgramFindParameterByName(program, name);
}

BACKEND_CALL unsigned int backend_program_default_uniforms_size(const SceGxmProgram *program) {
	return sceGxmProgramGetDefaultUniformBufferSize(program);
}

BACKEND_CALL unsigned int backend_program_parameter_count(const SceGxmProgram *program) {
	return sceGxmProgramGetParameterCount(program);
}

BACKEND_CALL unsigned int backend_param_array_size(const SceGxmProgramParameter *parameter) {
	return sceGxmProgramParameterGetArraySize(parameter);
}

BACKEND_CALL SceGxmParameterCategory backend_param_category(const SceGxmProgramParameter *parameter) {
	return sceGxmProgramParameterGetCategory(parameter);
}

BACKEND_CALL unsigned int backend_param_component_count(const SceGxmProgramParameter *parameter) {
	return sceGxmProgramParameterGetComponentCount(parameter);
}

BACKEND_CALL unsigned int backend_param_container_index(const SceGxmProgramParameter *parameter) {
	return sceGxmProgramParameterGetContainerIndex(parameter);
}

BACKEND_CALL unsigned int backend_param_index(const SceGxmProgram *program, const SceGxmProgramParameter *parameter) {
	return sceGxmProgramParameterGetIndex(program, parameter);
}

BACKEND_CALL const char *backend_param_name(const SceGxmProgramParameter *parameter) {
	return sceGxmProgramParameterGetName(parameter);
}

BACKEND_CALL unsigned int backend_param_resource_index(const SceGxmProgramParameter *parameter) {
	return sceGxmProgramParameterGetResourceIndex(parameter);
}

BACKEND_CALL SceGxmParameterType backend_param_type(const SceGxmProgramParameter *parameter) {
	return sceGxmProgramParameterGetType(parameter);
}

BACKEND_CALL SceBool backend_param_is_sampler_cube(const SceGxmProgramParameter *parameter) {
	return sceGxmProgramParameterIsSamplerCube(parameter);
}

/* ---- Textures and surfaces ---- */

BACKEND_CALL void *backend_color_surface_get_data(const SceGxmColorSurface *surface) {
	return sceGxmColorSurfaceGetData(surface);
}

BACKEND_CALL SceGxmColorFormat backend_color_surface_get_format(const SceGxmColorSurface *surface) {
	return sceGxmColorSurfaceGetFormat(surface);
}

BACKEND_CALL int backend_color_surface_init(SceGxmColorSurface *surface, SceGxmColorFormat colorFormat, SceGxmColorSurfaceType surfaceType, SceGxmColorSurfaceScaleMode scaleMode, SceGxmOutputRegisterSize outputRegisterSize, unsigned int width, unsigned int height, unsigned int strideInPixels, void *data) {
	return sceGxmColorSurfaceInit(surface, colorFormat, surfaceType, scaleMode, outputRegisterSize, width, height, strideInPixels, data);
}

BACKEND_CALL void backend_color_surface_set_scale_mode(SceGxmColorSurface *surface, SceGxmColorSurfaceScaleMode scaleMode) {
	sceGxmColorSurfaceSetScaleMode(surface, scaleMode);
}

BACKEND_CALL int backend_texture_init_linear(SceGxmTexture *texture, const void *data, SceGxmTextureFormat texFormat, unsigned int width, unsigned int height, unsigned int mipCount) {
	return sceGxmTextureInitLinear(texture, data, texFormat, width, height, mipCount);
}

BACKEND_CALL int backend_texture_init_swizzled(SceGxmTexture *texture, const void *data, SceGxmTextureFormat texFormat, unsigned int width, unsigned int height, unsigned int mipCount) {
	return sceGxmTextureInitSwizzled(texture, data, texFormat, width, height, mipCount);
}

BACKEND_CALL int backend_texture_init_tiled(SceGxmTexture *texture, const void *data, SceGxmTextureFormat texFormat, unsigned int width, unsigned int height, unsigned int mipCount) {
	return sceGxmTextureInitTiled(texture, data, texFormat, width, height, mipCount);
}

BACKEND_CALL int backend_texture_set_data(SceGxmTexture *texture, const void *data) {
	return sceGxmTextureSetData(texture, data);
}

BACKEND_CALL int backend_texture_set_height(SceGxmTexture *texture, unsigned int height) {
	return sceGxmTextureSetHeight(texture, height);
}

BACKEND_CALL int backend_texture_set_width(SceGxmTexture *texture, unsigned int width) {
	return sceGxmTextureSetWidth(texture, width);
}

/* ---- Transfers, which run beside the scenes ---- */

BACKEND_CALL int backend_transfer_copy(uint32_t width, uint32_t height, uint32_t colorKeyValue, uint32_t colorKeyMask, SceGxmTransferColorKeyMode colorKeyMode, SceGxmTransferFormat srcFormat, SceGxmTransferType srcType, const void *srcAddress, uint32_t srcX, uint32_t srcY, int32_t srcStride, SceGxmTransferFormat destFormat, SceGxmTransferType destType, void *destAddress, uint32_t destX, uint32_t destY, int32_t destStride, SceGxmSyncObject *syncObject, uint32_t syncFlags, const SceGxmNotification *notification) {
	return sceGxmTransferCopy(width, height, colorKeyValue, colorKeyMask, colorKeyMode, srcFormat, srcType, srcAddress, srcX, srcY, srcStride, destFormat, destType, destAddress, destX, destY, destStride, syncObject, syncFlags, notification);
}

BACKEND_CALL int backend_transfer_downscale(SceGxmTransferFormat srcFormat, const void *srcAddress, unsigned int srcX, unsigned int srcY, unsigned int srcWidth, unsigned int srcHeight, int srcStride, SceGxmTransferFormat destFormat, void *destAddress, unsigned int destX, unsigned int destY, int destStride, SceGxmSyncObject *syncObject, unsigned int syncFlags, const SceGxmNotification* notification) {
	return sceGxmTransferDownscale(srcFormat, srcAddress, srcX, srcY, srcWidth, srcHeight, srcStride, destFormat, destAddress, destX, destY, destStride, syncObject, syncFlags, notification);
}

/* ---- Memory the GPU may access ---- */

BACKEND_CALL int backend_map_fragment_usse_memory(void *base, SceSize size, unsigned int *offset) {
	return sceGxmMapFragmentUsseMemory(base, size, offset);
}

BACKEND_CALL int backend_map_memory(void *base, SceSize size, SceGxmMemoryAttribFlags attr) {
	return sceGxmMapMemory(base, size, attr);
}

BACKEND_CALL int backend_map_vertex_usse_memory(void *base, SceSize size, unsigned int *offset) {
	return sceGxmMapVertexUsseMemory(base, size, offset);
}

BACKEND_CALL int backend_unmap_fragment_usse_memory(void *base) {
	return sceGxmUnmapFragmentUsseMemory(base);
}

BACKEND_CALL int backend_unmap_memory(void *base) {
	return sceGxmUnmapMemory(base);
}

BACKEND_CALL int backend_unmap_vertex_usse_memory(void *base) {
	return sceGxmUnmapVertexUsseMemory(base);
}

/* ---- Synchronisation ---- */

BACKEND_CALL int backend_destroy_render_target(SceGxmRenderTarget *renderTarget) {
	return sceGxmDestroyRenderTarget(renderTarget);
}

BACKEND_CALL volatile unsigned int *backend_get_notification_region(void) {
	return sceGxmGetNotificationRegion();
}

BACKEND_CALL int backend_notification_wait(const SceGxmNotification *notification) {
	return BACKEND_TIMED(VGL_TIME_WAIT_GPU, sceGxmNotificationWait(notification));
}

/* ---- Diagnostics ---- */

BACKEND_CALL int backend_pop_user_marker(void) {
	return sceGxmPopUserMarker(gxm_context);
}

BACKEND_CALL int backend_push_user_marker(const char *tag) {
	return sceGxmPushUserMarker(gxm_context, tag);
}

BACKEND_CALL unsigned int backend_get_buffer_mem_allocated(void) {
	return sceGxmShaderPatcherGetBufferMemAllocated(gxm_shader_patcher);
}

BACKEND_CALL unsigned int backend_get_fragment_usse_mem_allocated(void) {
	return sceGxmShaderPatcherGetFragmentUsseMemAllocated(gxm_shader_patcher);
}

BACKEND_CALL unsigned int backend_get_host_mem_allocated(void) {
	return sceGxmShaderPatcherGetHostMemAllocated(gxm_shader_patcher);
}

BACKEND_CALL unsigned int backend_get_vertex_usse_mem_allocated(void) {
	return sceGxmShaderPatcherGetVertexUsseMemAllocated(gxm_shader_patcher);
}

/* ---- Frames and waiting, in gxm.c ---- */

void init_gxm(void);
void init_gxm_context(SceGxmContext **ctx, uint8_t ctx_slot);
void scene_reset(void); // Starts a scene for the current framebuffer if none is open
GLboolean is_scene_open(void); // Is there a scene the GPU has not got yet?
void wait_for_gpu(void); // Waits for all scenes that have ended, not for the open one
void wait_for_transfers(void); // Waits for the transfers

#endif
