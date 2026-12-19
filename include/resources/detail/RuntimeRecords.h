#pragma once

#include "common/SdBinaryRead.h"

// The contract loader has already resolved the section offsets.
struct RuntimeRecords {
    ~RuntimeRecords() { file.close(); }

    bool open(SdFat *sd) { return sd != nullptr && file.open("/runtime.bin", FILE_READ); }

    template <typename Record>
    bool read(uint32_t offset, uint16_t index, Record &record) {
        return readSdAt(file, offset + static_cast<uint32_t>(index) * sizeof(record), &record, sizeof(record));
    }

    SdBaseFile file;
};
