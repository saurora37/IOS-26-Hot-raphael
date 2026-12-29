#!/bin/bash
set -euo pipefail
cd /home/user/nmwork/a640_tri
g++ -std=c++20 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
  -I/home/user/nmwork/a640_pm4 \
  -I/home/user/nmwork/NativeMetal/cpp/pm4-a740/include \
  -I/home/user/nmwork/NativeMetal/cpp/pm4-a740/third_party/mesa-registers/generated \
  ib3_e2z.cpp /home/user/nmwork/a640_pm4/a640_pm4.cpp -o ib3_e2z
echo built-e2z
