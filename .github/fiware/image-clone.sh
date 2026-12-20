#!/bin/bash
#
# FILE            image-clone.sh
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# FIWARE's clone of the coraine image (contribution-requirements, docker.md: "A bash script MUST be added under
# .github/fiware/image-clone.sh"). Run by the FIWARE infrastructure when a release is tagged: copies the image of the
# newest release, quay.io/seamware/coraine:<version>, to FIWARE's registries - fiware/coraine on Docker Hub,
# quay.io/fiware/coraine - as <version> and latest.
#
#   image-clone.sh [docker] [quay]
#
# With neither, it only says which release it would copy. A release is the tag v<version> (v0.11.1) and its image
# the bare version (0.11.1) - .github/workflows/release.yml. The other tags in the repository (etsi-cov-base-*) are
# not releases and are skipped.
#
# The image is multi-arch (linux/amd64, linux/arm64): skopeo copies the whole index, as the catalogue's own clone
# scripts do - a docker pull/tag/push would copy only the architecture of the machine running it.
#
set -e

SOURCE="quay.io/seamware/coraine"
DOCKER_TARGET="docker.io/fiware/coraine"
QUAY_TARGET="quay.io/fiware/coraine"

REPOSITORY="$(git -C "$(dirname "$0")" rev-parse --show-toplevel)"
TAG=$(git -C "$REPOSITORY" tag --list 'v[0-9]*' --sort=-v:refname | head -1)
VERSION="${TAG#v}"

if [ -z "$VERSION" ]; then
  echo "image-clone.sh: no release tag (v<version>) in $REPOSITORY" >&2
  exit 1
fi

echo "$SOURCE - $VERSION (tag $TAG)"

function clone {
  echo "cloning $1:$2 to $3:$2 and $3:latest"
  skopeo copy --multi-arch all "docker://$1:$2" "docker://$3:$2"
  skopeo copy --multi-arch all "docker://$1:$2" "docker://$3:latest"
}

for i in "$@" ; do
  if [[ $i == "docker" ]]; then
    clone "$SOURCE" "$VERSION" "$DOCKER_TARGET"
  fi
  if [[ $i == "quay" ]]; then
    clone "$SOURCE" "$VERSION" "$QUAY_TARGET"
  fi
done
