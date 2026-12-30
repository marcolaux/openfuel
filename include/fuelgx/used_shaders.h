#pragma once
// The list of the shader variants that were used once (shader_build.h, LoadUsedVariants), as text.
#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

namespace fuelgx
{
namespace shaders
{

struct UsedVariantLine
{
    int quality = 0;  // the setting it was used with
    uint32_t key = 0; // which variant (kVar* in gxm_shader_build.cpp)
    std::string blob; // the program it is made from
};

inline std::string FormatUsedVariant(const UsedVariantLine& l)
{
    char line[96];
    const int n = std::snprintf(line, sizeof(line), "%d %x %s\n", l.quality, static_cast<unsigned>(l.key), l.blob.c_str());
    return n > 0 && n < static_cast<int>(sizeof(line)) ? std::string(line, static_cast<size_t>(n)) : std::string();
}

// Broken lines are left out, also a last one that was cut off while it was written.
inline std::vector<UsedVariantLine> ParseUsedVariants(const std::string& text)
{
    std::vector<UsedVariantLine> out;
    for (size_t at = 0, end; (end = text.find('\n', at)) != std::string::npos; at = end + 1)
    {
        const std::string line = text.substr(at, end - at);
        int quality = 0, used = 0;
        unsigned key = 0u;
        char blob[64];
        if (line.size() < 96u && std::sscanf(line.c_str(), "%d %x %63s%n", &quality, &key, blob, &used) == 3 &&
            static_cast<size_t>(used) == line.size() && quality >= 0 && key != 0u)
        {
            const std::string name = blob;
            if (name.size() > 4u && name.compare(name.size() - 4u, 4u, ".gxp") == 0)
                out.push_back({quality, key, name});
        }
    }
    return out;
}

// What the file has and what is still to be added to it. The file has at most kMostOf lines of one setting and no line twice:
// a launch that needs more reads the rest when it is asked for, as without a list.
class UsedVariantList
{
public:
    static constexpr uint32_t kMostOf = 1000u;
    static constexpr int kSettings = 3;
    static constexpr size_t kLongestText = 256u * 1024u; // more is not a file of ours

    // The lines of a file that is there
    void Known(const std::vector<UsedVariantLine>& lines)
    {
        for (const UsedVariantLine& l : lines)
        {
            const std::string text = FormatUsedVariant(l);
            if (!Counts(l) || text.empty())
                continue;
            if (known_.insert(text).second)
                ++count_[l.quality];
            else if (const size_t at = added_.find(text); at != std::string::npos)
                added_.erase(at, text.size()); // asked for before the file was read
        }
    }
    void Used(const UsedVariantLine& l)
    {
        const std::string text = FormatUsedVariant(l);
        if (text.empty() || !Counts(l) || count_[l.quality] >= kMostOf || !known_.insert(text).second)
            return;
        ++count_[l.quality];
        added_ += text;
    }
    // A line that names a program there is none of any more: the next Used adds it again.
    void Forget(const UsedVariantLine& l)
    {
        const std::string text = FormatUsedVariant(l);
        if (!Counts(l) || known_.erase(text) == 0u)
            return;
        --count_[l.quality];
        if (const size_t at = added_.find(text); at != std::string::npos)
            added_.erase(at, text.size());
        forgotten_.insert(text);
    }
    bool HasForgotten() const { return !forgotten_.empty(); }
    // The text of the file without what was forgotten and with what was added.
    std::string Rewritten(const std::string& text) const
    {
        std::string out;
        for (const UsedVariantLine& l : ParseUsedVariants(text))
            if (const std::string line = FormatUsedVariant(l); forgotten_.count(line) == 0u)
                out += line;
        return out + added_;
    }
    const std::string& Added() const { return added_; }
    void Written() { added_.clear(), forgotten_.clear(); }

private:
    static bool Counts(const UsedVariantLine& l) { return l.quality >= 0 && l.quality < kSettings; }
    std::set<std::string> known_, forgotten_;
    uint32_t count_[kSettings] = {};
    std::string added_;
};

} // namespace shaders
} // namespace fuelgx
