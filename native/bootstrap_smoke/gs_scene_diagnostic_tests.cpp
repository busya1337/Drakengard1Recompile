#include "../runner/gs_scene_diagnostic.h"

#include <cstdlib>

namespace {

void check(bool value) {
    if (!value) std::abort();
}

void intervalCountsAndReset() {
    using namespace drakengard::gs_scene;
    Diagnostic diagnostic;
    int backing{};
    diagnostic.observeBacking(&backing);
    diagnostic.draw(80, true, false, true, true, true, 2, true, false, true,
                    100, 0x1234, 49, false, 10, 20, 40, 60);
    diagnostic.draw(90, true, false, true, false, false, 1, false, true, false,
                    200, 0x5678, 58, true, 0, 0, 0, 0);
    diagnostic.draw(80, false, true, false, false, false, 0, false, false, false,
                    0, 0, 48, false, 0, 0, 10, 10);

    auto first = diagnostic.complete(diagnostic.freeze());
    check(first.report && first.interval);
    const auto& all = first.interval->counts;
    const auto* source = findTarget(*first.interval, 80);
    const auto* other = findTarget(*first.interval, 90);
    check(all.trianglesIn == 2 && all.trianglesAccepted == 1 &&
          all.trianglesScissorDropped == 1);
    check(all.texturedTrianglesIn == 2 && all.texturedTrianglesAccepted == 1);
    check(source && source->counts.trianglesIn == 1 &&
          source->counts.trianglesAccepted == 1 && source->counts.spritesAccepted == 1 &&
          source->counts.depthTestEnabled == 1 && source->counts.fogOn == 1);
    check(other && other->counts.trianglesScissorDropped == 1);
    check(source->textureBaseCount == 1 && source->textureBases[0] == 100);
    check(source->groups[0].used && source->groups[0].count == 1 &&
          source->groups[0].minX == 10 && source->groups[0].maxY == 60 &&
          source->groups[0].test == 0x1234 && source->groups[0].depthPsm == 49);

    diagnostic.draw(90, true, true, false, false, false, 3, false, false, false,
                    0, 0, 50, false, 1, 2, 3, 4);
    auto second = diagnostic.complete(diagnostic.freeze());
    check(!second.report && second.interval);
    check(second.interval->counts.trianglesIn == 1 &&
          second.interval->counts.spritesAccepted == 1);
    check(!findTarget(*second.interval, 80));
    for (uint64_t interval = 3; interval <= 50; ++interval) {
        const auto completion = diagnostic.complete(diagnostic.freeze());
        check(completion.number == interval && completion.report == (interval == 50));
    }

    diagnostic.draw(80, true, false, false, false, false, 0, false, false, false,
                    0, 0, 48, false, 1, 2, 3, 4);
    int otherBacking{};
    diagnostic.observeBacking(&otherBacking);
    auto reset = diagnostic.complete(diagnostic.freeze());
    check(reset.report && reset.number == 1 && reset.interval &&
          reset.interval->counts.trianglesIn == 0);
}

void groupAndTextureCaps() {
    using namespace drakengard::gs_scene;
    Diagnostic diagnostic;
    for (uint32_t i = 0; i < 33; ++i)
        diagnostic.draw(80, true, false, true, false, false, 0, false, false, false,
                       100 + i, i, 48, false, i, i, i + 1, i + 1);

    const auto completion = diagnostic.complete(diagnostic.freeze());
    const auto* target = completion.interval ? findTarget(*completion.interval, 80) : nullptr;
    check(target && target->textureBaseCount == 32 && target->textureBaseOverflow &&
          target->groupOverflow);
    for (uint32_t i = 0; i < 32; ++i)
        check(target->textureBases[i] == 100 + i && target->groups[i].used);
    check(target->groups[31].textureBase == 131 && target->groups[31].count == 1);
}

} // namespace

int main() {
    intervalCountsAndReset();
    groupAndTextureCaps();
}
