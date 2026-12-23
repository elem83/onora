#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace onora::editor {

struct RegistryAsset {
    std::string guid;
    std::string name;
    std::string path;
    std::string assetType;
    std::string collection;
    std::string tags;
    std::string status;
    std::string diagnosticsSummary;
    std::string usedBySummary;
    std::string thumbnailPath;
    size_t dependencyCount = 0;
    size_t usedByCount = 0;
};

struct DaemonQueueStatus {
    bool connected = false;
    size_t depth = 0;
    uint64_t completed = 0;
    std::string activeJob;
};

class DaemonClient {
   public:
    void setSocketPath(std::string socketPath);
    [[nodiscard]] auto hasSocket() const -> bool { return !socketPath_.empty(); }
    [[nodiscard]] auto queueStatus() const -> const DaemonQueueStatus& { return status_; }
    auto pollForUpdates(float dt, std::string& outMessage) -> bool;
    auto fetchAssets(std::vector<RegistryAsset>& outAssets) -> bool;
    auto triggerBakeThumbs(bool force = false) -> bool;
    auto triggerCook() -> bool;
    auto triggerCookAsset(const std::string& target) -> bool;
    auto sortAsset(const std::string& target, const std::string& collection) -> bool;
    auto moveAsset(const std::string& src, const std::string& dst) -> bool;

   private:
    std::string socketPath_;
    float timer_ = 0.0F;
    uint64_t lastSeq_ = 0;
    bool initialized_ = false;
    DaemonQueueStatus status_{};
};

}
