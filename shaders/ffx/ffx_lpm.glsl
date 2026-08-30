#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require
#define LPM_BIND_SRV_INPUT_COLOR 0
#define LPM_BIND_UAV_OUTPUT_COLOR 2000
#define LPM_BIND_CB_LPM 3000
#define rgba16 rgba16f
#define rgba32f rgba16f
#include "lpm/ffx_lpm_callbacks_glsl.h"
#include "lpm/ffx_lpm_filter.h"
#ifndef FFX_LPM_THREAD_GROUP_WIDTH
#define FFX_LPM_THREAD_GROUP_WIDTH 64
#endif
#ifndef FFX_LPM_THREAD_GROUP_HEIGHT
#define FFX_LPM_THREAD_GROUP_HEIGHT 1
#endif
#ifndef FFX_LPM_THREAD_GROUP_DEPTH
#define FFX_LPM_THREAD_GROUP_DEPTH 1
#endif
#ifndef FFX_LPM_NUM_THREADS
#define FFX_LPM_NUM_THREADS layout (local_size_x = FFX_LPM_THREAD_GROUP_WIDTH, local_size_y = FFX_LPM_THREAD_GROUP_HEIGHT, local_size_z = FFX_LPM_THREAD_GROUP_DEPTH) in;
#endif
FFX_LPM_NUM_THREADS
void main() {
    LPMFilter(gl_LocalInvocationID.xyz, gl_WorkGroupID.xyz, gl_GlobalInvocationID.xyz);
}
