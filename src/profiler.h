#pragma once

#include <chrono>
#include <cstdint>

#include <algorithm>
#include <print>
#include <string>
#include <vector>

struct StageTiming {
    std::string name;
    double totalMs = 0.0;
    double minMs = 1e9;
    double maxMs = 0.0;
    uint64_t count = 0;

    void record(double ms) {
        if (ms <= 0.0) {
            return;
        }
        totalMs += ms;
        minMs = std::min(minMs, ms);
        maxMs = std::max(maxMs, ms);
        count++;
    }

    [[nodiscard]] double average() const {
        return count > 0 ? (totalMs / static_cast<double>(count)) : 0.0;
    }
};

struct CpuScopeTimer {
    StageTiming& target;
    std::chrono::steady_clock::time_point startTime;

    explicit CpuScopeTimer(StageTiming& t) : target(t), startTime(std::chrono::steady_clock::now()) {}

    ~CpuScopeTimer() {
        auto endTime = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(endTime - startTime).count();
        target.record(ms);
    }
};

class FrameProfiler {
   public:
    static constexpr uint32_t GPU_QUERY_COUNT = 12;

    enum GpuStageIndex : std::uint8_t {
        GPU_STAGE_TOTAL = 0,
        GPU_STAGE_SHADOW = 1,
        GPU_STAGE_PREPASS = 2,
        GPU_STAGE_LIGHT_CULL = 3,
        GPU_STAGE_FORWARD = 4,
        GPU_STAGE_POST_PROCESS = 5,
        GPU_STAGE_COUNT = 6
    };

    StageTiming cpuFenceWait{.name = "GPU Sync / Fence Wait"};
    StageTiming cpuInputPoll{.name = "Window Events & Input"};
    StageTiming cpuCameraUpdate{.name = "Camera Update"};
    StageTiming cpuCulling{.name = "Frustum Culling"};
    StageTiming cpuBufferUpload{.name = "UBO / SSBO Upload"};
    StageTiming cpuShadowRecord{.name = "Shadow Pass Record"};
    StageTiming cpuPrepassRecord{.name = "Depth Prepass Record"};
    StageTiming cpuLightCullRecord{.name = "Light Cull Record"};
    StageTiming cpuForwardRecord{.name = "Forward Pass Record"};
    StageTiming cpuPostProcessRecord{.name = "Post-Process Record"};
    StageTiming cpuImguiRecord{.name = "ImGui Record"};
    StageTiming cpuQueueSubmit{.name = "Queue Submit"};
    StageTiming cpuPresent{.name = "Swapchain Present"};
    StageTiming cpuTotalFrame{.name = "Total CPU Frame Time"};

    StageTiming gpuShadowPass{.name = "GPU Shadow Map Pass"};
    StageTiming gpuDepthPrepass{.name = "GPU Depth Prepass"};
    StageTiming gpuLightCull{.name = "GPU Light Culling"};
    StageTiming gpuForwardPass{.name = "GPU Main Forward Shading"};
    StageTiming gpuPostProcess{.name = "GPU Post-Processing"};
    StageTiming gpuTotalFrame{.name = "GPU Total Execution"};

    uint64_t totalFrames = 0;
    std::chrono::steady_clock::time_point sessionStartTime;

    FrameProfiler() = default;

    auto recordGpuStage(uint32_t stageIdx, double ms) -> void {
        if (ms <= 0.0) {
            return;
        }
        switch (stageIdx) {
            case GPU_STAGE_TOTAL:
                gpuTotalFrame.record(ms);
                break;
            case GPU_STAGE_SHADOW:
                gpuShadowPass.record(ms);
                break;
            case GPU_STAGE_PREPASS:
                gpuDepthPrepass.record(ms);
                break;
            case GPU_STAGE_LIGHT_CULL:
                gpuLightCull.record(ms);
                break;
            case GPU_STAGE_FORWARD:
                gpuForwardPass.record(ms);
                break;
            case GPU_STAGE_POST_PROCESS:
                gpuPostProcess.record(ms);
                break;
            default:
                break;
        }
    }

    auto printSummaryReport() const -> void {
        auto now = std::chrono::steady_clock::now();
        double sessionSec = std::chrono::duration<double>(now - sessionStartTime).count();
        double avgFps = sessionSec > 0.0 ? (static_cast<double>(totalFrames) / sessionSec) : 0.0;

        std::println("");
        std::println("--------------------------------------------------------------------------------");
        std::println("                             PROFILING REPORT");
        std::println("--------------------------------------------------------------------------------");
        std::println("total frames profiled : {}", totalFrames);
        std::println("session duration      : {:.2f} s", sessionSec);
        std::println("average framerate     : {:.1f} FPS", avgFps);
        std::println("");

        double avgCpuTotal = cpuTotalFrame.average();
        double avgGpuTotal = gpuTotalFrame.average();

        std::println("--- CPU STAGES PER FRAME -------------------------------------------------------");
        std::println("{:<32} {:>10} {:>10} {:>10} {:>10}", "Stage Name", "Avg (ms)", "Min (ms)", "Max (ms)", "Frame %");
        std::println("--------------------------------------------------------------------------------");

        auto printCpuRow = [&](const StageTiming& st, bool indent = false) -> void {
            if (st.count == 0) {
                return;
            }
            double avg = st.average();
            double pct = avgCpuTotal > 0.0 ? (avg / avgCpuTotal * 100.0) : 0.0;
            std::string label = indent ? ("  " + st.name) : st.name;
            std::println("{:<32} {:>10.3f} {:>10.3f} {:>10.3f} {:>9.1f}%", label, avg, st.minMs, st.maxMs, pct);
        };

        printCpuRow(cpuFenceWait);
        printCpuRow(cpuInputPoll);
        printCpuRow(cpuCameraUpdate);
        printCpuRow(cpuCulling);
        printCpuRow(cpuBufferUpload);
        printCpuRow(cpuShadowRecord, true);
        printCpuRow(cpuPrepassRecord, true);
        printCpuRow(cpuLightCullRecord, true);
        printCpuRow(cpuForwardRecord, true);
        printCpuRow(cpuPostProcessRecord, true);
        printCpuRow(cpuImguiRecord, true);
        printCpuRow(cpuQueueSubmit);
        printCpuRow(cpuPresent);
        std::println("--------------------------------------------------------------------------------");
        printCpuRow(cpuTotalFrame);
        std::println("");

        std::println("--- GPU STAGES PER FRAME -------------------------------------------------------");
        std::println("{:<32} {:>10} {:>10} {:>10} {:>10}", "Stage Name", "Avg (ms)", "Min (ms)", "Max (ms)", "GPU %");
        std::println("--------------------------------------------------------------------------------");

        auto printGpuRow = [&](const StageTiming& st) -> void {
            if (st.count == 0) {
                return;
            }
            double avg = st.average();
            double pct = avgGpuTotal > 0.0 ? (avg / avgGpuTotal * 100.0) : 0.0;
            std::println("{:<32} {:>10.3f} {:>10.3f} {:>10.3f} {:>9.1f}%", st.name, avg, st.minMs, st.maxMs, pct);
        };

        printGpuRow(gpuShadowPass);
        printGpuRow(gpuDepthPrepass);
        printGpuRow(gpuLightCull);
        printGpuRow(gpuForwardPass);
        printGpuRow(gpuPostProcess);
        std::println("--------------------------------------------------------------------------------");
        printGpuRow(gpuTotalFrame);
        std::println("");

        std::println("--- BOTTLENECK ANALYSIS ---------------------------------------------------------");
        double activeCpu = cpuInputPoll.average() + cpuCameraUpdate.average() + cpuCulling.average() +
                           cpuBufferUpload.average() + cpuShadowRecord.average() + cpuPrepassRecord.average() +
                           cpuLightCullRecord.average() + cpuForwardRecord.average() + cpuPostProcessRecord.average() +
                           cpuImguiRecord.average() + cpuQueueSubmit.average();

        if (avgGpuTotal > 0.0) {
            if (avgGpuTotal > activeCpu) {
                std::println(
                    "Primary Bottleneck : GPU-BOUND (GPU execution {:.2f} ms > Active CPU recording {:.2f} ms)",
                    avgGpuTotal, activeCpu);
            } else {
                std::println(
                    "Primary Bottleneck : CPU-BOUND (Active CPU recording {:.2f} ms > GPU execution {:.2f} ms)",
                    activeCpu, avgGpuTotal);
            }
        } else if (cpuFenceWait.count > 0 && cpuFenceWait.average() > activeCpu) {
            std::println(
                "Primary Bottleneck : GPU-BOUND (CPU blocked {:.2f} ms waiting on GPU fence > Active CPU {:.2f} ms)",
                cpuFenceWait.average(), activeCpu);
        } else {
            std::println("Primary Bottleneck : CPU-BOUND (Active CPU recording {:.2f} ms)", activeCpu);
        }

        if (gpuForwardPass.count > 0 && avgGpuTotal > 0.0) {
            std::println("Heaviest GPU Stage : {} ({:.1f}% of GPU time)", gpuForwardPass.name,
                         (gpuForwardPass.average() / avgGpuTotal) * 100.0);
        }
        std::println("Top CPU Stages     : Forward Pass ({:.2f} ms), Depth Prepass ({:.2f} ms)",
                     cpuForwardRecord.average(), cpuPrepassRecord.average());
        std::println("--------------------------------------------------------------------------------");
        std::println("");
    }
};
