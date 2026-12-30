#pragma once

// Small text files (controls, language) written as the profile is: beside the old one, flushed to the card, then renamed
// into its place. Cut off at any point, the file of that name or a whole ".new" is there.

#include <cstdio>
#include <string>

#ifdef __vita__
#include <psp2/io/fcntl.h>
#endif

namespace fuelgx
{

inline bool ReadTextFile(const std::string& path, std::string* out)
{
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char buffer[512]; // the files are a few lines
    const size_t got = std::fread(buffer, 1u, sizeof(buffer), f);
    std::fclose(f);
    out->assign(buffer, got);
    return true;
}

inline bool WriteTextFlushed(const std::string& path, const std::string& text)
{
#ifdef __vita__
    const SceUID fd = sceIoOpen(path.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0)
        return false;
    const bool wrote = sceIoWrite(fd, text.data(), static_cast<SceSize>(text.size())) == static_cast<int>(text.size());
    sceIoSyncByFd(fd, 0); // a card that cannot do it still gets the file
    return sceIoClose(fd) >= 0 && wrote;
#else
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const bool wrote = std::fwrite(text.data(), 1u, text.size(), f) == text.size();
    return std::fclose(f) == 0 && wrote;
#endif
}

// The console's rename does not replace a file.
inline bool PutInPlace(const std::string& from, const std::string& to)
{
    std::remove(to.c_str());
    return std::rename(from.c_str(), to.c_str()) == 0;
}

// `parses(text)`: it is a file of this kind. Without such a file at `path`, a ".new" that parses and ends in its last
// newline (so it is not cut off) is read and put there.
template <class Parses> bool LoadSettledText(const std::string& path, std::string* out, Parses parses)
{
    if (ReadTextFile(path, out) && parses(*out))
        return true;
    const std::string fresh = path + ".new";
    if (!ReadTextFile(fresh, out) || out->empty() || out->back() != '\n' || !parses(*out))
        return false;
    PutInPlace(fresh, path);
    return true;
}

template <class Parses> bool SaveTextSafely(const std::string& path, const std::string& text, Parses parses)
{
    std::string before;
    LoadSettledText(path, &before, parses); // a whole ".new" goes into place before it is written over
    return WriteTextFlushed(path + ".new", text) && PutInPlace(path + ".new", path);
}

} // namespace fuelgx
