#include "editor/daemon_client.hpp"

#include <cstring>
#include <simdjson.h>
#include <string_view>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace onora::editor {
namespace {

auto sendCommand(const std::string& socketPath, std::string_view payload, std::string& outResponse) -> bool {
#if defined(__unix__) || defined(__APPLE__)
    if (socketPath.empty() || socketPath.size() >= sizeof(sockaddr_un::sun_path)) {
        return false;
    }
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return false;
    }

    timeval tv{};
    tv.tv_sec = 0;
    tv.tv_usec = 120000;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, socketPath.c_str(), socketPath.size() + 1);

    if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return false;
    }

    if (::send(fd, payload.data(), payload.size(), 0) != static_cast<ssize_t>(payload.size())) {
        ::close(fd);
        return false;
    }

    outResponse.clear();
    char buf[8192];
    for (;;) {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) {
            break;
        }
        outResponse.append(buf, static_cast<size_t>(n));
        if (outResponse.find('\n') != std::string::npos) {
            break;
        }
    }
    ::close(fd);
    return !outResponse.empty();
#else
    (void)socketPath;
    (void)payload;
    (void)outResponse;
    return false;
#endif
}

}

void DaemonClient::setSocketPath(std::string socketPath) {
    socketPath_ = std::move(socketPath);
    timer_ = 0.0F;
    lastSeq_ = 0;
    initialized_ = false;
}

auto DaemonClient::pollForUpdates(const float dt, std::string& outMessage) -> bool {
    if (socketPath_.empty()) {
        return false;
    }
    timer_ += dt;
    if (timer_ < 0.75F) {
        return false;
    }
    timer_ = 0.0F;

    const std::string req = initialized_
                                ? "{\"cmd\":\"events\",\"args\":{\"since\":" + std::to_string(lastSeq_) + "}}\n"
                                : "{\"cmd\":\"events\",\"args\":null}\n";
    std::string response;
    if (!sendCommand(socketPath_, req, response)) {
        status_.connected = false;
        return false;
    }

    simdjson::dom::parser parser;
    simdjson::dom::element doc;
    if (parser.parse(response).get(doc) != simdjson::SUCCESS) {
        return false;
    }
    bool ok = false;
    if (doc["ok"].get(ok) != simdjson::SUCCESS || !ok) {
        return false;
    }
    status_.connected = true;

    std::string statusResp;
    if (sendCommand(socketPath_, "{\"cmd\":\"status\",\"args\":null}\n", statusResp)) {
        simdjson::dom::element sdoc;
        if (parser.parse(statusResp).get(sdoc) == simdjson::SUCCESS) {
            uint64_t depth = 0;
            uint64_t completed = 0;
            std::string_view active;
            if (sdoc["data"]["queue"]["depth"].get(depth) == simdjson::SUCCESS) {
                status_.depth = static_cast<size_t>(depth);
            }
            if (sdoc["data"]["queue"]["completed"].get(completed) == simdjson::SUCCESS) {
                status_.completed = completed;
            }
            if (sdoc["data"]["queue"]["active"].get(active) == simdjson::SUCCESS) {
                status_.activeJob = std::string{active};
            } else {
                status_.activeJob.clear();
            }
        }
    }

    uint64_t latestSeq = lastSeq_;
    if (doc["data"]["latest_seq"].get(latestSeq) == simdjson::SUCCESS) {
        if (!initialized_) {
            initialized_ = true;
            lastSeq_ = latestSeq;
            return false;
        }
    }

    simdjson::dom::array events;
    if (doc["data"]["events"].get(events) != simdjson::SUCCESS) {
        return false;
    }

    bool relevant = false;
    std::string lastKind;
    size_t relevantCount = 0;
    for (const simdjson::dom::element ev : events) {
        uint64_t seq = 0;
        if (ev["seq"].get(seq) == simdjson::SUCCESS && seq > lastSeq_) {
            lastSeq_ = seq;
        }
        std::string_view kind;
        if (ev["kind"].get(kind) == simdjson::SUCCESS &&
            (kind == "asset_updated" || kind == "scan_complete" || kind == "validation_result")) {
            relevant = true;
            lastKind = std::string{kind};
            ++relevantCount;
        }
    }
    if (latestSeq > lastSeq_) {
        lastSeq_ = latestSeq;
    }

    if (relevant) {
        outMessage = relevantCount > 1 ? ("Daemon updated (" + std::to_string(relevantCount) + " events)")
                                       : ("Daemon event: " + lastKind);
        return true;
    }
    return false;
}

auto DaemonClient::fetchAssets(std::vector<RegistryAsset>& outAssets) -> bool {
    if (socketPath_.empty()) {
        return false;
    }
    std::string response;
    if (!sendCommand(socketPath_, "{\"cmd\":\"list\",\"args\":null}\n", response)) {
        return false;
    }
    simdjson::dom::parser parser;
    simdjson::dom::element doc;
    if (parser.parse(response).get(doc) != simdjson::SUCCESS) {
        return false;
    }
    bool ok = false;
    if (doc["ok"].get(ok) != simdjson::SUCCESS || !ok) {
        return false;
    }
    simdjson::dom::array items;
    if (doc["data"].get(items) != simdjson::SUCCESS) {
        return false;
    }
    outAssets.clear();
    for (const simdjson::dom::element item : items) {
        RegistryAsset asset;
        std::string_view sv;
        if (item["guid"].get(sv) == simdjson::SUCCESS) asset.guid = std::string{sv};
        if (item["name"].get(sv) == simdjson::SUCCESS) asset.name = std::string{sv};
        if (item["path"].get(sv) == simdjson::SUCCESS) asset.path = std::string{sv};
        if (item["asset_type"].get(sv) == simdjson::SUCCESS) asset.assetType = std::string{sv};
        if (item["collection"].get(sv) == simdjson::SUCCESS) asset.collection = std::string{sv};
        if (item["status"].get(sv) == simdjson::SUCCESS) asset.status = std::string{sv};

        simdjson::dom::array tags;
        if (item["tags"].get(tags) == simdjson::SUCCESS) {
            for (const simdjson::dom::element tagEl : tags) {
                if (tagEl.get(sv) == simdjson::SUCCESS) {
                    if (!asset.tags.empty()) asset.tags += ", ";
                    asset.tags += sv;
                }
            }
        }
        simdjson::dom::array diags;
        if (item["diagnostics"].get(diags) == simdjson::SUCCESS) {
            for (const simdjson::dom::element d : diags) {
                std::string_view msg;
                if (d["message"].get(msg) == simdjson::SUCCESS) {
                    if (!asset.diagnosticsSummary.empty()) asset.diagnosticsSummary += "\n";
                    asset.diagnosticsSummary += msg;
                }
            }
        }
        simdjson::dom::array deps;
        if (item["dependencies"].get(deps) == simdjson::SUCCESS) {
            asset.dependencyCount = deps.size();
        }
        simdjson::dom::array usedBy;
        if (item["used_by"].get(usedBy) == simdjson::SUCCESS) {
            asset.usedByCount = usedBy.size();
            for (const simdjson::dom::element u : usedBy) {
                if (u.get(sv) == simdjson::SUCCESS) {
                    if (!asset.usedBySummary.empty()) asset.usedBySummary += ", ";
                    asset.usedBySummary += sv;
                }
            }
        }
        if (item["thumbnail_path"].get(sv) == simdjson::SUCCESS) {
            asset.thumbnailPath = std::string{sv};
        }
        outAssets.push_back(std::move(asset));
    }
    return true;
}

auto DaemonClient::triggerBakeThumbs(const bool force) -> bool {
    if (socketPath_.empty()) {
        return false;
    }
    const std::string req =
        std::string{"{\"cmd\":\"bake_thumbs\",\"args\":{\"force\":"} + (force ? "true" : "false") + "}}\n";
    std::string response;
    return sendCommand(socketPath_, req, response);
}

auto DaemonClient::triggerCook() -> bool {
    if (socketPath_.empty()) {
        return false;
    }
    std::string response;
    return sendCommand(socketPath_, "{\"cmd\":\"cook\",\"args\":null}\n", response);
}

auto DaemonClient::triggerCookAsset(const std::string& target) -> bool {
    if (socketPath_.empty()) {
        return false;
    }
    const std::string req = "{\"cmd\":\"cook_asset\",\"args\":{\"target\":\"" + target + "\"}}\n";
    std::string response;
    return sendCommand(socketPath_, req, response);
}

auto DaemonClient::sortAsset(const std::string& target, const std::string& collection) -> bool {
    if (socketPath_.empty()) {
        return false;
    }
    const std::string req = "{\"cmd\":\"sort\",\"args\":{\"target\":\"" + target + "\",\"collection\":\"" + collection +
                            "\",\"tags\":[]}}\n";
    std::string response;
    if (!sendCommand(socketPath_, req, response)) {
        return false;
    }
    simdjson::dom::parser parser;
    simdjson::dom::element doc;
    bool ok = false;
    return parser.parse(response).get(doc) == simdjson::SUCCESS && doc["ok"].get(ok) == simdjson::SUCCESS && ok;
}

auto DaemonClient::moveAsset(const std::string& src, const std::string& dst) -> bool {
    if (socketPath_.empty()) {
        return false;
    }
    const std::string req = "{\"cmd\":\"move\",\"args\":{\"src\":\"" + src + "\",\"dst\":\"" + dst + "\"}}\n";
    std::string response;
    if (!sendCommand(socketPath_, req, response)) {
        return false;
    }
    simdjson::dom::parser parser;
    simdjson::dom::element doc;
    bool ok = false;
    return parser.parse(response).get(doc) == simdjson::SUCCESS && doc["ok"].get(ok) == simdjson::SUCCESS && ok;
}

}
