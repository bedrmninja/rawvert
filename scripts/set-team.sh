#!/usr/bin/env bash
# Saves your Apple team ID (and optionally a bundle ID) where `xcodegen generate`
# will not wipe it: Config/Signing.local.xcconfig (git-ignored).
#
#   scripts/set-team.sh ABCDE12345 [com.yourname.rawvert]
#
# Find your team ID in Xcode: select the Rawvert target > Build Settings >
# search "Development Team" after picking your team in Signing & Capabilities,
# or at developer.apple.com > Account > Membership details (paid accounts).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
if [ $# -lt 1 ]; then
  echo "usage: $0 TEAM_ID [BUNDLE_ID]" >&2
  exit 2
fi
{
  echo "DEVELOPMENT_TEAM = $1"
  if [ $# -ge 2 ]; then echo "PRODUCT_BUNDLE_IDENTIFIER = $2"; fi
} > "$ROOT/Config/Signing.local.xcconfig"
echo "wrote Config/Signing.local.xcconfig; now run: xcodegen generate"
