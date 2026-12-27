#pragma once

#include <algorithm>
#include <cstdint>
#include <string_view>
#include "../config/GameWindowLimits.h"

namespace drakengard {

using config::validGameWindowSize;

enum class AspectMode { Widescreen16x9, Original4x3 };
inline AspectMode startupAspect{AspectMode::Widescreen16x9};
inline int startupRenderScale{1};

inline bool configureStartupGpuScale(int scale) {
    if (!config::validGpuScale(scale)) return false;
    startupRenderScale = scale;
    return true;
}

inline bool configureStartupAspect(std::string_view aspect) {
    if (!config::validAspect(aspect)) return false;
    startupAspect = aspect == "4:3" ? AspectMode::Original4x3 : AspectMode::Widescreen16x9;
    return true;
}

inline float aspectRatio(AspectMode aspect = startupAspect) {
    return aspect == AspectMode::Original4x3 ? 4.0f / 3.0f : 16.0f / 9.0f;
}

inline bool wideAspectEnabled() { return startupAspect == AspectMode::Widescreen16x9; }

struct RenderSize {
    int width{};
    int height{};
};

struct RenderRect {
    float x{}, y{}, width{}, height{};
};

inline RenderRect fitGamePictureRect(float width, float height, AspectMode aspect = startupAspect);

inline RenderSize finalClientSize(int requestedWidth, int requestedHeight, int monitorWidth, int monitorHeight,
                                  AspectMode aspect = startupAspect) {
    if (monitorWidth <= 0 || monitorHeight <= 0) return {};
    if (!validGameWindowSize(requestedWidth, requestedHeight) ||
        (requestedWidth == 0 && requestedHeight == 0)) {
        const auto picture = fitGamePictureRect(std::min(1280.0f, monitorWidth * 0.85f),
                                                monitorHeight * 0.85f, aspect);
        return {std::max(1, static_cast<int>(picture.width)),
                std::max(1, static_cast<int>(picture.height))};
    }
    if (requestedWidth <= monitorWidth && requestedHeight <= monitorHeight)
        return {requestedWidth, requestedHeight};
    if (static_cast<int64_t>(requestedWidth) * monitorHeight >=
        static_cast<int64_t>(requestedHeight) * monitorWidth)
        return {monitorWidth, std::max(1, static_cast<int>(
            static_cast<int64_t>(requestedHeight) * monitorWidth / requestedWidth))};
    return {std::max(1, static_cast<int>(
                static_cast<int64_t>(requestedWidth) * monitorHeight / requestedHeight)),
            monitorHeight};
}

inline RenderRect fitGamePictureRect(float width, float height, AspectMode aspect) {
    if (width <= 0 || height <= 0) return {};
    const float ratio = aspectRatio(aspect);
    const float pictureWidth = std::min(width, height * ratio);
    const float pictureHeight = pictureWidth / ratio;
    return {(width - pictureWidth) * 0.5f, (height - pictureHeight) * 0.5f,
            pictureWidth, pictureHeight};
}

inline RenderSize startupGameWindowSize{};

} // namespace drakengard
