#include "ios_signing.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "toolchain.h"

namespace huxerui::cli {
namespace {

std::string_view TrimWhitespace(std::string_view text) noexcept {
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
    text.remove_prefix(1);
  }
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
    text.remove_suffix(1);
  }
  return text;
}

std::string EscapeXml(std::string_view value) {
  std::string escaped;
  escaped.reserve(value.size() + 8);
  for (const char character : value) {
    switch (character) {
    case '&':
      escaped += "&amp;";
      break;
    case '<':
      escaped += "&lt;";
      break;
    case '>':
      escaped += "&gt;";
      break;
    case '"':
      escaped += "&quot;";
      break;
    case '\'':
      escaped += "&apos;";
      break;
    default:
      escaped.push_back(character);
      break;
    }
  }
  return escaped;
}

std::string UnescapeXml(std::string_view value) {
  std::string output;
  output.reserve(value.size());
  for (std::size_t index = 0; index < value.size(); ++index) {
    if (value[index] != '&') {
      output.push_back(value[index]);
      continue;
    }
    const std::size_t semicolon = value.find(';', index + 1);
    if (semicolon == std::string_view::npos) {
      output.push_back(value[index]);
      continue;
    }
    const std::string_view entity = value.substr(index + 1, semicolon - index - 1);
    if (entity == "amp") {
      output.push_back('&');
    } else if (entity == "lt") {
      output.push_back('<');
    } else if (entity == "gt") {
      output.push_back('>');
    } else if (entity == "quot") {
      output.push_back('"');
    } else if (entity == "apos") {
      output.push_back('\'');
    } else {
      output.append(value.substr(index, semicolon - index + 1));
    }
    index = semicolon;
  }
  return output;
}

struct PlistValue {
  enum class Kind { Null, Bool, String, Array, Dict };

  Kind kind = Kind::Null;
  bool bool_value = false;
  std::string string_value;
  std::vector<PlistValue> array_values;
  std::map<std::string, PlistValue, std::less<>> dict_values;

  const PlistValue* Find(std::string_view key) const {
    if (kind != Kind::Dict) {
      return nullptr;
    }
    const auto it = dict_values.find(key);
    return it == dict_values.end() ? nullptr : &it->second;
  }

  std::string StringOrEmpty(std::string_view key) const {
    const PlistValue* found = Find(key);
    return found != nullptr && found->kind == Kind::String ? found->string_value : std::string{};
  }

  std::optional<bool> OptionalBool(std::string_view key) const {
    const PlistValue* found = Find(key);
    if (found == nullptr || found->kind != Kind::Bool) {
      return std::nullopt;
    }
    return found->bool_value;
  }
};

class XmlPlistParser {
public:
  explicit XmlPlistParser(std::string_view xml) : xml_(xml) {}

  std::optional<PlistValue> ParseRoot() {
    const std::size_t plist_tag = xml_.find("<plist");
    if (plist_tag == std::string_view::npos) {
      return std::nullopt;
    }
    const std::size_t plist_open_end = xml_.find('>', plist_tag);
    if (plist_open_end == std::string_view::npos) {
      return std::nullopt;
    }
    offset_ = plist_open_end + 1;
    return ParseValue();
  }

private:
  void SkipIgnorable() {
    while (offset_ < xml_.size()) {
      while (offset_ < xml_.size() && std::isspace(static_cast<unsigned char>(xml_[offset_]))) {
        ++offset_;
      }
      if (xml_.substr(offset_).starts_with("<!--")) {
        const std::size_t end = xml_.find("-->", offset_ + 4);
        offset_ = end == std::string_view::npos ? xml_.size() : end + 3;
        continue;
      }
      break;
    }
  }

  std::optional<std::pair<std::string_view, bool>> NextTag() {
    SkipIgnorable();
    if (offset_ >= xml_.size() || xml_[offset_] != '<') {
      return std::nullopt;
    }
    const std::size_t close = xml_.find('>', offset_ + 1);
    if (close == std::string_view::npos) {
      return std::nullopt;
    }
    std::string_view raw = TrimWhitespace(xml_.substr(offset_ + 1, close - offset_ - 1));
    offset_ = close + 1;
    bool self_closing = false;
    if (!raw.empty() && raw.back() == '/') {
      self_closing = true;
      raw = TrimWhitespace(raw.substr(0, raw.size() - 1));
    }
    const std::size_t space = raw.find_first_of(" \t\r\n");
    if (space != std::string_view::npos) {
      raw = raw.substr(0, space);
    }
    return std::pair{raw, self_closing};
  }

  std::optional<std::string> ReadElementText(std::string_view tag_name) {
    const std::string close_tag = "</" + std::string(tag_name) + ">";
    const std::size_t close_pos = xml_.find(close_tag, offset_);
    if (close_pos == std::string_view::npos) {
      return std::nullopt;
    }
    const std::string_view inner = xml_.substr(offset_, close_pos - offset_);
    offset_ = close_pos + close_tag.size();
    return UnescapeXml(inner);
  }

  std::optional<PlistValue> ParseValue() {
    const auto tag = NextTag();
    if (!tag || tag->first.empty() || tag->first.front() == '/') {
      return std::nullopt;
    }
    const std::string_view name = tag->first;
    const bool self_closing = tag->second;

    if (name == "true" || name == "false") {
      if (!self_closing) {
        if (!ReadElementText(name)) {
          return std::nullopt;
        }
      }
      PlistValue value;
      value.kind = PlistValue::Kind::Bool;
      value.bool_value = name == "true";
      return value;
    }
    if (name == "string" || name == "date" || name == "integer" || name == "real") {
      PlistValue value;
      value.kind = PlistValue::Kind::String;
      if (!self_closing) {
        auto text = ReadElementText(name);
        if (!text) {
          return std::nullopt;
        }
        value.string_value = std::move(*text);
      }
      return value;
    }
    if (name == "data") {
      if (!self_closing && !ReadElementText(name)) {
        return std::nullopt;
      }
      return PlistValue{};
    }
    if (name == "array") {
      PlistValue value;
      value.kind = PlistValue::Kind::Array;
      if (self_closing) {
        return value;
      }
      while (true) {
        SkipIgnorable();
        if (xml_.substr(offset_).starts_with("</array>")) {
          offset_ += std::string_view("</array>").size();
          return value;
        }
        auto element = ParseValue();
        if (!element) {
          return std::nullopt;
        }
        value.array_values.push_back(std::move(*element));
      }
    }
    if (name == "dict") {
      PlistValue value;
      value.kind = PlistValue::Kind::Dict;
      if (self_closing) {
        return value;
      }
      while (true) {
        SkipIgnorable();
        if (xml_.substr(offset_).starts_with("</dict>")) {
          offset_ += std::string_view("</dict>").size();
          return value;
        }
        const auto key_tag = NextTag();
        if (!key_tag || key_tag->first != "key") {
          return std::nullopt;
        }
        std::string key;
        if (!key_tag->second) {
          auto parsed_key = ReadElementText("key");
          if (!parsed_key) {
            return std::nullopt;
          }
          key = std::move(*parsed_key);
        }
        auto entry_value = ParseValue();
        if (!entry_value) {
          return std::nullopt;
        }
        value.dict_values[std::move(key)] = std::move(*entry_value);
      }
    }
    return std::nullopt;
  }

  std::string_view xml_;
  std::size_t offset_ = 0;
};

std::vector<std::pair<std::string, std::string>> SplitRfc2253Rdns(std::string_view subject) {
  std::vector<std::pair<std::string, std::string>> attributes;
  std::string token;
  bool escaped = false;
  const auto flush = [&](std::string_view part) {
    const std::string_view trimmed = TrimWhitespace(part);
    const std::size_t equals = trimmed.find('=');
    if (equals == std::string_view::npos) {
      return;
    }
    const std::string key(TrimWhitespace(trimmed.substr(0, equals)));
    const std::string val(TrimWhitespace(trimmed.substr(equals + 1)));
    attributes.emplace_back(key, val);
  };
  for (const char character : subject) {
    if (escaped) {
      token.push_back(character);
      escaped = false;
    } else if (character == '\\') {
      escaped = true;
    } else if (character == ',') {
      flush(token);
      token.clear();
    } else {
      token.push_back(character);
    }
  }
  if (!token.empty()) {
    flush(token);
  }
  return attributes;
}

bool IsUsableSigningValue(std::string_view value) noexcept {
  return !value.empty() && value != "YOUR_TEAM_ID" && !value.starts_with("$(");
}

void ParseXcconfigFile(const std::filesystem::path& path, std::map<std::string, std::string, std::less<>>& values) {
  if (!std::filesystem::is_regular_file(path)) {
    return;
  }
  std::istringstream lines(detail::ReadFile(path));
  for (std::string raw_line; std::getline(lines, raw_line);) {
    std::string_view line(raw_line);
    if (const std::size_t comment = line.find("//"); comment != std::string_view::npos) {
      line = line.substr(0, comment);
    }
    line = TrimWhitespace(line);
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    const std::size_t equals = line.find('=');
    if (equals == std::string_view::npos) {
      continue;
    }
    std::string_view key = TrimWhitespace(line.substr(0, equals));
    if (const std::size_t bracket = key.find('['); bracket != std::string_view::npos) {
      key = TrimWhitespace(key.substr(0, bracket));
    }
    std::string_view value = TrimWhitespace(line.substr(equals + 1));
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
      value = value.substr(1, value.size() - 2);
    }
    if (!key.empty() && IsUsableSigningValue(value)) {
      values[std::string(key)] = std::string(value);
    }
  }
}

void ParsePbxprojFallbackSettings(const std::filesystem::path& ios_root,
                                  std::map<std::string, std::string, std::less<>>& values) {
  if (!std::filesystem::is_directory(ios_root)) {
    return;
  }
  for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(ios_root)) {
    if (!entry.is_directory() || entry.path().extension() != ".xcodeproj") {
      continue;
    }
    const std::filesystem::path pbxproj = entry.path() / "project.pbxproj";
    if (!std::filesystem::is_regular_file(pbxproj)) {
      continue;
    }
    std::istringstream lines(detail::ReadFile(pbxproj));
    for (std::string raw_line; std::getline(lines, raw_line);) {
      std::string_view line = TrimWhitespace(raw_line);
      if (!line.ends_with(';')) {
        continue;
      }
      line.remove_suffix(1);
      const std::size_t equals = line.find('=');
      if (equals == std::string_view::npos) {
        continue;
      }
      const std::string_view key = TrimWhitespace(line.substr(0, equals));
      if (key != "DEVELOPMENT_TEAM" && key != "PROVISIONING_PROFILE_SPECIFIER" && key != "CODE_SIGN_IDENTITY" &&
          key != "CODE_SIGN_STYLE" && key != "PRODUCT_BUNDLE_IDENTIFIER") {
        continue;
      }
      std::string_view value = TrimWhitespace(line.substr(equals + 1));
      if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value = value.substr(1, value.size() - 2);
      }
      if (IsUsableSigningValue(value) && !values.contains(key)) {
        values.emplace(std::string(key), std::string(value));
      }
    }
  }
}

std::map<std::string, std::string, std::less<>> ParseSecurityPemBlocksBySha1(std::string_view pem_dump) {
  std::map<std::string, std::string, std::less<>> blocks;
  std::istringstream lines{std::string(pem_dump)};
  std::string current_sha1;
  bool reading_pem = false;
  std::string current_pem;

  for (std::string line; std::getline(lines, line);) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    constexpr std::string_view sha1_prefix = "SHA-1 hash:";
    if (line.starts_with(sha1_prefix)) {
      current_sha1 = std::string(TrimWhitespace(std::string_view(line).substr(sha1_prefix.size())));
      for (char& ch : current_sha1) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      }
      continue;
    }
    if (line.starts_with("-----BEGIN CERTIFICATE-----")) {
      reading_pem = true;
      current_pem = line + "\n";
      continue;
    }
    if (reading_pem) {
      current_pem += line + "\n";
      if (line.starts_with("-----END CERTIFICATE-----")) {
        reading_pem = false;
        if (!current_sha1.empty()) {
          blocks.try_emplace(current_sha1, std::move(current_pem));
        }
        current_pem.clear();
      }
    }
  }
  return blocks;
}

} // namespace

bool IsIosPackageFormat(std::string_view format) noexcept {
  return format == "development" || format == "ad-hoc" || format == "app-store" || format == "enterprise" ||
         format == "xcarchive" || format == "simulator";
}

std::string NormalizeIosExportMethod(std::string_view format) {
  if (format.empty() || format == "development") {
    return "development";
  }
  if (format == "ad-hoc") {
    return "ad-hoc";
  }
  if (format == "app-store" || format == "app-store-connect") {
    return "app-store-connect";
  }
  if (format == "enterprise") {
    return "enterprise";
  }
  throw std::invalid_argument("iOS package format does not use -exportArchive: " + std::string(format));
}

bool IosBundleIdMatchesPattern(std::string_view bundle_id, std::string_view pattern) noexcept {
  if (bundle_id.empty() || pattern.empty()) {
    return false;
  }
  if (pattern == "*" || bundle_id == pattern) {
    return true;
  }
  if (pattern.ends_with(".*")) {
    const std::string_view prefix = pattern.substr(0, pattern.size() - 1);
    return bundle_id.starts_with(prefix) && bundle_id.size() > prefix.size();
  }
  if (pattern.ends_with('*')) {
    return bundle_id.starts_with(pattern.substr(0, pattern.size() - 1));
  }
  return false;
}

std::vector<IosSigningCertificate> ParseIosCodesignIdentities(std::string_view security_output) {
  std::vector<IosSigningCertificate> certificates;
  std::set<std::string, std::less<>> seen_sha1;
  std::istringstream lines{std::string(security_output)};

  for (std::string raw_line; std::getline(lines, raw_line);) {
    const std::string_view line = TrimWhitespace(raw_line);
    const std::size_t paren = line.find(')');
    if (paren == std::string_view::npos || paren == 0) {
      continue;
    }
    if (!std::all_of(line.begin(), line.begin() + static_cast<std::ptrdiff_t>(paren),
                     [](unsigned char ch) { return std::isdigit(ch) != 0; })) {
      continue;
    }
    // Skip lines flagged by security with trailing status markers such as (CSSMERR_TP_CERT_EXPIRED).
    const std::size_t first_quote = line.find('"', paren + 1);
    const std::size_t second_quote =
        first_quote == std::string_view::npos ? std::string_view::npos : line.find('"', first_quote + 1);
    if (second_quote == std::string_view::npos) {
      continue;
    }
    const std::string_view trailing = TrimWhitespace(line.substr(second_quote + 1));
    if (!trailing.empty()) {
      continue;
    }
    const std::string_view sha1_token = TrimWhitespace(line.substr(paren + 1, first_quote - paren - 1));
    if (sha1_token.size() != 40 ||
        !std::all_of(sha1_token.begin(), sha1_token.end(), [](unsigned char ch) { return std::isxdigit(ch) != 0; })) {
      continue;
    }
    std::string sha1(sha1_token);
    for (char& ch : sha1) {
      ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    if (!seen_sha1.insert(sha1).second) {
      continue;
    }
    IosSigningCertificate cert;
    cert.sha1 = std::move(sha1);
    cert.name = std::string(line.substr(first_quote + 1, second_quote - first_quote - 1));
    certificates.push_back(std::move(cert));
  }
  return certificates;
}

void ParseOpensslRfc2253Metadata(std::string_view openssl_output, IosSigningCertificate& certificate) {
  std::istringstream lines{std::string(openssl_output)};
  for (std::string raw_line; std::getline(lines, raw_line);) {
    const std::string_view line = TrimWhitespace(raw_line);
    if (line.starts_with("subject=")) {
      std::string_view subject = TrimWhitespace(line.substr(std::string_view("subject=").size()));
      if (!subject.empty() && subject.front() == '/') {
        // Legacy slash-delimited OpenSSL subject fallback (/C=US/O=.../OU=...).
        while (!subject.empty()) {
          subject.remove_prefix(1);
          const std::size_t next = subject.find('/');
          const std::string_view part = subject.substr(0, next);
          const std::size_t eq = part.find('=');
          if (eq != std::string_view::npos) {
            const std::string_view key = part.substr(0, eq);
            const std::string_view val = part.substr(eq + 1);
            if (key == "OU") {
              certificate.team_id = std::string(val);
            } else if (key == "O") {
              certificate.team_name = std::string(val);
            }
          }
          if (next == std::string_view::npos) {
            break;
          }
          subject = subject.substr(next);
        }
      } else {
        for (const auto& [key, val] : SplitRfc2253Rdns(subject)) {
          if (key == "OU" && certificate.team_id.empty()) {
            certificate.team_id = val;
          } else if (key == "O" && certificate.team_name.empty()) {
            certificate.team_name = val;
          }
        }
      }
    } else if (line.starts_with("notAfter=")) {
      certificate.expires = std::string(TrimWhitespace(line.substr(std::string_view("notAfter=").size())));
    }
  }
}

std::vector<IosSigningTeam> ParseXcodeProvisioningTeamsPlist(std::string_view xml_plist) {
  XmlPlistParser parser(xml_plist);
  const std::optional<PlistValue> root = parser.ParseRoot();
  if (!root || root->kind != PlistValue::Kind::Dict) {
    return {};
  }

  std::map<std::string, IosSigningTeam, std::less<>> by_id;
  for (const auto& [account, teams_array] : root->dict_values) {
    static_cast<void>(account);
    if (teams_array.kind != PlistValue::Kind::Array) {
      continue;
    }
    for (const PlistValue& entry : teams_array.array_values) {
      if (entry.kind != PlistValue::Kind::Dict) {
        continue;
      }
      const std::string team_id = entry.StringOrEmpty("teamID");
      if (team_id.empty()) {
        continue;
      }
      IosSigningTeam team;
      team.id = team_id;
      team.name = entry.StringOrEmpty("teamName");
      team.type = entry.StringOrEmpty("teamType");
      team.free_provisioning = entry.OptionalBool("isFreeProvisioningTeam").value_or(false);
      by_id[team.id] = std::move(team);
    }
  }

  std::vector<IosSigningTeam> teams;
  teams.reserve(by_id.size());
  for (auto& [id, team] : by_id) {
    static_cast<void>(id);
    teams.push_back(std::move(team));
  }
  return teams;
}

std::optional<IosProvisioningProfile> ParseIosProvisioningProfilePlist(std::string_view xml_plist,
                                                                       const std::filesystem::path& path) {
  XmlPlistParser parser(xml_plist);
  const std::optional<PlistValue> root = parser.ParseRoot();
  if (!root || root->kind != PlistValue::Kind::Dict) {
    return std::nullopt;
  }

  if (const PlistValue* platforms = root->Find("Platform");
      platforms != nullptr && platforms->kind == PlistValue::Kind::Array && !platforms->array_values.empty()) {
    const bool supports_ios = std::ranges::any_of(platforms->array_values, [](const PlistValue& item) {
      return item.kind == PlistValue::Kind::String && item.string_value == "iOS";
    });
    if (!supports_ios) {
      return std::nullopt;
    }
  }

  IosProvisioningProfile profile;
  profile.uuid = root->StringOrEmpty("UUID");
  profile.name = root->StringOrEmpty("Name");
  if (profile.uuid.empty() || profile.name.empty()) {
    return std::nullopt;
  }
  profile.team_name = root->StringOrEmpty("TeamName");
  profile.expires = root->StringOrEmpty("ExpirationDate");
  profile.xcode_managed = root->OptionalBool("IsXcodeManaged").value_or(false);
  profile.path = path;

  if (const PlistValue* team_ids = root->Find("TeamIdentifier");
      team_ids != nullptr && team_ids->kind == PlistValue::Kind::Array && !team_ids->array_values.empty() &&
      team_ids->array_values.front().kind == PlistValue::Kind::String) {
    profile.team_id = team_ids->array_values.front().string_value;
  }

  bool get_task_allow = false;
  if (const PlistValue* entitlements = root->Find("Entitlements");
      entitlements != nullptr && entitlements->kind == PlistValue::Kind::Dict) {
    if (profile.team_id.empty()) {
      profile.team_id = entitlements->StringOrEmpty("com.apple.developer.team-identifier");
    }
    std::string app_id = entitlements->StringOrEmpty("application-identifier");
    if (app_id.empty()) {
      app_id = entitlements->StringOrEmpty("com.apple.application-identifier");
    }
    if (!profile.team_id.empty() && app_id.starts_with(profile.team_id + ".")) {
      profile.bundle_id_pattern = app_id.substr(profile.team_id.size() + 1);
    } else if (const std::size_t dot = app_id.find('.'); dot != std::string::npos) {
      profile.bundle_id_pattern = app_id.substr(dot + 1);
    } else {
      profile.bundle_id_pattern = std::move(app_id);
    }
    get_task_allow = entitlements->OptionalBool("get-task-allow").value_or(false);
  }

  const bool provisions_all_devices = root->OptionalBool("ProvisionsAllDevices").value_or(false);
  const bool has_provisioned_devices = root->Find("ProvisionedDevices") != nullptr;
  if (provisions_all_devices) {
    profile.export_method = "enterprise";
  } else if (get_task_allow) {
    profile.export_method = "development";
  } else if (has_provisioned_devices) {
    profile.export_method = "ad-hoc";
  } else {
    profile.export_method = "app-store-connect";
  }
  return profile;
}

IosProjectSigningConfig ReadIosProjectSigningConfig(const std::filesystem::path& project_root) {
  std::map<std::string, std::string, std::less<>> settings;
  const std::filesystem::path ios_root = project_root / "platform/ios";
  ParseXcconfigFile(project_root / ".huxerui/generated/ios/integration.xcconfig", settings);
  ParseXcconfigFile(ios_root / "Config/Base.xcconfig", settings);
  ParseXcconfigFile(ios_root / "Config/Release.xcconfig", settings);
  ParseXcconfigFile(ios_root / "Config/Local.xcconfig", settings);
  ParsePbxprojFallbackSettings(ios_root, settings);

  IosProjectSigningConfig config;
  if (const auto it = settings.find("PRODUCT_BUNDLE_IDENTIFIER");
      it != settings.end() && IsUsableSigningValue(it->second)) {
    config.bundle_identifier = it->second;
  }
  if (const auto it = settings.find("DEVELOPMENT_TEAM"); it != settings.end() && IsUsableSigningValue(it->second)) {
    config.team_id = it->second;
  }
  if (const auto it = settings.find("CODE_SIGN_STYLE"); it != settings.end() && IsUsableSigningValue(it->second)) {
    config.code_sign_style = it->second;
  }
  if (const auto it = settings.find("CODE_SIGN_IDENTITY"); it != settings.end() && IsUsableSigningValue(it->second)) {
    config.sign_identity = it->second;
  }
  if (const auto it = settings.find("PROVISIONING_PROFILE_SPECIFIER");
      it != settings.end() && IsUsableSigningValue(it->second)) {
    config.provisioning_profile = it->second;
  }
  return config;
}

std::optional<IosAppStoreConnectApiKey> ResolveAppStoreConnectApiKey() {
  const auto key_path = ReadEnvironmentVariable("APP_STORE_CONNECT_API_KEY_PATH");
  const auto key_id = ReadEnvironmentVariable("APP_STORE_CONNECT_API_KEY_ID");
  const auto issuer_id = ReadEnvironmentVariable("APP_STORE_CONNECT_API_ISSUER_ID");
  const bool any = (key_path && !key_path->empty()) || (key_id && !key_id->empty()) ||
                   (issuer_id && !issuer_id->empty());
  if (!any) {
    return std::nullopt;
  }
  if (!key_path || key_path->empty() || !key_id || key_id->empty() || !issuer_id || issuer_id->empty()) {
    throw std::runtime_error("App Store Connect API signing requires APP_STORE_CONNECT_API_KEY_PATH, "
                             "APP_STORE_CONNECT_API_KEY_ID, and APP_STORE_CONNECT_API_ISSUER_ID");
  }
  const std::filesystem::path resolved_path(*key_path);
  if (!std::filesystem::is_regular_file(resolved_path)) {
    throw std::runtime_error("App Store Connect API key file is missing: " + resolved_path.string());
  }
  return IosAppStoreConnectApiKey{resolved_path, *key_id, *issuer_id};
}

void AppendAppStoreConnectApiKeyArguments(std::vector<std::string>& arguments,
                                          const IosAppStoreConnectApiKey& api_key) {
  arguments.insert(arguments.end(), {
                                        "-authenticationKeyPath",
                                        api_key.key_path.string(),
                                        "-authenticationKeyID",
                                        api_key.key_id,
                                        "-authenticationKeyIssuerID",
                                        api_key.issuer_id,
                                    });
}

std::string RenderIosExportOptionsPlist(std::string_view export_method, std::string_view team_id, bool manual_signing,
                                        std::string_view bundle_identifier, std::string_view provisioning_profile,
                                        std::string_view sign_identity) {
  std::ostringstream plist;
  plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
           "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        << "<plist version=\"1.0\">\n"
        << "<dict>\n"
        << "  <key>method</key>\n"
        << "  <string>" << EscapeXml(export_method) << "</string>\n"
        << "  <key>signingStyle</key>\n"
        << "  <string>" << (manual_signing ? "manual" : "automatic") << "</string>\n";
  if (!team_id.empty()) {
    plist << "  <key>teamID</key>\n"
          << "  <string>" << EscapeXml(team_id) << "</string>\n";
  }
  if (manual_signing) {
    if (!sign_identity.empty()) {
      plist << "  <key>signingCertificate</key>\n"
            << "  <string>" << EscapeXml(sign_identity) << "</string>\n";
    }
    if (!bundle_identifier.empty() && !provisioning_profile.empty()) {
      plist << "  <key>provisioningProfiles</key>\n"
            << "  <dict>\n"
            << "    <key>" << EscapeXml(bundle_identifier) << "</key>\n"
            << "    <string>" << EscapeXml(provisioning_profile) << "</string>\n"
            << "  </dict>\n";
    }
  }
  plist << "</dict>\n"
        << "</plist>\n";
  return plist.str();
}

std::vector<IosProvisioningProfile> DiscoverIosProvisioningProfiles(const ProcessEnvironment& environment) {
  const std::optional<std::string> home = ReadEnvironmentVariable("HOME");
  if (!home || home->empty()) {
    return {};
  }
  const std::filesystem::path home_dir(*home);
  // Xcode 16+ stores managed and imported profiles under UserData/Provisioning Profiles, while earlier Xcode releases
  // and CI scripts install them under MobileDevice/Provisioning Profiles.
  const std::array directories{
      home_dir / "Library/Developer/Xcode/UserData/Provisioning Profiles",
      home_dir / "Library/MobileDevice/Provisioning Profiles",
  };

  std::map<std::string, IosProvisioningProfile, std::less<>> by_uuid;
  for (const std::filesystem::path& directory : directories) {
    if (!std::filesystem::is_directory(directory)) {
      continue;
    }
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory)) {
      if (!entry.is_regular_file()) {
        continue;
      }
      const std::filesystem::path ext = entry.path().extension();
      if (ext != ".mobileprovision" && ext != ".provisionprofile") {
        continue;
      }
      const ProcessCommand decode = detail::WithEnvironment(
          ProcessCommand{"security", {"cms", "-D", "-i", entry.path().string()}, {}}, environment);
      const ProcessResult decoded = RunProcessCapture(decode);
      if (decoded.exit_code != 0) {
        continue;
      }
      if (auto parsed = ParseIosProvisioningProfilePlist(decoded.output, entry.path())) {
        by_uuid.try_emplace(parsed->uuid, std::move(*parsed));
      }
    }
  }

  std::vector<IosProvisioningProfile> profiles;
  profiles.reserve(by_uuid.size());
  for (auto& [uuid, profile] : by_uuid) {
    static_cast<void>(uuid);
    profiles.push_back(std::move(profile));
  }
  std::ranges::sort(profiles, [](const IosProvisioningProfile& lhs, const IosProvisioningProfile& rhs) {
    return std::tie(lhs.team_id, lhs.name, lhs.uuid) < std::tie(rhs.team_id, rhs.name, rhs.uuid);
  });
  return profiles;
}

IosSigningCatalog DiscoverIosSigning(const ProcessEnvironment& environment) {
  if (CurrentHostId() != "macos") {
    throw std::runtime_error("iOS code-signing discovery is available only on macOS");
  }

  IosSigningCatalog catalog;
  std::map<std::string, IosSigningTeam, std::less<>> teams_by_id;

  if (const std::optional<std::string> home = ReadEnvironmentVariable("HOME"); home && !home->empty()) {
    const std::filesystem::path xcode_plist =
        std::filesystem::path(*home) / "Library/Preferences/com.apple.dt.Xcode.plist";
    if (std::filesystem::is_regular_file(xcode_plist)) {
      const ProcessCommand extract = detail::WithEnvironment(
          ProcessCommand{"plutil", {"-extract", "IDEProvisioningTeams", "xml1", "-o", "-", xcode_plist.string()}, {}},
          environment);
      const ProcessResult result = RunProcessCapture(extract);
      if (result.exit_code == 0) {
        for (IosSigningTeam& team : ParseXcodeProvisioningTeamsPlist(result.output)) {
          teams_by_id[team.id] = std::move(team);
        }
      }
    }
  }

  const ProcessCommand list_identities =
      detail::WithEnvironment(ProcessCommand{"security", {"find-identity", "-v", "-p", "codesigning"}, {}}, environment);
  const ProcessResult identities_result = RunProcessCapture(list_identities);
  if (identities_result.exit_code == 0) {
    catalog.certificates = ParseIosCodesignIdentities(identities_result.output);
    std::set<std::string, std::less<>> unique_names;
    for (const IosSigningCertificate& cert : catalog.certificates) {
      unique_names.insert(cert.name);
    }

    std::map<std::string, std::string, std::less<>> pem_by_sha1;
    for (const std::string& name : unique_names) {
      const ProcessCommand export_pem = detail::WithEnvironment(
          ProcessCommand{"security", {"find-certificate", "-a", "-Z", "-c", name, "-p"}, {}}, environment);
      const ProcessResult pem_result = RunProcessCapture(export_pem);
      if (pem_result.exit_code == 0) {
        for (auto& [sha1, pem] : ParseSecurityPemBlocksBySha1(pem_result.output)) {
          pem_by_sha1.try_emplace(sha1, std::move(pem));
        }
      }
    }

    if (!pem_by_sha1.empty()) {
      const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
      const std::filesystem::path temp_pem =
          std::filesystem::temp_directory_path() / ("huxerui-ios-cert-" + std::to_string(stamp) + ".pem");
      struct TempGuard {
        std::filesystem::path path;
        ~TempGuard() {
          std::error_code ec;
          std::filesystem::remove(path, ec);
        }
      } guard{temp_pem};

      for (IosSigningCertificate& cert : catalog.certificates) {
        const auto pem_it = pem_by_sha1.find(cert.sha1);
        if (pem_it == pem_by_sha1.end()) {
          continue;
        }
        {
          std::ofstream out(temp_pem, std::ios::binary | std::ios::trunc);
          out << pem_it->second;
        }
        const ProcessCommand inspect = detail::WithEnvironment(
            ProcessCommand{"openssl",
                           {"x509", "-in", temp_pem.string(), "-noout", "-subject", "-enddate", "-nameopt", "RFC2253"},
                           {}},
            environment);
        const ProcessResult inspect_result = RunProcessCapture(inspect);
        if (inspect_result.exit_code == 0) {
          ParseOpensslRfc2253Metadata(inspect_result.output, cert);
        }
      }
    }
  }

  std::ranges::sort(catalog.certificates, [](const IosSigningCertificate& lhs, const IosSigningCertificate& rhs) {
    return std::tie(lhs.team_id, lhs.name, lhs.sha1) < std::tie(rhs.team_id, rhs.name, rhs.sha1);
  });
  for (const IosSigningCertificate& cert : catalog.certificates) {
    if (cert.team_id.empty()) {
      continue;
    }
    auto [it, inserted] = teams_by_id.try_emplace(cert.team_id, IosSigningTeam{cert.team_id, cert.team_name, {}, false});
    if (!inserted && it->second.name.empty() && !cert.team_name.empty()) {
      it->second.name = cert.team_name;
    }
  }

  catalog.profiles = DiscoverIosProvisioningProfiles(environment);
  for (const IosProvisioningProfile& profile : catalog.profiles) {
    if (profile.team_id.empty()) {
      continue;
    }
    auto [it, inserted] =
        teams_by_id.try_emplace(profile.team_id, IosSigningTeam{profile.team_id, profile.team_name, {}, false});
    if (!inserted && it->second.name.empty() && !profile.team_name.empty()) {
      it->second.name = profile.team_name;
    }
  }

  catalog.teams.reserve(teams_by_id.size());
  for (auto& [id, team] : teams_by_id) {
    static_cast<void>(id);
    catalog.teams.push_back(std::move(team));
  }
  return catalog;
}

} // namespace huxerui::cli
