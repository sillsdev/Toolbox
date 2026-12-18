#pragma once

#include "Str8.h"
#include <atlenc.h>
#include <algorithm>

// Windows profile APIs can truncate non-ASCII values in an ANSI INI file.
// Keep existing plain paths readable. The prefix cannot start a Windows path.
namespace ProjectIni
{
    inline Str8 EncodePath(const char* path)
    {
        const std::string bytes(path);
        if (std::all_of(bytes.begin(), bytes.end(), [](unsigned char c) { return c < 128; }))
            return path;
        const int length = static_cast<int>(bytes.size());
        int size = ATL::AtlHexEncodeGetRequiredLength(length);
        std::string hex(size, ' ');
        if (!ATL::AtlHexEncode(reinterpret_cast<const BYTE*>(path), length, hex.data(), &size))
            return Str8();
        hex.resize(size);
        return ("utf8:" + hex).c_str();
    }

    inline Str8 DecodePath(const Str8& value)
    {
        if (value.Left(5) != "utf8:")
            return value;
        const Str8 hex = value.Mid(5);
        if (hex.IsEmpty() || hex.GetLength() % 2)
            return Str8();
        int size = ATL::AtlHexDecodeGetRequiredLength(hex.GetLength());
        std::string bytes(size, ' ');
        if (!ATL::AtlHexDecode(hex, hex.GetLength(), reinterpret_cast<BYTE*>(bytes.data()), &size)
            || bytes.find('\0') != std::string::npos)
            return Str8();
        return bytes.c_str();
    }
}
