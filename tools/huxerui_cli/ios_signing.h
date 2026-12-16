#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "platform.h"

namespace huxerui::cli {

/// Apple Developer team entry aggregated from Xcode accounts, Keychain certificates, or provisioning profiles.
struct IosSigningTeam {
  /// 10-character Apple `DEVELOPMENT_TEAM` identifier, such as `7FBWN97Q4S`.
  std::string id;
  /// Human-readable team or organization name.
  std::string name;
  /// Optional Xcode account classification, such as `"Personal Team"`.
  std::string type;
  /// Whether Xcode reports this team as a free personal provisioning account (`isFreeProvisioningTeam`).
  bool free_provisioning = false;

  bool operator==(const IosSigningTeam&) const = default;
};

/// Valid code-signing certificate identity present in the macOS Keychain.
struct IosSigningCertificate {
  /// Uppercase 40-character SHA-1 fingerprint reported by `security find-identity`.
  std::string sha1;
  /// Certificate common name (`CN`), such as `"Apple Development: user@example.com (MEMBERID)"`.
  std::string name;
  /// Apple Developer `DEVELOPMENT_TEAM` extracted from the X.509 `OU` subject attribute.
  std::string team_id;
  /// Organization or owner name extracted from the X.509 `O` subject attribute.
  std::string team_name;
  /// Certificate expiration timestamp reported by X.509 `notAfter`.
  std::string expires;

  bool operator==(const IosSigningCertificate&) const = default;
};

/// Installed iOS `.mobileprovision` or `.provisionprofile` decoded from disk.
struct IosProvisioningProfile {
  /// Profile `UUID` identifier.
  std::string uuid;
  /// Human-readable profile `Name` (`PROVISIONING_PROFILE_SPECIFIER`).
  std::string name;
  /// Primary `TeamIdentifier` entry (`DEVELOPMENT_TEAM`).
  std::string team_id;
  /// Human-readable `TeamName`.
  std::string team_name;
  /// Application identifier pattern with the `<TeamID>.` prefix stripped, such as `com.acme.*` or `com.acme.app`.
  std::string bundle_id_pattern;
  /// Inferred `ExportOptions.plist` method: `"development"`, `"ad-hoc"`, `"app-store-connect"`, or `"enterprise"`.
  std::string export_method;
  /// ISO-8601 `ExpirationDate` string from the profile plist.
  std::string expires;
  /// Whether `IsXcodeManaged` is true in the profile plist.
  bool xcode_managed = false;
  /// Path to the profile file on disk.
  std::filesystem::path path;

  bool operator==(const IosProvisioningProfile&) const = default;
};

/// Complete local iOS code-signing inventory discovered on a macOS host.
struct IosSigningCatalog {
  /// Unique Apple Developer teams sorted by `id`.
  std::vector<IosSigningTeam> teams;
  /// Valid Keychain code-signing certificates sorted by team, name, and SHA-1.
  std::vector<IosSigningCertificate> certificates;
  /// Installed iOS provisioning profiles sorted by team, name, and UUID.
  std::vector<IosProvisioningProfile> profiles;
};

/// Signing settings configured in an iOS shell's `.xcconfig` files or `project.pbxproj`.
struct IosProjectSigningConfig {
  /// Resolved `PRODUCT_BUNDLE_IDENTIFIER`, if present.
  std::string bundle_identifier;
  /// Configured `DEVELOPMENT_TEAM`, excluding template placeholders.
  std::string team_id;
  /// Configured `CODE_SIGN_STYLE` (`Automatic` or `Manual`).
  std::string code_sign_style;
  /// Configured `CODE_SIGN_IDENTITY`.
  std::string sign_identity;
  /// Configured `PROVISIONING_PROFILE_SPECIFIER`.
  std::string provisioning_profile;
};

/// Headless App Store Connect API key credentials read from environment variables for CI automatic signing.
struct IosAppStoreConnectApiKey {
  /// Path to the `.p8` private key file (`APP_STORE_CONNECT_API_KEY_PATH`).
  std::filesystem::path key_path;
  /// Key identifier (`APP_STORE_CONNECT_API_KEY_ID`).
  std::string key_id;
  /// Issuer UUID (`APP_STORE_CONNECT_API_ISSUER_ID`).
  std::string issuer_id;
};

/// Checks whether a `--format` value is a recognized iOS application packaging format.
/// @param format Candidate format spelling.
/// @return `true` for `development`, `ad-hoc`, `app-store`, `enterprise`, `xcarchive`, or `simulator`.
bool IsIosPackageFormat(std::string_view format) noexcept;

/// Maps an iOS `--format` spelling to the `ExportOptions.plist` `method` value.
/// @param format Empty string (defaults to `"development"`) or an explicit IPA format.
/// @return `"development"`, `"ad-hoc"`, `"app-store-connect"`, or `"enterprise"`.
/// @throws std::invalid_argument if `format` does not use `-exportArchive` (such as `"xcarchive"` or `"simulator"`).
std::string NormalizeIosExportMethod(std::string_view format);

/// Checks whether an application bundle identifier matches a provisioning profile's bundle ID pattern.
/// @param bundle_id Concrete reverse-domain bundle identifier, such as `com.acme.app`.
/// @param pattern Exact bundle identifier, `*`, or prefix wildcard such as `com.acme.*`.
/// @return `true` when the profile pattern covers `bundle_id`.
bool IosBundleIdMatchesPattern(std::string_view bundle_id, std::string_view pattern) noexcept;

/// Parses valid identity lines emitted by `security find-identity -v -p codesigning`.
/// @param security_output Complete stdout of `security find-identity`.
/// @return Deduplicated certificates with `sha1` and `name` populated in output order.
std::vector<IosSigningCertificate> ParseIosCodesignIdentities(std::string_view security_output);

/// Populates `team_id` (`OU`), `team_name` (`O`), and `expires` (`notAfter`) from `openssl x509 -nameopt RFC2253`
/// output onto a certificate entry.
/// @param openssl_output Complete stdout of `openssl x509 -noout -subject -enddate -nameopt RFC2253`.
/// @param certificate Target certificate to enrich.
void ParseOpensslRfc2253Metadata(std::string_view openssl_output, IosSigningCertificate& certificate);

/// Parses `IDEProvisioningTeams` XML plist data extracted from `com.apple.dt.Xcode.plist`.
/// @param xml_plist XML property list text.
/// @return Deduplicated team entries sorted by `id`.
std::vector<IosSigningTeam> ParseXcodeProvisioningTeamsPlist(std::string_view xml_plist);

/// Parses a decoded `.mobileprovision` or `.provisionprofile` XML plist produced by `security cms -D -i`.
/// @param xml_plist Decoded XML property list text.
/// @param path Optional source file path recorded on the returned profile.
/// @return Parsed profile when compatible with iOS, or `std::nullopt` for non-iOS or malformed plists.
std::optional<IosProvisioningProfile> ParseIosProvisioningProfilePlist(std::string_view xml_plist,
                                                                       const std::filesystem::path& path = {});

/// Reads `PRODUCT_BUNDLE_IDENTIFIER` and any configured signing properties from `platform/ios/Config/*.xcconfig` and
/// `project.pbxproj`.
/// @param project_root Application project root containing `platform/ios`.
/// @return Resolved signing configuration values.
IosProjectSigningConfig ReadIosProjectSigningConfig(const std::filesystem::path& project_root);

/// Resolves headless App Store Connect API key credentials from `APP_STORE_CONNECT_API_KEY_PATH`,
/// `APP_STORE_CONNECT_API_KEY_ID`, and `APP_STORE_CONNECT_API_ISSUER_ID`.
/// @return Populated credentials when all three variables are set, or `std::nullopt` when none are set.
/// @throws std::runtime_error if only a subset of the three variables is set or the key file is missing.
std::optional<IosAppStoreConnectApiKey> ResolveAppStoreConnectApiKey();

/// Appends `-authenticationKeyPath`, `-authenticationKeyID`, and `-authenticationKeyIssuerID` arguments to an
/// `xcodebuild` invocation.
/// @param arguments Target argument list.
/// @param api_key Validated App Store Connect API key credentials.
void AppendAppStoreConnectApiKeyArguments(std::vector<std::string>& arguments, const IosAppStoreConnectApiKey& api_key);

/// Renders an `ExportOptions.plist` document for `xcodebuild -exportArchive`.
/// @param export_method Xcode export method (`development`, `ad-hoc`, `app-store-connect`, or `enterprise`).
/// @param team_id Optional `DEVELOPMENT_TEAM` (`teamID`).
/// @param manual_signing Whether manual signing (`signingStyle = manual`) is active.
/// @param bundle_identifier Application bundle identifier mapped in `provisioningProfiles` under manual signing.
/// @param provisioning_profile Profile name or UUID mapped in `provisioningProfiles` under manual signing.
/// @param sign_identity Optional `signingCertificate` override under manual signing.
/// @return Complete XML property list contents.
std::string RenderIosExportOptionsPlist(std::string_view export_method, std::string_view team_id, bool manual_signing,
                                        std::string_view bundle_identifier = {},
                                        std::string_view provisioning_profile = {},
                                        std::string_view sign_identity = {});

/// Discovers installed iOS provisioning profiles under the current user's Xcode and MobileDevice profile directories.
/// @param environment Optional child-process environment overrides.
/// @return Sorted iOS provisioning profiles decoded via `security cms`.
std::vector<IosProvisioningProfile> DiscoverIosProvisioningProfiles(const ProcessEnvironment& environment = {});

/// Discovers all iOS teams, Keychain code-signing certificates, and provisioning profiles on a macOS host.
/// @param environment Optional child-process environment overrides.
/// @return Complete sorted signing catalog.
/// @throws std::runtime_error if invoked on a non-macOS host.
IosSigningCatalog DiscoverIosSigning(const ProcessEnvironment& environment = {});

} // namespace huxerui::cli
