#include "fuelgx/language.h"
#include "fuelgx/safe_file.h"

#include <cstdio>

namespace fuelgx
{

const Language kLanguages[kLanguageCount] = {
    {1, "ENGLISH (US)", "LANGUAGE"}, {10, "ENGLISH (UK)", "LANGUAGE"}, {2, "FRAN\xC3\x87" "AIS", "LANGUE"},
    {3, "ESPA\xC3\x91OL", "IDIOMA"}, {4, "DEUTSCH", "SPRACHE"},       {5, "ITALIANO", "LINGUA"},
};

const Language* FindLanguage(int32_t file)
{
    for (const Language& l : kLanguages)
        if (l.file == file)
            return &l;
    return nullptr;
}

std::string TrTextPath(const std::string& dataRoot, int32_t file)
{
    char name[32];
    std::snprintf(name, sizeof(name), "/trtext/tt%02d.pc", static_cast<int>(file));
    return dataRoot + name;
}

int32_t LanguageOfSystem(int32_t sceLanguage)
{
    switch (sceLanguage) // SCE_SYSTEM_PARAM_LANG_*
    {
    case 2: return 2;   // French
    case 3: return 3;   // Spanish
    case 4: return 4;   // German
    case 5: return 5;   // Italian
    case 18: return 10; // British English
    default: return 1;
    }
}

namespace
{
bool Has(int32_t file, uint32_t available)
{
    for (uint32_t i = 0u; i < kLanguageCount; ++i)
        if (kLanguages[i].file == file)
            return (available >> i) & 1u;
    return false;
}
} // namespace

int32_t ChooseLanguage(int32_t choice, int32_t system, uint32_t available)
{
    for (const int32_t file : {choice, system, 1, 10})
        if (Has(file, available))
            return file;
    for (uint32_t i = 0u; i < kLanguageCount; ++i)
        if ((available >> i) & 1u)
            return kLanguages[i].file;
    return 1;
}

int32_t NextLanguageChoice(int32_t choice, uint32_t available)
{
    uint32_t from = 0u;
    for (uint32_t i = 0u; i < kLanguageCount; ++i)
        if (kLanguages[i].file == choice)
            from = i + 1u;
    for (uint32_t i = from; i < kLanguageCount; ++i)
        if ((available >> i) & 1u)
            return kLanguages[i].file;
    return kLanguageAuto;
}

static bool LanguageFileParses(const std::string& text)
{
    int value = 0;
    return std::sscanf(text.c_str(), "%d", &value) == 1;
}

int32_t LoadLanguageChoice(const char* path)
{
    std::string text;
    int value = 0;
    if (!path || !LoadSettledText(path, &text, LanguageFileParses) || std::sscanf(text.c_str(), "%d", &value) != 1)
        return kLanguageAuto;
    return FindLanguage(value) ? value : kLanguageAuto;
}

bool SaveLanguageChoice(const char* path, int32_t choice)
{
    return path && SaveTextSafely(path, std::to_string(choice) + "\n", LanguageFileParses);
}

} // namespace fuelgx
