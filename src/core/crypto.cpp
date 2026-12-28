#include "core/crypto.h"

#include "core/util.h"

#include <bcrypt.h>

#include <algorithm>
#include <cstring>
#include <fstream>

#include "core/util.h"

#ifndef BCRYPT_ECDSA_PUBLIC_P256_MAGIC
#define BCRYPT_ECDSA_PUBLIC_P256_MAGIC 0x31534345
#endif

namespace ffg {

Sha256::Sha256() {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return;
    DWORD obj_len = 0, cb = 0;
    if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &cb, 0) != 0) {
        BCryptCloseAlgorithmProvider(alg, 0);
        return;
    }
    BCRYPT_HASH_HANDLE h = nullptr;
    if (BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) != 0) {
        BCryptCloseAlgorithmProvider(alg, 0);
        return;
    }
    alg_ = alg;
    hash_ = h;
}

Sha256::~Sha256() {
    if (hash_) BCryptDestroyHash(static_cast<BCRYPT_HASH_HANDLE>(hash_));
    if (alg_) BCryptCloseAlgorithmProvider(static_cast<BCRYPT_ALG_HANDLE>(alg_), 0);
}

void Sha256::update(const void* data, size_t len) {
    if (!hash_ || len == 0) return;
    const auto* p = static_cast<const uint8_t*>(data);
    while (len > 0) {
        ULONG chunk = static_cast<ULONG>(std::min<size_t>(len, 1u << 30));
        BCryptHashData(static_cast<BCRYPT_HASH_HANDLE>(hash_), const_cast<PUCHAR>(p), chunk, 0);
        p += chunk;
        len -= chunk;
    }
}

std::array<uint8_t, 32> Sha256::finish() {
    std::array<uint8_t, 32> out{};
    if (hash_) {
        BCryptFinishHash(static_cast<BCRYPT_HASH_HANDLE>(hash_), out.data(), static_cast<ULONG>(out.size()), 0);
    }
    return out;
}

std::string Sha256::finish_hex() {
    auto d = finish();
    return to_hex(d.data(), d.size());
}

std::string sha256_hex(const void* data, size_t len) {
    Sha256 h;
    h.update(data, len);
    return h.finish_hex();
}

std::string sha256_hex(std::string_view s) {
    return sha256_hex(s.data(), s.size());
}

std::optional<std::string> sha256_file_hex(const std::filesystem::path& p, std::string* error) {
    std::ifstream f(p, std::ios::binary);
    if (!f) {
        if (error) *error = "Cannot open file for hashing: " + path_utf8(p);
        return std::nullopt;
    }
    Sha256 h;
    std::vector<char> buf(1 << 16);
    while (f) {
        f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        std::streamsize n = f.gcount();
        if (n > 0) h.update(buf.data(), static_cast<size_t>(n));
    }
    if (f.bad()) {
        if (error) *error = "Read error while hashing: " + path_utf8(p);
        return std::nullopt;
    }
    return h.finish_hex();
}

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64_encode(const uint8_t* data, size_t len) {
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= data[i + 2];
        out.push_back(kB64[(v >> 18) & 63]);
        out.push_back(kB64[(v >> 12) & 63]);
        out.push_back(i + 1 < len ? kB64[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < len ? kB64[v & 63] : '=');
    }
    return out;
}

std::string base64_encode(std::string_view s) {
    return base64_encode(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

std::optional<std::vector<uint8_t>> base64_decode(std::string_view s) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<uint8_t> out;
    uint32_t buf = 0;
    int bits = 0;
    bool pad = false;
    for (char c : s) {
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
        if (c == '=') {
            pad = true;
            continue;
        }
        if (pad) return std::nullopt;
        int v = val(c);
        if (v < 0) return std::nullopt;
        buf = (buf << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((buf >> bits) & 0xFF));
        }
    }
    if (bits >= 6) return std::nullopt;
    return out;
}

std::optional<std::vector<uint8_t>> ecdsa_der_to_raw(const std::vector<uint8_t>& der) {
    size_t i = 0;
    auto read_len = [&](size_t& pos, size_t& len) -> bool {
        if (pos >= der.size()) return false;
        uint8_t b = der[pos++];
        if ((b & 0x80) == 0) {
            len = b;
            return true;
        }
        size_t n = b & 0x7F;
        if (n == 0 || n > 2 || pos + n > der.size()) return false;
        len = 0;
        for (size_t k = 0; k < n; ++k) len = (len << 8) | der[pos++];
        return true;
    };
    if (der.size() < 8 || der[0] != 0x30) return std::nullopt;
    i = 1;
    size_t seq_len = 0;
    if (!read_len(i, seq_len)) return std::nullopt;
    std::vector<uint8_t> out;
    out.reserve(64);
    for (int part = 0; part < 2; ++part) {
        if (i >= der.size() || der[i++] != 0x02) return std::nullopt;
        size_t n = 0;
        if (!read_len(i, n)) return std::nullopt;
        if (n == 0 || i + n > der.size() || n > 33) return std::nullopt;
        const uint8_t* p = der.data() + i;
        i += n;
        if (p[0] & 0x80) return std::nullopt;  // negative integer
        // Strip leading zero padding.
        while (n > 1 && p[0] == 0) {
            ++p;
            --n;
        }
        if (n > 32) return std::nullopt;
        std::vector<uint8_t> part_bytes(32, 0);
        std::memcpy(part_bytes.data() + (32 - n), p, n);
        out.insert(out.end(), part_bytes.begin(), part_bytes.end());
    }
    if (out.size() != 64) return std::nullopt;
    return out;
}

bool ecdsa_p256_verify_der(const uint8_t pub_x[32], const uint8_t pub_y[32], std::string_view message,
                           const std::vector<uint8_t>& der_sig) {
    auto raw = ecdsa_der_to_raw(der_sig);
    if (!raw) return false;
    Sha256 h;
    if (!h.ok()) return false;
    h.update(message.data(), message.size());
    auto hash = h.finish();

    struct {
        ULONG magic;
        ULONG cb;
        uint8_t x[32];
        uint8_t y[32];
    } blob{};
    blob.magic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    blob.cb = 32;
    std::memcpy(blob.x, pub_x, 32);
    std::memcpy(blob.y, pub_y, 32);

    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, reinterpret_cast<PUCHAR>(&blob),
                                sizeof(blob), 0) == 0) {
            NTSTATUS st = BCryptVerifySignature(key, nullptr, hash.data(), static_cast<ULONG>(hash.size()),
                                                raw->data(), static_cast<ULONG>(raw->size()), 0);
            ok = (st == 0);
        }
    }
    if (key) BCryptDestroyKey(key);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

}  // namespace ffg
