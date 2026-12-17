#!/bin/sh
# Build Camel + the headless UI test driver, run it against the mock
# ollama-tui --api server, then also run the no-server path.
# Usage: sh camel_test.sh [Qt prefix dir]
# Qt prefix defaults to ./build_tools/Qt/6.8.3/gcc_64 if present;
# otherwise the system Qt6 is used (install qt6-base-dev and qt6-svg-dev).
set -e
cd "$(dirname "$0")"
QT_PREFIX="${1:-$PWD/build_tools/Qt/6.8.3/gcc_64}"
export PATH="/tmp/qtvenv/bin:$QT_PREFIX/bin:$PATH"
if [ -d "$QT_PREFIX" ] && [ -d "$PWD/rootfs/usr" ]; then
  export LD_LIBRARY_PATH="$PWD/rootfs/usr/lib/x86_64-linux-gnu:$QT_PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
  CMAKE_ARGS="-DCMAKE_PREFIX_PATH=$QT_PREFIX;$PWD/rootfs/usr \
    -DCMAKE_INCLUDE_PATH=$PWD/rootfs/usr/include \
    -DCMAKE_LIBRARY_PATH=$PWD/rootfs/usr/lib/x86_64-linux-gnu \
    -DCMAKE_SYSTEM_PREFIX_PATH=$PWD/rootfs/usr;/usr \
    -DCMAKE_EXE_LINKER_FLAGS=-Wl,-rpath-link,$PWD/rootfs/usr/lib/x86_64-linux-gnu -Wl,-rpath,$PWD/rootfs/usr/lib/x86_64-linux-gnu:$QT_PREFIX/lib"
else
  CMAKE_ARGS=""
fi

# shellcheck disable=SC2086
if ! cmake -S . -B build-test $CMAKE_ARGS -DCAMEL_BUILD_TEST=ON > /tmp/camel-cmake.log 2>&1; then
  echo "cmake configure failed; last 40 lines of /tmp/camel-cmake.log:"
  tail -40 /tmp/camel-cmake.log
  exit 1
fi
tail -3 /tmp/camel-cmake.log
if ! cmake --build build-test -j2 > /tmp/camel-build.log 2>&1; then
  echo "cmake build failed; last 40 lines of /tmp/camel-build.log:"
  tail -40 /tmp/camel-build.log
  exit 1
fi
tail -5 /tmp/camel-build.log

rm -f /tmp/mock-ready /tmp/mock-requests.log /tmp/camel-ui.png
rm -rf /tmp/camel-test-home
mkdir -p /tmp/camel-test-home
python3 mock-server.py > /tmp/mock-requests.log 2>&1 &
MOCK_PID=$!
trap 'kill $MOCK_PID 2>/dev/null || true' EXIT
i=0
while [ ! -f /tmp/mock-ready ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done

echo "=== with mock server ==="
XDG_DATA_HOME=/tmp/camel-test-home QT_QPA_PLATFORM=offscreen ./build-test/camel_uitest /tmp/mock-requests.log

echo "=== without server ==="
kill $MOCK_PID 2>/dev/null || true
sleep 1
XDG_DATA_HOME=/tmp/camel-test-home QT_QPA_PLATFORM=offscreen CAMEL_TEST_NO_SERVER=1 ./build-test/camel_uitest || true
echo "done"
