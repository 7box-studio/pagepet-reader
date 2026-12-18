#pragma once

#include <BookStorage.h>
#include <BookTypes.h>

bool isEpubPath(const char* path);
bool isBookPath(const char* path);
// Hash the complete TXT or just the CRC-bearing ZIP directory for EPUB.
freeink::book::BookStatus bookFingerprint(freeink::book::BookSource& source, bool epub, uint32_t* out);
