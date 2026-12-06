#!/bin/sh
# Native checks of nabraMPC (build machine only). Usage: tests/run.sh
set -e
cd "$(dirname "$0")/.."
SDK=../..
mkdir -p build/test
c++ -std=c++17 -O2 -I"$SDK/framework" -Isrc -Inabra/Source -isystem src/shim \
    tests/native_test.cpp nabra/Source/Engine.cpp nabra/Source/Specs.cpp -o build/test/native_test -lpthread
build/test/native_test
