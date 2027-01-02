#include <core/crypto/crypto.hpp>

#include <zlib.h>

#include <array>

namespace b_music_base_ncm::crypto {

namespace {

constexpr std::string_view kBase64Alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

constexpr std::string_view kSafeBase64Alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

std::string base64_encode_impl(std::span<const std::uint8_t> data,
                               std::string_view alphabet) {
  std::string out;
  out.reserve(((data.size() + 2) / 3) * 4);
  std::size_t i = 0;
  while (i + 3 <= data.size()) {
    const std::uint32_t v = (static_cast<std::uint32_t>(data[i]) << 16U) |
                            (static_cast<std::uint32_t>(data[i + 1]) << 8U) |
                            static_cast<std::uint32_t>(data[i + 2]);
    out.push_back(alphabet[(v >> 18U) & 0x3fU]);
    out.push_back(alphabet[(v >> 12U) & 0x3fU]);
    out.push_back(alphabet[(v >> 6U) & 0x3fU]);
    out.push_back(alphabet[v & 0x3fU]);
    i += 3;
  }

  const std::size_t rem = data.size() - i;
  if (rem == 1) {
    const std::uint32_t v = static_cast<std::uint32_t>(data[i]) << 16U;
    out.push_back(alphabet[(v >> 18U) & 0x3fU]);
    out.push_back(alphabet[(v >> 12U) & 0x3fU]);
    out.push_back('=');
    out.push_back('=');
  } else if (rem == 2) {
    const std::uint32_t v = (static_cast<std::uint32_t>(data[i]) << 16U) |
                            (static_cast<std::uint32_t>(data[i + 1]) << 8U);
    out.push_back(alphabet[(v >> 18U) & 0x3fU]);
    out.push_back(alphabet[(v >> 12U) & 0x3fU]);
    out.push_back(alphabet[(v >> 6U) & 0x3fU]);
    out.push_back('=');
  }
  return out;
}

int b64_char_val(unsigned char c) noexcept {
  if (c >= 'A' && c <= 'Z') {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9') {
    return c - '0' + 52;
  }
  if (c == '+' || c == '-') {
    return 62;
  }
  if (c == '/' || c == '_') {
    return 63;
  }
  return -1;
}

Result<std::vector<std::uint8_t>> base64_decode_impl(std::string_view encoded) {
  std::string cleaned;
  cleaned.reserve(encoded.size());
  for (char ch : encoded) {
    if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
      continue;
    }
    cleaned.push_back(ch);
  }
  while (cleaned.size() % 4 != 0) {
    cleaned.push_back('=');
  }

  std::vector<std::uint8_t> out;
  out.reserve((cleaned.size() / 4) * 3);

  for (std::size_t i = 0; i < cleaned.size(); i += 4) {
    const char c0 = cleaned[i];
    const char c1 = cleaned[i + 1];
    const char c2 = cleaned[i + 2];
    const char c3 = cleaned[i + 3];

    const int v0 = b64_char_val(static_cast<unsigned char>(c0));
    const int v1 = b64_char_val(static_cast<unsigned char>(c1));
    if (v0 < 0 || v1 < 0) {
      return make_error(Errc::EncodingFailure, "Invalid Base64 character");
    }

    const int v2 =
        (c2 == '=') ? 0 : b64_char_val(static_cast<unsigned char>(c2));
    const int v3 =
        (c3 == '=') ? 0 : b64_char_val(static_cast<unsigned char>(c3));
    if (v2 < 0 || v3 < 0) {
      return make_error(Errc::EncodingFailure, "Invalid Base64 character");
    }

    const std::uint32_t triple = (static_cast<std::uint32_t>(v0) << 18U) |
                                 (static_cast<std::uint32_t>(v1) << 12U) |
                                 (static_cast<std::uint32_t>(v2) << 6U) |
                                 static_cast<std::uint32_t>(v3);

    out.push_back(static_cast<std::uint8_t>((triple >> 16U) & 0xffU));
    if (c2 != '=') {
      out.push_back(static_cast<std::uint8_t>((triple >> 8U) & 0xffU));
    }
    if (c3 != '=') {
      out.push_back(static_cast<std::uint8_t>(triple & 0xffU));
    }
  }
  return out;
}

int hex_nibble(char ch) noexcept {
  if (ch >= '0' && ch <= '9') {
    return ch - '0';
  }
  if (ch >= 'a' && ch <= 'f') {
    return ch - 'a' + 10;
  }
  if (ch >= 'A' && ch <= 'F') {
    return ch - 'A' + 10;
  }
  return -1;
}

}

std::string base64_encode(std::span<const std::uint8_t> data) {
  return base64_encode_impl(data, kBase64Alphabet);
}

std::string base64_encode(std::string_view text) {
  return base64_encode(std::span<const std::uint8_t>(
      reinterpret_cast<const std::uint8_t *>(text.data()), text.size()));
}

Result<std::vector<std::uint8_t>> base64_decode(std::string_view encoded) {
  return base64_decode_impl(encoded);
}

std::string safe_base64_encode(std::span<const std::uint8_t> data) {
  return base64_encode_impl(data, kSafeBase64Alphabet);
}

Result<std::vector<std::uint8_t>> safe_base64_decode(std::string_view encoded) {
  return base64_decode_impl(encoded);
}

std::string hex_encode(std::span<const std::uint8_t> data, bool upper) {
  const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
  std::string out;
  out.reserve(data.size() * 2);
  for (std::uint8_t b : data) {
    out.push_back(digits[(b >> 4U) & 0x0fU]);
    out.push_back(digits[b & 0x0fU]);
  }
  return out;
}

Result<std::vector<std::uint8_t>> hex_decode(std::string_view hex) {
  if (hex.size() % 2 != 0) {
    return make_error(Errc::EncodingFailure, "Odd hex string length");
  }
  std::vector<std::uint8_t> out;
  out.reserve(hex.size() / 2);
  for (std::size_t i = 0; i < hex.size(); i += 2) {
    const int hi = hex_nibble(hex[i]);
    const int lo = hex_nibble(hex[i + 1]);
    if (hi < 0 || lo < 0) {
      return make_error(Errc::EncodingFailure, "Invalid hex digit");
    }
    out.push_back(static_cast<std::uint8_t>((hi << 4) | lo));
  }
  return out;
}

std::string url_encode(std::string_view value) {
  constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(value.size() * 3);
  for (unsigned char c : value) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
        c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[(c >> 4U) & 0x0fU]);
      out.push_back(kHex[c & 0x0fU]);
    }
  }
  return out;
}

std::string url_decode(std::string_view value) {
  std::string out;
  out.reserve(value.size());
  for (std::size_t i = 0; i < value.size(); ++i) {
    if (value[i] == '+') {
      out.push_back(' ');
    } else if (value[i] == '%' && i + 2 < value.size()) {
      const int hi = hex_nibble(value[i + 1]);
      const int lo = hex_nibble(value[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
      } else {
        out.push_back(value[i]);
      }
    } else {
      out.push_back(value[i]);
    }
  }
  return out;
}

bool is_gzip_compressed(std::span<const std::uint8_t> data) noexcept {
  return data.size() >= 2 && data[0] == 0x1fU && data[1] == 0x8bU;
}

namespace {

Result<std::vector<std::uint8_t>>
deflate_bytes(std::span<const std::uint8_t> data, int window_bits) {
  z_stream zs{};
  if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, window_bits, 8,
                   Z_DEFAULT_STRATEGY) != Z_OK) {
    return make_error(Errc::CompressionFailure, "deflateInit2 failed");
  }

  zs.next_in =
      const_cast<Bytef *>(reinterpret_cast<const Bytef *>(data.data()));
  zs.avail_in = static_cast<uInt>(data.size());

  std::vector<std::uint8_t> out;
  std::array<std::uint8_t, 16384> chunk{};
  int ret = Z_OK;
  do {
    zs.next_out = reinterpret_cast<Bytef *>(chunk.data());
    zs.avail_out = static_cast<uInt>(chunk.size());
    ret = deflate(&zs, Z_FINISH);
    if (ret != Z_OK && ret != Z_STREAM_END) {
      deflateEnd(&zs);
      return make_error(Errc::CompressionFailure, "deflate failed");
    }
    const std::size_t have = chunk.size() - zs.avail_out;
    out.insert(out.end(), chunk.begin(), chunk.begin() + have);
  } while (ret != Z_STREAM_END);

  deflateEnd(&zs);
  return out;
}

}

Result<std::vector<std::uint8_t>>
gzip_compress(std::span<const std::uint8_t> data) {
  return deflate_bytes(data, 15 + 16);
}

Result<std::vector<std::uint8_t>>
zlib_compress(std::span<const std::uint8_t> data) {
  return deflate_bytes(data, 15);
}

Result<std::vector<std::uint8_t>>
zip_single_file(std::string_view filename, std::span<const std::uint8_t> data) {
  if (filename.empty() || filename.size() > 0xffffU) {
    return make_error(Errc::InvalidArgument, "Invalid zip entry filename");
  }
  BMN_TRY_ASSIGN(const auto compressed, deflate_bytes(data, -15));

  uLong running_crc = crc32(0L, Z_NULL, 0);
  if (!data.empty()) {
    running_crc =
        crc32(running_crc, reinterpret_cast<const Bytef *>(data.data()),
              static_cast<uInt>(data.size()));
  }
  const auto crc = static_cast<std::uint32_t>(running_crc);
  const auto comp_size = static_cast<std::uint32_t>(compressed.size());
  const auto uncomp_size = static_cast<std::uint32_t>(data.size());
  const auto name_len = static_cast<std::uint16_t>(filename.size());
  constexpr std::uint16_t kDosTime = 0x0000U;
  constexpr std::uint16_t kDosDate = 0x0021U;

  std::vector<std::uint8_t> out;
  out.reserve(30 + filename.size() + compressed.size() + 46 + filename.size() +
              22);

  const auto put16 = [&out](std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xffU));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xffU));
  };
  const auto put32 = [&out](std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xffU));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xffU));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xffU));
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xffU));
  };

  put32(0x04034b50U);
  put16(20);
  put16(0);
  put16(8);
  put16(kDosTime);
  put16(kDosDate);
  put32(crc);
  put32(comp_size);
  put32(uncomp_size);
  put16(name_len);
  put16(0);
  out.insert(out.end(), filename.begin(), filename.end());
  out.insert(out.end(), compressed.begin(), compressed.end());

  const auto cd_offset = static_cast<std::uint32_t>(out.size());
  put32(0x02014b50U);
  put16(20);
  put16(20);
  put16(0);
  put16(8);
  put16(kDosTime);
  put16(kDosDate);
  put32(crc);
  put32(comp_size);
  put32(uncomp_size);
  put16(name_len);
  put16(0);
  put16(0);
  put16(0);
  put16(0);
  put32(0);
  put32(0);
  out.insert(out.end(), filename.begin(), filename.end());
  const auto cd_size = static_cast<std::uint32_t>(out.size()) - cd_offset;

  put32(0x06054b50U);
  put16(0);
  put16(0);
  put16(1);
  put16(1);
  put32(cd_size);
  put32(cd_offset);
  put16(0);
  return out;
}

Result<std::vector<std::uint8_t>>
gzip_decompress(std::span<const std::uint8_t> data) {
  if (data.empty()) {
    return std::vector<std::uint8_t>{};
  }
  z_stream zs{};
  if (inflateInit2(&zs, 15 + 32) != Z_OK) {
    return make_error(Errc::CompressionFailure, "inflateInit2 failed");
  }

  zs.next_in =
      const_cast<Bytef *>(reinterpret_cast<const Bytef *>(data.data()));
  zs.avail_in = static_cast<uInt>(data.size());

  std::vector<std::uint8_t> out;
  std::array<std::uint8_t, 16384> chunk{};
  int ret = Z_OK;
  do {
    zs.next_out = reinterpret_cast<Bytef *>(chunk.data());
    zs.avail_out = static_cast<uInt>(chunk.size());
    ret = inflate(&zs, Z_NO_FLUSH);
    if (ret != Z_OK && ret != Z_STREAM_END) {
      inflateEnd(&zs);
      return make_error(Errc::CompressionFailure, "inflate failed");
    }
    const std::size_t have = chunk.size() - zs.avail_out;
    out.insert(out.end(), chunk.begin(), chunk.begin() + have);
  } while (ret != Z_STREAM_END);

  inflateEnd(&zs);
  return out;
}

}
