#pragma once
// Files of the host tests. Each run of a test has a folder of its own, so that two checkouts can be tested at the same time; the folder
// goes when the test ends.
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <string>
#include <system_error>
#include <unistd.h>

namespace fuelgx::test
{
inline const std::string& TmpDir()
{
    static const std::string* dir = [] {
        const char* base = std::getenv("TMPDIR");
        std::string made = std::string(base && *base ? base : "/tmp") + "/fuelgx_test_XXXXXX";
        if (!mkdtemp(made.data()))
        {
            std::perror("no folder for the files of the test");
            std::exit(1);
        }
        return new std::string(made);
    }();
    static const int atEnd = std::atexit([] {
        std::error_code ignored;
        std::filesystem::remove_all(TmpDir(), ignored);
    });
    (void)atEnd;
    return *dir;
}

// The path of a file in it; the text stays valid until the test ends.
inline const char* TmpFile(const char* name)
{
    static std::deque<std::string>* paths = new std::deque<std::string>;
    paths->push_back(TmpDir() + "/" + name);
    return paths->back().c_str();
}
} // namespace fuelgx::test
