#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace drakengard::config {

class IniFile {
public:
    static bool parse(std::string_view text, IniFile* out, std::string* error = nullptr);
    static bool loadFile(const std::filesystem::path& path, IniFile* out, std::string* error = nullptr);
    std::string serialize() const;
    std::string get(std::string_view section, std::string_view key, std::string defaultValue = {}) const;
    bool has(std::string_view section, std::string_view key) const;
    void set(std::string_view section, std::string_view key, std::string_view value);
    void eraseSection(std::string_view section);
    void eraseSectionsWithPrefix(std::string_view prefix);
    const std::map<std::string, std::map<std::string, std::string>>& sections() const { return values; }

private:
    struct Line { std::string text, section, key; bool assignment{}; };
    std::vector<Line> lines;
    std::map<std::string, std::map<std::string, std::string>> values;
};

bool writeAtomic(const std::filesystem::path& path, std::string_view bytes, std::string* error = nullptr);

class FileLock {
public:
    explicit FileLock(const std::filesystem::path& path, std::string* error = nullptr);
    ~FileLock();
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    bool locked() const { return handle != -1; }
private:
    long long handle{-1};
};

} // namespace drakengard::config
