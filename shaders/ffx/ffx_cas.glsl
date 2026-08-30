#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require
#define CAS_BIND_SRV_INPUT_COLOR 0
#define CAS_BIND_UAV_OUTPUT_COLOR 2000
#define CAS_BIND_CB_CAS 3000
#define rgba16 rgba16f
#include "cas/ffx_cas_callbacks_glsl.h"
#include "cas/ffx_cas_sharpen.h"
#ifndef FFX_CAS_THREAD_GROUP_WIDTH
#define FFX_CAS_THREAD_GROUP_WIDTH 64
#endif
#ifndef FFX_CAS_THREAD_GROUP_HEIGHT
#define FFX_CAS_THREAD_GROUP_HEIGHT 1
#endif
#ifndef FFX_CAS_THREAD_GROUP_DEPTH
#define FFX_CAS_THREAD_GROUP_DEPTH 1
#endif
#ifndef FFX_CAS_NUM_THREADS
#define FFX_CAS_NUM_THREADS layout (local_size_x = FFX_CAS_THREAD_GROUP_WIDTH, local_size_y = FFX_CAS_THREAD_GROUP_HEIGHT, local_size_z = FFX_CAS_THREAD_GROUP_DEPTH) in;
#endif
FFX_CAS_NUM_THREADS
void main() {
    Sharpen(gl_LocalInvocationID.xyz, gl_WorkGroupID.xyz, gl_GlobalInvocationID.xyz);
}
