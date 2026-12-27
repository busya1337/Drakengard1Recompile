"""Small strict UTF-8 INI editor that keeps comments and unknown content intact."""
import re
import math


_SECTION = re.compile(r"^\s*\[([^\[\]\r\n]+)\]\s*$")
_KEY = re.compile(r"^\s*([^=:#\s][^=:]*?)\s*=\s*(.*?)\s*$")


class Ini:
    def __init__(self, text=""):
        if text.startswith("\ufeff") or "\0" in text:
            raise ValueError("INI must be UTF-8 without BOM or NUL")
        self.lines = text.splitlines()
        self._sections()

    @classmethod
    def read(cls, path):
        return cls(path.read_text(encoding="utf-8"))

    def _sections(self):
        result = {}
        current = None
        start = 0
        for index, line in enumerate(self.lines):
            item = line.strip()
            if not item or item.startswith((";", "#")):
                continue
            match = _SECTION.fullmatch(line)
            if match:
                if current is not None:
                    result.setdefault(current, []).append((start, index))
                current, start = match.group(1).strip(), index
                if not current:
                    raise ValueError(f"empty section at line {index + 1}")
            elif current is None or not _KEY.fullmatch(line):
                raise ValueError(f"malformed INI line {index + 1}")
        if current is not None:
            result.setdefault(current, []).append((start, len(self.lines)))
        return result

    def get(self, section, key, default=None):
        value = default
        current = None
        for line in self.lines:
            header = _SECTION.fullmatch(line)
            if header:
                current = header.group(1).strip()
            elif current == section:
                match = _KEY.fullmatch(line)
                if match and match.group(1).strip() == key:
                    value = match.group(2).strip()
        return value

    def set(self, section, key, value):
        value = str(value)
        if any(c in value for c in "\r\n\0"):
            raise ValueError(f"invalid INI value for {section}/{key}")
        ranges = self._sections().get(section)
        if ranges:
            found = next((index for start, end in reversed(ranges)
                          for index in range(end - 1, start, -1)
                          if (match := _KEY.fullmatch(self.lines[index]))
                          and match.group(1).strip() == key), None)
            if found is not None:
                self.lines[found] = f"{key}={value}"
            else:
                self.lines.insert(ranges[-1][1], f"{key}={value}")
            return
        if self.lines and self.lines[-1]:
            self.lines.append("")
        self.lines.extend((f"[{section}]", f"{key}={value}"))

    def remove(self, section, key):
        ranges = self._sections().get(section)
        if ranges:
            for start, end in reversed(ranges):
                self.lines[start + 1:end] = [
                    line for line in self.lines[start + 1:end]
                    if not (_KEY.fullmatch(line) and _KEY.fullmatch(line).group(1).strip() == key)
                ]

    def remove_section(self, section):
        ranges = self._sections().get(section)
        if ranges:
            for start, end in reversed(ranges):
                del self.lines[start:end]

    def replace_section(self, section, content):
        replacement = [f"[{section}]"] + str(content).splitlines()
        ranges = self._sections().get(section)
        if ranges:
            first = ranges[0][0]
            for start, end in reversed(ranges):
                del self.lines[start:end]
            self.lines[first:first] = replacement
        else:
            if self.lines and self.lines[-1]:
                self.lines.append("")
            self.lines.extend(replacement)

    def merge_sections(self, other, exclude=()):
        other = other if isinstance(other, Ini) else Ini(other)
        excluded = set(exclude)
        for section, ranges in other._sections().items():
            if section not in excluded:
                content = [line for start, end in ranges for line in other.lines[start + 1:end]]
                self.replace_section(section, "\n".join(content))

    def validate(self):
        if self.get("Config", "version") != "1":
            raise ValueError("invalid Config/version")
        for key in ("boot_elf", "iso"):
            value = self.get("Firmware", key)
            if not value or any(c in value for c in "\r\n\0"):
                raise ValueError(f"invalid Firmware/{key}")
        bounds = {"Audio": {"volume": (0, 100), "last_volume": (1, 100)},
                  "Graphics": {"live_scale": (1, 4), "gpu_scale": (1, 2)},
                  "Launcher": {"window_width": (1, 100000), "window_height": (1, 100000)},
                  "Saves": {"active_slot": (1, 2147483647)}}
        for section, keys in bounds.items():
            for key, (low, high) in keys.items():
                value = self.get(section, key)
                if value is not None and (not re.fullmatch(r"[0-9]+", value)
                                          or not low <= int(value) <= high):
                    raise ValueError(f"invalid {section}/{key}")
        aspect = self.get("Graphics", "aspect")
        if aspect is not None and aspect not in ("16:9", "4:3"):
            raise ValueError("invalid Graphics/aspect")
        game_width = self.get("Graphics", "game_width")
        game_height = self.get("Graphics", "game_height")
        if (game_width is None) != (game_height is None):
            raise ValueError("invalid Graphics/game_width and game_height pair")
        if game_width is not None:
            for key, value in (("game_width", game_width), ("game_height", game_height)):
                if not re.fullmatch(r"[0-9]+", value):
                    raise ValueError(f"invalid Graphics/{key}")
            width, height = int(game_width), int(game_height)
            if (width, height) != (0, 0) and not (
                    1 <= width <= 16384 and 1 <= height <= 16384):
                raise ValueError("invalid Graphics/game_width and game_height pair")
        for key, low, high in (("sensitivity", 0.0001, 1.0), ("center_rate", 0.0, 1.0)):
            value = self.get("Mouse", key)
            if value is not None:
                if not re.fullmatch(r"-?[0-9]+(?:\.[0-9]+)?", value):
                    raise ValueError(f"invalid Mouse/{key}")
                try:
                    number = float(value)
                except ValueError:
                    raise ValueError(f"invalid Mouse/{key}") from None
                if not math.isfinite(number) or not low <= number <= high:
                    raise ValueError(f"invalid Mouse/{key}")
        for key in ("invert_x", "invert_y"):
            value = self.get("Mouse", key)
            if value is not None and value not in ("0", "1"):
                raise ValueError(f"invalid Mouse/{key}")
        value = self.get("Debug", "test_menu")
        if value is not None and value not in ("0", "1"):
            raise ValueError("invalid Debug/test_menu")
        for section, key in (("Input", "active"), ("Saves", "active_card")):
            value = self.get(section, key)
            if value is not None and (not value or any(c in value for c in "\r\n\0")):
                raise ValueError(f"invalid {section}/{key}")
        active = self.get("Input", "active")
        if active is not None and not re.fullmatch(r"[A-Za-z0-9_-]{1,32}", active):
            raise ValueError("invalid Input/active")
        for section, ranges in self._sections().items():
            if section.casefold().startswith("input.profile."):
                if not re.fullmatch(r"Input\.profile\.[A-Za-z0-9_-]{1,32}", section):
                    raise ValueError(f"invalid input profile name: {section}")
                for start, end in ranges:
                    for line in self.lines[start + 1:end]:
                        match = _KEY.fullmatch(line)
                        if not match:
                            continue
                        key, value = match.group(1).strip(), match.group(2).strip()
                        if key == "device" and (not re.fullmatch(r"[0-3]", value)):
                            raise ValueError(f"invalid {section}/device")
                        if key.endswith(".deadzone") or key.endswith(".sensitivity"):
                            try:
                                number = float(value)
                            except ValueError:
                                raise ValueError(f"invalid {section}/{key}") from None
                            low, high = (0, 1) if key.endswith(".deadzone") else (.1, 4)
                            if not low <= number <= high:
                                raise ValueError(f"invalid {section}/{key}")
        return self

    def text(self):
        return "\n".join(self.lines) + "\n"


def migrate_legacy(ini, root):
    from pathlib import Path
    root = Path(root)
    migrated = Ini(ini.text())

    def read(path):
        try:
            return Ini.read(path)
        except (OSError, UnicodeError, ValueError) as error:
            raise ValueError(f"Cannot read legacy INI {path}: {error}") from error

    controls = root / "config/controls.ini"
    if controls.is_file() and not controls.is_symlink():
        source = read(controls)
        for section, ranges in source._sections().items():
            mapped = "Input" if section.casefold() == "controls" else (
                "Input.profile." + section[len("profile."):]
                if section.casefold().startswith("profile.") else None)
            if mapped:
                content = [line for start, end in ranges for line in source.lines[start + 1:end]]
                candidate = Ini(migrated.text())
                candidate.replace_section(mapped, "\n".join(content))
                try:
                    candidate.validate()
                except ValueError:
                    if mapped.startswith("Input.profile."):
                        raise
                    continue
                migrated = candidate
    launcher = root / "config/launcher.ini"
    if launcher.is_file() and not launcher.is_symlink():
        source = read(launcher)
        for old_section, old_key, section, key in (
                ("audio", "lastVolume", "Audio", "last_volume"),
                ("window", "width", "Launcher", "window_width"),
                ("window", "height", "Launcher", "window_height"),
                ("saves", "activeCard", "Saves", "active_card")):
            value = source.get(old_section, old_key)
            if value is not None:
                candidate = Ini(migrated.text())
                candidate.set(section, key, value)
                try:
                    candidate.validate()
                except ValueError:
                    continue
                migrated = candidate
    for filename, section, key, low, high in (
            ("volume.txt", "Audio", "volume", 0, 100),
            ("gs-live-scale.txt", "Graphics", "live_scale", 1, 4)):
        path = root / filename
        if path.is_file() and not path.is_symlink():
            try:
                value = path.read_text(encoding="utf-8")
            except (OSError, UnicodeError) as error:
                raise ValueError(f"Cannot read legacy setting {path}: {error}") from error
            match = re.fullmatch(r"[ \t]*([0-9]+)[ \t]*(?:\r?\n)?", value)
            if match:
                try:
                    number = int(match.group(1))
                except ValueError:
                    continue
                if low <= number <= high:
                    migrated.set(section, key, str(number))
    ini.lines = migrated.lines
