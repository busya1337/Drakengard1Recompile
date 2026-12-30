import re


_INSTRUCTION = re.compile(
    r"^[ \t]*//[ \t]*0x(?P<pc>[0-9a-f]+):[ \t]*0x(?P<word>[0-9a-f]{8})"
    r"[ \t]+c1[ \t]+0x(?P<operands>[0-9a-f]+)[ \t]*$",
    re.IGNORECASE,
)
_PC = re.compile(r"^[ \t]*ctx->pc = 0x(?P<pc>[0-9a-f]+)u;[ \t]*$", re.IGNORECASE)
_BODY = re.compile(
    r"^[ \t]*ctx->f\[(?P<dst>\d+)\] = FPU_SQRT_S\(ctx->f\[(?P<src>\d+)\]\);[ \t]*$"
)


def correct_sqrt_sources(text: str) -> str:
    """Correct generated SQRT.S sources using the guarded R5900 instruction."""
    lines = text.splitlines(keepends=True)
    replacements = []

    for index, line in enumerate(lines):
        if "FPU_SQRT_S" not in line:
            continue

        body_line = line.rstrip("\r\n")
        body = _BODY.fullmatch(body_line)
        if body is None or line.count("FPU_SQRT_S") != 1 or index < 2:
            raise ValueError("unsupported SQRT.S emission")

        instruction = _INSTRUCTION.fullmatch(lines[index - 2].rstrip("\r\n"))
        pc_line = _PC.fullmatch(lines[index - 1].rstrip("\r\n"))
        if instruction is None or pc_line is None:
            raise ValueError("unsupported SQRT.S guard")

        pc = int(instruction.group("pc"), 16)
        word = int(instruction.group("word"), 16)
        operands = int(instruction.group("operands"), 16)
        if int(pc_line.group("pc"), 16) != pc or operands != (word & 0x001FFFFF):
            raise ValueError("SQRT.S guard does not match its PC/opcode")

        opcode = word >> 26
        fmt = (word >> 21) & 0x1F
        ft = (word >> 16) & 0x1F
        fs = (word >> 11) & 0x1F
        fd = (word >> 6) & 0x1F
        function = word & 0x3F
        dst = int(body.group("dst"))
        src = int(body.group("src"))
        if (opcode, fmt, fs, function) != (0x11, 0x10, 0, 0x04) or dst != fd:
            raise ValueError("unsupported SQRT.S opcode/emitter shape")
        if src not in (fs, ft):
            raise ValueError("SQRT.S source does not match its guarded opcode")

        if src != ft:
            replacements.append((index, body.start("src"), body.end("src"), str(ft)))

    for index, start, end, source in reversed(replacements):
        lines[index] = lines[index][:start] + source + lines[index][end:]
    return "".join(lines)
