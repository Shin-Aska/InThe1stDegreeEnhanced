// SPDX-License-Identifier: GPL-3.0-only
#include "sha256.hpp"

#include <algorithm>
#include <bit>

namespace {

constexpr std::array<std::uint32_t, 64> round_constants{
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

} // namespace

void Sha256::update(std::span<const std::byte> input)
{
    bytes_hashed_ += input.size();
    while (!input.empty()) {
        const auto count = std::min(input.size(), block_.size() - buffered_);
        std::copy_n(input.data(), count, block_.data() + buffered_);
        input = input.subspan(count);
        buffered_ += count;
        if (buffered_ == block_.size()) {
            compress();
            buffered_ = 0;
        }
    }
}

void Sha256::compress()
{
    std::array<std::uint32_t, 64> words{};
    for (std::size_t index = 0; index < 16; ++index) {
        for (std::size_t byte = 0; byte < 4; ++byte) {
            words[index] = (words[index] << 8) | std::to_integer<std::uint32_t>(block_[4 * index + byte]);
        }
    }
    for (std::size_t index = 16; index < words.size(); ++index) {
        const auto first = words[index - 15];
        const auto second = words[index - 2];
        const auto sigma0 = std::rotr(first, 7) ^ std::rotr(first, 18) ^ (first >> 3);
        const auto sigma1 = std::rotr(second, 17) ^ std::rotr(second, 19) ^ (second >> 10);
        words[index] = words[index - 16] + sigma0 + words[index - 7] + sigma1;
    }

    auto [a, b, c, d, e, f, g, h] = state_;
    for (std::size_t index = 0; index < words.size(); ++index) {
        const auto sigma1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
        const auto choice = (e & f) ^ (~e & g);
        const auto first = h + sigma1 + choice + round_constants[index] + words[index];
        const auto sigma0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
        const auto majority = (a & b) ^ (a & c) ^ (b & c);
        const auto second = sigma0 + majority;

        h = g;
        g = f;
        f = e;
        e = d + first;
        d = c;
        c = b;
        b = a;
        a = first + second;
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

std::string Sha256::hex_digest() const
{
    auto copy = *this;
    std::array<std::byte, 128> padding{};
    padding[0] = std::byte{0x80};
    const auto length_offset = (buffered_ < 56 ? 56 : 120) - buffered_;
    const auto bit_length = bytes_hashed_ * 8;
    for (std::size_t index = 0; index < 8; ++index) {
        const auto shift = (7 - index) * 8;
        padding[length_offset + index] = static_cast<std::byte>((bit_length >> shift) & 0xff);
    }
    copy.update(std::span(padding).first(length_offset + 8));

    constexpr char digits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(64);
    for (const auto word : copy.state_) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            hex.push_back(digits[(word >> shift) & 0xf]);
        }
    }
    return hex;
}
