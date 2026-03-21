#pragma once

#include <cstdint>
#include <ios>

/**
 * @brief Recognized byte-order marks used by strategy validators.
 */
enum class KnownBom { None, Utf8, Utf16Le, Utf16Be, Utf32Le, Utf32Be };

/**
 * @brief Detects a known BOM from a file prefix buffer.
 * @param bom Pointer to the first bytes of the file.
 * @param bytesRead Number of bytes available in @p bom.
 * @return KnownBom value for detected BOM, or KnownBom::None.
 */
inline KnownBom detectBom(const unsigned char* bom, std::streamsize bytesRead) {
    if (bytesRead >= 3 && bom[0] == 0xEF && bom[1] == 0xBB && bom[2] == 0xBF) {
        return KnownBom::Utf8;
    }

    if (bytesRead < 2) {
        return KnownBom::None;
    }

    if (bom[0] == 0xFF && bom[1] == 0xFE) {
        return (bytesRead >= 4 && bom[2] == 0x00 && bom[3] == 0x00) ? KnownBom::Utf32Le : KnownBom::Utf16Le;
    }

    if (bom[0] == 0xFE && bom[1] == 0xFF) {
        return KnownBom::Utf16Be;
    }

    if (bytesRead >= 4 && bom[0] == 0x00 && bom[1] == 0x00 && bom[2] == 0xFE && bom[3] == 0xFF) {
        return KnownBom::Utf32Be;
    }

    return KnownBom::None;
}
