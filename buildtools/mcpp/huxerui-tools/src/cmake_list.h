#pragma once

import std;

// The body of a `set(VAR ...)` list, tokenised.
//
// `"-framework AppKit"` is ONE token. Splitting on whitespace made every macOS
// framework look unmatched and the parity check fail on a platform it was
// meant to protect.
inline std::vector<std::string> cmake_list(std::string_view text, std::string_view variable) {
    const std::string open = "set(" + std::string(variable);
    std::size_t at = text.find(open);
    if (at == std::string_view::npos) {
        // `set(\n        VAR` is also legal; fall back to the bare name.
        at = text.find(variable);
        if (at == std::string_view::npos) return {};
    }
    const std::size_t body = text.find_first_of("\n", at);
    if (body == std::string_view::npos) return {};
    // The list ends at the first `)` alone on a line, which is how this
    // repository writes them.
    std::size_t end = body;
    while (true) {
        const std::size_t nl = text.find('\n', end + 1);
        const std::string_view line =
            text.substr(end + 1, (nl == std::string_view::npos ? text.size() : nl) - end - 1);
        std::string_view trimmed = line;
        while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t'))
            trimmed.remove_prefix(1);
        if (trimmed.starts_with(")")) break;
        if (nl == std::string_view::npos) break;
        end = nl;
    }
    const std::string_view region = text.substr(body, end - body);

    std::vector<std::string> tokens;
    for (std::size_t i = 0; i < region.size(); ++i) {
        const char c = region[i];
        if (c == '#') {                       // a comment runs to end of line
            while (i < region.size() && region[i] != '\n') ++i;
            continue;
        }
        if (c == '"') {
            const std::size_t close = region.find('"', i + 1);
            if (close == std::string_view::npos) break;
            tokens.emplace_back(region.substr(i + 1, close - i - 1));
            i = close;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) continue;
        std::size_t j = i;
        while (j < region.size() && !std::isspace(static_cast<unsigned char>(region[j])) &&
               region[j] != '#')
            ++j;
        tokens.emplace_back(region.substr(i, j - i));
        i = j - 1;
    }
    return tokens;
}
