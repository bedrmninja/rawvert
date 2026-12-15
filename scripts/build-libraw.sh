#!/usr/bin/env bash
# Builds LibRaw as a static library.
#
#   scripts/build-libraw.sh ios      -> Vendor/LibRaw.xcframework (iPhone + Apple-silicon simulator)
#   scripts/build-libraw.sh host     -> Vendor/host/libraw_r.a (Mac or Linux, for tests and rv_cli)
#
# LibRaw source is fetched into Vendor/LibRaw-src at the pinned tag below.
# Its headers are used from there by the app and the core.
set -euo pipefail

LIBRAW_TAG="0.22.3"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/Vendor/LibRaw-src"
OUT="$ROOT/Vendor"
IOS_MIN="17.0"
JOBS="$( (sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4) )"

fetch() {
  if [ ! -d "$SRC/.git" ]; then
    git clone --depth 1 --branch "$LIBRAW_TAG" https://github.com/LibRaw/LibRaw.git "$SRC"
  fi
  git -C "$SRC" describe --tags --exact-match 2>/dev/null | grep -qx "$LIBRAW_TAG" || {
    echo "Vendor/LibRaw-src is not at $LIBRAW_TAG; delete it and re-run." >&2
    exit 1
  }
}

# build <dest dir> <compiler flags>
build() {
  local dest="$1" flags="$2"
  (
    cd "$SRC"
    make -f Makefile.dist clean >/dev/null
    make -f Makefile.dist -j"$JOBS" lib/libraw_r.a \
      CC="${CC_BIN} ${flags}" CXX="${CXX_BIN} ${flags}" \
      CFLAGS="-O3 -I. -w -DUSE_ZLIB" >/dev/null
  )
  mkdir -p "$dest"
  cp "$SRC/lib/libraw_r.a" "$dest/libraw_r.a"
  echo "built $dest/libraw_r.a"
}

target="${1:-ios}"
fetch

case "$target" in
  ios)
    CC_BIN="$(xcrun -f clang)"
    CXX_BIN="$(xcrun -f clang++)"
    DEV_SDK="$(xcrun --sdk iphoneos --show-sdk-path)"
    SIM_SDK="$(xcrun --sdk iphonesimulator --show-sdk-path)"
    TMP="$OUT/build-ios"
    rm -rf "$TMP" "$OUT/LibRaw.xcframework"
    build "$TMP/iphoneos" "-isysroot $DEV_SDK -target arm64-apple-ios$IOS_MIN"
    build "$TMP/iphonesimulator" "-isysroot $SIM_SDK -target arm64-apple-ios$IOS_MIN-simulator"
    xcodebuild -create-xcframework \
      -library "$TMP/iphoneos/libraw_r.a" \
      -library "$TMP/iphonesimulator/libraw_r.a" \
      -output "$OUT/LibRaw.xcframework"
    rm -rf "$TMP"
    echo "done: Vendor/LibRaw.xcframework"
    ;;
  host)
    CC_BIN="${CC:-cc}"
    CXX_BIN="${CXX:-c++}"
    build "$OUT/host" ""
    ;;
  *)
    echo "usage: $0 [ios|host]" >&2
    exit 2
    ;;
esac
