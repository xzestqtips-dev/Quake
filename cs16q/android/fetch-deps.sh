#!/usr/bin/env bash
# Fetches SDL3 (+ its Java glue, which must match the native version) and gl4es into the Android project.
set -euo pipefail
SDL_TAG="${SDL_TAG:-release-3.4.22}"
GL4ES_REV="${GL4ES_REV:-806c8089e60c2a266588f2580a4a3d90452c7b6d}"
cd "$(dirname "$0")/app"
if [ ! -d jni/SDL ]; then
  git clone --quiet --depth 1 --branch "$SDL_TAG" https://github.com/libsdl-org/SDL.git jni/SDL
fi
if [ ! -d jni/gl4es ]; then
  mkdir jni/gl4es && git -C jni/gl4es init --quiet
  git -C jni/gl4es fetch --quiet --depth 1 https://github.com/ptitSeb/gl4es.git "$GL4ES_REV"
  git -C jni/gl4es checkout --quiet FETCH_HEAD
fi
mkdir -p src/main/java/org
rm -rf src/main/java/org/libsdl
cp -r jni/SDL/android-project/app/src/main/java/org/libsdl src/main/java/org/
echo "deps ready: SDL $SDL_TAG, gl4es $GL4ES_REV"
