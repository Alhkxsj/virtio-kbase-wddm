#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
host=${1:-../virtio-kbase}
sed '/^#include/d;/^void InstallIrq/,$d' kmd/irq.cpp > "$tmp/irq_body.inc"
sed -n '/^bool Reset(/,/^}/p; /^static void ReleaseQueues(/,/^}/p; /^bool Shutdown(/,/^}/p' kmd/transport.cpp > "$tmp/reset_body.inc"
sed -n '/^static u64 DisplayTime(/,/^}/p; /^static VOID WorkerMain(/,/^}/p' kmd/scanout.cpp > "$tmp/worker.inc"
for cxx in g++ clang++; do
 for test in umd_layout panvk_host pinned_mode scanout_sequence dma_reply dma_marker display_math display_worker residency fence_queue flip_mailbox irq_recheck pci_window queue_reset; do
  "$cxx" -std=c++17 -O2 -I"$tmp" -Wall -Wextra -Werror -pthread -fsanitize=undefined -fsanitize-undefined-trap-on-error "tests/$test.cpp" -o "$tmp/$test"
  "$tmp/$test"
  echo "$cxx $test OK"
 done
done
g++ -std=c++17 -DHOST_CHECK -I"$host/include" tests/abi_layout.cpp -o "$tmp/abi"
"$tmp/abi"
g++ -std=c++17 -I"$host/include" tests/umd_wire.cpp -o "$tmp/wire"
"$tmp/wire"
cc -std=c11 -Wall -Werror tests/abi_c.c -o "$tmp/abi-c"
"$tmp/abi-c"
bash ci/test-queue-wait.sh "$tmp"
