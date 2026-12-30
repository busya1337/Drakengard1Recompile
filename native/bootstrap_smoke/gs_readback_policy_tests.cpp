#include "gs_readback_policy.h"
#include <bitset>
#include <cstdlib>

namespace {
void check(bool value) { if (!value) std::abort(); }

std::bitset<512> pages(std::initializer_list<unsigned> bits) {
    std::bitset<512> b;
    for (unsigned bit : bits) b.set(bit);
    return b;
}
}

int main() {
    using drakengard::gpu_detail::readbackPages;

    // Empty inputs -> nothing to read back.
    check(readbackPages({}, {}, {}) == std::bitset<512>{});

    // CPU overwrote a touched page and no command writes it -> skip readback.
    check(readbackPages(pages({1}), pages({}), pages({1})) == std::bitset<512>{});

    // A queued command write wins -> page must be read back.
    check(readbackPages(pages({1}), pages({1}), pages({1})) == pages({1}));

    // CPU did not overwrite -> read back whatever the commands touched.
    check(readbackPages(pages({1}), pages({}), pages({})) == pages({1}));

    // Untouched page 4 is never read back; page 2 has a command write so it
    // stays even though the CPU overwrote it.
    check(readbackPages(pages({1, 2, 3}), pages({2}), pages({2, 4})) == pages({1, 2, 3}));

    // Highest page follows the same rule.
    check(readbackPages(pages({511}), pages({}), pages({511})) == std::bitset<512>{});
}