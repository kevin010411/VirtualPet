#ifndef SD_BINARY_READ_H
#define SD_BINARY_READ_H

#include <SdFat.h>
#include <stddef.h>

// Binary contracts use SdFat's base file type directly.  The Arduino File
// facade inherits Stream and retains String/numeric conversion helpers even
// though the firmware only needs exact binary reads.
inline bool readSdAt(SdBaseFile &file, uint32_t offset, void *destination, size_t size)
{
    return destination != nullptr && file.seekSet(offset) &&
           file.read(destination, size) == static_cast<int>(size);
}

#endif // SD_BINARY_READ_H
