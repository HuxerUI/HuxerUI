#pragma once

namespace huxerui::rules::detail {

// The resource namespace a library's public identity projects to, matching the
// CLI and CMake helpers: each `::` segment lower-cased, joined by `_`, and
// folded to one segment when both segments match (`CameraKit::CameraKit` ->
// `camerakit`, `HuxerUI::Charts` -> `huxerui_charts`).
inline std::string library_namespace(std::string_view identity) {
    std::vector<std::string> segments;
    std::string current;
    for (std::size_t index = 0; index < identity.size(); ++index) {
        if (identity[index] == ':') {
            if (!current.empty()) segments.push_back(std::move(current));
            current.clear();
            continue;
        }
        current.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(identity[index]))));
    }
    if (!current.empty()) segments.push_back(std::move(current));
    if (segments.empty()) return {};
    if (segments.size() == 2 && segments[0] == segments[1]) return segments[0];
    std::string out = segments[0];
    for (std::size_t index = 1; index < segments.size(); ++index) out += "_" + segments[index];
    return out;
}

// Matches CMake's `^[A-Za-z_][A-Za-z0-9_]*$` resource-namespace check.
inline bool is_resource_namespace(std::string_view value) {
    if (value.empty()) return false;
    const auto is_alpha = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    };
    const auto is_digit = [](char c) {
        return c >= '0' && c <= '9';
    };
    if (!is_alpha(value.front()) && value.front() != '_') return false;
    for (std::size_t index = 1; index < value.size(); ++index) {
        const char c = value[index];
        if (!is_alpha(c) && !is_digit(c) && c != '_') return false;
    }
    return true;
}

inline std::string resource_namespace(std::string_view identity, std::string_view declared) {
    if (!declared.empty()) return std::string(declared);
    return identity.empty() ? "app" : library_namespace(identity);
}

// WiX can accept a malformed GUID and silently break in-place upgrades.
inline bool is_upgrade_code(std::string_view value) {
    if (value.size() != 36) return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash) {
            if (value[i] != '-') return false;
        } else if (!std::isxdigit(static_cast<unsigned char>(value[i]))) {
            return false;
        }
    }
    return true;
}

inline std::array<std::uint8_t, 20> sha1(std::span<const std::uint8_t> data) {
    std::uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    std::vector<std::uint8_t> message(data.begin(), data.end());
    const std::uint64_t bits = static_cast<std::uint64_t>(data.size()) * 8;
    message.push_back(0x80);
    while (message.size() % 64 != 56) message.push_back(0);
    for (int shift = 56; shift >= 0; shift -= 8) message.push_back(static_cast<std::uint8_t>(bits >> shift));
    const auto rotl = [](std::uint32_t v, int n) { return (v << n) | (v >> (32 - n)); };
    for (std::size_t block = 0; block < message.size(); block += 64) {
        std::uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = (std::uint32_t{message[block + 4 * i]} << 24) | (std::uint32_t{message[block + 4 * i + 1]} << 16) |
                   (std::uint32_t{message[block + 4 * i + 2]} << 8) | std::uint32_t{message[block + 4 * i + 3]};
        }
        for (int i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            const std::uint32_t f = i < 20 ? ((b & c) | (~b & d)) : i < 40 ? (b ^ c ^ d)
                                  : i < 60 ? ((b & c) | (b & d) | (c & d)) : (b ^ c ^ d);
            const std::uint32_t k = i < 20 ? 0x5A827999u : i < 40 ? 0x6ED9EBA1u : i < 60 ? 0x8F1BBCDCu : 0xCA62C1D6u;
            const std::uint32_t t = rotl(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rotl(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    std::array<std::uint8_t, 20> out{};
    for (int i = 0; i < 20; ++i) out[i] = static_cast<std::uint8_t>(h[i / 4] >> (24 - 8 * (i % 4)));
    return out;
}

// A name-based UUID (RFC 9562 version 5) in upper case: what CMake's
// `string(UUID ... TYPE SHA1 UPPER)` returns, so an application's installer
// upgrade code is the same whichever integration packaged it. Empty when
// `name_space` is not a UUID.
inline std::string name_uuid(std::string_view name_space, std::string_view name) {
    if (!is_upgrade_code(name_space)) return {};
    std::vector<std::uint8_t> input;
    for (std::size_t i = 0; i < name_space.size(); i += (name_space[i] == '-') ? 1 : 2) {
        if (name_space[i] == '-') continue;
        input.push_back(static_cast<std::uint8_t>(std::stoi(std::string(name_space.substr(i, 2)), nullptr, 16)));
    }
    input.insert(input.end(), name.begin(), name.end());
    auto digest = sha1(input);
    digest[6] = static_cast<std::uint8_t>((digest[6] & 0x0F) | 0x50);
    digest[8] = static_cast<std::uint8_t>((digest[8] & 0x3F) | 0x80);
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out.push_back('-');
        out.push_back(hex[digest[i] >> 4]);
        out.push_back(hex[digest[i] & 0x0F]);
    }
    return out;
}

// Replaces every @TOKEN@ a platform shell's template names, the spelling CMake's
// configure_file(@ONLY) reads. An unknown token is an error rather than a
// literal, so a shell that gains a token fails here and not in the package.
inline std::string render_at_tokens(std::string_view text,
                                    const std::vector<std::pair<std::string, std::string>>& values,
                                    std::string& error) {
    std::string out;
    std::size_t cursor = 0;
    while (cursor < text.size()) {
        const std::size_t open = text.find('@', cursor);
        if (open == std::string_view::npos) { out.append(text.substr(cursor)); break; }
        const std::size_t close = text.find('@', open + 1);
        const std::string_view key =
            close == std::string_view::npos ? std::string_view{} : text.substr(open + 1, close - open - 1);
        const bool token = !key.empty() && std::ranges::all_of(key, [](char c) {
            const auto byte = static_cast<unsigned char>(c);
            return std::isupper(byte) || std::isdigit(byte) || c == '_';
        });
        if (!token) {
            out.append(text.substr(cursor, open + 1 - cursor));
            cursor = open + 1;
            continue;
        }
        out.append(text.substr(cursor, open - cursor));
        const auto it = std::ranges::find_if(values, [&](const auto& kv) { return kv.first == key; });
        if (it == values.end()) {
            error = "unknown token @" + std::string(key) + "@";
            return {};
        }
        out.append(it->second);
        cursor = close + 1;
    }
    return out;
}

} // namespace huxerui::rules::detail
