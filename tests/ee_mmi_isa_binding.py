import re

from mmi_isa_prepare import INSTRUCTION_COMMENT, _decode_supported_word


OPERATION_END = {
    "PMULTH": re.compile(r"ps2_mmi_pmulth\(ctx,\s*\d+,\s*\d+,\s*\d+\);"),
    "PHMSBH": re.compile(r"ps2_mmi_phmsbh\(ctx,\s*\d+,\s*\d+,\s*\d+\);"),
    "PMFHL.UW": re.compile(r"SET_GPR_VEC\(ctx,\s*\d+,\s*ps2_mmi_pmfhl_uw\(ctx\)\);"),
    "PMFHL.LH": re.compile(r"SET_GPR_VEC\(ctx,\s*\d+,\s*ps2_mmi_pmfhl_lh\(ctx\)\);"),
    "PINTEH": re.compile(
        r"SET_GPR_VEC\(ctx,\s*\d+,\s*ps2_mmi_pinteh\(GPR_VEC\(ctx,\s*\d+\),\s*"
        r"GPR_VEC\(ctx,\s*\d+\)\)\);"
    ),
}


def instructions(text, name):
    matches = list(re.finditer(INSTRUCTION_COMMENT.pattern, text, re.MULTILINE))
    records = []
    for index, match in enumerate(matches):
        end = matches[index + 1].start() if index + 1 < len(matches) else len(text)
        word = int(match["word"], 16)
        records.append({
            "marker": match,
            "pc": int(match["pc"], 16),
            "word": word,
            "kind": _decode_supported_word(word, name),
            "body": text[match.start():end],
        })
    return records


def fields(record):
    word = record["word"]
    return (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31


def writes(record):
    body = record["body"]
    gprs = {int(value) for value in re.findall(
        r"\bSET_GPR_[A-Za-z0-9_]+\s*\(\s*ctx\s*,\s*(\d+)", body)}
    gprs.update(int(value) for value in re.findall(r"\bctx->r\[(\d+)\]\s*=", body))
    hilo = bool(re.search(r"\bctx->(?:hi|lo|hi1|lo1)\s*=", body))
    return gprs, hilo


def is_linear(record):
    body = re.sub(r"(?m)^[ \t]*//.*$", "", record["body"])
    pc = re.findall(r"(?m)^[ \t]*ctx->pc = 0x([0-9a-fA-F]+)u;", body)
    if len(pc) != 1 or int(pc[0], 16) != record["pc"]:
        return False
    if re.search(r"\b(?:goto|return|if|switch|break|continue)\b", body):
        return False
    if body.count("{") != body.count("}"):
        return False
    return not re.search(r"(?m)^[ \t]*[A-Za-z_]\w*:\s", body)


def operation_end(record):
    if record["kind"] not in OPERATION_END:
        return None
    match = OPERATION_END[record["kind"]].search(record["body"])
    return match.end() if match else None


def find_chain(records, kinds):
    found = []
    for start, first in enumerate(records):
        if first["kind"] != kinds[0] or operation_end(first) is None:
            continue
        protected_gprs = set()
        protect_hilo = first["kind"] in {"PMULTH", "PHMSBH"}
        if first["kind"] == "PMULTH":
            protected_gprs.add(fields(first)[2])
        selected = [first]
        previous = first
        for record in records[start + 1:]:
            if record["pc"] != previous["pc"] + 4 or not is_linear(previous):
                break
            expected = kinds[len(selected)] if len(selected) < len(kinds) else None
            if record["kind"] == expected and operation_end(record) is not None:
                if expected == "PMFHL.UW":
                    protected_gprs.add(fields(record)[2])
                    protect_hilo = False
                elif expected == "PMFHL.LH":
                    protect_hilo = False
                elif expected == "PINTEH":
                    mul_rs, mul_rt, mul_rd = fields(first)
                    pin_rs, pin_rt, _ = fields(record)
                    uw_rd = fields(selected[-1])[2]
                    if pin_rs != uw_rd or pin_rt != mul_rd:
                        break
                selected.append(record)
                previous = record
                if len(selected) == len(kinds):
                    found.append(selected)
                    break
                continue
            gprs, hilo = writes(record)
            if (gprs & protected_gprs) or (protect_hilo and hilo):
                break
            previous = record
    return found


def unique_chain(records, kinds, name):
    found = find_chain(records, kinds)
    if len(found) != 1:
        raise ValueError(f"{name}: expected one dependency-checked chain, found {len(found)}")
    return found[0]


def discover_sequences(sources, prepare_text, name="local lift"):
    grouped = {kind: [] for kind in ("PMULTH", "PHMSBH", "PMFHL.UW", "PMFHL.LH", "PINTEH")}
    for source_name, raw in sources:
        prepared = prepare_text(raw, source_name)
        records = instructions(prepared, source_name)
        for record in records:
            if record["kind"] in grouped and operation_end(record) is not None:
                grouped[record["kind"]].append((source_name, prepared, record))
        for chain in find_chain(records, ("PMULTH", "PMFHL.UW", "PINTEH")):
            grouped.setdefault("UW_CHAIN", []).append((source_name, prepared, chain))
        for chain in find_chain(records, ("PMULTH", "PMFHL.LH")):
            grouped.setdefault("LH_CHAIN", []).append((source_name, prepared, chain))
    for kind in ("UW_CHAIN", "LH_CHAIN"):
        if len(grouped.get(kind, [])) != 1:
            raise ValueError(f"{name}: expected one dependency-checked {kind}, found {len(grouped.get(kind, []))}")
    return grouped
