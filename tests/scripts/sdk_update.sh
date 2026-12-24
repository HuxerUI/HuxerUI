#!/bin/sh
set -eu

installer=$1
cli=$2
test_root=$(mktemp -d "${TMPDIR:-/tmp}/huxerui-update-test.XXXXXX")
trap 'rm -rf "$test_root"' EXIT
test_root=$(cd "$test_root" && pwd -P)
export TEST_PREFIX="$test_root/SDK with spaces and 'quotes'"
export TEST_PACKAGES="$test_root/packages"
export TEST_CURL_LOG="$test_root/curl.log"
export TEST_LATEST=0.2.0
unset HUXERUI_MIRROR
mkdir -p "$TEST_PACKAGES" "$test_root/bin"
case "$(uname -s)" in
Darwin) host=macos ;;
Linux) host=linux ;;
*) exit 0 ;;
esac
case "$(uname -m)" in
arm64 | aarch64)
  if [ "$host" = macos ]; then arch=arm64; else arch=aarch64; fi ;;
*) arch=x86_64 ;;
esac

cat >"$test_root/bin/curl" <<'EOF'
#!/bin/sh
set -eu
printf '%s\n' "$*" >>"$TEST_CURL_LOG"
[ "${TEST_NETWORK_FAILURE:-false}" = false ] || exit 22
output=""
latest=false
while [ "$#" -gt 0 ]; do
  case "$1" in
  -o) output=$2; shift 2 ;;
  -w) latest=true; shift 2 ;;
  --retry) shift 2 ;;
  *) url=$1; shift ;;
  esac
done
if [ "$latest" = true ]; then
  if [ -n "${TEST_LATEST_REDIRECT_URL:-}" ]; then
    printf '%s' "$TEST_LATEST_REDIRECT_URL"
  else
    printf 'https://github.com/HuxerUI/HuxerUI/releases/tag/v%s' "$TEST_LATEST"
  fi
else
  cp "$TEST_PACKAGES/${url##*/}" "$output"
fi
EOF
chmod +x "$test_root/bin/curl"
export TEST_REAL_RM=$(command -v rm)
export TEST_BACKUP_PATH_FILE="$test_root/retained-backup"
cat >"$test_root/bin/rm" <<'EOF'
#!/bin/sh
set -eu
if [ "${TEST_BACKUP_CLEANUP:-}" ] && [ "$#" -eq 2 ] && [ "$1" = -rf ]; then
  case "$2" in
  "$(dirname "$TEST_PREFIX")"/.huxerui-backup.*)
    printf '%s\n' "$2" >"$TEST_BACKUP_PATH_FILE"
    if [ "$TEST_BACKUP_CLEANUP" = partial ]; then
      "$TEST_REAL_RM" -f "$2/version"
    fi
    exit 1
    ;;
  esac
fi
exec "$TEST_REAL_RM" "$@"
EOF
chmod +x "$test_root/bin/rm"
export PATH="$test_root/bin:$PATH"

make_sdk() {
  root=$1
  sdk_version=$2
  mkdir -p "$root/bin" "$root/include/huxerui" "$root/lib/cmake/HuxerUI" \
    "$root/share/huxerui/resources/huxerui" "$root/share/huxerui/tools" \
    "$root/share/huxerui/skills/huxerui-app-development"
  touch "$root/include/huxerui/huxerui.h" "$root/lib/cmake/HuxerUI/HuxerUIConfig.cmake" \
    "$root/share/huxerui/resources/huxerui/resources.bin"
  printf '%s\n' "$sdk_version" >"$root/version"
  cat >"$root/bin/huxerui" <<'EOF'
#!/bin/sh
set -eu
if [ -f "$HUXERUI_HOME/fail-publication" ] && [ "$HUXERUI_HOME" = "$TEST_PREFIX" ]; then
  exit 1
fi
case "$*" in
  --version) printf 'huxerui %s\n' "$(cat "$HUXERUI_HOME/version")" ;;
  'sdk --help') [ ! -f "$HUXERUI_HOME/legacy-cli" ] && printf '  huxerui sdk list\n' ;;
  *) exit 2 ;;
esac
EOF
  chmod +x "$root/bin/huxerui"
}

for sdk_version in 0.1.0 0.2.0 0.3.0 0.4.0; do
  name="huxerui-sdk-$sdk_version-$host-$arch"
  make_sdk "$test_root/$name" "$sdk_version"
  if [ "$sdk_version" = 0.2.0 ]; then
    ln -s version "$test_root/$name/version-link"
  elif [ "$sdk_version" = 0.3.0 ]; then
    touch "$test_root/$name/fail-publication"
  elif [ "$sdk_version" = 0.4.0 ]; then
    ln -s /etc/passwd "$test_root/$name/unsafe-link"
  fi
  tar -czf "$TEST_PACKAGES/$name.tar.gz" -C "$test_root" "$name"
  (cd "$TEST_PACKAGES" && shasum -a 256 "$name.tar.gz" >"$name.tar.gz.sha256")
done
make_sdk "$TEST_PREFIX" 0.1.0
printf 'preserve profile\n' >"$test_root/profile"
touch "$TEST_PREFIX/local-modification"

run_update() {
  expected=$1
  message=$2
  shift 2
  result=0
  sh "$installer" --update --prefix "$TEST_PREFIX" --profile "$test_root/profile" "$@" \
    >"$test_root/output" 2>&1 || result=$?
  if [ "$result" -ne "$expected" ] || ! grep -q "$message" "$test_root/output"; then
    cat "$test_root/output"
    printf 'Expected exit %s with %s, got %s\n' "$expected" "$message" "$result" >&2
    exit 1
  fi
  [ "$(cat "$test_root/profile")" = 'preserve profile' ]
}

run_update 0 'already at' --version 0.1.0 --yes
[ ! -f "$TEST_CURL_LOG" ]
run_update 0 'update available' --check
[ "$(wc -l <"$TEST_CURL_LOG" | tr -d ' ')" = 1 ]
[ -f "$TEST_PREFIX/local-modification" ]
[ ! -e "$TEST_PREFIX.huxerui-lock" ]
export TEST_NETWORK_FAILURE=true
run_update 1 'failed to resolve' --check
unset TEST_NETWORK_FAILURE
mkdir "$TEST_PREFIX.huxerui-lock"
run_update 1 'another installer' --yes
rmdir "$TEST_PREFIX.huxerui-lock"
run_update 0 'installed at' --yes
[ "$(cat "$TEST_PREFIX/version")" = 0.2.0 ]
[ ! -f "$TEST_PREFIX/local-modification" ]
[ -L "$TEST_PREFIX/version-link" ]
export TEST_LATEST=0.1.0
run_update 0 'installed SDK is newer' --yes
[ "$(cat "$TEST_PREFIX/version")" = 0.2.0 ]
run_update 0 'installed at' --version 0.1.0 --yes
touch "$TEST_PREFIX/local-modification"
run_update 1 'SDK CLI cannot run' --version 0.3.0 --yes
[ "$(cat "$TEST_PREFIX/version")" = 0.1.0 ]
[ -f "$TEST_PREFIX/local-modification" ]
[ ! -e "$TEST_PREFIX.huxerui-lock" ]
run_update 1 'unsafe symbolic link' --version 0.4.0 --yes
[ -f "$TEST_PREFIX/local-modification" ]
for cleanup_failure in fail partial; do
  export TEST_BACKUP_CLEANUP="$cleanup_failure"
  run_update 0 'could not completely remove old SDK backup' --version 0.2.0 --yes
  [ "$(HUXERUI_HOME="$TEST_PREFIX" "$TEST_PREFIX/bin/huxerui" --version)" = 'huxerui 0.2.0' ]
  [ ! -e "$TEST_PREFIX.huxerui-lock" ]
  retained_backup=$(cat "$TEST_BACKUP_PATH_FILE")
  [ -d "$retained_backup" ]
  grep -Fq "$retained_backup" "$test_root/output"
  if [ "$cleanup_failure" = partial ]; then
    [ ! -f "$retained_backup/version" ]
  else
    [ "$(cat "$retained_backup/version")" = 0.1.0 ]
  fi
  unset TEST_BACKUP_CLEANUP
  "$TEST_REAL_RM" -rf "$retained_backup"
  run_update 0 'installed at' --version 0.1.0 --yes
done
touch "$TEST_PREFIX/local-modification"
printf 'corrupt\n' >>"$TEST_PACKAGES/huxerui-sdk-0.2.0-$host-$arch.tar.gz"
run_update 1 'checksum does not match' --version 0.2.0 --yes
[ -f "$TEST_PREFIX/local-modification" ]

cp "$cli" "$TEST_PREFIX/bin/huxerui"
export HUXERUI_HOME="$TEST_PREFIX"
current_version=$("$TEST_PREFIX/bin/huxerui" --version)
current_version=${current_version#huxerui }
export HOME="$test_root/home"
export SHELL=/bin/bash
unset _HUXERUI_SDK_PROFILE
mkdir "$HOME"
profile="$HOME/.bashrc"
printf 'export KEEP_TEST=preserved\n' >"$profile"
sh "$installer" --sdk use --prefix "$TEST_PREFIX" --version "$current_version" --profile "$profile" >"$test_root/output"
cp "$profile" "$test_root/original-profile"
export TEST_LATEST=9.0.0
"$TEST_PREFIX/bin/huxerui" sdk update --check >"$test_root/output"
grep -q 'update available' "$test_root/output"
cmp -s "$profile" "$test_root/original-profile"
if "$cli" sdk update --check >"$test_root/output" 2>&1; then
  printf 'CLI accepted a different installation\n' >&2
  exit 1
fi
grep -q 'different installations' "$test_root/output"

name="huxerui-sdk-$TEST_LATEST-$host-$arch"
make_sdk "$test_root/$name" "$TEST_LATEST"
tar -czf "$TEST_PACKAGES/$name.tar.gz" -C "$test_root" "$name"
(cd "$TEST_PACKAGES" && shasum -a 256 "$name.tar.gz" >"$name.tar.gz.sha256")
"$TEST_PREFIX/bin/huxerui" sdk update --yes >"$test_root/output"
selected="$TEST_PREFIX-versions/$TEST_LATEST"
( . "$profile"; test "$HUXERUI_HOME" = "$selected"; test "$(huxerui --version)" = "huxerui $TEST_LATEST" )
test -f "$TEST_PREFIX/local-modification"
grep -Fqx 'export KEEP_TEST=preserved' "$profile"
"$TEST_PREFIX/bin/huxerui" sdk list >"$test_root/output"
test "$(awk '$1 == "*" { print $2 }' "$test_root/output")" = "$TEST_LATEST"
grep -Fq "$current_version" "$test_root/output"

export TEST_NETWORK_FAILURE=true
"$TEST_PREFIX/bin/huxerui" sdk use "$current_version" >"$test_root/output"
grep -Fq "Shell profile: $profile" "$test_root/output"
grep -Fq "Restart the terminal, or run: . '$profile' && hash -r" "$test_root/output"
( . "$profile"; test "$HUXERUI_HOME" = "$TEST_PREFIX"; test "$(huxerui --version)" = "huxerui $current_version" )
test ! -e "$HOME/.bash_profile"
"$TEST_PREFIX/bin/huxerui" sdk list >"$test_root/output"
test "$(awk '$1 == "*" { print $2 }' "$test_root/output")" = "$current_version"

custom_profile="$HOME/custom 'settings'"
sh "$installer" --sdk use --prefix "$TEST_PREFIX" --version "$current_version" \
  --profile "$custom_profile" >"$test_root/output"
(
  . "$custom_profile"
  "$TEST_PREFIX/bin/huxerui" sdk use "$TEST_LATEST" >"$test_root/output"
  "$TEST_PREFIX/bin/huxerui" sdk list >"$test_root/output"
  test "$(awk '$1 == "*" { print $2 }' "$test_root/output")" = "$TEST_LATEST"
  ( . "$custom_profile"; test "$HUXERUI_HOME" = "$selected" )
  "$TEST_PREFIX/bin/huxerui" sdk use "$current_version" >"$test_root/output"
  ( . "$custom_profile"; test "$HUXERUI_HOME" = "$TEST_PREFIX" )
)
cmp -s "$profile" "$test_root/original-profile"

if "$TEST_PREFIX/bin/huxerui" sdk use 0.3.0 --yes >"$test_root/output" 2>&1; then
  printf 'CLI selected a release without SDK management\n' >&2
  exit 1
fi
grep -q 'SDK switching starts with' "$test_root/output"
touch "$selected/legacy-cli"
if "$TEST_PREFIX/bin/huxerui" sdk use "$TEST_LATEST" >"$test_root/output" 2>&1; then
  printf 'CLI selected an SDK without the sdk command\n' >&2
  exit 1
fi
grep -q 'does not support SDK switching' "$test_root/output"
( . "$profile"; test "$HUXERUI_HOME" = "$TEST_PREFIX" )

for shell_name in zsh bash; do
  default_home="$test_root/default-$shell_name-home"
  mkdir "$default_home"
  if [ "$shell_name" = zsh ]; then
    if [ "$host" = macos ]; then
      expected_profile="$default_home/.zprofile"
      unexpected_profile="$default_home/.zshrc"
    else
      expected_profile="$default_home/.zshrc"
      unexpected_profile="$default_home/.zprofile"
    fi
  else
    if [ "$host" = macos ]; then
      expected_profile="$default_home/.bash_profile"
      unexpected_profile="$default_home/.bashrc"
    else
      expected_profile="$default_home/.bashrc"
      unexpected_profile="$default_home/.bash_profile"
    fi
  fi
  HOME="$default_home" SHELL="/bin/$shell_name" sh "$installer" \
    --sdk use --prefix "$TEST_PREFIX" --version "$current_version" >"$test_root/output"
  test -f "$expected_profile"
  test ! -e "$unexpected_profile"
  grep -Fq "Shell profile: $expected_profile" "$test_root/output"
  grep -Fq "Restart the terminal, or run: . '$expected_profile' && hash -r" "$test_root/output"
  ( . "$expected_profile"; test "$HUXERUI_HOME" = "$TEST_PREFIX" )
done

legacy_home="$test_root/legacy-profile-home"
mkdir "$legacy_home"
legacy_profile="$legacy_home/.zprofile"
HOME="$legacy_home" SHELL=/bin/zsh sh "$installer" \
  --sdk use --prefix "$TEST_PREFIX" --version "$current_version" --profile "$legacy_profile" >"$test_root/output"
HOME="$legacy_home" SHELL=/bin/zsh "$TEST_PREFIX/bin/huxerui" sdk use "$current_version" >"$test_root/output"
grep -Fq "Shell profile: $legacy_profile" "$test_root/output"
test ! -e "$legacy_home/.zshrc"

install_home="$test_root/default-install-home"
mkdir "$install_home"
if [ "$host" = macos ]; then
  expected_install_profile="$install_home/.zprofile"
  unexpected_install_profile="$install_home/.zshrc"
else
  expected_install_profile="$install_home/.zshrc"
  unexpected_install_profile="$install_home/.zprofile"
fi
HOME="$install_home" SHELL=/bin/zsh TEST_NETWORK_FAILURE=false sh "$installer" \
  --version 0.1.0 --prefix "$test_root/fresh-install" --yes >"$test_root/output"
test -f "$expected_install_profile"
test ! -e "$unexpected_install_profile"
grep -Fq "Restart the terminal, or run: . '$expected_install_profile' && hash -r" "$test_root/output"
test ! -e "$test_root/fresh-install/share/huxerui/sdk-mirror.txt"

if sh "$installer" --version 0.1.0 --prefix "$test_root/bad-mirror" \
  --mirror http://cnb.cool/HuxerUI/HuxerUI/-/releases --yes >"$test_root/output" 2>&1; then
  printf 'Installer accepted a non-HTTPS mirror\n' >&2
  exit 1
fi
grep -q 'invalid SDK mirror' "$test_root/output"

if sh "$installer" --uninstall --prefix "$test_root/fresh-install" \
  --mirror default --yes >"$test_root/output" 2>&1; then
  printf 'Installer accepted --mirror with --uninstall\n' >&2
  exit 1
fi
grep -q -- '--uninstall cannot be combined' "$test_root/output"

if sh "$installer" --archive "$TEST_PACKAGES/huxerui-sdk-0.1.0-$host-$arch.tar.gz" \
  --prefix "$test_root/bad-archive-mirror" --mirror default --yes >"$test_root/output" 2>&1; then
  printf 'Installer accepted --mirror with --archive\n' >&2
  exit 1
fi
grep -q -- '--mirror and --archive cannot be combined' "$test_root/output"

unset TEST_NETWORK_FAILURE
env_only_home="$test_root/env-only-home"
mkdir "$env_only_home"
: >"$TEST_CURL_LOG"
HOME="$env_only_home" SHELL=/bin/bash HUXERUI_MIRROR=https://env.example.com:8443/releases \
  sh "$installer" --version 0.1.0 --prefix "$test_root/env-only-sdk" \
  --profile "$env_only_home/.bashrc" --yes >"$test_root/output"
grep -Fq 'https://env.example.com:8443/releases/download/v0.1.0/' "$TEST_CURL_LOG"
test ! -e "$test_root/env-only-sdk/share/huxerui/sdk-mirror.txt"

mirror_cli_version=$("$cli" --version)
mirror_cli_version=${mirror_cli_version#huxerui }
real_cli_pkg="huxerui-sdk-$mirror_cli_version-$host-$arch"
make_sdk "$test_root/$real_cli_pkg" "$mirror_cli_version"
cp "$cli" "$test_root/$real_cli_pkg/bin/huxerui"
tar -czf "$TEST_PACKAGES/$real_cli_pkg.tar.gz" -C "$test_root" "$real_cli_pkg"
(cd "$TEST_PACKAGES" && shasum -a 256 "$real_cli_pkg.tar.gz" >"$real_cli_pkg.tar.gz.sha256")

mirror_home="$test_root/mirror-home"
mkdir "$mirror_home"
mirror_prefix="$test_root/mirror-sdk"
mirror_profile="$mirror_home/.bashrc"
: >"$TEST_CURL_LOG"
HOME="$mirror_home" SHELL=/bin/bash sh "$installer" \
  --version 0.1.0 --prefix "$mirror_prefix" --profile "$mirror_profile" \
  --mirror https://cnb.cool/HuxerUI/HuxerUI/-/releases/ --yes >"$test_root/output"
test "$(cat "$mirror_prefix/share/huxerui/sdk-mirror.txt")" = 'https://cnb.cool/HuxerUI/HuxerUI/-/releases'
grep -Fq 'https://cnb.cool/HuxerUI/HuxerUI/-/releases/download/v0.1.0/' "$TEST_CURL_LOG"

: >"$TEST_CURL_LOG"
HOME="$mirror_home" SHELL=/bin/bash sh "$installer" \
  --sdk use --prefix "$mirror_prefix" --version "$mirror_cli_version" --profile "$mirror_profile" \
  --yes >"$test_root/output"
mirror_selected="$mirror_prefix-versions/$mirror_cli_version"
grep -Fq "https://cnb.cool/HuxerUI/HuxerUI/-/releases/download/v$mirror_cli_version/" "$TEST_CURL_LOG"
test "$(cat "$mirror_selected/share/huxerui/sdk-mirror.txt")" = 'https://cnb.cool/HuxerUI/HuxerUI/-/releases'

: >"$TEST_CURL_LOG"
export TEST_LATEST=9.0.0
HOME="$mirror_home" SHELL=/bin/bash HUXERUI_HOME="$mirror_selected" \
  HUXERUI_MIRROR=https://env.example.com:8443/releases \
  "$mirror_selected/bin/huxerui" sdk update --check >"$test_root/output"
grep -Fq 'https://env.example.com:8443/releases/latest' "$TEST_CURL_LOG"
test "$(cat "$mirror_selected/share/huxerui/sdk-mirror.txt")" = 'https://cnb.cool/HuxerUI/HuxerUI/-/releases'

: >"$TEST_CURL_LOG"
HOME="$mirror_home" SHELL=/bin/bash HUXERUI_HOME="$mirror_selected" \
  "$mirror_selected/bin/huxerui" sdk update --check >"$test_root/output"
grep -Fq 'https://cnb.cool/HuxerUI/HuxerUI/-/releases/latest' "$TEST_CURL_LOG"

: >"$TEST_CURL_LOG"
printf 'http://broken-mirror.example.com/releases\n' >"$mirror_selected/share/huxerui/sdk-mirror.txt"
if HOME="$mirror_home" SHELL=/bin/bash HUXERUI_HOME="$mirror_selected" \
  "$mirror_selected/bin/huxerui" sdk update --check >"$test_root/output" 2>&1; then
  printf 'CLI accepted an invalid persisted sdk-mirror.txt\n' >&2
  exit 1
fi
grep -q 'invalid SDK mirror' "$test_root/output"

: >"$TEST_CURL_LOG"
export TEST_LATEST="$mirror_cli_version"
HOME="$mirror_home" SHELL=/bin/bash HUXERUI_HOME="$mirror_selected" \
  "$mirror_selected/bin/huxerui" sdk update --mirror default --yes >"$test_root/output"
grep -Fq 'https://github.com/HuxerUI/HuxerUI/releases/latest' "$TEST_CURL_LOG"
test ! -e "$mirror_selected/share/huxerui/sdk-mirror.txt"

: >"$TEST_CURL_LOG"
HOME="$mirror_home" SHELL=/bin/bash HUXERUI_HOME="$mirror_selected" \
  "$mirror_selected/bin/huxerui" sdk update --check >"$test_root/output"
grep -Fq 'https://github.com/HuxerUI/HuxerUI/releases/latest' "$TEST_CURL_LOG"

cnb_hosted_installer="$test_root/install-cnb.sh"
sed 's|^default_releases_url="\$upstream_releases_url"|default_releases_url="https://cnb.cool/HuxerUI/HuxerUI/-/releases"|' \
  "$installer" >"$cnb_hosted_installer"
export TEST_LATEST=0.1.0
export TEST_LATEST_REDIRECT_URL="https://cnb.cool/HuxerUI/HuxerUI/-/releases/tag/v0.1.0/"
: >"$TEST_CURL_LOG"
HOME="$mirror_home" SHELL=/bin/bash sh "$cnb_hosted_installer" \
  --prefix "$test_root/cnb-hosted-sdk" --profile "$mirror_profile" --yes >"$test_root/output"
unset TEST_LATEST_REDIRECT_URL
grep -Fq 'https://cnb.cool/HuxerUI/HuxerUI/-/releases/latest' "$TEST_CURL_LOG"
grep -Fq 'https://cnb.cool/HuxerUI/HuxerUI/-/releases/download/v0.1.0/' "$TEST_CURL_LOG"
test "$(cat "$test_root/cnb-hosted-sdk/share/huxerui/sdk-mirror.txt")" = 'https://cnb.cool/HuxerUI/HuxerUI/-/releases'

for bad_redirect in \
  "http://cnb.cool/HuxerUI/HuxerUI/-/releases/tag/v0.1.0" \
  "https://cnb.cool/HuxerUI/HuxerUI/-/releases" \
  "https://cnb.cool/HuxerUI/HuxerUI/-/releases/tag/v0.1.0/extra"; do
  export TEST_LATEST_REDIRECT_URL="$bad_redirect"
  if HOME="$mirror_home" SHELL=/bin/bash sh "$installer" \
    --prefix "$test_root/bad-redirect-sdk" --profile "$mirror_profile" --yes >"$test_root/output" 2>&1; then
    printf 'Installer accepted invalid /latest redirect: %s\n' "$bad_redirect" >&2
    exit 1
  fi
  grep -q 'did not redirect to a valid tag' "$test_root/output"
done
unset TEST_LATEST_REDIRECT_URL

ln -s "$test_root/output" "$test_root/cnb-hosted-sdk/share/huxerui/sdk-mirror.txt.link"
mv "$test_root/cnb-hosted-sdk/share/huxerui/sdk-mirror.txt.link" "$test_root/cnb-hosted-sdk/share/huxerui/sdk-mirror.txt"
if HOME="$mirror_home" SHELL=/bin/bash sh "$installer" \
  --update --prefix "$test_root/cnb-hosted-sdk" --profile "$mirror_profile" --check >"$test_root/output" 2>&1; then
  printf 'Installer accepted a symlinked sdk-mirror.txt\n' >&2
  exit 1
fi
grep -q 'must be a regular file' "$test_root/output"

printf 'SDK update tests passed.\n'
