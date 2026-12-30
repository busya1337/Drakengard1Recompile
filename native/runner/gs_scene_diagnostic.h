#pragma once

#include <algorithm>
#include <cstdint>

namespace drakengard::gs_scene {

inline constexpr uint32_t noRecord = 0xffffffffu;

struct Counts {
    uint64_t trianglesIn{}, trianglesAccepted{}, trianglesScissorDropped{};
    uint64_t texturedTrianglesIn{}, texturedTrianglesAccepted{};
    uint64_t spritesIn{}, spritesAccepted{}, spritesScissorDropped{};
    uint64_t alphaBlend{}, alphaTest{}, depthTestEnabled{}, depthMasked{};
    uint64_t depthTest[4]{}, fogOn{}, fogOff{};
};

struct TriangleGroup {
    uint32_t textureBase{}, test{}, depthPsm{}, depthTest{}, depthMasked{};
    uint32_t minX{}, minY{}, maxX{}, maxY{};
    uint64_t count{};
    bool used{};
};

struct Target {
    uint32_t fbp{};
    bool used{}, textureBaseOverflow{}, groupOverflow{};
    Counts counts;
    uint32_t textureBases[32]{};
    uint32_t textureBaseCount{};
    TriangleGroup groups[32]{};
};

struct Interval {
    Counts counts;
    Target targets[8]{};
    bool targetOverflow{};
};

class Diagnostic {
    struct Pending {
        Interval interval;
        bool used{};
    };
    Interval current_{};
    Pending pending_[8]{};
    uint64_t completed_{};
    const void* backing_{};

    static void count(Counts& c, bool triangle, bool sprite, bool textured,
                      bool alphaBlend, bool alphaTest, uint32_t depthTest,
                      bool depthEnabled, bool depthMasked, bool fog, bool clipped) {
        if (triangle) {
            ++c.trianglesIn;
            if (clipped) ++c.trianglesScissorDropped;
            else ++c.trianglesAccepted;
            if (textured) {
                ++c.texturedTrianglesIn;
                if (!clipped) ++c.texturedTrianglesAccepted;
            }
            if (alphaBlend) ++c.alphaBlend;
            if (alphaTest) ++c.alphaTest;
            if (depthEnabled) ++c.depthTestEnabled;
            if (depthTest < 4) ++c.depthTest[depthTest];
            if (depthMasked) ++c.depthMasked;
            if (fog) ++c.fogOn;
            else ++c.fogOff;
        }
        if (sprite) {
            ++c.spritesIn;
            if (clipped) ++c.spritesScissorDropped;
            else ++c.spritesAccepted;
        }
    }

    Target* target(uint32_t fbp) {
        Target* empty = nullptr;
        for (auto& t : current_.targets) {
            if (t.used && t.fbp == fbp) return &t;
            if (!t.used && !empty) empty = &t;
        }
        if (!empty) {
            current_.targetOverflow = true;
            return nullptr;
        }
        empty->used = true;
        empty->fbp = fbp;
        return empty;
    }

    static void noteTextureBase(Target& t, uint32_t base) {
        for (uint32_t i = 0; i < t.textureBaseCount; ++i)
            if (t.textureBases[i] == base) return;
        if (t.textureBaseCount == 32) {
            t.textureBaseOverflow = true;
            return;
        }
        t.textureBases[t.textureBaseCount++] = base;
    }

    static void acceptedGroup(Target& t, uint32_t base, uint32_t test,
                              uint32_t depthPsm, uint32_t depthTest,
                              bool depthMasked, uint32_t x0, uint32_t y0,
                              uint32_t x1, uint32_t y1) {
        const uint32_t masked = depthMasked ? 1u : 0u;
        for (auto& g : t.groups) {
            if (g.used && g.textureBase == base && g.test == test &&
                g.depthPsm == depthPsm && g.depthTest == depthTest &&
                g.depthMasked == masked) {
                ++g.count;
                g.minX = std::min(g.minX, x0);
                g.minY = std::min(g.minY, y0);
                g.maxX = std::max(g.maxX, x1);
                g.maxY = std::max(g.maxY, y1);
                return;
            }
        }
        for (auto& g : t.groups) {
            if (!g.used) {
                g = {base, test, depthPsm, depthTest, masked, x0, y0, x1, y1, 1, true};
                return;
            }
        }
        t.groupOverflow = true;
    }

public:
    struct Completion {
        const Interval* interval{};
        uint64_t number{};
        bool report{};
    };

    void reset() {
        current_ = {};
        for (auto& pending : pending_) pending.used = false;
        completed_ = 0;
        backing_ = nullptr;
    }

    void observeBacking(const void* backing) {
        if (backing_ && backing_ != backing) reset();
        backing_ = backing;
    }

    void draw(uint32_t fbp, bool triangle, bool sprite, bool textured,
              bool alphaBlend, bool alphaTest, uint32_t depthTest,
              bool depthEnabled, bool depthMasked, bool fog, uint32_t textureBase,
              uint32_t test, uint32_t depthPsm, bool clipped,
              uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
        count(current_.counts, triangle, sprite, textured, alphaBlend, alphaTest,
              depthTest, depthEnabled, depthMasked, fog, clipped);
        Target* t = target(fbp);
        if (!t) return;
        count(t->counts, triangle, sprite, textured, alphaBlend, alphaTest,
              depthTest, depthEnabled, depthMasked, fog, clipped);
        if (!triangle || !textured) return;
        noteTextureBase(*t, textureBase);
        if (!clipped)
            acceptedGroup(*t, textureBase, test, depthPsm, depthTest, depthMasked,
                          x0, y0, x1, y1);
    }

    uint32_t freeze() {
        uint32_t slot = noRecord;
        for (uint32_t i = 0; i < 8; ++i) {
            if (!pending_[i].used) {
                slot = i;
                pending_[i].used = true;
                pending_[i].interval = current_;
                break;
            }
        }
        current_ = {};
        return slot;
    }

    Completion complete(uint32_t slot) {
        const uint64_t number = ++completed_;
        const bool report = number == 1 || number % 50 == 0;
        if (slot >= 8 || !pending_[slot].used) return {nullptr, number, report};
        const Interval* result = &pending_[slot].interval;
        pending_[slot].used = false;
        return {result, number, report};
    }
};

inline const Target* findTarget(const Interval& interval, uint32_t fbp) {
    for (const auto& target : interval.targets)
        if (target.used && target.fbp == fbp) return &target;
    return nullptr;
}

} // namespace drakengard::gs_scene
