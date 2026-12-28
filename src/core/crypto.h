// SHA-256, Base64 and ECDSA P-256 signature verification (Windows CNG / BCrypt).
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ffg {

class Sha256 {
public:
    Sha256();
    ~Sha256();
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;

    bool ok() const { return hash_ != nullptr; }
    void update(const void* data, size_t len);
    std::array<uint8_t, 32> finish();
    std::string finish_hex();

private:
    void* alg_ = nullptr;
    void* hash_ = nullptr;
};

std::string sha256_hex(const void* data, size_t len);
std::string sha256_hex(std::string_view s);
std::optional<std::string> sha256_file_hex(const std::filesystem::path& p, std::string* error = nullptr);

std::string base64_encode(const uint8_t* data, size_t len);
std::string base64_encode(std::string_view s);
std::optional<std::vector<uint8_t>> base64_decode(std::string_view s);

// Verify an ECDSA P-256 signature (DER encoded, SHA-256) over `message`.
bool ecdsa_p256_verify_der(const uint8_t pub_x[32], const uint8_t pub_y[32], std::string_view message,
                           const std::vector<uint8_t>& der_sig);

// Convert a DER ECDSA signature to the raw 64-byte r||s form (for tests/tools).
std::optional<std::vector<uint8_t>> ecdsa_der_to_raw(const std::vector<uint8_t>& der);

}  // namespace ffg
