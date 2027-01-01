#!/bin/bash
set -e

cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTING=ON
cmake --build build --target FastLogWorkload --parallel

rm -f *.log
./build/test/FastLogWorkload "$@"
