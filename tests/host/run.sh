#!/bin/sh
# Builds and runs the tests of the protocol core. CXX may name another compiler, such as "zig c++".
set -e
cd "$(dirname "$0")/../.."
mkdir -p build
core=components/plum_ecomax
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -g -fsanitize=undefined ${CXXFLAGS:-} \
  tests/host/test_core.cpp "$core/protocol.cpp" "$core/messages.cpp" "$core/controller.cpp" -o build/test_core
./build/test_core
