#include "Archive.hpp"
#include "GView.hpp"
#include <stdexcept>
#include <utility>

namespace GView::Type::Archive
{
using namespace GView::View;

constexpr std::string_view ArchiveIcon =
    "................"
    "..WWWWWWWWWWWW.."
    ".WYYYYYYYYYYYYW."
    ".WYYYYYYYYYYYYW."
    ".WWWWWWWWWWWWWW."
    "..WbbbbbbbbbbW.."
    "..WbWWWWWWWWbW.."
    "..WbWYYYYYYWbW.."
    "..WbWWWWWWWWbW.."
    "..WbbbbbbbbbbW.."
    "..WbbbWWWWbbbW.."
    "..WbbbbbbbbbbW.."
    "..WbbbbbbbbbbW.."
    "..WWWWWWWWWWWW.."
    "................"
    "................";

static std::u8string_view AsUtf8(const std::string& value)
{
    return { reinterpret_cast<const char8_t*>(value.data()), value.size() };
}

static std::filesystem::path LibraryPath()
{
    const auto directory = AppCUI::OS::GetCurrentApplicationPath().parent_path();
    if (!directory.is_absolute())
        throw std::runtime_error("Cannot determine the GView application directory.");
#ifdef BUILD_FOR_WINDOWS
    const auto path = directory / "7z.dll";
#else
    const auto path = directory / "7z.so";
#endif
    if (!std::filesystem::is_regular_file(path))
        throw std::runtime_error("The full 7-Zip library is missing next to GView. Rebuild the ARCHIVE target.");
    return path;
}

class ArchiveFile final : public TypeInterface,
                          public ContainerViewer::EnumerateInterface,
                          public ContainerViewer::OpenItemInterface
{
    std::unique_ptr<Archive> archive;
    const Format* format = nullptr;
    const std::vector<size_t>* children = nullptr;
    size_t position = 0;
    Reference<GView::Utils::SelectionZoneInterface> selection;

  public:
    std::string_view GetTypeName() override
    {
        return "ARCHIVE";
    }

    void RunCommand(std::string_view) override
    {
    }

    bool UpdateKeys(KeyboardControlsInterface*) override
    {
        return true;
    }

    uint32 GetSelectionZonesCount() override
    {
        return selection.IsValid() ? selection->GetSelectionZonesCount() : 0;
    }

    SelectionZone GetSelectionZone(uint32 index) override
    {
        return index < GetSelectionZonesCount() ? selection->GetSelectionZone(index) : SelectionZone{};
    }

    GView::Utils::JsonBuilderInterface* GetSmartAssistantContext(const std::string_view&, std::string_view) override
    {
        auto builder = GView::Utils::JsonBuilderInterface::Create();
        builder->AddU16String("Name", obj->GetName());
        builder->AddUInt("ContentSize", obj->GetData().GetSize());
        if (archive)
        {
            builder->AddString("Format", format->name);
            builder->AddUInt("EntriesCount", archive->Count());
        }
        return builder;
    }

    void Load()
    {
        auto& data = obj->GetData();
        const auto header = data.Get(0, 512, false);
        format = Detect({ header.GetData(), header.GetLength() });
        if (!format)
            throw std::runtime_error("Invalid archive header.");

        auto result = std::make_unique<Archive>(LibraryPath());
        if (obj->GetObjectType() == GView::Object::Type::File)
            result->OpenFile(std::filesystem::path(obj->GetPath()), *format);
        else
        {
            if (data.GetSize() > MaxFileSize)
                throw std::length_error("This nested archive exceeds 128 MiB.");
            const auto buffer = data.CopyEntireFile();
            if (buffer.GetLength() != data.GetSize())
                throw std::runtime_error("Cannot read the complete nested archive.");
            std::vector<uint8_t> input(buffer.GetData(), buffer.GetData() + buffer.GetLength());
            result->OpenBuffer(std::move(input), *format, std::filesystem::path(obj->GetName()));
        }
        archive = std::move(result);
    }

    bool BeginIteration(std::u16string_view path, TreeViewItem parent) override
    {
        const auto id = path.empty() ? 0 : parent.GetData(0);
        children = &archive->Get(id).children;
        position = 0;
        return !children->empty();
    }

    bool PopulateItem(TreeViewItem item) override
    {
        const auto id = (*children)[position++];
        const auto& entry = archive->Get(id);
        item.SetData(id);
        item.SetText(AsUtf8(entry.name));
        item.SetPriority(entry.directory);
        item.SetExpandable(entry.directory);
        item.SetText(1, entry.directory ? "Folder" : "File");
        if (!entry.directory)
        {
            item.SetText(2, entry.size ? std::to_string(*entry.size) : "-");
            item.SetText(3, entry.packedSize ? std::to_string(*entry.packedSize) : "-");
            item.SetText(4, entry.encrypted ? "Yes" : "No");
        }
        return position < children->size();
    }

    void OnOpenItem(std::u16string_view path, TreeViewItem item) override
    {
        const auto id = item.GetData(0);
        const auto& entry = archive->Get(id);
        if (entry.directory)
            return;
        try
        {
            const auto bytes = archive->Extract(id);
            if (bytes.empty())
            {
                Dialogs::MessageBox::ShowNotification("Archive", "This file is empty.");
                return;
            }
            std::u16string fullPath(obj->GetPath());
            fullPath += u'/';
            fullPath += path;
            GView::App::OpenBuffer({ bytes.data(), bytes.size() }, AsUtf8(entry.name), fullPath,
                                    GView::App::OpenMethod::BestMatch, "", Application::GetCurrentWindow(), "bit7z extraction");
        }
        catch (const std::exception& error)
        {
            Dialogs::MessageBox::ShowError("Cannot extract archive entry", error.what());
        }
    }

    bool Populate(Reference<WindowInterface> window)
    {
        try
        {
            Load();
        }
        catch (const std::exception& error)
        {
            Dialogs::MessageBox::ShowError("Cannot read archive", error.what());
        }

        if (archive)
        {
            ContainerViewer::Settings settings;
            settings.SetIcon(ArchiveIcon);
            settings.SetPathSeparator(u'/');
            settings.AddProperty("Format", format->name);
            settings.AddProperty("Entries", std::to_string(archive->Count()));
            settings.AddProperty("Archive size", std::to_string(obj->GetData().GetSize()));
            settings.AddProperty("Signature", format->Pattern());
            settings.SetColumns({ "n:&Name,a:l,w:42", "n:&Type,a:l,w:10", "n:&Size,a:r,w:16",
                                  "n:&Packed,a:r,w:16", "n:&Encrypted,a:l,w:12" });
            settings.SetEnumerateCallback(this);
            settings.SetOpenItemCallback(this);
            if (!window->CreateViewer(settings))
                return false;
            if (auto hdf = window->GetHDF(); hdf.IsValid())
            {
                const std::string_view predicates[] = { "IsArchive" };
                hdf->DiscloseUnary(window->GetSubject(), predicates, "opened the archive with bit7z");
            }
        }

        BufferViewer::Settings buffer;
        if (format)
        {
            buffer.AddZone(format->offset, format->magic.size(), { Color::Black, Color::Yellow }, "Magic");
            buffer.AddBookmark(1, format->offset);
        }
        selection = window->GetSelectionZoneInterfaceFromViewerCreation(buffer);
        return selection.IsValid() || archive != nullptr;
    }
};

template <size_t... Indices>
void RegisterPatterns(IniSection section, std::index_sequence<Indices...>)
{
    section["Pattern"] = std::initializer_list<std::string>{ Formats[Indices].Pattern()... };
}
}

using namespace GView::Type::Archive;

GVIEW_PLUGIN_ENTRY_POINTS {
PLUGIN_EXPORT bool Validate(const BufferView& buffer, const std::string_view&)
{
    return Detect({ buffer.GetData(), buffer.GetLength() }) != nullptr;
}

PLUGIN_EXPORT GView::TypeInterface* CreateInstance()
{
    return new ArchiveFile();
}

PLUGIN_EXPORT bool PopulateWindow(Reference<GView::View::WindowInterface> window)
{
    return window->GetObject()->GetContentType<ArchiveFile>()->Populate(window);
}

PLUGIN_EXPORT void RegisterPlugin(Reference<GView::PluginRegistry> registry)
{
    registry->HDFVocabulary().Predicate("IsArchive", { { "x", "Subject" } }, "{x} is an archive");
}

PLUGIN_EXPORT void UpdateSettings(IniSection section)
{
    RegisterPatterns(section, std::make_index_sequence<std::size(Formats)>{});
    section["Extension"] = std::initializer_list<const char*>{ "7z", "rar", "cab", "tar", "gz", "tgz", "bz2", "tbz2",
                                                               "xz", "txz", "zst", "zstd", "tzst" };
    section["Priority"] = 1;
    section["Description"] = "Archives and compressed files (bit7z)";
}
}
