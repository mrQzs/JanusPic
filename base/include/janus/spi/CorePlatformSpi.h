#pragma once

#include "SpiTypes.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace janus::spi {

struct MonitorQuery {
    std::string_view screenId;
    uint64_t         nativeDisplayHandle = 0;
    std::string_view platformToken;
};

struct MonitorIccResult {
    std::string          screenId;
    std::string          profilePath;
    std::string          description;
    std::vector<uint8_t> iccBytes;
    bool                 customIcc = false;
};

class IMonitorColorProfileProvider {
public:
    virtual ~IMonitorColorProfileProvider() = default;
    virtual MonitorIccResult queryProfile(std::string_view screenId) const = 0;
    virtual MonitorIccResult queryProfileForScreen(const MonitorQuery& q) const {
        return queryProfile(q.screenId);
    }
};

struct VideoProbeResult {
    PixelBuffer frame;
    int64_t     durationMs = -1;
    int32_t     width = 0;
    int32_t     height = 0;
    int32_t     orientationDeg = 0;
    double      frameRate = 0.0;
    int64_t     bitrateBps = 0;
    int32_t     errorCode = 0;
    bool        metadataValid = false;
    bool        staExhausted = false;
};

class ISystemThumbnailProvider {
public:
    virtual ~ISystemThumbnailProvider() = default;
    virtual PixelBuffer extractThumbnail(std::string_view filePath, int targetEdgePx) = 0;
};

class IVideoThumbnailProvider {
public:
    virtual ~IVideoThumbnailProvider() = default;
    virtual VideoProbeResult probeVideo(std::string_view filePath, int targetEdgePx) = 0;
};

class ICharsetDecoder {
public:
    virtual ~ICharsetDecoder() = default;
    virtual std::optional<std::string> decodeToUtf8(std::span<const uint8_t> rawBytes,
                                                    std::string_view         encodingHint) const = 0;
};

class IPathCasePolicy {
public:
    virtual ~IPathCasePolicy() = default;
    virtual bool        isCaseSensitiveAt(std::string_view path) const = 0;
    virtual std::string normalizeCompareKey(std::string_view path) const = 0;
};

class IPlatformImageDecoder {
public:
    virtual ~IPlatformImageDecoder() = default;
    virtual std::string              backendName() const = 0;
    virtual std::vector<std::string> supportedExtensions() const = 0;
    virtual bool                     canHandle(std::span<const uint8_t> magic,
                                               std::string_view         filePath) const = 0;
    virtual bool                     probeSize(std::string_view filePath,
                                               uint32_t& outW, uint32_t& outH) const = 0;
    virtual PixelBuffer              decode(std::string_view filePath,
                                            uint32_t maxW, uint32_t maxH) const = 0;
};

} // namespace janus::spi
