#include "Internal.hpp"
#include <charconv>

namespace GView::Type::Matcher
{

class OffsetMagicMatcher final : public MagicMatcher
{
    size_t offset;

  public:
    explicit OffsetMagicMatcher(size_t position) : offset(position)
    {
    }

    bool Match(AppCUI::Utils::BufferView buffer, TextParser& text) override
    {
        if (offset >= buffer.GetLength())
            return false;
        return MagicMatcher::Match({ buffer.GetData() + offset, buffer.GetLength() - offset }, text);
    }
};

Interface* CreateFromString(std::string_view str)
{
    Interface* i = nullptr;
    string_view data;
    if (str.empty())
        return nullptr;

    auto ch = str[0];
    switch (ch)
    {
    case 'm':
        if (str.starts_with("magic:"))
        {
            i    = new MagicMatcher();
            data = str.substr(6);
        }
        else if (str.starts_with("magic@"))
        {
            const auto separator = str.find(':', 6);
            if (separator == string_view::npos)
                return nullptr;
            size_t offset = 0;
            const auto end = str.data() + separator;
            const auto result = std::from_chars(str.data() + 6, end, offset);
            if (result.ec != std::errc{} || result.ptr != end)
                return nullptr;
            i    = new OffsetMagicMatcher(offset);
            data = str.substr(separator + 1);
        }
        break;
    case 's':
        if (str.starts_with("startswith:"))
        {
            i    = new StartsWithMatcher();
            data = str.substr(11);
        }
        break;
    case 'l':
        if (str.starts_with("linestartswith:"))
        {
            i    = new LineStartsWithMatcher();
            data = str.substr(15);
        }
        break;
    }
    if (i == nullptr)
        return nullptr;
    if (i->Init(data) == false)
    {
        delete i;
        return nullptr;
    }
    return i;
}
} // namespace GView::Type::Matcher
