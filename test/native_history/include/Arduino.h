#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

unsigned long millis();

// Minimal FS File stub so HistoryStore.h can declare streaming export/restore APIs.
class File {
public:
    operator bool() const { return false; }
    size_t read(uint8_t *, size_t) { return 0; }
    size_t write(const uint8_t *, size_t) { return 0; }
    size_t write(const char *, size_t) { return 0; }
    bool seek(uint32_t) { return false; }
    void close() {}
    void flush() {}
    size_t size() const { return 0; }
};
