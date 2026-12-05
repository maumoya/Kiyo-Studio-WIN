#!/bin/bash -eu
# Build the libFuzzer target for parse.h (ClusterFuzzLite sets CXX, CXXFLAGS, LIB_FUZZING_ENGINE, OUT).
$CXX $CXXFLAGS -std=c++17 fuzz/fuzz_parse.cpp -o "$OUT/fuzz_parse" $LIB_FUZZING_ENGINE
