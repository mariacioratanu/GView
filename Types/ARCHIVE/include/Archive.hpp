#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bit7z
{
class Bit7zLibrary;
class BitArchiveReader;
class BitInFormat;
}

namespace GView::Type::Archive
{
inline constexpr size_t MaxFileSize = 128 * 1024 * 1024;

struct Format
{
    const char* name;
    const bit7z::BitInFormat& decoder;
    std::string_view magic;
    size_t minimumSize;
    size_t offset = 0;

    std::string Pattern() const;
};

extern const Format Formats[9];
const Format* Detect(std::span<const uint8_t> header);

struct Entry
{
    std::string name;
    bool directory;
    uint32_t index;
    std::optional<uint64_t> size;
    std::optional<uint64_t> packedSize;
    bool encrypted = false;
    std::vector<size_t> children;
};

class Archive
{
    std::unique_ptr<bit7z::Bit7zLibrary> library;
    std::vector<uint8_t> input;
    std::unique_ptr<bit7z::BitArchiveReader> reader;
    std::vector<Entry> entries;

    void BuildTree(const std::string& fallbackName);

  public:
    explicit Archive(const std::filesystem::path& libraryPath);
    ~Archive();
    void OpenFile(const std::filesystem::path& path, const Format& format);
    void OpenBuffer(std::vector<uint8_t> bytes, const Format& format, const std::filesystem::path& name);
    const Entry& Get(size_t id) const;
    uint32_t Count() const;
    std::vector<uint8_t> Extract(size_t id, size_t limit = MaxFileSize) const;
};
}
