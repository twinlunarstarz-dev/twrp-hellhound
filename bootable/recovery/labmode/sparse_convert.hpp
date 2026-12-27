/*
 * sparse_convert.hpp - Android sparse-image detection and streaming
 * conversion to raw (spec section 4.2.3: sparse inputs are converted once at
 * staging time; the reuses-the-simg2img-idiom note in G13 refers to the same
 * magic/format family defined by system/core/libsparse/sparse_format.h).
 * Streaming design keeps memory bounded for cache-class images. CRC32
 * verification against image_checksum is enforced (fail-closed); don't-care
 * chunks count as zeros per sparse_format.h:102-105.
 */
#ifndef _LAB_MODE_SPARSE_CONVERT_HPP
#define _LAB_MODE_SPARSE_CONVERT_HPP

#include <cstddef>
#include <string>

namespace lab {

bool ImgIsSparse(const unsigned char* d, size_t n);
bool SparseToRawFile(const std::string& src_path, const std::string& dst_path, std::string& err);

}  // namespace lab

#endif  // _LAB_MODE_SPARSE_CONVERT_HPP
