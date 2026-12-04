#pragma once
#include <cstddef>

namespace qz
{
// web/*.html, embedded at build time (cmake/EmbedFiles.cmake)
extern const unsigned char kPlayHtml[];
extern const size_t kPlayHtmlSize;
extern const unsigned char kAdminHtml[];
extern const size_t kAdminHtmlSize;
}// namespace qz
