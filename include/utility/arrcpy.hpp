#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>

namespace CoTP {

template <size_t Size>
void arrcpy(char (&dst)[Size], const char* src) { // NOLINT
    std::strncpy(dst, src, Size);
}

template <size_t DSize, size_t SSize>
void arrcpy(char (&dst)[DSize], const char (&src)[SSize]) { // NOLINT
    std::strncpy(dst, src, std::min(DSize, SSize));
}

template <size_t DSize, size_t SSize>
void arrcpy(char (&dst)[DSize], const std::array<char, SSize>& src) { // NOLINT
    std::strncpy(dst, src.data(), std::min(DSize, SSize));
}

} // namespace CoTP
