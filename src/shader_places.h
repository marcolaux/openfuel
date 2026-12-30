#pragma once
// Where shader programs and their tables are looked up. The files in the program package come first: they were made for this
// very program, while the card may hold older ones under the same name that an earlier version or a developer left there.
// What the console compiles itself is always written to the card.
#include <cstddef>
#include <string>

namespace fuelgx
{
namespace shaderplaces
{

constexpr const char* kPackageShaders = "app0:shaders/";  // shadercache.pack, shadervariants.pack, index.txt, usedshaders.txt
constexpr const char* kPackageTables = "app0:shaderlib/"; // requests.tsv, techniques.tsv
constexpr unsigned kPlaces = 2u;

// Place 0 is the package, place 1 the card.
inline std::string ShaderFilePlace(unsigned place, const std::string& cacheDir, const char* file)
{
    return (place == 0u ? std::string(kPackageShaders) : cacheDir) + file;
}
inline std::string ShaderTablePlace(unsigned place, const std::string& dataDir, const char* file)
{
    return (place == 0u ? std::string(kPackageTables) : dataDir + "shaderlib/") + file;
}

// Files a computer adds to a folder by itself ("._base.vhl", ".DS_Store", "Thumbs.db", "desktop.ini"). They are not the game's:
// read as shader sources they would change the stamp of the request index and make a good pack look foreign.
inline bool IsStrayFile(const std::string& name)
{
    if (name.empty() || name[0] == '.')
        return true;
    std::string low = name;
    for (char& c : low)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return low == "thumbs.db" || low == "desktop.ini";
}

} // namespace shaderplaces
} // namespace fuelgx
