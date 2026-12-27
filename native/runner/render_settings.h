#pragma once

#include <algorithm>
#include <cstdint>
#include "../config/GameWindowLimits.h"

namespace drakengard {

using config::validGameWindowSize;

struct RenderSize {
    int width{};
    int height{};
};

struct RenderRect {
    float x{}, y{}, width{}, height{};
};

inline RenderRect fitGamePictureRect(float width, float height);

inline RenderSize finalClientSize(int requestedWidth, int requestedHeight, int monitorWidth, int monitorHeight) {
    if (monitorWidth <= 0 || monitorHeight <= 0) return {};
    if (!validGameWindowSize(requestedWidth, requestedHeight) ||
        (requestedWidth == 0 && requestedHeight == 0)) {
        const auto picture = fitGamePictureRect(std::min(1280.0f, monitorWidth * 0.85f),
                                                monitorHeight * 0.85f);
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

inline RenderRect fitGamePictureRect(float width, float height) {
    if (width <= 0 || height <= 0) return {};
    constexpr float aspect = 16.0f / 9.0f;
    const float pictureWidth = std::min(width, height * aspect);
    const float pictureHeight = pictureWidth / aspect;
    return {(width - pictureWidth) * 0.5f, (height - pictureHeight) * 0.5f,
            pictureWidth, pictureHeight};
}

inline RenderSize startupGameWindowSize{};

} // namespace drakengard
