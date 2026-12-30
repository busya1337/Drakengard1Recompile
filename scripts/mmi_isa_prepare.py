import bisect
import hashlib
import re
import sys
from pathlib import Path
from types import MappingProxyType

INSTRUCTION_COMMENT = re.compile(
    r"^[ \t]*//[ \t]*0x(?P<pc>[0-9a-fA-F]+):[ \t]*0x(?P<word>[0-9a-fA-F]{1,8})"
    r"(?:[ \t]+(?P<mnemonic>[A-Za-z.][A-Za-z0-9.]*)\b(?P<operands>[^\r\n]*))?[ \t]*$"
)
INSTRUCTION_PREFIX = re.compile(r"^[ \t]*//[ \t]*0x")
SUPPORTED_COMMENT = re.compile(
    r"\b(?:pmulth|phmsbh|pmfhl\.(?:uw|lh)|pinteh)\b", re.IGNORECASE
)
PC_LINE = re.compile(
    r"^[ \t]*ctx->pc = 0x(?P<pc>[0-9a-fA-F]+)u;[ \t]*(?=\r?$)", re.MULTILINE
)

# Digests are SHA-256 of exact translator output after replacing only validated
# register-number spans with {RS}, {RT}, and {RD}; line endings alone are normalized.
# Provenance: public PS2Recomp commit eb8688b2fd191129f103a39543002c005b33409c,
# compiled and called with synthetic Instruction values, never derived from lift input.
PRODUCTION_FINGERPRINTS = MappingProxyType({
    "PMULTH": "5352a82b05dff78fbead96ddc1fc38d3cce99377c0fa0f41a6f340b53f4bafa3",
    "PHMSBH": "441d7dfa0ae8414f7b371643af3c7086f4df6de93244b3b038622384b972f1a7",
    "PMFHL.UW": "7fdb83695aa29edbee48a20986942e3e829f20ecc1678f28ebdea234773b2efc",
    "PMFHL.LH": "649362233987f05bf6d9339bb99c9ae8e58ab6e455d6d799f901a443fe825730",
    "PINTEH": "3a6cd9e8134e143d2ffab272a5fcd274edb7faa1fb16e9f11182818ac0467989",
})

_KIND_BY_MNEMONIC = {
    "pmulth": "PMULTH",
    "phmsbh": "PHMSBH",
    "pmfhl.uw": "PMFHL.UW",
    "pmfhl.lh": "PMFHL.LH",
    "pinteh": "PINTEH",
}
_OPERAND_PATTERNS = {
    "PMULTH": (
        (r"GPR_VEC\(ctx, (?P<reg>\d+)\)", "RS"),
        (r"GPR_VEC\(ctx, (?P<reg>\d+)\)", "RT"),
        (r"SET_GPR_U64\(ctx, (?P<reg>\d+),", "RD"),
    ),
    "PHMSBH": (
        (r"GPR_VEC\(ctx, (?P<reg>\d+)\)", "RS"),
        (r"GPR_VEC\(ctx, (?P<reg>\d+)\)", "RT"),
        (r"GPR_VEC\(ctx, (?P<reg>\d+)\)", "RS"),
        (r"GPR_VEC\(ctx, (?P<reg>\d+)\)", "RT"),
        (r"SET_GPR_U64\(ctx, (?P<reg>\d+),", "RD"),
    ),
    "PMFHL.UW": ((r"SET_GPR_VEC\(ctx, (?P<reg>\d+),", "RD"),),
    "PMFHL.LH": ((r"SET_GPR_VEC\(ctx, (?P<reg>\d+),", "RD"),),
    "PINTEH": (
        (r"SET_GPR_VEC\(ctx, (?P<reg>\d+),", "RD"),
        (r"GPR_VEC\(ctx, (?P<reg>\d+)\)", "RS"),
        (r"GPR_VEC\(ctx, (?P<reg>\d+)\)", "RT"),
    ),
}
_CANDIDATE_MARKERS = {
    "PMULTH": "_mm_madd_epi16",
    "PHMSBH": "_mm_sub_epi16",
    "PMFHL.UW": "PS2_PMFHL_UW",
    "PMFHL.LH": "PS2_PMFHL_LH",
    "PINTEH": "PS2_PINTEH",
}
_PREPARED_INCLUDE = '#include "mmi_isa.h" // mmi_isa_prepare\n'
_CPP_NONCODE = re.compile(
    r'R"(?P<delimiter>[^ ()\\\t\r\n]{0,16})\(.*?\)(?P=delimiter)"'
    r'|/\*.*?\*/|//[^\r\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
    re.DOTALL,
)
_PREPARED = {
    "PMULTH": re.compile(
        r"ps2_mmi_pmulth\(ctx, (?P<rs>\d+), (?P<rt>\d+), (?P<rd>\d+)\);"
    ),
    "PHMSBH": re.compile(
        r"ps2_mmi_phmsbh\(ctx, (?P<rs>\d+), (?P<rt>\d+), (?P<rd>\d+)\);"
    ),
    "PMFHL.UW": re.compile(
        r"SET_GPR_VEC\(ctx, (?P<rd>\d+), ps2_mmi_pmfhl_uw\(ctx\)\);"
    ),
    "PMFHL.LH": re.compile(
        r"SET_GPR_VEC\(ctx, (?P<rd>\d+), ps2_mmi_pmfhl_lh\(ctx\)\);"
    ),
    "PINTEH": re.compile(
        r"SET_GPR_VEC\(ctx, (?P<rd>\d+), "
        r"ps2_mmi_pinteh\(GPR_VEC\(ctx, (?P<rs>\d+)\), "
        r"GPR_VEC\(ctx, (?P<rt>\d+)\)\)\);"
    ),
}
class _BraceTracker:
    def __init__(self, text, name):
        self.text = text
        self.name = name
        self.position = 0
        self.depth = 0
        self.state = "code"
        self.quote = ""
        self.escaped = False
        self.raw_end = ""

    def advance(self, end):
        text = self.text
        while self.position < end:
            i = self.position
            char = text[i]
            following = text[i + 1] if i + 1 < len(text) else ""
            self.position += 1
            if self.state == "line":
                if char == "\n":
                    self.state = "code"
            elif self.state == "block":
                if char == "*" and following == "/":
                    self.position += 1
                    self.state = "code"
            elif self.state in ("string", "char"):
                if self.escaped:
                    self.escaped = False
                elif char == "\\":
                    self.escaped = True
                elif char == self.quote:
                    self.state = "code"
            elif self.state == "raw":
                close = text.find(self.raw_end, i)
                if close < 0 or close + len(self.raw_end) > end:
                    self.position = end
                else:
                    self.position = close + len(self.raw_end)
                    self.state = "code"
            elif char == "/" and following == "/":
                self.position += 1
                self.state = "line"
            elif char == "/" and following == "*":
                self.position += 1
                self.state = "block"
            elif char == "R" and following == '"':
                open_paren = text.find("(", i + 2, min(len(text), i + 19))
                if open_paren >= 0:
                    delimiter = text[i + 2:open_paren]
                    self.raw_end = ")" + delimiter + '"'
                    self.position = open_paren + 1
                    self.state = "raw"
            elif char in ('"', "'"):
                self.quote = char
                self.state = "string" if char == '"' else "char"
                self.escaped = False
            elif char == "{":
                self.depth += 1
            elif char == "}":
                self.depth -= 1
                if self.depth < 0:
                    raise ValueError(f"{self.name}: unmatched closing brace")


def _mask_cpp_noncode(text):
    return _CPP_NONCODE.sub(
        lambda match: "".join(char if char in "\r\n" else " " for char in match.group()),
        text,
    )


def _physical_lines(text):
    start = 0
    while start < len(text):
        end = text.find("\n", start)
        if end < 0:
            yield text[start:]
            return
        yield text[start:end + 1]
        start = end + 1


def _top_level_helper_includes(text, name):
    masked = _mask_cpp_noncode(text)
    braces = _BraceTracker(text, name)
    conditional_depth = 0
    includes = []
    offset = 0
    continuation = False
    directive = re.compile(r"^[ \t]*#[ \t]*([A-Za-z_]\w*)\b")
    helper_include = re.compile(r'^[ \t]*#[ \t]*include[ \t]*["<]mmi_isa\.h[">]')
    for line in _physical_lines(masked):
        original_line = text[offset:offset + len(line)].rstrip("\r\n")
        masked_line = line.rstrip("\r\n")
        match = None if continuation else directive.match(masked_line)
        if match:
            command = match[1].lower()
            if command in ("if", "ifdef", "ifndef"):
                conditional_depth += 1
            elif command == "endif":
                conditional_depth -= 1
                if conditional_depth < 0:
                    raise ValueError(f"{name}: unmatched #endif")
            elif command == "include" and conditional_depth == 0:
                if helper_include.match(original_line):
                    braces.advance(offset)
                    if braces.depth:
                        raise ValueError(f"{name}: mmi_isa.h include is not at top level")
                    includes.append(offset)
        continuation = original_line.rstrip().endswith("\\")
        offset += len(line)
    if conditional_depth:
        raise ValueError(f"{name}: unmatched preprocessor conditional")
    return includes, masked


def _safe_include_offset(text, masked, name):
    conditional_depth = 0
    offset = 0
    continuation = False
    pending_comment = None
    pack_stack = []
    pack_active = False
    directive = re.compile(r"^[ \t]*#[ \t]*([A-Za-z_]\w*)\b")
    for line in _physical_lines(masked):
        content = line.rstrip("\r\n")
        original_line = text[offset:offset + len(line)].rstrip("\r\n")
        if continuation:
            raise ValueError(f"{name}: cannot safely add mmi_isa.h across a backslash-newline splice")
        match = directive.match(content)
        if not content.strip():
            if original_line.strip() and pending_comment is None:
                pending_comment = offset
        elif match:
            pending_comment = None
            command = match[1].lower()
            if command in ("if", "ifdef", "ifndef"):
                conditional_depth += 1
            elif command == "endif":
                conditional_depth -= 1
                if conditional_depth < 0:
                    raise ValueError(f"{name}: unmatched #endif")
            elif command == "pragma" and re.match(r"^[ \t]*#[ \t]*pragma[ \t]+pack\b", content):
                if conditional_depth:
                    raise ValueError(f"{name}: cannot safely add mmi_isa.h around conditional #pragma pack")
                pack_match = re.match(
                    r"^[ \t]*#[ \t]*pragma[ \t]+pack[ \t]*\(([^)]*)\)[ \t]*$",
                    content,
                )
                if not pack_match:
                    raise ValueError(f"{name}: cannot safely add mmi_isa.h around #pragma pack")
                args = [arg.strip() for arg in pack_match[1].split(",")]
                if args == [""]:
                    pack_active = False
                elif args[0] == "push" and len(args) in (1, 2) and (
                    len(args) == 1 or args[1].isdigit()
                ):
                    pack_stack.append(pack_active)
                    if len(args) == 2:
                        pack_active = True
                elif args == ["pop"] and pack_stack:
                    pack_active = pack_stack.pop()
                elif len(args) == 1 and args[0].isdigit():
                    pack_active = True
                else:
                    raise ValueError(f"{name}: cannot safely add mmi_isa.h around #pragma pack")
        elif conditional_depth:
            raise ValueError(f"{name}: cannot safely add mmi_isa.h inside a conditional source region")
        else:
            if pack_active or pack_stack:
                raise ValueError(f"{name}: cannot safely add mmi_isa.h while #pragma pack state is active")
            return pending_comment if pending_comment is not None else offset
        continuation = original_line.rstrip().endswith("\\")
        offset += len(line)
    if conditional_depth:
        raise ValueError(f"{name}: unmatched preprocessor conditional")
    return pending_comment if pending_comment is not None else len(masked)


def _decode_supported_word(word, name):
    if ((word >> 26) & 0x3f) != 0x1c:
        return None
    rs, rt = (word >> 21) & 31, (word >> 16) & 31
    sa, funct = (word >> 6) & 31, word & 0x3f
    if funct == 0x09 and sa == 0x1c:
        return "PMULTH"
    if funct == 0x09 and sa == 0x15:
        return "PHMSBH"
    if funct == 0x30:
        if sa not in (0, 1, 2, 3, 4):
            raise ValueError(f"{name}: PMFHL reserved sa encoding")
        if rs or rt:
            raise ValueError(f"{name}: PMFHL reserved Rs/Rt bits are nonzero")
        return {1: "PMFHL.UW", 3: "PMFHL.LH"}.get(sa)
    if funct == 0x29 and sa == 0x0a:
        return "PINTEH"
    return None


def _instruction_records(text, name):
    records = []
    offset = 0
    for line in text.splitlines(keepends=True):
        content = line.rstrip("\r\n")
        if content.lstrip().startswith("//"):
            supported = SUPPORTED_COMMENT.search(content)
            if not INSTRUCTION_PREFIX.match(content):
                if supported:
                    raise ValueError(f"{name}: malformed supported MMI instruction comment/opcode")
            else:
                match = INSTRUCTION_COMMENT.fullmatch(content)
                if match is None:
                    raise ValueError(f"{name}: malformed instruction comment/opcode")
                word = int(match["word"], 16)
                decoded = _decode_supported_word(word, name)
                annotated = _KIND_BY_MNEMONIC.get((match["mnemonic"] or "").lower())
                if supported and annotated is None:
                    raise ValueError(f"{name}: unsupported or malformed MMI mnemonic")
                if decoded != annotated and (decoded is not None or annotated is not None):
                    raise ValueError(
                        f"{name}: opcode/mnemonic mismatch "
                        f"({decoded or 'unsupported opcode'} vs {annotated or 'missing mnemonic'})"
                    )
                records.append({
                    "kind": decoded,
                    "pc": int(match["pc"], 16),
                    "word": word,
                    "start": offset,
                    "end": offset + len(line),
                })
        offset += len(line)
    return records


def _expected_registers(word):
    return {
        "RS": (word >> 21) & 31,
        "RT": (word >> 16) & 31,
        "RD": (word >> 11) & 31,
    }


def _extract_body(segment, name, kind, *, strict_tail=True):
    pc_matches = list(PC_LINE.finditer(segment))
    if len(pc_matches) != 1:
        raise ValueError(f"{name}: {kind} requires exactly one PC assignment")
    pc_match = pc_matches[0]
    before_pc = segment[:pc_match.start()]
    if before_pc.strip():
        raise ValueError(f"{name}: unexpected text before {kind} PC assignment")
    after_pc = segment[pc_match.end():]
    lead = re.match(r"\r?\n[ \t]*", after_pc)
    if lead is None:
        raise ValueError(f"{name}: missing {kind} emission after PC assignment")
    start = pc_match.end() + lead.end()
    if start >= len(segment):
        raise ValueError(f"{name}: missing {kind} emission")
    if segment[start] == "{":
        depth = 0
        end = None
        for index in range(start, len(segment)):
            char = segment[index]
            if char == "{":
                depth += 1
                if depth > 1:
                    raise ValueError(f"{name}: nested braces in {kind} emission")
            elif char == "}":
                depth -= 1
                if depth < 0:
                    raise ValueError(f"{name}: unmatched closing brace in {kind} emission")
                if depth == 0:
                    end = index + 1
                    break
        if end is None:
            raise ValueError(f"{name}: unmatched opening brace in {kind} emission")
    else:
        depth = 0
        end = None
        for index in range(start, len(segment)):
            char = segment[index]
            if char == "{":
                raise ValueError(f"{name}: unexpected brace in {kind} expression")
            if char == "}":
                raise ValueError(f"{name}: unmatched closing brace in {kind} expression")
            if char == "(":
                depth += 1
            elif char == ")":
                depth -= 1
                if depth < 0:
                    raise ValueError(f"{name}: unmatched parenthesis in {kind} emission")
            elif char == ";" and depth == 0:
                end = index + 1
                break
        if end is None or depth != 0:
            raise ValueError(f"{name}: unterminated {kind} emission")
    tail = segment[end:]
    if strict_tail and re.fullmatch(r"[ \t\r\n}]*", tail) is None:
        raise ValueError(f"{name}: extra statements after {kind} emission")
    return pc_match, start, end, segment[start:end], tail


def _hash_body(kind, body, word, name):
    normalized = body.replace("\r\n", "\n").replace("\r", "\n")
    spans = []
    position = 0
    registers = _expected_registers(word) if word is not None else {}
    for pattern, role in _OPERAND_PATTERNS[kind]:
        match = re.search(pattern, normalized[position:])
        if match is None:
            raise ValueError(f"{name}: {kind} has a missing or malformed {role} operand")
        start = position + match.start("reg")
        end = position + match.end("reg")
        if word is not None and int(match["reg"]) != registers[role]:
            raise ValueError(f"{name}: {kind} {role} differs from opcode")
        spans.append((start, end, "{" + role + "}"))
        position += match.end()
    canonical = normalized
    for start, end, placeholder in reversed(spans):
        canonical = canonical[:start] + placeholder + canonical[end:]
    return hashlib.sha256(canonical.encode("utf-8")).hexdigest()


def _check_prepared(kind, body, word, name):
    match = _PREPARED[kind].fullmatch(body)
    if match is None:
        return False
    registers = _expected_registers(word)
    for role in ("rs", "rt", "rd"):
        if role in match.groupdict() and int(match[role]) != registers[role.upper()]:
            raise ValueError(f"{name}: prepared {kind} {role.upper()} differs from opcode")
    return True


_STRIP_SHUFFLE_BODIES = {
    "PEXEH": (
        "SET_GPR_VEC(ctx, 9, _mm_shufflelo_epi16(_mm_shufflehi_epi16(GPR_VEC(ctx, 9), _MM_SHUFFLE(2,3,0,1)), _MM_SHUFFLE(2,3,0,1)));",
        "SET_GPR_VEC(ctx, 9, ps2_mmi_pexeh(GPR_VEC(ctx, 9)));",
    ),
    "PSLLVW": (
        "SET_GPR_VEC(ctx, 10, PS2_PSLLVW(GPR_VEC(ctx, 0), GPR_VEC(ctx, 10)));",
        "SET_GPR_VEC(ctx, 10, ps2_mmi_psllvw_zero(GPR_VEC(ctx, 10)));",
    ),
}
_STRIP_SHUFFLE_SITES = {
    "fn_0029484C_0x29484c.cpp": {
        0x295410: ("0x70094e89  pexeh       $t1, $t1", "PEXEH"),
        0x295428: ("0x700a5089  psllvw      $t2, $t2, $zero", "PSLLVW"),
    },
    "fn_0029A180_0x29a180.cpp": {
        0x29B218: ("0x70094e89  pexeh       $t1, $t1", "PEXEH"),
        0x29B230: ("0x700a5089  psllvw      $t2, $t2, $zero", "PSLLVW"),
        0x29B3C0: ("0x70094e89  pexeh       $t1, $t1", "PEXEH"),
        0x29B3D4: ("0x700a5089  psllvw      $t2, $t2, $zero", "PSLLVW"),
    },
}


def _prepare_strip_shuffles(text, name):
    sites = _STRIP_SHUFFLE_SITES.get(name)
    if sites is None:
        return text

    expected_pcs = {f"{pc:x}" for pc in sites}
    known_words = {"0x70094e89", "0x700a5089"}
    candidates = []
    for line in text.splitlines():
        content = line.rstrip("\r\n")
        if content.lstrip().startswith("//"):
            lower = content.lower()
            pc_match = re.search(r"\b0x([0-9a-f]+)\b", lower)
            is_candidate = (
                bool(pc_match and pc_match[1] in expected_pcs)
                or bool(re.search(r"\b(?:pexeh|psllvw)\b", lower))
                or any(word in lower for word in known_words)
            )
            if is_candidate:
                if pc_match is None:
                    raise ValueError(f"{name}: malformed pinned shuffle instruction comment")
                candidates.append(int(pc_match[1], 16))

    if len(candidates) != len(sites) or set(candidates) != set(sites):
        raise ValueError(f"{name}: pinned shuffle instruction sites mismatch")

    replacements = []
    for pc in candidates:
        comment, kind = sites[pc]
        original, prepared = _STRIP_SHUFFLE_BODIES[kind]
        pattern = re.compile(
            rf"(?m)^(?P<indent>[ \t]*)// 0x{pc:x}: {re.escape(comment)}\r?\n"
            rf"(?P=indent)ctx->pc = 0x{pc:x}u;\r?\n"
            rf"(?P=indent)(?P<body>{re.escape(original)}|{re.escape(prepared)})(?=\r?$)"
        )
        matches = list(pattern.finditer(text))
        if len(matches) != 1:
            raise ValueError(f"{name}: pinned shuffle site 0x{pc:x} does not match")
        match = matches[0]
        if match["body"] == original:
            replacements.append((match.start("body"), match.end("body"), prepared))

    for start, end, replacement in reversed(replacements):
        text = text[:start] + replacement + text[end:]
    return text


_EXTRA_INSTRUCTION = re.compile(
    r"^(?P<indent>[ \t]*)//[ \t]*0x(?P<pc>[0-9a-fA-F]+):[ \t]*0x(?P<word>[0-9a-fA-F]+)"
    r"[ \t]+(?P<mnemonic>[A-Za-z][A-Za-z0-9.]*)[ \t]*(?P<operands>[^\r\n]*?)[ \t]*$"
)
_EXTRA_PC = re.compile(r"^[ \t]*ctx->pc = 0x(?P<pc>[0-9a-fA-F]+)u;[ \t]*$")


def _extra_pexew(body, word):
    if ((word >> 26) & 0x3F) != 0x1C or (word & 0x3F) != 0x09 or \
            ((word >> 6) & 31) != 0x1E:
        raise ValueError("Unexpected PEXEW encoding")
    rt, rd = (word >> 16) & 31, (word >> 11) & 31
    replacement = f"SET_GPR_VEC(ctx, {rd}, ps2_mmi_pexew(GPR_VEC(ctx, {rt})));"
    if body == replacement:
        return body
    match = re.fullmatch(
        r"SET_GPR_VEC\(ctx, (?P<rd>\d+), PS2_PEXEW\(GPR_VEC\(ctx, (?P<rt>\d+)\)\)\);"
        r"(?P<tail>.*)", body)
    if match is None or int(match["rd"]) != rd or int(match["rt"]) != rt:
        raise ValueError("Unexpected PEXEW emission")
    return replacement + match["tail"]


def _extra_prot3w(body, word):
    if ((word >> 26) & 0x3F) != 0x1C or (word & 0x3F) != 0x09 or \
            ((word >> 6) & 31) != 0x1F:
        raise ValueError("Unexpected PROT3W encoding")
    rt, rd = (word >> 16) & 31, (word >> 11) & 31
    replacement = f"SET_GPR_VEC(ctx, {rd}, ps2_mmi_prot3w(GPR_VEC(ctx, {rt})));"
    if body == replacement:
        return body
    match = re.fullmatch(
        rf"SET_GPR_VEC\(ctx, (?P<rd>\d+), _mm_shuffle_epi32\("
        rf"GPR_VEC\(ctx, (?P<rt>\d+)\), _MM_SHUFFLE\(0,3,2,1\)\)\);(?P<tail>.*)",
        body)
    if match is None or int(match["rd"]) != rd or int(match["rt"]) != rt:
        raise ValueError("Unexpected PROT3W emission")
    return replacement + match["tail"]


def _extra_madd(body, word):
    if ((word >> 26) & 0x3F) != 0x1C or (word & 0x3F) != 0x00 or \
            ((word >> 6) & 31) != 0:
        raise ValueError("Unexpected MADD encoding")
    rs, rt, rd = (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
    replacement = f"ps2_mmi_madd(ctx, {rs}, {rt}, {rd});"
    if body == replacement:
        return body
    assign = rf"SET_GPR_S32\(ctx, (?P<setrd>\d+), \(int32_t\)result\); " if rd else ""
    match = re.fullmatch(
        rf"\{{ uint64_t acc = Ps2HiLoToU64\(ctx->hi, ctx->lo\); int64_t prod = "
        rf"\(int64_t\)GPR_S32\(ctx, (?P<rs>\d+)\) \* \(int64_t\)GPR_S32\(ctx, "
        rf"(?P<rt>\d+)\); int64_t result = acc \+ prod; ctx->lo = "
        rf"Ps2SignExt32ToU64\(\(uint32_t\)result\); ctx->hi = "
        rf"Ps2SignExt32ToU64\(\(uint32_t\)\(result >> 32\)\); {assign}\}}"
        rf"(?P<tail>.*)", body)
    if match is None or int(match["rs"]) != rs or int(match["rt"]) != rt:
        raise ValueError("Unexpected MADD emission")
    if rd and int(match["setrd"]) != rd:
        raise ValueError("Unexpected MADD destination")
    return replacement + match["tail"]


def _prepare_extra_mmi(text, name):
    lines = text.splitlines(keepends=True)
    offsets = []
    position = 0
    for line in lines:
        offsets.append(position)
        position += len(line)
    replacements = []
    index = 0
    while index < len(lines):
        content = lines[index].rstrip("\r\n")
        match = _EXTRA_INSTRUCTION.fullmatch(content)
        if match is None:
            index += 1
            continue
        mnemonic = match["mnemonic"].lower()
        if mnemonic not in ("pexew", "prot3w", "madd"):
            index += 1
            continue
        body_index = index + 1
        if body_index < len(lines):
            pc_match = _EXTRA_PC.fullmatch(lines[body_index].rstrip("\r\n"))
            if pc_match is not None:
                if int(pc_match["pc"], 16) != int(match["pc"], 16):
                    raise ValueError(f"{name}: instruction PC mismatch")
                body_index += 1
        if body_index >= len(lines):
            raise ValueError(f"{name}: missing {mnemonic} emission")
        body_raw = lines[body_index]
        body_content = body_raw.rstrip("\r\n")
        indent = re.match(r"[ \t]*", body_content).group()
        expr = body_content[len(indent):]
        word = int(match["word"], 16)
        if mnemonic == "pexew":
            new_expr = _extra_pexew(expr, word)
        elif mnemonic == "prot3w":
            new_expr = _extra_prot3w(expr, word)
        else:
            new_expr = _extra_madd(expr, word)
        if new_expr != expr:
            start = offsets[body_index] + len(indent)
            replacements.append((start, offsets[body_index] + len(body_content), new_expr))
        index = body_index + 1
    if not replacements:
        return text, False
    for start, end, replacement in reversed(replacements):
        text = text[:start] + replacement + text[end:]
    includes, masked = _top_level_helper_includes(text, name)
    earliest_use = min(
        match.start() for match in re.finditer(r"\bps2_mmi_(?:pexew|prot3w|madd)\b", text))
    if includes:
        if min(includes) > earliest_use:
            raise ValueError(f"{name}: mmi_isa.h include follows a prepared helper use")
    else:
        offset = _safe_include_offset(text, masked, name)
        if offset > earliest_use:
            raise ValueError(f"{name}: cannot place mmi_isa.h before prepared helper")
        include = _PREPARED_INCLUDE
        if "\r\n" in text:
            include = include.replace("\n", "\r\n")
        text = text[:offset] + include + text[offset:]
    return text, True


def prepare_text(text, name="prepared source", *, fingerprints=None):
    allowed = PRODUCTION_FINGERPRINTS if fingerprints is None else fingerprints
    records = _instruction_records(text, name)
    target_record_starts = [
        record["start"] for record in records if record["kind"] is not None
    ]
    annotation_starts = [record["start"] for record in records]
    pc_matches = list(PC_LINE.finditer(text))
    pc_starts = [match.start() for match in pc_matches]
    annotation_pc_starts = set()
    for index, record in enumerate(records):
        boundary = records[index + 1]["start"] if index + 1 < len(records) else len(text)
        first_pc = bisect.bisect_left(pc_starts, record["end"])
        if first_pc < len(pc_starts) and pc_starts[first_pc] < boundary:
            annotation_pc_starts.add(pc_starts[first_pc])
    braces = _BraceTracker(text, name)
    replacements = []
    requires_include = False
    for index, record in enumerate(records):
        braces.advance(record["start"])
        if record["kind"] is None:
            continue
        next_record = records[index + 1] if index + 1 < len(records) else None
        boundary = next_record["start"] if next_record else len(text)
        segment = text[record["end"]:boundary]
        pc_match, start, end, body, _ = _extract_body(segment, name, record["kind"])
        braces.advance(record["end"] + end)
        if int(pc_match["pc"], 16) != record["pc"]:
            raise ValueError(f"{name}: {record['kind']} PC update differs from original instruction")
        kind = record["kind"]
        if _check_prepared(kind, body, record["word"], name):
            requires_include = True
            continue
        actual = _hash_body(kind, body, record["word"], name)
        if actual != allowed.get(kind):
            raise ValueError(f"{name}: {kind} normalized emission fingerprint mismatch")
        requires_include = True
        if kind == "PMULTH":
            replacement = (
                f"ps2_mmi_pmulth(ctx, {(record['word'] >> 21) & 31}, "
                f"{(record['word'] >> 16) & 31}, {(record['word'] >> 11) & 31});"
            )
        elif kind == "PHMSBH":
            replacement = (
                f"ps2_mmi_phmsbh(ctx, {(record['word'] >> 21) & 31}, "
                f"{(record['word'] >> 16) & 31}, {(record['word'] >> 11) & 31});"
            )
        elif kind == "PMFHL.UW":
            replacement = f"SET_GPR_VEC(ctx, {(record['word'] >> 11) & 31}, ps2_mmi_pmfhl_uw(ctx));"
        elif kind == "PMFHL.LH":
            replacement = f"SET_GPR_VEC(ctx, {(record['word'] >> 11) & 31}, ps2_mmi_pmfhl_lh(ctx));"
        else:
            replacement = (
                f"SET_GPR_VEC(ctx, {(record['word'] >> 11) & 31}, "
                f"ps2_mmi_pinteh(GPR_VEC(ctx, {(record['word'] >> 21) & 31}), "
                f"GPR_VEC(ctx, {(record['word'] >> 16) & 31})));"
            )
        replacements.append((record["end"] + start, record["end"] + end, replacement))

    for index, pc_match in enumerate(pc_matches):
        if pc_match.start() in annotation_pc_starts:
            continue
        boundary = pc_matches[index + 1].start() if index + 1 < len(pc_matches) else len(text)
        next_annotation_index = bisect.bisect_right(annotation_starts, pc_match.start())
        next_annotation = (
            annotation_starts[next_annotation_index]
            if next_annotation_index < len(annotation_starts) else boundary
        )
        boundary = min(boundary, next_annotation)
        try:
            _, _, _, body, tail = _extract_body(
                text[pc_match.start():boundary], name, "unannotated", strict_tail=False
            )
        except ValueError:
            candidate = text[pc_match.start():boundary]
            if any(marker in candidate for marker in _CANDIDATE_MARKERS.values()):
                raise ValueError(f"{name}: malformed unannotated MMI-like emission")
            continue
        for kind, fingerprint in allowed.items():
            if _PREPARED[kind].fullmatch(body):
                raise ValueError(f"{name}: unannotated {kind} emission")
            if _CANDIDATE_MARKERS[kind] not in body:
                continue
            try:
                matches_target = _hash_body(kind, body, None, name) == fingerprint
            except ValueError:
                matches_target = False
            if matches_target:
                if re.fullmatch(r"[ \t\r\n}]*", tail) is None:
                    raise ValueError(f"{name}: extra statements after unannotated {kind} emission")
                raise ValueError(f"{name}: unannotated {kind} emission")

    braces.advance(len(text))
    if braces.depth:
        raise ValueError(f"{name}: unmatched opening brace")
    include_offset = None
    if requires_include:
        includes, masked = _top_level_helper_includes(text, name)
        if includes:
            if min(includes) > min(target_record_starts):
                raise ValueError(f"{name}: mmi_isa.h include follows a prepared helper use")
        else:
            include_offset = _safe_include_offset(text, masked, name)
    for start, end, replacement in sorted(replacements, reverse=True):
        text = text[:start] + replacement + text[end:]
    if include_offset is not None:
        include = _PREPARED_INCLUDE.replace("\n", "\r\n") if "\r\n" in text else _PREPARED_INCLUDE
        text = text[:include_offset] + include + text[include_offset:]
    text = _prepare_strip_shuffles(text, name)
    text, _ = _prepare_extra_mmi(text, name)
    return text


def prepare_file(source, destination, *, fingerprints=None):
    source = Path(source)
    original = source.read_text(encoding="utf-8")
    prepared = prepare_text(original, source.name, fingerprints=fingerprints)
    if prepared == original:
        return source
    destination = Path(destination)
    destination.parent.mkdir(parents=True, exist_ok=True)
    if not destination.exists() or destination.read_text(encoding="utf-8") != prepared:
        destination.write_text(prepared, encoding="utf-8")
    return destination


def main(manifest_path, result_path, *expected_values):
    if len(expected_values) != 5:
        raise ValueError("expected five MMI inventory counts")
    expected = dict(zip(("PMULTH", "PHMSBH", "PMFHL.UW", "PMFHL.LH", "PINTEH"),
                        map(int, expected_values)))
    counts = {kind: 0 for kind in expected}
    prepared_paths = []
    for entry in Path(manifest_path).read_text(encoding="utf-8").splitlines():
        source, destination = entry.split("|", 1)
        source_path = Path(source)
        original = source_path.read_text(encoding="utf-8")
        for record in _instruction_records(original, source_path.name):
            if record["kind"] is not None:
                counts[record["kind"]] += 1
        prepared = prepare_text(original, source_path.name)
        if prepared == original:
            prepared_paths.append(source_path.as_posix())
            continue
        destination_path = Path(destination)
        destination_path.parent.mkdir(parents=True, exist_ok=True)
        if (not destination_path.exists() or
                destination_path.read_text(encoding="utf-8") != prepared):
            destination_path.write_text(prepared, encoding="utf-8")
        prepared_paths.append(destination_path.as_posix())
    if counts != expected:
        raise ValueError(f"decoded MMI inventory mismatch: expected {expected}, found {counts}")
    Path(result_path).write_text("\n".join(prepared_paths) + "\n", encoding="utf-8")


if __name__ == "__main__":
    try:
        main(*sys.argv[1:])
    except ValueError:
        print("MMI preparation failed: invalid source or inventory", file=sys.stderr)
        sys.exit(2)
    except OSError:
        print("MMI preparation failed: input/output error", file=sys.stderr)
        sys.exit(2)
    except Exception:
        print("MMI preparation failed", file=sys.stderr)
        sys.exit(2)
