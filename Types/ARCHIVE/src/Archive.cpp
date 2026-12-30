#include "Archive.hpp"
#include <bit7z/bit7zlibrary.hpp>
#include <bit7z/bitarchivereader.hpp>
#include <algorithm>
#include <exception>
#include <map>
#include <stdexcept>

namespace GView::Type::Archive
{
using namespace std::string_view_literals;

const Format Formats[] = {
    { "TAR", bit7z::BitFormat::Tar, "ustar"sv, 512, 257 },
    { "7z", bit7z::BitFormat::SevenZip, "7z\xBC\xAF\x27\x1C"sv, 32 },
    { "RAR", bit7z::BitFormat::Rar, "Rar!\x1A\x07\x00"sv, 20 },
    { "RAR5", bit7z::BitFormat::Rar5, "Rar!\x1A\x07\x01\x00"sv, 16 },
    { "CAB", bit7z::BitFormat::Cab, "MSCF\0\0\0\0"sv, 36 },
    { "GZip", bit7z::BitFormat::GZip, "\x1F\x8B\x08"sv, 18 },
    { "BZip2", bit7z::BitFormat::BZip2, "BZh"sv, 14 },
    { "XZ", bit7z::BitFormat::Xz, "\xFD" "7zXZ\x00"sv, 32 },
    { "Zstandard", bit7z::BitFormat::Zstd, "\x28\xB5\x2F\xFD"sv, 9 }
};

std::string Format::Pattern() const
{
    constexpr char hex[] = "0123456789ABCDEF";
    std::string result = offset == 0 ? "magic:" : "magic@" + std::to_string(offset) + ":";
    for (unsigned char byte : magic)
    {
        if (result.back() != ':')
            result += ' ';
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

static bool ValidTarChecksum(std::span<const uint8_t> header)
{
    size_t stored = 0;
    size_t sum = 0;
    bool finished = false;
    for (size_t i = 0; i < 512; i++)
    {
        if (i >= 148 && i < 156)
        {
            const auto byte = header[i];
            if (!finished && byte >= '0' && byte <= '7')
                stored = stored * 8 + byte - '0';
            else if (byte == 0 || byte == ' ')
                finished = finished || stored != 0 || byte == 0;
            else
                return false;
            sum += ' ';
        }
        else
            sum += header[i];
    }
    return sum == stored;
}

static bool ValidBZip2Header(std::span<const uint8_t> header)
{
    if (header.size() < 10 || header[3] < '1' || header[3] > '9')
        return false;
    constexpr auto block = "\x31\x41\x59\x26\x53\x59"sv;
    constexpr auto end = "\x17\x72\x45\x38\x50\x90"sv;
    const std::string_view marker(reinterpret_cast<const char*>(header.data() + 4), 6);
    return marker == block || marker == end;
}

const Format* Detect(std::span<const uint8_t> header)
{
    for (const auto& format : Formats)
    {
        if (header.size() < format.minimumSize || format.offset > header.size() || format.magic.size() > header.size() - format.offset)
            continue;
        const auto* start = reinterpret_cast<const char*>(header.data() + format.offset);
        if (std::string_view(start, format.magic.size()) != format.magic)
            continue;
        if (&format.decoder == &bit7z::BitFormat::Tar && !ValidTarChecksum(header))
            continue;
        if (&format.decoder == &bit7z::BitFormat::BZip2 && !ValidBZip2Header(header))
            continue;
        if (&format.decoder == &bit7z::BitFormat::GZip && (header[3] & 0xE0) != 0)
            continue;
        return &format;
    }
    return nullptr;
}

static std::string Utf8Path(const std::filesystem::path& path)
{
    const auto text = path.u8string();
    return { reinterpret_cast<const char*>(text.data()), text.size() };
}

Archive::Archive(const std::filesystem::path& libraryPath)
    : library(std::make_unique<bit7z::Bit7zLibrary>(Utf8Path(libraryPath)))
{
}

Archive::~Archive() = default;

void Archive::OpenFile(const std::filesystem::path& path, const Format& format)
{
    reader = std::make_unique<bit7z::BitArchiveReader>(*library, Utf8Path(path), format.decoder);
    BuildTree(Utf8Path(path.stem()));
}

void Archive::OpenBuffer(std::vector<uint8_t> bytes, const Format& format, const std::filesystem::path& name)
{
    reader.reset();
    input = std::move(bytes);
    reader = std::make_unique<bit7z::BitArchiveReader>(*library, input, format.decoder);
    BuildTree(Utf8Path(name.stem()));
}

static std::optional<uint64_t> ReadSize(const bit7z::BitArchiveItemOffset& item, bit7z::BitProperty property)
{
    const auto value = item.itemProperty(property);
    if (value.isEmpty())
        return std::nullopt;
    return value.getUInt64();
}

void Archive::BuildTree(const std::string& fallbackName)
{
    entries.clear();
    entries.push_back({ "/", true, 0, {}, {}, false, {} });
    std::map<std::pair<size_t, std::string>, size_t> folders;
    for (const auto& item : *reader)
    {
        std::string path = item.path();
        if (path.empty())
            path = fallbackName.empty() ? "content" : fallbackName;
        std::replace(path.begin(), path.end(), '\\', '/');
        size_t parent = 0;
        size_t start = 0;
        while (start < path.size())
        {
            const auto end = path.find('/', start);
            auto name = path.substr(start, end - start);
            if (end == std::string::npos && !item.isDir())
            {
                entries[parent].children.push_back(entries.size());
                const auto size = ReadSize(item, bit7z::BitProperty::Size);
                const auto packed = ReadSize(item, bit7z::BitProperty::PackSize);
                entries.push_back({ name, false, item.index(), size, packed, item.isEncrypted(), {} });
                break;
            }
            if (!name.empty() && name != ".")
            {
                const auto [folder, added] = folders.emplace(std::make_pair(parent, name), entries.size());
                if (added)
                {
                    entries[parent].children.push_back(entries.size());
                    entries.push_back({ name, true, 0, {}, {}, false, {} });
                }
                parent = folder->second;
            }
            if (end == std::string::npos)
                break;
            start = end + 1;
        }
    }
}

const Entry& Archive::Get(size_t id) const
{
    return entries.at(id);
}

uint32_t Archive::Count() const
{
    return reader->itemsCount();
}

std::vector<uint8_t> Archive::Extract(size_t id, size_t limit) const
{
    const auto& entry = Get(id);
    if (entry.directory)
        throw std::runtime_error("Select a file inside the folder.");
    if (entry.encrypted)
        throw std::runtime_error("This file is encrypted. Password-protected entries are not supported.");
    if (entry.size && *entry.size > limit)
        throw std::length_error("This file exceeds the in-memory extraction limit.");

    bit7z::buffer_t output;
    std::exception_ptr failure;
    bit7z::RawDataCallback append = [&](const bit7z::byte_t* data, size_t size) noexcept {
        try
        {
            if (size > limit - output.size())
                throw std::length_error("This file exceeds the in-memory extraction limit.");
            if (size != 0)
                output.insert(output.end(), data, data + size);
            return true;
        }
        catch (...)
        {
            failure = std::current_exception();
            return false;
        }
    };
    try
    {
        reader->extractTo(append, entry.index);
    }
    catch (const std::exception&)
    {
        if (!failure)
            throw;
    }
    if (failure)
        std::rethrow_exception(failure);
    return output;
}
}
