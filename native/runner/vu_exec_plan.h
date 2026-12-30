#pragma once

#include <bit>
#include <cstdint>

namespace drakengard {

enum class VuUpperOpId : uint8_t {
    Fallback,
    Fmac,
    Opmula,
    Max,
    Mini,
    Ftoi,
    Itof,
    Clip,
    Abs,
    NopSpecial,
    Nop2ff,
};

enum class VuLowerOpId : uint8_t {
    Fallback,
    Nop,
    LqFull,
    LqMasked,
    SqFull,
    SqMasked,
    LqiFull,
    SqiFull,
    Mr32,
    Ilw,
    IswFull,
    IswMasked,
    Iaddiu,
    Isubiu,
    Iadd,
    Isub,
    Iaddi,
    Iand,
    Ior,
    MoveFull,
    MoveMasked,
    Lqd,
    Sqd,
    Div,
    Sqrt,
    Rsqrt,
    Waitq,
    Mtir,
    Mfir,
    Ilwr,
    Iswr,
    Rnext,
    Rget,
    Rinit,
    Rxor,
    Xtop,
    Xitop,
    B,
    Bal,
    Jr,
    Jalr,
    Ibeq,
    Ibne,
    Ibltz,
    Ibgtz,
    Iblez,
    Ibgez,
    Xgkick,
};

struct PairExecPlan {
    uint32_t immI = 0;
    int16_t imm = 0;
    int16_t byteOffset = 0;
    uint8_t flags = 0;
    uint8_t writtenVi = 0;
    VuUpperOpId upperOpId = VuUpperOpId::Fallback;
    VuLowerOpId lowerOpId = VuLowerOpId::Fallback;
    uint8_t fd = 0;
    uint8_t fs = 0;
    uint8_t ft = 0;
    uint8_t dest = 0;
    uint8_t bcLane = 0;
    uint8_t dst = 0;
    uint8_t src1 = 0;
    uint8_t src2 = 0;
    uint8_t destMask = 0;
    uint8_t comp = 0;
    uint8_t upperOpcode = 0;
    uint8_t viD = 0;
};
static_assert(sizeof(PairExecPlan) == 24u);

enum : uint8_t {
    VuPlanIBit = 1u << 0,
    VuPlanHasShadow = 1u << 1,
    VuPlanIsBranch = 1u << 2,
    VuPlanDelaysBranchVi = 1u << 3,
    VuPlanHasReserved = 1u << 4,
    VuPlanUpperSpecial = 1u << 5,
    VuPlanFastLinear = 1u << 6,
    VuPlanFastBlock = 1u << 7,
};

#ifdef DRAKENGARD_VU_FAST_BLOCK_TEST
namespace vuFastBlockTest {
inline bool enabled = true;
inline uint64_t entries = 0;
inline uint32_t longest = 0;
}
#endif

constexpr bool vuUpperFastBlockOp(VuUpperOpId op) noexcept {
    return op == VuUpperOpId::Fmac || op == VuUpperOpId::Nop2ff || op == VuUpperOpId::Max ||
           op == VuUpperOpId::Mini || op == VuUpperOpId::Ftoi ||
           op == VuUpperOpId::Itof || op == VuUpperOpId::Abs ||
           op == VuUpperOpId::NopSpecial;
}

constexpr bool vuLowerFastBlockOp(VuLowerOpId op) noexcept {
    switch (op) {
    case VuLowerOpId::Nop:
    case VuLowerOpId::LqFull:
    case VuLowerOpId::LqMasked:
    case VuLowerOpId::SqFull:
    case VuLowerOpId::SqMasked:
    case VuLowerOpId::Ilw:
    case VuLowerOpId::IswFull:
    case VuLowerOpId::IswMasked:
    case VuLowerOpId::Iaddiu:
    case VuLowerOpId::Isubiu:
    case VuLowerOpId::Iadd:
    case VuLowerOpId::Isub:
    case VuLowerOpId::Iand:
    case VuLowerOpId::Ior:
    case VuLowerOpId::MoveFull:
    case VuLowerOpId::MoveMasked:
    case VuLowerOpId::LqiFull:
    case VuLowerOpId::SqiFull:
    case VuLowerOpId::Mr32:
    case VuLowerOpId::Lqd:
    case VuLowerOpId::Sqd:
    case VuLowerOpId::Mfir:
    case VuLowerOpId::Mtir:
    case VuLowerOpId::Ilwr:
    case VuLowerOpId::Iswr:
    case VuLowerOpId::Rnext:
    case VuLowerOpId::Rget:
    case VuLowerOpId::Rinit:
    case VuLowerOpId::Rxor:
    case VuLowerOpId::Xtop:
    case VuLowerOpId::Xitop:
        return true;
    default:
        return false;
    }
}

constexpr VuUpperOpId vuUpperOpId(uint32_t upper) noexcept {
    if ((upper & 0x7FFu) == 0x2FFu)
        return VuUpperOpId::Nop2ff;

    const uint8_t op = static_cast<uint8_t>(upper & 0x3Fu);
    if (op >= 0x3Cu) {
        const uint8_t special = static_cast<uint8_t>((upper & 3u) | ((upper >> 4) & 0x7Cu));
        if (special >= 0x10u && special <= 0x13u)
            return VuUpperOpId::Itof;
        if (special >= 0x14u && special <= 0x17u)
            return VuUpperOpId::Ftoi;
        if (special == 0x1Fu)
            return VuUpperOpId::Clip;
        if (special == 0x1Du)
            return VuUpperOpId::Abs;
        if (special == 0x2Fu || special == 0x30u)
            return VuUpperOpId::NopSpecial;
        if ((special <= 0x0Fu) ||
            (special >= 0x18u && special <= 0x1Cu) ||
            special == 0x1Eu ||
            (special >= 0x20u && special <= 0x2Du))
            return VuUpperOpId::Fmac;
        if (special == 0x2Eu)
            return VuUpperOpId::Opmula;
        return VuUpperOpId::Fallback;
    }

    if ((op >= 0x10u && op <= 0x13u) || op == 0x1Du || op == 0x2Bu)
        return VuUpperOpId::Max;
    if ((op >= 0x14u && op <= 0x17u) || op == 0x1Fu || op == 0x2Fu)
        return VuUpperOpId::Mini;
    if (op <= 0x0Fu || (op >= 0x18u && op <= 0x1Cu) || op == 0x1Eu ||
        (op >= 0x20u && op <= 0x2Au) || (op >= 0x2Cu && op <= 0x2Eu))
        return VuUpperOpId::Fmac;
    return VuUpperOpId::Fallback;
}

constexpr VuLowerOpId vuLowerOpId(uint32_t lower) noexcept {
    if (lower == 0u || lower == 0x8000033Cu)
        return VuLowerOpId::Nop;
    const uint8_t op = static_cast<uint8_t>((lower >> 25) & 0x7Fu);
    const uint8_t mask = static_cast<uint8_t>((lower >> 21) & 0xFu);
    switch (op) {
    case 0x00: return mask == 0xFu ? VuLowerOpId::LqFull : VuLowerOpId::LqMasked;
    case 0x01: return mask == 0xFu ? VuLowerOpId::SqFull : VuLowerOpId::SqMasked;
    case 0x04: return VuLowerOpId::Ilw;
    case 0x05: return mask == 0xFu ? VuLowerOpId::IswFull : VuLowerOpId::IswMasked;
    case 0x08: return VuLowerOpId::Iaddiu;
    case 0x09: return VuLowerOpId::Isubiu;
    case 0x20: return VuLowerOpId::B;
    case 0x21: return VuLowerOpId::Bal;
    case 0x24: return VuLowerOpId::Jr;
    case 0x25: return VuLowerOpId::Jalr;
    case 0x28: return VuLowerOpId::Ibeq;
    case 0x29: return VuLowerOpId::Ibne;
    case 0x2C: return VuLowerOpId::Ibltz;
    case 0x2D: return VuLowerOpId::Ibgtz;
    case 0x2E: return VuLowerOpId::Iblez;
    case 0x2F: return VuLowerOpId::Ibgez;
    case 0x6C: return VuLowerOpId::Xgkick;
    case 0x40:
    {
        const uint8_t funct = static_cast<uint8_t>(lower & 0x3Fu);
        switch (funct) {
        case 0x30: return VuLowerOpId::Iadd;
        case 0x31: return VuLowerOpId::Isub;
        case 0x32: return VuLowerOpId::Iaddi;
        case 0x34: return VuLowerOpId::Iand;
        case 0x35: return VuLowerOpId::Ior;
        default: break;
        }
        if (funct >= 0x3Cu) {
            const uint8_t special = static_cast<uint8_t>((lower & 3u) | ((lower >> 4) & 0x7Cu));
            switch (special) {
            case 0x30: return mask == 0xFu ? VuLowerOpId::MoveFull : VuLowerOpId::MoveMasked;
            case 0x31: return VuLowerOpId::Mr32;
            case 0x34: return VuLowerOpId::LqiFull;
            case 0x35: return VuLowerOpId::SqiFull;
            case 0x36: return VuLowerOpId::Lqd;
            case 0x37: return VuLowerOpId::Sqd;
            case 0x38: return VuLowerOpId::Div;
            case 0x39: return VuLowerOpId::Sqrt;
            case 0x3A: return VuLowerOpId::Rsqrt;
            case 0x3B: return VuLowerOpId::Waitq;
            case 0x3C: return VuLowerOpId::Mtir;
            case 0x3D: return VuLowerOpId::Mfir;
            case 0x3E: return VuLowerOpId::Ilwr;
            case 0x3F: return VuLowerOpId::Iswr;
            case 0x40: return VuLowerOpId::Rnext;
            case 0x41: return VuLowerOpId::Rget;
            case 0x42: return VuLowerOpId::Rinit;
            case 0x43: return VuLowerOpId::Rxor;
            case 0x68: return VuLowerOpId::Xtop;
            case 0x69: return VuLowerOpId::Xitop;
            default: break;
            }
        }
        break;
    }
    default:
        break;
    }
    return VuLowerOpId::Fallback;
}

constexpr PairExecPlan makePairExecPlan(uint32_t lower, uint32_t upper, bool iBit,
                                        bool hasShadow, bool delaysBranchVi,
                                        bool hasReserved, uint16_t viWrites,
                                        bool hasCycleControl = false) noexcept {
    PairExecPlan plan{};
    const uint8_t op = static_cast<uint8_t>((lower >> 25) & 0x7Fu);
    const uint8_t rawUpperOpcode = static_cast<uint8_t>(upper & 0x3Fu);
    const bool upperSpecial = rawUpperOpcode >= 0x3Cu;
    const uint8_t upperSpecialOpcode = static_cast<uint8_t>((upper & 3u) | ((upper >> 4) & 0x7Cu));
    plan.immI = iBit ? lower : 0u;
    const uint16_t rawImm = static_cast<uint16_t>(lower & 0x7FFu);
    const uint8_t funct = static_cast<uint8_t>(lower & 0x3Fu);
    plan.imm = (op == 0x08u || op == 0x09u)
                   ? static_cast<int16_t>((lower & 0x7FFu) | ((lower >> 10) & 0x7800u))
                   : op == 0x40u && funct == 0x32u
                         ? static_cast<int16_t>(static_cast<int32_t>((lower >> 6) & 0x1Fu) << 27 >> 27)
                         : static_cast<int16_t>((rawImm & 0x400u) != 0u ? rawImm | 0xF800u : rawImm);
    plan.byteOffset = static_cast<int16_t>(plan.imm * 8);
    plan.flags = static_cast<uint8_t>((iBit ? VuPlanIBit : 0u) |
                                       (hasShadow ? VuPlanHasShadow : 0u) |
                                       (delaysBranchVi ? VuPlanDelaysBranchVi : 0u) |
                                       (hasReserved ? VuPlanHasReserved : 0u) |
                                       (upperSpecial ? VuPlanUpperSpecial : 0u));
    const uint16_t writableVi = viWrites & 0xFFFEu;
    plan.writtenVi = writableVi != 0u
                         ? static_cast<uint8_t>(std::countr_zero(writableVi))
                         : 0u;
    plan.upperOpId = vuUpperOpId(upper);
    plan.lowerOpId = vuLowerOpId(lower);
    plan.fd = static_cast<uint8_t>((upper >> 6) & 0x1Fu);
    plan.fs = static_cast<uint8_t>((upper >> 11) & 0x1Fu);
    plan.ft = static_cast<uint8_t>((upper >> 16) & 0x1Fu);
    plan.dest = static_cast<uint8_t>((upper >> 21) & 0xFu);
    plan.bcLane = upperSpecial ? static_cast<uint8_t>(upperSpecialOpcode & 3u)
                               : static_cast<uint8_t>(rawUpperOpcode & 3u);
    plan.dst = static_cast<uint8_t>((lower >> 16) & 0x1Fu);
    plan.src1 = static_cast<uint8_t>((lower >> 11) & 0x1Fu);
    plan.src2 = static_cast<uint8_t>(plan.dst & 0xFu);
    plan.destMask = static_cast<uint8_t>((lower >> 21) & 0xFu);
    plan.upperOpcode = upperSpecial ? upperSpecialOpcode : rawUpperOpcode;
    plan.viD = static_cast<uint8_t>((lower >> 6) & 0xFu);
    plan.comp = (plan.destMask & 8u) != 0u ? 0u :
                (plan.destMask & 4u) != 0u ? 1u :
                (plan.destMask & 2u) != 0u ? 2u : 3u;
    plan.flags |= (plan.lowerOpId >= VuLowerOpId::B && plan.lowerOpId <= VuLowerOpId::Ibgez)
                      ? VuPlanIsBranch : 0u;
    if ((plan.flags & (VuPlanIBit | VuPlanHasShadow | VuPlanDelaysBranchVi |
                       VuPlanHasReserved | VuPlanIsBranch)) == 0u &&
        plan.upperOpId != VuUpperOpId::Fallback &&
        plan.lowerOpId != VuLowerOpId::Fallback &&
        plan.lowerOpId != VuLowerOpId::Xgkick && !hasCycleControl)
        plan.flags |= VuPlanFastLinear;
    // FC/FM/FS flag operations and EFU/WAITP stay on the original path to
    // preserve flag FIFO and P-pipeline timing; unknown/reserved encodings do too.
    return plan;
}

constexpr PairExecPlan kVuExecPlanCheck =
    makePairExecPlan((0x20u << 25) | 0x7FFu, 0x2FFu, true, false, true, false, 1u << 3);
static_assert(kVuExecPlanCheck.lowerOpId == VuLowerOpId::B &&
              kVuExecPlanCheck.upperOpId == VuUpperOpId::Nop2ff &&
              kVuExecPlanCheck.immI == ((0x20u << 25) | 0x7FFu) &&
              kVuExecPlanCheck.imm == -1 && kVuExecPlanCheck.byteOffset == -8 &&
              kVuExecPlanCheck.writtenVi == 3u &&
              (kVuExecPlanCheck.flags & (VuPlanIBit | VuPlanIsBranch | VuPlanDelaysBranchVi)) ==
                  (VuPlanIBit | VuPlanIsBranch | VuPlanDelaysBranchVi) &&
              (kVuExecPlanCheck.flags & VuPlanFastLinear) == 0u);
constexpr PairExecPlan kVuFastLinearPlanCheck =
    makePairExecPlan(0u, 0x2FFu, false, false, false, false, 0u);
static_assert((kVuFastLinearPlanCheck.flags & VuPlanFastLinear) != 0u);
static_assert(vuUpperFastBlockOp(VuUpperOpId::Max) &&
              vuUpperFastBlockOp(VuUpperOpId::Fmac) &&
              vuLowerFastBlockOp(VuLowerOpId::Iadd) &&
              !vuLowerFastBlockOp(VuLowerOpId::Div));
static_assert(vuLowerOpId(0x6Cu << 25) == VuLowerOpId::Xgkick);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Cu | (0x34u << 4)) == VuLowerOpId::LqiFull);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Du | (0x35u << 4)) == VuLowerOpId::SqiFull);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Eu | (0x36u << 4)) == VuLowerOpId::Lqd);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Fu | (0x37u << 4)) == VuLowerOpId::Sqd);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Du | (0x3Du << 4)) == VuLowerOpId::Mfir);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Du | (0x31u << 4)) == VuLowerOpId::Mr32);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Eu | (0x3Eu << 4)) == VuLowerOpId::Ilwr);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Fu | (0x3Fu << 4)) == VuLowerOpId::Iswr);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Cu | (0x38u << 4)) == VuLowerOpId::Div);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Du | (0x39u << 4)) == VuLowerOpId::Sqrt);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Eu | (0x3Au << 4)) == VuLowerOpId::Rsqrt);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Fu | (0x3Bu << 4)) == VuLowerOpId::Waitq);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Cu | (0x3Cu << 4)) == VuLowerOpId::Mtir);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Cu | (0x40u << 4)) == VuLowerOpId::Rnext);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Du | (0x41u << 4)) == VuLowerOpId::Rget);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Eu | (0x42u << 4)) == VuLowerOpId::Rinit);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Fu | (0x43u << 4)) == VuLowerOpId::Rxor);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Cu | (0x68u << 4)) == VuLowerOpId::Xtop);
static_assert(vuLowerOpId((0x40u << 25) | 0x3Du | (0x69u << 4)) == VuLowerOpId::Xitop);
static_assert(vuUpperOpId(0x28u) == VuUpperOpId::Fmac &&
              vuUpperOpId(0x2Bu) == VuUpperOpId::Max &&
              vuUpperOpId(0x2Fu) == VuUpperOpId::Mini &&
              vuUpperOpId(0x3Eu | (0x2Cu << 4)) == VuUpperOpId::Opmula);
static_assert(vuLowerOpId(0x11u << 25) == VuLowerOpId::Fallback &&
              vuLowerOpId(0x12u << 25) == VuLowerOpId::Fallback &&
              vuLowerOpId((0x40u << 25) | 0x3Cu | (0x64u << 4)) == VuLowerOpId::Fallback &&
              vuLowerOpId((0x40u << 25) | 0x3Fu | (0x7Bu << 4)) == VuLowerOpId::Fallback);
constexpr PairExecPlan kVuControlBitPlanCheck =
    makePairExecPlan(0u, 0x2FFu, false, false, false, false, 0u, true);
static_assert((kVuControlBitPlanCheck.flags & VuPlanFastLinear) == 0u);
constexpr PairExecPlan kVuUpperSpecialCheck =
    makePairExecPlan(0u, 0x3Cu | (0x10u << 4), false, false, false, false, 0u);
static_assert(kVuUpperSpecialCheck.upperOpId == VuUpperOpId::Itof &&
              kVuUpperSpecialCheck.upperOpcode == 0x10u &&
              (kVuUpperSpecialCheck.flags & VuPlanUpperSpecial) != 0u);
constexpr PairExecPlan kVuUpperBroadcastCheck =
    makePairExecPlan(0u, 0x02u | (0x01u << 21), false, false, false, false, 0u);
static_assert(kVuUpperBroadcastCheck.bcLane == 2u);

} // namespace drakengard
