"""Prepare private compiler units with discarded VF0 writes and guarded SUBs."""
from ee_sqrt import correct_sqrt_sources
from local_fingerprints import expected
import argparse
import hashlib
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
GRID_UNIT = "fn_002408DC_0x2408dc.cpp"
ACTIVATION_UNIT = "fn_00130828_0x130828.cpp"
CLAMP_UNIT = "fn_001B8244_0x1b8244.cpp"
VCALLMSR_UNIT = "fn_002FC608_0x2fc608.cpp"
ACTOR_CLAMPS = {
    "fn_00136094_0x136094.cpp": 0x1360ac,
    "fn_00137CF8_0x137cf8.cpp": 0x137d10,
}
MARKER = "// Prepared macro-VU register semantics v1."
DISCARD = "drakengard::discardVu0Write"
RESULT_FINGERPRINT = "1236e22b57a1b3c0ffae3be9cf636266da4688e07f57ce1d8d8f6a1fbca48c29"
RESULT_READS = 128
RESULT_PRODUCERS = 125
RESULT_AT_14 = 101
RESULT_AT_18 = 24
# Game bindings are restricted to two instruction identities. The surrounding
# generator shape is separately checked below; no guest code is published.
GRID_SUBS = ((0x241108, 0x4BE06004, 12, 0, True, "_mm_blendv_ps"),
             (0x241120, 0x4BEC682C, 13, 12, False, "PS2_VBLEND"))
FUNCTION = re.compile(r"void fn_\w+\(uint8_t\* rdram, R5900Context\* ctx, PS2Runtime \*runtime\) \{")
VF0 = r"ctx\s*->\s*vu0_vf\s*\[\s*0\s*\]"
WRITE = re.compile(VF0 + r"\s*=(?!=)")
SIMPLE_WRITE = re.compile(VF0 + r"[ \t]*=[ \t]*(?P<rhs>[^;\n]+);")
OTHER_WRITE = re.compile(VF0 + r"\s*(?:[+*/&|^-]=|\+\+|--)")
INSTRUCTION = re.compile(
    r"^    // 0x(?P<pc>[0-9a-f]+): 0x(?P<opcode>[0-9a-f]+)\s+(?P<disasm>[^\n]+)",
    re.MULTILINE)
RESULT = re.compile(r"\b__m128\s+res\s*=\s*(?P<expr>[^;\n]+);")
EXPECTED_FMAC = re.compile(
    r"(?:vsub[xyzw]?\.[xyzw]+|vmul\.x|vaddq\.x|vaddw\.x|vmaddw\.xyzw)\Z")
VCALLMSR_TEXT = re.compile(r"\bvcallmsr\b", re.IGNORECASE)
VCALLMSR_SETUP = re.compile(
    r"(?m)^    // 0x2fc60c: 0x48c4d800  ctc2\.ni\s+\$a0,\s+\$vi27\n"
    r"    ctx->pc = 0x2fc60cu;\n"
    r"    ctx->vu0_cmsar0 = GPR_U32\(ctx, 4\);$")
VCALLMSR_DELAY = re.compile(
    r"(?m)^    // 0x2fc610: 0x3e00008  jr\s+\$ra\n"
    r"    ctx->pc = 0x2FC610u;\n"
    r"    \{\n"
    r"        const uint32_t jumpTarget = GPR_U32\(ctx, 31\);\n"
    r"        ctx->pc = 0x2FC614u;\n"
    r"        ctx->in_delay_slot = true;\n"
    r"        ctx->branch_pc = 0x2FC610u;\n"
    r"        // 0x2fc614: 0x4a00d839  vcallmsr\s+\$vi27 \(Delay Slot\)\n"
    r"        \{     uint16_t instr_index = ctx->vi\[27\] & 0x1FF;     "
    r"uint32_t target_byte_addr = \(uint32_t\)instr_index << 3;     "
    r"ctx->vu0_pc = target_byte_addr;     "
    r"runtime->vu0StartMicroProgram\(rdram, ctx, target_byte_addr\); \}\n"
    r"        ctx->in_delay_slot = false;\n"
    r"        ctx->pc = jumpTarget;")

MAC_READ_EXCEPTIONS = {
    0x24111C: (0x48468800, GRID_UNIT),
    0x241134: (0x48478800, GRID_UNIT),
    0x2FC6D4: (0x48428800, "fn_002FC628_0x2fc628.cpp"),
}
STATUS_GROUPS = (
    ("fn_0022BFE4_0x22bfe4.cpp", (0x22C040, 0x48C28000),
     ((0x22C044, 0x4B804D2C), (0x22C048, 0x4B89452C)),
     (0x22C064, 0x48428000)),
    ("fn_003014D8_0x3014d8.cpp", (0x301508, 0x48C08000),
     ((0x30150C, 0x4BA4396C), (0x301510, 0x4B87316C)),
     (0x301528, 0x48438000)),
    ("fn_00301558_0x301558.cpp", (0x3015A0, 0x48C08000),
     ((0x3015A4, 0x4BA4316C), (0x3015A8, 0x4B86396C),
      (0x3015AC, 0x4BA4416C), (0x3015B0, 0x4B88396C),
      (0x3015B4, 0x4BA4496C), (0x3015B8, 0x4B89396C)),
     (0x3015D0, 0x48438000)),
    ("fn_00301608_0x301608.cpp", (0x301680, 0x48C08000),
     ((0x301684, 0x4BAB42EC), (0x301688, 0x4BA8632C)),
     (0x3016A4, 0x48438000)),
)
STATUS_FILES = frozenset(group[0] for group in STATUS_GROUPS)


def _instruction_records(text):
    records = []
    for match in INSTRUCTION.finditer(text):
        record = {
            "pc": int(match.group("pc"), 16),
            "opcode": int(match.group("opcode"), 16),
            "disasm": match.group("disasm"),
            "start": match.start(),
            "end": match.end(),
        }
        line_end = text.find("\n", match.end())
        record["line_end"] = len(text) if line_end < 0 else line_end + 1
        records.append(record)
    for index, record in enumerate(records):
        record["body_end"] = records[index + 1]["start"] if index + 1 < len(records) else len(text)
    return records


def _instruction_at(records, pc, opcode=None):
    matches = [record for record in records if record["pc"] == pc]
    if len(matches) != 1 or (opcode is not None and matches[0]["opcode"] != opcode):
        raise ValueError(f"Generated instruction identity changed at {pc:#x}")
    return matches[0]


def correct_vcallmsr_source(text, name):
    """Use the VU0 CMSAR0 register for the sole pinned VCALLMSR delay slot."""
    calls = list(VCALLMSR_TEXT.finditer(text))
    if name != VCALLMSR_UNIT:
        if calls:
            raise ValueError("Unexpected generated VCALLMSR instruction")
        return text
    setups = list(VCALLMSR_SETUP.finditer(text))
    delays = list(VCALLMSR_DELAY.finditer(text))
    if len(calls) != 1 or len(setups) != 1 or len(delays) != 1:
        raise ValueError("Pinned VCALLMSR instruction or CMSAR0 setup changed")
    if not setups[0].end() < delays[0].start():
        raise ValueError("Pinned VCALLMSR CMSAR0 setup order changed")
    block = delays[0].group()
    if block.count("ctx->vi[27]") != 1:
        raise ValueError("Pinned VCALLMSR register expression changed")
    corrected = block.replace("ctx->vi[27]", "ctx->vu0_cmsar0", 1)
    return text[:delays[0].start()] + corrected + text[delays[0].end():]


def _result_expression(text, record):
    block = text[record["end"]:record["body_end"]]
    matches = list(RESULT.finditer(block))
    if len(matches) != 1:
        raise ValueError(f"Generated arithmetic result shape changed at {record['pc']:#x}")
    expression = " ".join(matches[0].group("expr").split())
    return expression, record["end"] + matches[0].end()


def _is_vnop(record):
    return record["disasm"].split(None, 1)[0] == "vnop"


def _select_mac_producer(records, consumer_pc):
    producer = _instruction_at(records, consumer_pc - 0x14)
    distance = 0x14
    if _is_vnop(producer):
        producer = _instruction_at(records, consumer_pc - 0x18)
        distance = 0x18
    mnemonic = producer["disasm"].split(None, 1)[0]
    if not EXPECTED_FMAC.fullmatch(mnemonic):
        raise ValueError(f"Unsuitable FMAC producer at {producer['pc']:#x} for {consumer_pc:#x}")
    return producer, distance


def audit_source_batch(source_items, strict=True):
    """Audit the CFC2 consumers and their delayed VU result producers."""
    audit = {}
    digest_rows = []
    seen_reads = {}
    selected_producers = set()
    result_read_count = 0
    result_distances = {0x14: 0, 0x18: 0}

    for name, text in source_items:
        if "$vi17" not in text and name not in STATUS_FILES:
            continue
        records = _instruction_records(text)
        info = {"slots": 0, "producers": {}, "consumers": {}, "status": {}}
        entries = []
        reads = [r for r in records if "cfc2" in r["disasm"] and "$vi17" in r["disasm"]]
        result_read_count += len(reads)

        for read in reads:
            pc = read["pc"]
            if pc in MAC_READ_EXCEPTIONS:
                expected_opcode, expected_file = MAC_READ_EXCEPTIONS[pc]
                if read["opcode"] != expected_opcode or name != expected_file:
                    raise ValueError(f"Pinned CFC2 MAC read identity changed at {pc:#x}")
                seen_reads[pc] = (read["opcode"], name)
                continue

            producer, distance = _select_mac_producer(records, pc)
            result_distances[distance] += 1
            expression, _ = _result_expression(text, producer)
            entries.append((producer, read, (producer["opcode"] >> 21) & 0xF))
            selected_producers.add((name, producer["pc"]))
            digest_rows.append(
                f"R:{pc:08x}:{read['opcode']:08x}:{producer['pc']:08x}:"
                f"{producer['opcode']:08x}:{expression}")

        if strict:
            for group_file, ctc, producers, cfc in STATUS_GROUPS:
                if name != group_file:
                    continue
                reset = _instruction_at(records, *ctc)
                subs = [_instruction_at(records, *producer) for producer in producers]
                status_read = _instruction_at(records, *cfc)
                positions = [records.index(reset), *(records.index(r) for r in subs),
                             records.index(status_read)]
                if positions != sorted(positions):
                    raise ValueError(f"Pinned sticky STATUS sequence changed in {name}")
                for producer in subs:
                    expression, _ = _result_expression(text, producer)
                    mask = (producer["opcode"] >> 21) & 0xF
                    if producer["pc"] in info["producers"]:
                        if info["producers"][producer["pc"]][0] != mask:
                            raise ValueError(f"Conflicting result mask at {producer['pc']:#x}")
                    info["status"][producer["pc"]] = mask
                    digest_rows.append(
                        f"S:{producer['pc']:08x}:{producer['opcode']:08x}:{expression}")

        # Snapshot only overlapping producer-to-read intervals (plus a bound
        # sticky-status producer that would otherwise replace the pending MAC).
        positions = [(records.index(producer), records.index(read))
                     for producer, read, _ in entries]
        snapshots = set()
        for index, (start, end) in enumerate(positions):
            if any(start < records.index(_instruction_at(records, pc)) < end
                   for pc in info["status"]):
                snapshots.add(index)
            for other, (other_start, other_end) in enumerate(positions):
                if index != other and max(start, other_start) < min(end, other_end):
                    snapshots.add(index)
                    snapshots.add(other)
        for index, (producer, read, mask) in enumerate(entries):
            slot = info["slots"] if index in snapshots else None
            if slot is not None:
                info["slots"] += 1
                info["consumers"][read["pc"]] = slot
            info["producers"][producer["pc"]] = (mask, slot)

        if info["producers"] or info["status"]:
            audit[name] = info

    if not strict:
        return audit

    if result_read_count != RESULT_READS or set(seen_reads) != set(MAC_READ_EXCEPTIONS):
        raise ValueError("Pinned CFC2 MAC read count or exclusions changed")
    selected_count = sum(len(info["producers"]) for info in audit.values())
    if selected_count != RESULT_PRODUCERS or len(selected_producers) != RESULT_PRODUCERS:
        raise ValueError("Pinned CFC2 arithmetic producer count changed")
    if result_distances != {0x14: RESULT_AT_14, 0x18: RESULT_AT_18}:
        raise ValueError("Pinned CFC2 producer instruction spacing changed")
    fingerprint = hashlib.sha256(
        ("\n".join(sorted(digest_rows)) + "\n").encode("utf-8")).hexdigest()
    if fingerprint != RESULT_FINGERPRINT:
        raise ValueError("Pinned CFC2 arithmetic sequence fingerprint changed")
    return audit


def _gameplay_minmax(text, pc, opcode, operation, fd, ft):
    if len(re.findall(rf"^    // 0x{pc:x}:", text, re.MULTILINE)) != 1:
        raise ValueError(f"Pinned gameplay min/max instruction duplicated/missing at {pc:#x}")
    left = f"ctx->vu0_vf[{fd}]"
    right = f"ctx->vu0_vf[{ft}]"
    body = (f"{{ __m128 res = _mm_{operation}_ps({left}, {right}); "
            "__m128i mask = _mm_set_epi32(0, -1, -1, -1); "
            f"{left} = _mm_blendv_ps({left}, res, _mm_castsi128_ps(mask)); }}")
    pattern = re.compile(
        rf"(?P<comment>    // 0x{pc:x}: 0x{opcode:x}  [^\n]+\n)"
        + re.escape(f"    ctx->pc = 0x{pc:x}u;\n    {body}"))
    if len(list(pattern.finditer(text))) != 1:
        raise ValueError(f"Pinned gameplay min/max instruction shape changed at {pc:#x}")
    replacement = (rf"\g<comment>    ctx->pc = 0x{pc:x}u;" + "\n"
                   f"    {left} = drakengard::eeVu0MinMaxXyz({left}, {right}, "
                   f"{'true' if operation == 'max' else 'false'});")
    return pattern.sub(lambda m: m.expand(replacement), text, count=1)


def _grid_sub(text, binding):
    pc, opcode, fs, ft, broadcast, blend = binding
    if len(re.findall(rf"^    // 0x{pc:x}:", text, re.MULTILINE)) != 1:
        raise ValueError(f"Pinned macro-VU SUB identity duplicated/missing at {pc:#x}")
    left = f"ctx->vu0_vf[{fs}]"
    right = f"ctx->vu0_vf[{ft}]"
    if broadcast:
        right = f"_mm_shuffle_ps({right}, {right}, _MM_SHUFFLE(0,0,0,0))"
    # The pinned emitter has two spellings of the same destination blend.
    body = (f"{{ __m128 res = PS2_VSUB({left}, {right}); "
            "__m128i mask = _mm_set_epi32(-1, -1, -1, -1); "
            f"ctx->vu0_vf[0] = {blend}(ctx->vu0_vf[0], res, _mm_castsi128_ps(mask)); }}")
    pattern = re.compile(
        rf"(?P<comment>    // 0x{pc:x}: 0x{opcode:x}  [^\n]+\n)"
        + re.escape(f"    ctx->pc = 0x{pc:x}u;\n    {body}"))
    matches = list(pattern.finditer(text))
    if len(matches) != 1:
        raise ValueError(f"Pinned macro-VU SUB shape changed at {pc:#x}")
    replacement = (matches[0].group("comment") + f"    ctx->pc = 0x{pc:x}u;\n"
                   f"    drakengard::eeVu0Sub(ctx, 0u, 15u, {left}, {right});")
    return pattern.sub(lambda _: replacement, text, count=1)


_SEMANTIC_INSTRUCTION = re.compile(
    r"^(?P<indent>[ \t]*)//[ \t]*0x(?P<pc>[0-9a-fA-F]+):[ \t]*0x(?P<word>[0-9a-fA-F]+)"
    r"[ \t]+(?P<mnemonic>[A-Za-z.][A-Za-z0-9.]*)[ \t]*(?P<operands>[^\r\n]*?)[ \t]*$"
)
_WORD_ANNOTATION = re.compile(
    r"^[ \t]*(?P<literal>0x[0-9a-fA-F]+)[ \t]+#[ \t]*"
    r"(?P<mnemonic>[A-Za-z][A-Za-z0-9.]*)\b"
)
_SEMANTIC_PC = re.compile(r"^[ \t]*ctx->pc = 0x(?P<pc>[0-9a-fA-F]+)u;[ \t]*$")
_FPU_ADDSUB = {
    "add.s": (0x00, "add", "set"),
    "sub.s": (0x01, "sub", "set"),
    "adda.s": (0x18, "add", "acc"),
    "suba.s": (0x19, "sub", "acc"),
    "madd.s": (0x1C, "add", "madd"),
    "msub.s": (0x1D, "sub", "madd"),
    "madda.s": (0x1E, "add", "maddacc"),
    "msuba.s": (0x1F, "sub", "maddacc"),
}
_VU_FTOI_CODES = {
    "vftoi0": (0x14, 0),
    "vftoi4": (0x15, 4),
    "vftoi12": (0x16, 12),
    "vftoi15": (0x17, 15),
}


def _vu_special2(word):
    if (((word >> 26) & 0x3F) != 0x12 or
            ((word >> 21) & 0x1F) < 0x10 or (word & 0x3F) < 0x3C):
        raise ValueError("Unexpected macro-VU instruction encoding")
    return (((word >> 6) & 0x1F) << 2) | (word & 0x3)


def _vu_field_suffix(mask):
    return "".join(letter for bit, letter in ((8, "x"), (4, "y"), (2, "z"), (1, "w"))
                   if mask & bit)


def _vu_mask_args(mask):
    return ", ".join("-1" if mask & bit else "0" for bit in (1, 2, 4, 8))


def _expect_vu_mnemonic(mnemonic, base, mask=None):
    expected = base if mask is None else f"{base}.{_vu_field_suffix(mask)}"
    if mnemonic != expected:
        raise ValueError("Macro-VU mnemonic does not match its encoding")


def _u32_literal(text):
    value = int(text, 16) if text.lower().startswith("0x") else int(text)
    if not 0 <= value <= 0xFFFFFFFF:
        raise ValueError("Unexpected generated address literal")
    return value


def _sign_extended_u32(imm16):
    return (imm16 - 0x10000 if imm16 & 0x8000 else imm16) & 0xFFFFFFFF


def _normalize_address_constant(text):
    value = _u32_literal(text.rstrip("uU"))
    masked = value & ~0xF
    return text if masked == value else f"0x{masked:x}u"


def _replace_address_constant(expr, literal):
    normalized = _normalize_address_constant(literal)
    if normalized == literal:
        return expr
    return re.sub(rf"(?<![0-9A-Za-z_]){re.escape(literal)}(?![0-9A-Za-z_])",
                  lambda _: normalized, expr)


def _fpu_addsub_expr(mnemonic, word, expr):
    if ((word >> 26) & 0x3F) != 0x11 or ((word >> 21) & 0x1F) != 0x10:
        raise ValueError("Unexpected EE FPU ADD/SUB encoding")
    funct, operation, shape = _FPU_ADDSUB[mnemonic]
    if (word & 0x3F) != funct:
        raise ValueError("EE FPU mnemonic does not match its encoding")
    fs, ft, fd = (word >> 11) & 31, (word >> 16) & 31, (word >> 6) & 31
    old_macro = "FPU_ADD_S" if operation == "add" else "FPU_SUB_S"
    helper = "drakengard::eeFpuAddS" if operation == "add" else "drakengard::eeFpuSubS"
    if shape == "set":
        match = re.fullmatch(
            rf"ctx->f\[(?P<fd>\d+)\] = {old_macro}\(ctx->f\[(?P<fs>\d+)\], "
            rf"ctx->f\[(?P<ft>\d+)\]\);(?P<tail>.*)", expr)
        if match is None or int(match["fd"]) != fd or int(match["fs"]) != fs or \
                int(match["ft"]) != ft:
            raise ValueError("Unexpected EE FPU ADD/SUB emission")
    elif shape == "acc":
        match = re.fullmatch(
            rf"FPU_SET_ACC\(ctx, {old_macro}\(ctx->f\[(?P<fs>\d+)\], "
            rf"ctx->f\[(?P<ft>\d+)\]\)\);(?P<tail>.*)", expr)
        if match is None or int(match["fs"]) != fs or int(match["ft"]) != ft:
            raise ValueError("Unexpected EE FPU accumulate emission")
    elif shape == "madd":
        match = re.fullmatch(
            rf"ctx->f\[(?P<fd>\d+)\] = {old_macro}\(ctx->f_acc, "
            rf"FPU_MUL_S\(ctx->f\[(?P<fs>\d+)\], ctx->f\[(?P<ft>\d+)\]\)\);(?P<tail>.*)",
            expr)
        if match is None or int(match["fd"]) != fd or int(match["fs"]) != fs or \
                int(match["ft"]) != ft:
            raise ValueError("Unexpected EE FPU multiply-add emission")
    else:
        match = re.fullmatch(
            rf"FPU_SET_ACC\(ctx, {old_macro}\(ctx->f_acc, "
            rf"FPU_MUL_S\(ctx->f\[(?P<fs>\d+)\], ctx->f\[(?P<ft>\d+)\]\)\)\);(?P<tail>.*)",
            expr)
        if match is None or int(match["fs"]) != fs or int(match["ft"]) != ft:
            raise ValueError("Unexpected EE FPU multiply-add accumulate emission")
    if expr.count(old_macro + "(") != 1:
        raise ValueError("Unexpected EE FPU ADD/SUB macro count")
    return expr.replace(old_macro + "(", helper + "(", 1), "ee_vu0_ops.h"


def _mov_cond_expr(mnemonic, word, expr):
    expected = 0x0A if mnemonic == "movz" else 0x0B
    if ((word >> 26) & 0x3F) != 0 or (word & 0x3F) != expected:
        raise ValueError("EE MOVZ/MOVN encoding does not match its mnemonic")
    rs, rt, rd = (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
    match = re.fullmatch(
        r"if \(GPR_U64\(ctx, (?P<rt>\d+)\) (?P<op>==|!=) 0\) "
        r"SET_GPR_VEC\(ctx, (?P<rd>\d+), GPR_VEC\(ctx, (?P<rs>\d+)\)\);(?P<tail>.*)",
        expr)
    condition = "==" if mnemonic == "movz" else "!="
    if match is None or int(match["rt"]) != rt or match["op"] != condition or \
            int(match["rd"]) != rd or int(match["rs"]) != rs:
        raise ValueError("Unexpected EE MOVZ/MOVN emission")
    return (f"if (GPR_U64(ctx, {rt}) {condition} 0) "
            f"SET_GPR_U64(ctx, {rd}, GPR_U64(ctx, {rs}));{match['tail']}"), None


def _addi_expr(word, expr):
    if ((word >> 26) & 0x3F) != 0x08:
        raise ValueError("Unexpected EE ADDI encoding")
    rs, rt = (word >> 21) & 31, (word >> 16) & 31
    immediate = _sign_extended_u32(word & 0xFFFF)
    match = re.fullmatch(
        r"\{ uint32_t tmp; bool ov; ADD32_OV\(GPR_U32\(ctx, (?P<rs>\d+)\), "
        r"\(int32_t\)(?P<imm>\d+), tmp, ov\); if \(ov\) "
        r"runtime->SignalException\(ctx, EXCEPTION_INTEGER_OVERFLOW\); else "
        r"SET_GPR_S32\(ctx, (?P<rt>\d+), \(int32_t\)tmp\); \}(?P<tail>.*)", expr)
    if match is None or int(match["rs"]) != rs or int(match["rt"]) != rt or \
            _u32_literal(match["imm"]) != immediate:
        raise ValueError("Unexpected EE ADDI emission")
    return (f"{{ uint32_t tmp; bool ov; tmp = drakengard::eeAdd32Overflow("
            f"GPR_U32(ctx, {rs}), (uint32_t)(int32_t){match['imm']}, ov); if (ov) "
            f"runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW); else "
            f"SET_GPR_S32(ctx, {rt}, (int32_t)tmp); }}{match['tail']}"), "ee_vu0_ops.h"


def _daddiu_expr(word, expr):
    if ((word >> 26) & 0x3F) != 0x19:
        raise ValueError("Unexpected EE DADDIU encoding")
    rs, rt = (word >> 21) & 31, (word >> 16) & 31
    immediate = _sign_extended_u32(word & 0xFFFF)
    match = re.fullmatch(
        r"SET_GPR_S64\(ctx, (?P<rt>\d+), \(int64_t\)GPR_S64\(ctx, (?P<rs>\d+)\) "
        r"\+ \(int64_t\)\(int32_t\)(?P<imm>\d+)\);(?P<tail>.*)", expr)
    if match is None or int(match["rs"]) != rs or int(match["rt"]) != rt or \
            _u32_literal(match["imm"]) != immediate:
        raise ValueError("Unexpected EE DADDIU emission")
    return (f"SET_GPR_U64(ctx, {rt}, (uint64_t)GPR_U64(ctx, {rs}) + "
            f"(uint64_t)(int64_t)(int32_t){match['imm']});{match['tail']}"), None


def _dadd_expr(word, expr):
    if ((word >> 26) & 0x3F) != 0 or (word & 0x3F) != 0x2C:
        raise ValueError("Unexpected EE DADD encoding")
    rs, rt, rd = (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
    match = re.fullmatch(
        r"\{ int64_t a = \(int64_t\)GPR_S64\(ctx, (?P<rs>\d+)\); "
        r"int64_t b = \(int64_t\)GPR_S64\(ctx, (?P<rt>\d+)\); "
        r"int64_t r = a \+ b; if \(\(\(a \^ b\) >= 0\) && \(\(a \^ r\) < 0\)\) "
        r"runtime->SignalException\(ctx, EXCEPTION_INTEGER_OVERFLOW\); else "
        r"SET_GPR_S64\(ctx, (?P<rd>\d+), r\); \}(?P<tail>.*)", expr)
    if match is None or int(match["rs"]) != rs or int(match["rt"]) != rt or \
            int(match["rd"]) != rd:
        raise ValueError("Unexpected EE DADD emission")
    return (f"{{ uint64_t result; bool overflow; result = "
            f"drakengard::eeAdd64Overflow(GPR_U64(ctx, {rs}), GPR_U64(ctx, {rt}), "
            f"overflow); if (overflow) runtime->SignalException(ctx, "
            f"EXCEPTION_INTEGER_OVERFLOW); else SET_GPR_U64(ctx, {rd}, result); }}"
            f"{match['tail']}"), "ee_vu0_ops.h"


def _quadword_expr(mnemonic, word, expr):
    opcode = (word >> 26) & 0x3F
    expected_opcode = {"lq": 0x1E, "sq": 0x1F, "lqc2": 0x36, "sqc2": 0x3E}[mnemonic]
    if opcode != expected_opcode:
        raise ValueError("EE quadword mnemonic does not match its encoding")
    base_reg = (word >> 21) & 31
    rt_reg = (word >> 16) & 31
    immediate = _sign_extended_u32(word & 0xFFFF)
    if mnemonic in ("lq", "lqc2"):
        if mnemonic == "lq":
            dyn = (r"SET_GPR_VEC\(ctx, (?P<reg>\d+), READ128\((?P<addr>"
                   r"ADD32\(GPR_U32\(ctx, (?P<base>\d+)\), (?P<imm>\d+)\))\)\);(?P<tail>.*)")
            fast = r"SET_GPR_VEC\(ctx, (?P<reg>\d+), FAST_READ128\((?P<addr>0x[0-9a-fA-F]+u?)\)\);(?P<tail>.*)"
            load = (r"SET_GPR_VEC\(ctx, (?P<reg>\d+), runtime->Load128\("
                    r"rdram, ctx, (?P<addr>0x[0-9a-fA-F]+u?)\)\);(?P<tail>.*)")
        else:
            dyn = (r"ctx->vu0_vf\[(?P<reg>\d+)\] = _mm_castsi128_ps\(READ128\("
                   r"(?P<addr>ADD32\(GPR_U32\(ctx, (?P<base>\d+)\), "
                   r"(?P<imm>\d+)\))\)\);(?P<tail>.*)")
            fast = (r"ctx->vu0_vf\[(?P<reg>\d+)\] = _mm_castsi128_ps\("
                    r"FAST_READ128\((?P<addr>0x[0-9a-fA-F]+u?)\)\);(?P<tail>.*)")
            load = None
        for pattern, mode in ((dyn, "dynamic"), (fast, "constant"), (load, "constant")):
            if pattern is None:
                continue
            match = re.fullmatch(pattern, expr)
            if match is None:
                continue
            if int(match["reg"]) != rt_reg:
                raise ValueError("EE quadword load destination mismatch")
            if mode == "dynamic":
                if int(match["base"]) != base_reg or \
                        _u32_literal(match["imm"]) != immediate:
                    raise ValueError("EE quadword load address mismatch")
                return (expr[:match.start("addr")] +
                        f"(({match.group('addr')}) & ~0xFu)" +
                        expr[match.end("addr"):]), None
            return _replace_address_constant(expr, match["addr"]), None
        raise ValueError("Unexpected EE quadword load emission")
    if mnemonic == "sq":
        dyn = (r"WRITE128\((?P<addr>ADD32\(GPR_U32\(ctx, (?P<base>\d+)\), "
               r"(?P<imm>\d+)\)), GPR_VEC\(ctx, (?P<reg>\d+)\)\);(?P<tail>.*)")
        store = (r"runtime->Store128\(rdram, ctx, (?P<addr>0x[0-9a-fA-F]+u?), "
                 r"GPR_VEC\(ctx, (?P<reg>\d+)\)\);(?P<tail>.*)")
        value = r"GPR_VEC\(ctx, (?P<reg>\d+)\)"
    else:
        dyn = (r"WRITE128\((?P<addr>ADD32\(GPR_U32\(ctx, (?P<base>\d+)\), "
               r"(?P<imm>\d+)\)), _mm_castps_si128\(ctx->vu0_vf\[(?P<reg>\d+)\]\)\);"
               r"(?P<tail>.*)")
        store = (r"runtime->Store128\(rdram, ctx, (?P<addr>0x[0-9a-fA-F]+u?), "
                 r"_mm_castps_si128\(ctx->vu0_vf\[(?P<reg>\d+)\]\)\);(?P<tail>.*)")
        value = r"_mm_castps_si128\(ctx->vu0_vf\[(?P<reg>\d+)\]\)"
    match = re.fullmatch(dyn, expr)
    if match is not None:
        if int(match["base"]) != base_reg or _u32_literal(match["imm"]) != immediate or \
                int(match["reg"]) != rt_reg:
            raise ValueError("EE quadword store address/source mismatch")
        return (expr[:match.start("addr")] + f"(({match.group('addr')}) & ~0xFu)" +
                expr[match.end("addr"):]), None
    match = re.fullmatch(store, expr)
    if match is not None:
        if int(match["reg"]) != rt_reg:
            raise ValueError("EE quadword store source mismatch")
        return _replace_address_constant(expr, match["addr"]), None
    trace = re.fullmatch(
        rf"do \{{ __m128i _value = \((?P<value>{value})\); "
        r"const uint64_t _lo = static_cast<uint64_t>\(PS2_EXTRACT_EPI64_0\(_value\)\); "
        r"const uint64_t _hi = static_cast<uint64_t>\(PS2_EXTRACT_EPI64_1\(_value\)\); "
        r"ps2TraceGuestWrite\(rdram, (?P<a1>0x[0-9a-fA-F]+u?), 16u, _lo, _hi, "
        r"\"WRITE128\", ctx\); FAST_WRITE128\((?P<a2>0x[0-9a-fA-F]+u?), _value\); \} "
        r"while \(0\);(?P<tail>.*)", expr)
    if trace is None or int(trace["reg"]) != rt_reg:
        raise ValueError("Unexpected EE quadword store emission")
    result = expr
    for literal in dict.fromkeys((trace["a1"], trace["a2"])):
        result = _replace_address_constant(result, literal)
    return result, None


def _vu_macro_expr(mnemonic, word, expr):
    if mnemonic == "vdiv":
        _expect_vu_mnemonic(mnemonic, "vdiv")
        if _vu_special2(word) != 0x38:
            raise ValueError("Unexpected VDIV encoding")
        fs, ft = (word >> 11) & 31, (word >> 16) & 31
        fsf, ftf = (word >> 21) & 3, (word >> 23) & 3
        match = re.fullmatch(
            r"\{ float fs = _mm_cvtss_f32\(_mm_shuffle_ps\(ctx->vu0_vf\[(?P<fs>\d+)\], "
            r"ctx->vu0_vf\[(?P=fs)\], _MM_SHUFFLE\(0,0,0,(?P<fsf>\d)\)\)\); "
            r"float ft = _mm_cvtss_f32\(_mm_shuffle_ps\(ctx->vu0_vf\[(?P<ft>\d+)\], "
            r"ctx->vu0_vf\[(?P=ft)\], _MM_SHUFFLE\(0,0,0,(?P<ftf>\d)\)\)\); "
            r"ctx->vu0_q = \(ft != 0\.0f\) \? \(fs / ft\) : 0\.0f; \}(?P<tail>.*)",
            expr)
        if match is None or int(match["fs"]) != fs or int(match["ft"]) != ft or \
                int(match["fsf"]) != fsf or int(match["ftf"]) != ftf:
            raise ValueError("Unexpected VDIV emission")
        old = "ctx->vu0_q = (ft != 0.0f) ? (fs / ft) : 0.0f;"
        new = "ctx->vu0_q = drakengard::eeVu0Divide(ctx->vu0_status, fs, ft);"
        return expr.replace(old, new, 1), "ee_vu0_ops.h"
    if mnemonic == "vrsqrt":
        _expect_vu_mnemonic(mnemonic, "vrsqrt")
        if _vu_special2(word) != 0x3A:
            raise ValueError("Unexpected VRSQRT encoding")
        fs, ft = (word >> 11) & 31, (word >> 16) & 31
        fsf, ftf = (word >> 21) & 3, (word >> 23) & 3
        match = re.fullmatch(
            r"\{ float ft = _mm_cvtss_f32\(_mm_shuffle_ps\(ctx->vu0_vf\[(?P<ft>\d+)\], "
            r"ctx->vu0_vf\[(?P=ft)\], _MM_SHUFFLE\(0,0,0,(?P<ftf>\d)\)\)\); "
            r"ctx->vu0_q = \(ft > 0\.0f\) \? \(1\.0f / sqrtf\(ft\)\) : 0\.0f; \}"
            r"(?P<tail>.*)", expr)
        if match is None or int(match["ft"]) != ft or int(match["ftf"]) != ftf:
            raise ValueError("Unexpected VRSQRT emission")
        body = (
            f"{{ float fs = _mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[{fs}], "
            f"ctx->vu0_vf[{fs}], _MM_SHUFFLE(0,0,0,{fsf}))); "
            f"float ft = _mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[{ft}], "
            f"ctx->vu0_vf[{ft}], _MM_SHUFFLE(0,0,0,{ftf}))); "
            f"ctx->vu0_q = drakengard::eeVu0Rsqrt(ctx->vu0_status, fs, ft); }}")
        return body + match["tail"], "ee_vu0_ops.h"
    if mnemonic == "vsqrt":
        if _vu_special2(word) != 0x39:
            raise ValueError("Unexpected VSQRT encoding")
        ft = (word >> 16) & 31
        ftf = (word >> 23) & 3
        old = (
            f"{{ float ft = _mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[{ft}], "
            f"ctx->vu0_vf[{ft}], _MM_SHUFFLE(0,0,0,{ftf}))); "
            f"ctx->vu0_q = sqrtf(std::max(0.0f, ft)); }}")
        match = re.fullmatch(re.escape(old) + r"(?P<tail>.*)", expr)
        if match is None:
            raise ValueError("Unexpected VSQRT emission")
        body = (
            f"{{ float ft = _mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[{ft}], "
            f"ctx->vu0_vf[{ft}], _MM_SHUFFLE(0,0,0,{ftf}))); "
            f"ctx->vu0_q = drakengard::eeVu0Sqrt(ctx->vu0_status, ft); }}")
        return body + match["tail"], "ee_vu0_ops.h"
    if mnemonic.startswith("vclipw"):
        mask = (word >> 21) & 0xF
        _expect_vu_mnemonic(mnemonic, "vclipw", mask)
        if _vu_special2(word) != 0x1F or (word & 3) != 3:
            raise ValueError("Unexpected VCLIP encoding")
        fs, ft = (word >> 11) & 31, (word >> 16) & 31
        old = (
            f"{{ __m128 fs = ctx->vu0_vf[{fs}]; __m128 ft = _mm_shuffle_ps("
            f"ctx->vu0_vf[{ft}], ctx->vu0_vf[{ft}], _MM_SHUFFLE(3,3,3,3)); "
            f"__m128 neg_ft = _mm_xor_ps(ft, _mm_castsi128_ps(_mm_set1_epi32("
            f"0x80000000))); __m128 gt = _mm_cmpgt_ps(fs, ft); __m128 lt = "
            f"_mm_cmplt_ps(fs, neg_ft); uint32_t gt_mask = (uint32_t)"
            f"_mm_movemask_ps(gt); uint32_t lt_mask = (uint32_t)_mm_movemask_ps(lt); "
            f"uint32_t flags = ((lt_mask & 0x1) << 0) | ((gt_mask & 0x1) << 1) | "
            f"((lt_mask & 0x2) << 1) | ((gt_mask & 0x2) << 2) | "
            f"((lt_mask & 0x4) << 2) | ((gt_mask & 0x4) << 3); "
            f"ctx->vu0_clip_flags = ((ctx->vu0_clip_flags << 6) | (flags & 0x3F)) "
            f"& 0xFFFFFF; }}")
        match = re.fullmatch(re.escape(old) + r"(?P<tail>.*)", expr)
        if match is None:
            raise ValueError("Unexpected VCLIP emission")
        body = (
            f"{{ alignas(16) float fs[4]; alignas(16) float ft[4]; "
            f"_mm_store_ps(fs, ctx->vu0_vf[{fs}]); "
            f"_mm_store_ps(ft, ctx->vu0_vf[{ft}]); "
            f"ctx->vu0_clip_flags = ((ctx->vu0_clip_flags << 6) | "
            f"drakengard::eeVu0ClipJudge(fs, ft[3])) & 0xFFFFFFu; }}")
        return body + match["tail"], "ee_vu0_ops.h"
    base = mnemonic.split(".")[0]
    if base in _VU_FTOI_CODES:
        special2_code, shift = _VU_FTOI_CODES[base]
        mask = (word >> 21) & 0xF
        _expect_vu_mnemonic(mnemonic, base, mask)
        if _vu_special2(word) != special2_code:
            raise ValueError("Unexpected VFTOI encoding")
        src, dst = (word >> 11) & 31, (word >> 16) & 31
        match = re.fullmatch(
            r"\{ __m128 src = ctx->vu0_vf\[(?P<src>\d+)\]; src = _mm_mul_ps\("
            r"src, _mm_set1_ps\((?P<scale>[0-9]+\.0)f\)\); __m128i res_i = "
            r"_mm_cvttps_epi32\(src\); __m128 res = _mm_castsi128_ps\(res_i\); "
            r"__m128i mask = _mm_set_epi32\((?P<mask>[-0-9, ]*)\); "
            r"ctx->vu0_vf\[(?P<dst>\d+)\] = _mm_blendv_ps\(ctx->vu0_vf\[(?P=dst)\], "
            r"res, _mm_castsi128_ps\(mask\)\); \}(?P<tail>.*)", expr)
        scale = f"{1 << shift}.0"
        if match is None or int(match["src"]) != src or int(match["dst"]) != dst or \
                match["scale"] != scale or match["mask"] != _vu_mask_args(mask):
            raise ValueError("Unexpected VFTOI emission")
        body = (
            f"{{ __m128 res = drakengard::eeVu0Ftoi(ctx->vu0_vf[{src}], {scale}f); "
            f"__m128i mask = _mm_set_epi32({_vu_mask_args(mask)}); "
            f"ctx->vu0_vf[{dst}] = _mm_blendv_ps(ctx->vu0_vf[{dst}], res, "
            f"_mm_castsi128_ps(mask)); }}")
        return body + match["tail"], "ee_vu0_ops.h"
    if base == "vabs":
        mask = (word >> 21) & 0xF
        _expect_vu_mnemonic(mnemonic, "vabs", mask)
        if _vu_special2(word) != 0x1D:
            raise ValueError("Unexpected VABS encoding")
        src, dst = (word >> 11) & 31, (word >> 16) & 31
        match = re.fullmatch(
            r"\{ __m128 res = _mm_and_ps\(ctx->vu0_vf\[(?P<src>\d+)\], "
            r"_mm_castsi128_ps\(_mm_set1_epi32\(0x7FFFFFFF\)\)\); "
            r"__m128i mask = _mm_set_epi32\((?P<mask>[-0-9, ]*)\); "
            r"ctx->vu0_vf\[(?P<dst>\d+)\] = _mm_blendv_ps\(ctx->vu0_vf\[(?P=dst)\], "
            r"res, _mm_castsi128_ps\(mask\)\); \}(?P<tail>.*)", expr)
        if match is None or int(match["src"]) != src or int(match["dst"]) != dst or \
                match["mask"] != _vu_mask_args(mask):
            raise ValueError("Unexpected VABS emission")
        body = (
            f"{{ __m128 res = drakengard::eeVu0Abs(ctx->vu0_vf[{src}]); "
            f"__m128i mask = _mm_set_epi32({_vu_mask_args(mask)}); "
            f"ctx->vu0_vf[{dst}] = _mm_blendv_ps(ctx->vu0_vf[{dst}], res, "
            f"_mm_castsi128_ps(mask)); }}")
        return body + match["tail"], "ee_vu0_ops.h"
    if base == "vlqi":
        mask = (word >> 21) & 0xF
        _expect_vu_mnemonic(mnemonic, "vlqi", mask)
        if _vu_special2(word) != 0x34:
            raise ValueError("Unexpected VLQI encoding")
        base_reg, ft = (word >> 11) & 31, (word >> 16) & 31
        match = re.fullmatch(
            r"\{ uint32_t addr = \(\(uint32_t\)\(ctx->vi\[(?P<base>\d+)\] & 0x3FF\)\) << 4; "
            r"__m128 res = _mm_castsi128_ps\(READ128\(addr\)\); "
            r"__m128i mask = _mm_set_epi32\((?P<mask>[-0-9, ]*)\); "
            r"ctx->vu0_vf\[(?P<ft>\d+)\] = _mm_blendv_ps\(ctx->vu0_vf\[(?P=ft)\], res, "
            r"_mm_castsi128_ps\(mask\)\); ctx->vi\[(?P=base)\] = "
            r"\(ctx->vi\[(?P=base)\] \+ 1\) & 0x3FF; \}(?P<tail>.*)", expr)
        if match is None or int(match["base"]) != base_reg or int(match["ft"]) != ft or \
                match["mask"] != _vu_mask_args(mask):
            raise ValueError("Unexpected VLQI emission")
        body = (f"{{ drakengard::eeVu0QwordLoad(ctx, runtime, {ft}u, {base_reg}u, "
                f"{mask}u, false, true); }}")
        return body + match["tail"], "ee_vu0_ops.h"
    if base == "vsqi":
        mask = (word >> 21) & 0xF
        _expect_vu_mnemonic(mnemonic, "vsqi", mask)
        if _vu_special2(word) != 0x35:
            raise ValueError("Unexpected VSQI encoding")
        old_base, old_src = (word >> 11) & 31, (word >> 16) & 31
        match = re.fullmatch(
            r"\{ uint32_t addr = \(\(uint32_t\)\(ctx->vi\[(?P<base>\d+)\] & 0x3FF\)\) << 4; "
            r"__m128i old_val = READ128\(addr\); __m128 res = _mm_blendv_ps\("
            r"_mm_castsi128_ps\(old_val\), ctx->vu0_vf\[(?P<src>\d+)\], "
            r"_mm_castsi128_ps\(_mm_set_epi32\((?P<mask>[-0-9, ]*)\)\)\); "
            r"WRITE128\(addr, _mm_castps_si128\(res\)\); ctx->vi\[(?P=base)\] = "
            r"\(ctx->vi\[(?P=base)\] \+ 1\) & 0x3FF; \}(?P<tail>.*)", expr)
        if match is None or int(match["base"]) != old_base or \
                int(match["src"]) != old_src or match["mask"] != _vu_mask_args(mask):
            raise ValueError("Unexpected VSQI emission")
        # VSQI sources VF from fs (rd) and addresses via it (rt), as in the VU ISA.
        body = (f"{{ drakengard::eeVu0QwordStore(ctx, runtime, {old_base}u, "
                f"{old_src}u, {mask}u, false, true); }}")
        return body + match["tail"], "ee_vu0_ops.h"
    return None, None


def _ctc2_expr(mnemonic, word, expr):
    if not mnemonic.startswith("ctc2"):
        return None, None
    if ((word >> 26) & 0x3F) != 0x12 or ((word >> 21) & 0x1F) != 0x06:
        return None, None
    if ((word >> 11) & 31) != 20:
        return None, None
    rt = (word >> 16) & 31
    match = re.fullmatch(
        r"ctx->vu0_r = _mm_castsi128_ps\(_mm_set1_epi32\(static_cast<int32_t>\("
        r"GPR_U32\(ctx, (?P<rt>\d+)\)\)\)\);(?P<tail>.*)", expr)
    if match is not None:
        if int(match["rt"]) != rt:
            raise ValueError("CTC2 R source register mismatch")
        return (f"ctx->vu0_r = _mm_castsi128_ps(_mm_set1_epi32(static_cast<int32_t>("
                f"0x3F800000u | (GPR_U32(ctx, {rt}) & 0x007FFFFFu))));{match['tail']}"), None
    if "0x3F800000u | (GPR_U32(ctx," in expr:
        return expr, None
    raise ValueError("Unexpected CTC2 R emission")


def _transform_semantics_expr(mnemonic, word, expr, name):
    if mnemonic in _FPU_ADDSUB:
        return _fpu_addsub_expr(mnemonic, word, expr)
    if mnemonic in ("movz", "movn"):
        return _mov_cond_expr(mnemonic, word, expr)
    if mnemonic == "addi":
        return _addi_expr(word, expr)
    if mnemonic == "daddiu":
        return _daddiu_expr(word, expr)
    if mnemonic == "dadd":
        return _dadd_expr(word, expr)
    if mnemonic in ("lq", "sq", "lqc2", "sqc2"):
        return _quadword_expr(mnemonic, word, expr)
    if mnemonic.startswith("ctc2"):
        return _ctc2_expr(mnemonic, word, expr)
    return _vu_macro_expr(mnemonic, word, expr)


def _vrnext_replacement(lines, comment_line, start_line, word, name):
    if _vu_special2(word) != 0x40:
        raise ValueError("Unexpected VRNEXT encoding")
    mask = (word >> 21) & 0xF
    mnemonic = _SEMANTIC_INSTRUCTION.fullmatch(
        lines[comment_line].rstrip("\r\n"))["mnemonic"].lower()
    _expect_vu_mnemonic(mnemonic, "vrnext", mask)
    rt = (word >> 16) & 31
    depth = 0
    end_line = None
    for index in range(start_line, len(lines)):
        line = lines[index]
        depth += line.count("{") - line.count("}")
        if index == start_line and depth == 0:
            raise ValueError("Malformed VRNEXT block")
        if depth == 0:
            end_line = index
            break
    if end_line is None:
        raise ValueError("Unterminated VRNEXT block")
    raw = "".join(lines[start_line:end_line + 1])
    normalized = [line.strip() for line in raw.splitlines()]
    expected = [
        "{",
        "uint32_t r_vals[4];",
        "_mm_storeu_si128((__m128i*)r_vals, _mm_castps_si128(ctx->vu0_r));",
        "",
        "// Simple LFSR-based random number generation (PS2-like behavior)",
        "uint32_t feedback = r_vals[0] ^ (r_vals[0] << 13) ^ (r_vals[1] >> 19) ^ "
        "(r_vals[2] << 7);",
        "r_vals[0] = r_vals[1];",
        "r_vals[1] = r_vals[2];",
        "r_vals[2] = r_vals[3];",
        "r_vals[3] = feedback;",
        "",
        "ctx->vu0_r = _mm_castsi128_ps(_mm_loadu_si128((__m128i*)r_vals));",
        "}",
    ]
    if normalized != expected:
        raise ValueError("Unexpected VRNEXT emission")
    indent = re.match(r"[ \t]*", lines[start_line]).group()
    line_ending = "\r\n" if lines[end_line].endswith("\r\n") else "\n"
    replacement = (f"{indent}{{ drakengard::eeVu0Rnext(ctx, {rt}u, {mask}u); }}"
                   f"{line_ending}")
    return end_line, replacement


def _prepare_generated_semantics(text, name):
    lines = text.splitlines(keepends=True)
    offsets = []
    position = 0
    for line in lines:
        offsets.append(position)
        position += len(line)
    replacements = []
    headers = set()
    index = 0
    while index < len(lines):
        content = lines[index].rstrip("\r\n")
        match = _SEMANTIC_INSTRUCTION.fullmatch(content)
        if match is None:
            index += 1
            continue
        body_index = index + 1
        if body_index < len(lines):
            pc_match = _SEMANTIC_PC.fullmatch(lines[body_index].rstrip("\r\n"))
            if pc_match is not None:
                if int(pc_match["pc"], 16) != int(match["pc"], 16):
                    raise ValueError("Instruction comment PC differs from PC assignment")
                body_index += 1
        if body_index >= len(lines):
            raise ValueError("Instruction comment has no body")
        mnemonic = match["mnemonic"].lower()
        word = int(match["word"], 16)
        if mnemonic == ".word":
            annotation = _WORD_ANNOTATION.match(match["operands"])
            if annotation is None:
                index = body_index + 1
                continue
            if _u32_literal(annotation["literal"]) != word:
                raise ValueError("Word annotation differs from instruction word")
            mnemonic = annotation["mnemonic"].lower()
            if mnemonic not in ("vsqrt", "vclipw.xyz"):
                index = body_index + 1
                continue
        if mnemonic.startswith("vrnext"):
            end_line, replacement = _vrnext_replacement(
                lines, index, body_index, word, name)
            replacements.append((offsets[body_index],
                                 offsets[end_line] + len(lines[end_line]), replacement))
            headers.add("ee_vu0_ops.h")
            index = end_line + 1
            continue
        body_raw = lines[body_index]
        body_content = body_raw.rstrip("\r\n")
        body_indent = re.match(r"[ \t]*", body_content).group()
        expr = body_content[len(body_indent):]
        new_expr, header = _transform_semantics_expr(mnemonic, word, expr, name)
        if new_expr is not None:
            if header:
                headers.add(header)
            if new_expr != expr:
                start = offsets[body_index] + len(body_indent)
                replacements.append((start, offsets[body_index] + len(body_content), new_expr))
        index = body_index + 1
    for start, end, replacement in reversed(replacements):
        text = text[:start] + replacement + text[end:]
    return text, headers


def _bind_result_flags(text, bindings):
    if not bindings:
        return text
    records = _instruction_records(text)
    edits = []
    producers = dict(bindings.get("producers", {}))
    for pc, mask in bindings.get("status", {}).items():
        if pc in producers and producers[pc][0] != mask:
            raise ValueError(f"Conflicting result mask at {pc:#x}")
        if pc not in producers:
            producers[pc] = (mask, None)

    for pc, (mask, slot) in producers.items():
        record = _instruction_at(records, pc)
        _, end = _result_expression(text, record)
        call = f"drakengard::eeVu0ResultFlags(ctx, 0x{mask:x}u, res)"
        if slot is None:
            call = f"(void){call};"
        else:
            call = (f"vu0_mac_snapshots[{slot}] = {call}; "
                    f"vu0_mac_snapshot_valid[{slot}] = true;")
        edits.append((end, " " + call))

    for pc, slot in bindings.get("consumers", {}).items():
        record = _instruction_at(records, pc)
        restore = (f"    if (vu0_mac_snapshot_valid[{slot}]) {{ "
                   f"ctx->vu0_mac_flags = vu0_mac_snapshots[{slot}]; "
                   f"vu0_mac_snapshot_valid[{slot}] = false; }}\n")
        edits.append((record["line_end"], restore))

    slots = bindings.get("slots", 0)
    if slots:
        functions = list(FUNCTION.finditer(text))
        if len(functions) != 1:
            raise ValueError("Generated function signature contract changed")
        declarations = (f"\n    uint32_t vu0_mac_snapshots[{slots}] = {{}};"
                        f"\n    bool vu0_mac_snapshot_valid[{slots}] = {{}};")
        edits.append((functions[0].end(), declarations))

    for offset, insertion in sorted(edits, reverse=True):
        text = text[:offset] + insertion + text[offset:]
    return text


def prepare_source(text, name, result_flags=None):
    """Pure transform. Accept originals only, so prepared text cannot hide drift."""
    if (MARKER in text or DISCARD in text or '"ee_vu0_sub.h"' in text or
            '"ee_vu0_minmax.h"' in text or '"ee_vu0_ops.h"' in text):
        raise ValueError("Expected original generated source, not a prepared unit")
    if OTHER_WRITE.search(text):
        raise ValueError("Unreviewed VF0 assignment operator")
    semantics, headers = _prepare_generated_semantics(text, name)
    changed = semantics != text
    text = semantics
    minmax = name in (ACTIVATION_UNIT, CLAMP_UNIT) or name in ACTOR_CLAMPS
    bound = _bind_result_flags(text, result_flags)
    changed |= bound != text
    text = bound
    if name == ACTIVATION_UNIT:
        text = _gameplay_minmax(text, 0x130848, 0x4bc2212f, "min", 4, 2)
        text = _gameplay_minmax(text, 0x13084c, 0x4bc3212b, "max", 4, 3)
        changed = True
    elif name == CLAMP_UNIT:
        text = _gameplay_minmax(text, 0x1b827c, 0x4bcd632f, "min", 12, 13)
        text = _gameplay_minmax(text, 0x1b8280, 0x4bce632b, "max", 12, 14)
        changed = True
    elif name in ACTOR_CLAMPS:
        first_pc = ACTOR_CLAMPS[name]
        text = _gameplay_minmax(text, first_pc, 0x4bc2086f, "min", 1, 2)
        text = _gameplay_minmax(text, first_pc + 4, 0x4bc3086b, "max", 1, 3)
        changed = True
    if name == GRID_UNIT:
        for binding in GRID_SUBS:
            text = _grid_sub(text, binding)
        changed = True
    if WRITE.search(text):
        functions = list(FUNCTION.finditer(text))
        if len(functions) != 1:
            raise ValueError("Generated function signature contract changed")
        simple = list(SIMPLE_WRITE.finditer(text))
        if len(simple) != len(WRITE.findall(text)):
            raise ValueError("Unreviewed multiline/compound VF0 assignment")
        for match in simple:
            if re.search(r"(?<![<>=!])=(?!=)", match.group("rhs")):
                raise ValueError("Unreviewed nested VF0 assignment")
        text = SIMPLE_WRITE.sub(lambda m: f'{DISCARD}({m.group("rhs")});', text)
        changed = True
    return (MARKER + '\n#include "ee_vu0_sub.h"\n'
            + ('#include "ee_vu0_minmax.h"\n' if minmax else '')
            + ('#include "ee_vu0_ops.h"\n' if "ee_vu0_ops.h" in headers else '')
            + text) if changed else text


def prepare(source, output, elf):
    # Verify before reading generated guest units or writing any output.
    if hashlib.sha256(elf.read_bytes()).hexdigest() != expected("elf"):
        raise ValueError("Unsupported input ELF SHA-256")
    source, output = source.resolve(), output.resolve()
    if (not output.is_relative_to(ROOT.resolve() / "build") or output == source
            or source.is_relative_to(output) or output.is_relative_to(source)):
        raise ValueError("Compiler units must remain private in build/ and outside the source")
    paths = sorted(source.glob("*.cpp"))
    if not any(path.name == GRID_UNIT for path in paths):
        raise ValueError("Missing pinned grid compiler unit")
    if not any(path.name == ACTIVATION_UNIT for path in paths):
        raise ValueError("Missing pinned activation compiler unit")
    if not any(path.name == CLAMP_UNIT for path in paths):
        raise ValueError("Missing pinned movement clamp compiler unit")
    for name in ACTOR_CLAMPS:
        if not any(path.name == name for path in paths):
            raise ValueError(f"Missing pinned actor clamp compiler unit: {name}")
    if not any(path.name == VCALLMSR_UNIT for path in paths):
        raise ValueError("Missing pinned VCALLMSR compiler unit")
    # Validate audited flag consumers before creating/replacing compiler units.
    result_flags = audit_source_batch(
        (path.name, path.read_text(encoding="utf-8")) for path in paths)
    prepared = []
    for path in paths:
        original = path.read_text(encoding="utf-8")
        content = prepare_source(
            correct_vcallmsr_source(correct_sqrt_sources(original), path.name),
            path.name, result_flags.get(path.name))
        if content != original:
            prepared.append((path.name, content))
    if output.exists() and {path.name for path in output.glob("*.cpp")} - {name for name, _ in prepared}:
        raise ValueError("Stale compiler units in output; choose a fresh build-local directory")
    output.mkdir(parents=True, exist_ok=True)
    changed = 0
    for name, content in prepared:
        destination = output / name
        if not destination.is_file() or destination.read_text(encoding="utf-8") != content:
            destination.write_text(content, encoding="utf-8")
            changed += 1
    return len(paths), changed


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--input-complete", action="store_true")
    parser.add_argument("--source", type=Path, default=ROOT / "generated/lift-011")
    parser.add_argument("--input", type=Path, default=ROOT / "work/local_input/boot.elf")
    args = parser.parse_args(argv)
    if not args.input_complete:
        parser.error("Confirm original inputs are complete with --input-complete")
    count, changed = prepare(args.source, args.output, args.input)
    print(f"Prepared {count} macro-VU compiler units; {changed} files updated")


if __name__ == "__main__":
    main()
