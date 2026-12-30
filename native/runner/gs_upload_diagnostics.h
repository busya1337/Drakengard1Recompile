#pragma once

#include <bitset>
#include <cstdint>
#include <limits>
#include <ostream>

namespace drakengard {

inline bool gsUploadUnknownExtent(uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    return !width || !height || x > std::numeric_limits<uint32_t>::max() - (width - 1) ||
           y > std::numeric_limits<uint32_t>::max() - (height - 1);
}

inline bool gsUploadReadModifyWrite(uint32_t psm) {
    // Mirrors the read/modify/write cases of PixelStorageTraits::Write in ps2_gs_memory.h.
    return psm == 1 || psm == 49 || psm == 20 || psm == 36 || psm == 44; // C24, Z24, P4, P4HL, P4HH
}

// Number of pixels this packet could write before the transfer ends.
// Formats use GS PSM values. Packed 4-bit formats contain two pixels per byte.
inline uint64_t gsUploadPossiblePixels(uint32_t psm, uint32_t bytes, uint32_t remaining) {
    uint32_t unit = 0;
    switch (psm) {
    case 0: case 48: unit = 4; break;
    case 1: case 49: unit = 3; break;
    case 2: case 10: case 50: case 58: unit = 2; break;
    case 19: case 27: unit = 1; break;
    case 20: case 36: case 44: return uint64_t(bytes) * 2 < remaining ? uint64_t(bytes) * 2 : remaining;
    default: return 0;
    }
    return bytes / unit < remaining ? bytes / unit : remaining;
}

// Return false when the cursor or extent cannot be trusted;
// the caller must retain the original full-rectangle footprint in that case.
template<class Footprint>
bool gsUploadFragment(Footprint& out, uint32_t base, uint32_t bw, uint32_t psm,
                      uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                      uint32_t cursorX, uint32_t cursorY, uint32_t copied,
                      uint32_t total, uint32_t bytes) {
    if (gsUploadUnknownExtent(x, y, width, height) || !gsUploadPossiblePixels(psm, 4, 8) ||
        uint64_t(width) * height != total || copied >= total ||
        cursorX != x + copied % width || cursorY != y + copied / width)
        return false;
    uint64_t remaining = gsUploadPossiblePixels(psm, bytes, total - copied);
    if (!remaining) return true;
    uint32_t col = copied % width, row = copied / width;
    const uint32_t first = static_cast<uint32_t>(remaining < width - col ? remaining : width - col);
    out.rectangle(base, bw, psm, x + col, y + row, x + col + first - 1, y + row);
    remaining -= first;
    if (!remaining) return true;
    ++row;
    const uint32_t rows = static_cast<uint32_t>(remaining / width);
    if (rows) {
        out.rectangle(base, bw, psm, x, y + row, x + width - 1, y + row + rows - 1);
        row += rows;
        remaining -= uint64_t(rows) * width;
    }
    if (remaining)
        out.rectangle(base, bw, psm, x, y + row, x + static_cast<uint32_t>(remaining) - 1, y + row);
    return true;
}

// Pages (mod 512) where every touched page is completely inside the rectangle.
// Caller must ensure the upload writes every pixel of the rectangle.
// Mirrors Footprint::rectangle indexing for page-aligned bases.
inline std::bitset<512> gsUploadFullPages(uint32_t base, uint32_t bw, uint32_t psm,
                                          uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    // RMW formats keep old bits, and P8H (27) writes only the high byte of each word.
    if (gsUploadReadModifyWrite(psm) || psm == 27) return {};
    uint64_t w = 64, h = 32;
    switch (psm) {
    case 0: case 48: break;
    case 2: case 10: case 50: case 58: h = 64; break;
    case 19: w = 128; h = 64; break;
    default: return {};
    }
    if ((base & 31u) || !bw || gsUploadUnknownExtent(x, y, width, height)) return {};
    const uint64_t pitch = uint64_t(bw) * 64 / w;
    const uint64_t x1 = uint64_t(x) + width, y1 = uint64_t(y) + height; // exclusive
    std::bitset<512> full, partial;
    for (uint64_t row = y / h; row <= (y1 - 1) / h; ++row)
        for (uint64_t col = x / w; col <= (x1 - 1) / w; ++col) {
            const bool whole = col * w >= x && (col + 1) * w <= x1 && row * h >= y && (row + 1) * h <= y1;
            (whole ? full : partial).set((uint64_t(base >> 5) + row * pitch + col) & 511u);
        }
    // An aliased bit is safe only when every touched page on it is whole.
    return full & ~partial;
}

// Page intersections are candidates. They do not prove pixel-level hazards.
struct GsUploadDiagnostics {
    using Pages = std::bitset<512>;
    struct Access { Pages framebufferRead, framebufferWrite, depth, textureRead; };
    struct Counts {
        uint64_t calls{}, noops{}, noopPending{}, pixels{}, pending{},
            war{}, waw{}, raw{}, combined{}, conservativeOnly{}, warPixels{}, wawPixels{}, rawPixels{},
            fragmentFallback{}, fragmentPending{}, removedPending{}, removedWar{},
            warFbRead{}, warFbWrite{}, warDepth{}, warTexRead{};
    } counts;

    void observe(bool noop, uint64_t pixels, const Pages& upload,
                 const Pages& reads, const Pages& writes,
                 const Access& access, const Pages& legacy,
                 bool readsOldBytes, const Pages& fragment, bool fragmentKnown) {
        ++counts.calls;
        if (noop) { ++counts.noops; counts.noopPending += (upload & legacy).any(); return; }
        counts.pixels += pixels;
        const bool war = (upload & reads).any();
        if (war) {
            counts.warFbRead += (upload & access.framebufferRead).any();
            counts.warFbWrite += (upload & access.framebufferWrite).any();
            counts.warDepth += (upload & access.depth).any();
            counts.warTexRead += (upload & access.textureRead).any();
        }
        const bool waw = (upload & writes).any();
        const bool raw = readsOldBytes && waw;
        const bool pending = (upload & legacy).any();
        if (!fragmentKnown) ++counts.fragmentFallback;
        const auto& narrowed = fragmentKnown ? fragment : upload;
        const bool fragmentPending = (narrowed & legacy).any();
        counts.fragmentPending += fragmentPending;
        counts.removedPending += pending && !fragmentPending;
        counts.removedWar += war && !(narrowed & reads).any();
        counts.pending += pending;
        counts.war += war;
        counts.waw += waw;
        counts.raw += raw;
        if (war) counts.warPixels += pixels;
        if (waw) counts.wawPixels += pixels;
        if (raw) counts.rawPixels += pixels;
        counts.combined += war && waw;
        counts.conservativeOnly += pending && !war && !waw;
    }
    void report(std::ostream& out, uint64_t elapsedMs = 0, uint64_t intervalMs = 0) {
        out << "[gs-upload-diagnostic] elapsed_ms=" << elapsedMs << " interval_ms=" << intervalMs
            << " calls=" << counts.calls << " noops=" << counts.noops
            << " noop_pending_page_matches=" << counts.noopPending
            << " pixels_possible=" << counts.pixels
            << " pending_page_matches=" << counts.pending << " war_candidates=" << counts.war
            << " war_fb_read=" << counts.warFbRead << " war_fb_write=" << counts.warFbWrite
            << " war_depth=" << counts.warDepth << " war_tex_read=" << counts.warTexRead
            << " waw_candidates=" << counts.waw << " raw_candidates=" << counts.raw
            << " war_and_waw=" << counts.combined << " other_page_matches=" << counts.conservativeOnly
            << " war_pixels=" << counts.warPixels << " waw_pixels=" << counts.wawPixels
            << " raw_pixels=" << counts.rawPixels << " fragment_fallback=" << counts.fragmentFallback
            << " fragment_pending_matches=" << counts.fragmentPending
            << " removed_pending_matches=" << counts.removedPending << " removed_war=" << counts.removedWar << '\n';
        counts = {};
    }
};

}
