#pragma once

#include <cstdio>
#include <filesystem>

// fclose can report a delayed failure even when all writes appeared to succeed.
inline bool CloseOutput(FILE* file)
{
    const bool complete = !ferror(file);
    return fclose(file) == 0 && complete;
}

// Check the final selection, including aliases such as hard links and short names.
// The destination may be new. Other lookup failures must not authorize overwriting.
inline bool CanExportTo(const wchar_t* source, const wchar_t* destination)
{
    namespace fs = std::filesystem;
    if (!source || !*source || !destination || !*destination)
        return false;
    std::error_code error;
    const auto input = fs::absolute(source, error).lexically_normal();
    if (error)
        return false;
    const auto output = fs::absolute(destination, error).lexically_normal();
    if (error || CompareStringOrdinal(input.c_str(), -1, output.c_str(), -1, TRUE) == CSTR_EQUAL)
        return false;
    if (!fs::exists(output, error))
        return !error;
    return !fs::equivalent(input, output, error) && !error;
}
