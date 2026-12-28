#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
g++ -std=c++20 -O2 -g -Wall -Wextra -Wno-unused-parameter \
  -I. -I/home/user/nmwork/NativeMetal/cpp/pm4-a740/include \
  -I/home/user/nmwork/NativeMetal/cpp/pm4-a740/third_party/mesa-registers/generated \
  a640_pm4.cpp test_a640_pm4.cpp -o test_a640_pm4
./test_a640_pm4
