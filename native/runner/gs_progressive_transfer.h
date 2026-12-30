#pragma once

#include "runtime/gs/gs_types.h"
#include "runtime/gs/ps2_gs_psmct16.h"
#include "runtime/gs/ps2_gs_psmct32.h"
#include "runtime/gs/ps2_gs_psmt4.h"
#include "runtime/gs/ps2_gs_psmt8.h"
#include <cstdint>

namespace drakengard {

inline bool gsProgressiveTransferOverlaps(const GSTransferCommand& command,
                                          uint32_t firstPage, uint32_t pageCount) {
    if (!pageCount || !command.trxreg.rrw || !command.trxreg.rrh) return false;

    const uint64_t x0 = command.trxpos.dsax;
    const uint64_t y0 = command.trxpos.dsay;
    const uint64_t x1 = x0 + command.trxreg.rrw - 1u;
    const uint64_t y1 = y0 + command.trxreg.rrh - 1u;
    // Runtime coordinates are 11-bit; wrapping beyond 2047 is not modeled.
    if (x0 > 2047u || y0 > 2047u || x1 > 2047u || y1 > 2047u) return true;
    if (pageCount >= 512u) return true;

    const auto overlapsTable = [&](const auto& table, uint32_t blockWidth,
                                   uint32_t blockHeight) {
        constexpr uint64_t blockRows = sizeof(table) / sizeof(table[0]);
        constexpr uint64_t blockCols = sizeof(table[0]) / sizeof(table[0][0]);
        const uint64_t pageWidth = uint64_t(blockWidth) * blockCols;
        const uint64_t pageHeight = uint64_t(blockHeight) * blockRows;
        const auto& dst = command.bitbltbuf;
        const uint64_t basePage = uint64_t(dst.dbp) >> 5u;
        const uint32_t baseOffset = dst.dbp & 31u;
        const uint64_t pageCol0 = x0 / pageWidth, pageCol1 = x1 / pageWidth;
        const uint64_t pageRow0 = y0 / pageHeight, pageRow1 = y1 / pageHeight;
        const uint64_t stride = dst.dbw ? uint64_t(dst.dbw) * 64u / pageWidth
                                        : (pageWidth == 64u ? 1u : 0u);

        const auto inTarget = [&](uint64_t page) {
            return ((uint32_t(page & 511u) - firstPage) & 511u) < pageCount;
        };
        const auto overlaps = [&](uint64_t start, uint64_t count) {
            if (!count || !pageCount) return false;
            if (count >= 512u || pageCount >= 512u) return true;
            const uint32_t a = uint32_t(start & 511u);
            return ((a - firstPage) & 511u) < pageCount ||
                   ((firstPage - a) & 511u) < count;
        };

        const uint64_t firstPageWritten = basePage + pageRow0 * stride + pageCol0;
        const uint64_t lastPageWritten =
            basePage + pageRow1 * stride + pageCol1 + (baseOffset ? 1u : 0u);
        const uint64_t span = lastPageWritten - firstPageWritten + 1u;
        if (!overlaps(firstPageWritten, span >= 512u ? 512u : span)) return false;

        if (!baseOffset) {
            const uint32_t count = uint32_t(pageCol1 - pageCol0 + 1u);
            for (uint64_t row = pageRow0; row <= pageRow1; ++row)
                if (overlaps(basePage + row * stride + pageCol0, count)) return true;
            return false;
        }

        const uint64_t bx0 = x0 / blockWidth, bx1 = x1 / blockWidth;
        const uint64_t by0 = y0 / blockHeight, by1 = y1 / blockHeight;
        if ((bx1 - bx0 + 1u) * (by1 - by0 + 1u) > 65536u) return true;
        for (uint64_t by = by0; by <= by1; ++by) {
            const uint64_t pageRow = (by / blockRows) * stride;
            for (uint64_t bx = bx0; bx <= bx1; ++bx) {
                const uint32_t block = table[by % blockRows][bx % blockCols];
                const uint64_t page = basePage + pageRow + bx / blockCols +
                                      ((baseOffset + block) >> 5u);
                if (inTarget(page)) return true;
            }
        }
        return false;
    };

    static constexpr uint8_t kBlockZ32[4][8] = {
        {24, 25, 28, 29, 8, 9, 12, 13},
        {26, 27, 30, 31, 10, 11, 14, 15},
        {16, 17, 20, 21, 0, 1, 4, 5},
        {18, 19, 22, 23, 2, 3, 6, 7},
    };

    switch (command.bitbltbuf.dpsm) {
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_T8H:
    case GS_PSM_T4HL: case GS_PSM_T4HH:
        return overlapsTable(GSPSMCT32::blockTable32, 8, 8);
    case GS_PSM_Z32: case GS_PSM_Z24:
        return overlapsTable(kBlockZ32, 8, 8);
    case GS_PSM_CT16:
        return overlapsTable(GSPSMCT16::blockTable16, 16, 8);
    case GS_PSM_CT16S:
        return overlapsTable(GSPSMCT16::blockTable16S, 16, 8);
    case GS_PSM_Z16:
        return overlapsTable(GSPSMCT16::blockTableZ16, 16, 8);
    case GS_PSM_Z16S:
        return overlapsTable(GSPSMCT16::blockTableZ16S, 16, 8);
    case GS_PSM_T8:
        return overlapsTable(GSPSMT8::blockTable8, 16, 16);
    case GS_PSM_T4:
        return overlapsTable(GSPSMT4::blockTable4, 32, 16);
    default:
        return true;
    }
}

} // namespace drakengard
