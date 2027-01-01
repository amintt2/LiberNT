/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     A zip archive that is read from memory
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include "minizip/ioapi.h"
#include "minizip/unzip.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace lntget
{

/* Lives as long as the archive that is opened from it */
struct MemoryFile
{
    explicit MemoryFile(const std::vector<uint8_t> &contents) : bytes(contents) {}

    const std::vector<uint8_t> &bytes;
    std::size_t position = 0;
};

inline voidpf ZCALLBACK OpenMemory(voidpf opaque, const void *, int mode)
{
    return (mode & ZLIB_FILEFUNC_MODE_READWRITEFILTER) == ZLIB_FILEFUNC_MODE_READ ? opaque : nullptr;
}

inline uLong ZCALLBACK ReadMemory(voidpf, voidpf stream, void *buffer, uLong size)
{
    auto &file = *static_cast<MemoryFile *>(stream);
    const std::size_t amount = std::min<std::size_t>(size, file.bytes.size() - file.position);
    if (amount)
        std::memcpy(buffer, file.bytes.data() + file.position, amount);
    file.position += amount;
    return static_cast<uLong>(amount);
}

inline ZPOS64_T ZCALLBACK TellMemory(voidpf, voidpf stream)
{
    return static_cast<MemoryFile *>(stream)->position;
}

inline long ZCALLBACK SeekMemory(voidpf, voidpf stream, ZPOS64_T offset, int origin)
{
    auto &file = *static_cast<MemoryFile *>(stream);
    const std::size_t start = origin == ZLIB_FILEFUNC_SEEK_SET ? 0 : origin == ZLIB_FILEFUNC_SEEK_CUR ? file.position : file.bytes.size();
    if (offset > file.bytes.size() - start)
        return -1;
    file.position = start + static_cast<std::size_t>(offset);
    return 0;
}

inline int ZCALLBACK CloseMemory(voidpf, voidpf)
{
    return 0;
}

inline unzFile OpenArchive(MemoryFile &file)
{
    zlib_filefunc64_def functions{};
    functions.zopen64_file = OpenMemory;
    functions.zread_file = ReadMemory;
    functions.ztell64_file = TellMemory;
    functions.zseek64_file = SeekMemory;
    functions.zclose_file = CloseMemory;
    functions.zerror_file = CloseMemory;
    functions.opaque = &file;
    return unzOpen2_64("", &functions);
}

} // namespace lntget
