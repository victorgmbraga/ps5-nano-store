#!/usr/bin/env bash
# Build the versioned installer ELF for the selected profile (default: nano-store).
set -euo pipefail
cd "$(dirname "$0")"
if [ "$#" -ne 0 ]; then
    echo "Usage: PROFILE=nano-store|store|<profile> BUILD_TYPE=stable|dev|pre-release CUSTOM_VERSION=<suffix> ./build_release.sh" >&2
    exit 1
fi
PROFILE="${PROFILE:-nano-store}"
export PROFILE
if [ "$PROFILE" = "store" ] || [ "$PROFILE" = "manager" ]; then
    ELF_PREFIX="nano-store"
    MAKE_TARGET="store"
    BUILT_ELF="store.elf"
else
    ELF_PREFIX="$(python3 tools/profile_config.py --get elf_prefix)"
    MAKE_TARGET="all"
    BUILT_ELF="installer.elf"
fi
BUILD_VERSION="$(python3 tools/gen_version.py --print)"
if [ -z "$BUILD_VERSION" ] || [ -z "$ELF_PREFIX" ]; then
    echo "Error: Could not compute version or profile metadata" >&2
    exit 1
fi
export BUILD_VERSION
OUTPUT_ELF="${ELF_PREFIX}_v${BUILD_VERSION}.elf"
IMAGE_NAME="ps5-nano-store-sdk"

# Remove previous versioned outputs for this profile only, leaving other
# profiles' installer ELFs untouched.
rm -f "${ELF_PREFIX}_v"*.elf

if [ -z "$(docker images -q "$IMAGE_NAME")" ]; then
    docker build -t "$IMAGE_NAME" -f Dockerfile.sdk .
fi

ENV_ARGS=(
    -e PROFILE
    -e BUILD_VERSION
    -e "BUILD_TYPE=${BUILD_TYPE:-dev}"
    -e "CUSTOM_VERSION=${CUSTOM_VERSION:-}"
)
for var in GITHUB_TOKEN APP_NAME TITLE_ID WKALI_PORT THREAD_NAME ELF_PREFIX ICON_PATH \
           DISPLAY_LOCATION SORT_PRIORITY HIDE_AFTER_LAUNCH \
           PAYLOAD_NAME PAYLOAD_PROCESS_NAME PAYLOAD_REPO PAYLOAD_TAG PAYLOAD_ASSET \
           PAYLOAD_SHA256 PAYLOAD_BIN PAYLOAD_DEDUP KSTUFF_TAG KSTUFF_SHA256; do
    if [ "${!var+x}" = "x" ]; then
        ENV_ARGS+=(-e "$var")
    fi
done

USER_ARGS=()
# Rootless Podman maps container root (0:0) to the invoking host user; passing
# -u uid:gid breaks write permissions on the bind-mounted /src volume.
if ! docker --version 2>/dev/null | grep -qi podman; then
    USER_ARGS=(-u "$(id -u):$(id -g)")
fi

docker run --rm "${USER_ARGS[@]}" \
    "${ENV_ARGS[@]}" \
    -v "$(pwd)":/src -w /src "$IMAGE_NAME" bash -c "make clean && make $MAKE_TARGET"
mv "$BUILT_ELF" "$OUTPUT_ELF"
echo "Built $OUTPUT_ELF (profile: $PROFILE)."
