#include "render_settings.h"

#include <cstdlib>

namespace {
void check(bool value) { if (!value) std::abort(); }
}

int main() {
    using namespace drakengard;
    check(validGameWindowSize(0, 0));
    check(validGameWindowSize(1, 16384));
    check(!validGameWindowSize(0, 1));
    check(!validGameWindowSize(-1, 720));
    check(!validGameWindowSize(16385, 720));
    check(finalClientSize(0, 0, 1920, 1080).width == 1280);
    check(finalClientSize(0, 0, 1920, 1080).height == 720);
    const auto small = finalClientSize(0, 0, 800, 600);
    check(small.width == 680 && small.height == 382);
    check(finalClientSize(0, 0, 1366, 768).width == 1160);
    check(finalClientSize(0, 0, 1366, 768).height == 652);
    const auto autoPicture = fitGamePictureRect(1161.1f, 652.8f);
    check(static_cast<int>((1366 - autoPicture.width) * 0.5f) == 102);
    check(static_cast<int>((768 - autoPicture.height) * 0.5f) == 57);
    const auto explicitSize = finalClientSize(1280, 720, 1920, 1080);
    check(explicitSize.width == 1280 && explicitSize.height == 720);
    const auto clamped = finalClientSize(1920, 1080, 1366, 768);
    check(clamped.width == 1365 && clamped.height == 768);
    const auto widthLimited = finalClientSize(2148, 1000, 1920, 1080);
    check(widthLimited.width == 1920 && widthLimited.height == 893);
    const auto centered = fitGamePictureRect(1280, 800);
    check(centered.x == 0 && centered.y == 40 && centered.width == 1280 && centered.height == 720);
    check(fitGamePictureRect(0, 10).width == 0);
    check(fitGamePictureRect(10, 0).height == 0);
    check(configureStartupAspect("4:3") && !wideAspectEnabled());
    const auto letterbox43 = fitGamePictureRect(1280, 720);
    check(letterbox43.x == 160 && letterbox43.y == 0 &&
          letterbox43.width == 960 && letterbox43.height == 720);
    const auto wideIn4x3 = fitGamePictureRect(1024, 768, AspectMode::Widescreen16x9);
    check(wideIn4x3.x == 0 && wideIn4x3.y == 96 &&
          wideIn4x3.width == 1024 && wideIn4x3.height == 576);
    const auto auto43 = finalClientSize(0, 0, 1920, 1080);
    check(auto43.width == 1224 && auto43.height == 918);
    const auto odd43 = fitGamePictureRect(11, 7);
    check(odd43.width > 9.3f && odd43.width < 9.4f &&
          odd43.height > 6.99f && odd43.height < 7.01f);
    check(configureStartupAspect("16:9") && wideAspectEnabled());
    check(!configureStartupAspect("16:10") && wideAspectEnabled());
}
