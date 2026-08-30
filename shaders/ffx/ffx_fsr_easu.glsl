#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require
#define FSR1_BIND_SRV_INPUT_COLOR 0
#define FSR1_BIND_UAV_INTERNAL_UPSCALED_COLOR 2000
#define FSR1_BIND_UAV_UPSCALED_OUTPUT 2001
#define FSR1_BIND_CB_FSR1 3000
#define rgba16 rgba16f
#define rgba32f rgba16f
#include "fsr1/ffx_fsr1_callbacks_glsl.h"
#include "fsr1/ffx_fsr1_easu.h"
#ifndef FFX_FSR1_THREAD_GROUP_WIDTH
#define FFX_FSR1_THREAD_GROUP_WIDTH 64
#endif
#ifndef FFX_FSR1_THREAD_GROUP_HEIGHT
#define FFX_FSR1_THREAD_GROUP_HEIGHT 1
#endif
#ifndef FFX_FSR1_THREAD_GROUP_DEPTH
#define FFX_FSR1_THREAD_GROUP_DEPTH 1
#endif
#ifndef FFX_FSR1_NUM_THREADS
#define FFX_FSR1_NUM_THREADS layout (local_size_x = FFX_FSR1_THREAD_GROUP_WIDTH, local_size_y = FFX_FSR1_THREAD_GROUP_HEIGHT, local_size_z = FFX_FSR1_THREAD_GROUP_DEPTH) in;
#endif
FFX_FSR1_NUM_THREADS
void main() {
    EASU(gl_LocalInvocationID.xyz, gl_WorkGroupID.xyz, gl_GlobalInvocationID.xyz);
}
