#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
workspace_test_dir="$(mktemp -d /tmp/pink-vocab-tests.XXXXXX)"
trap 'rm -rf -- "$workspace_test_dir"' EXIT
cc -Wall -Wextra main/host_test/test_dc_logic.c main/dc_logic.c -o "$workspace_test_dir/logic"
"$workspace_test_dir/logic"
cc -Wall -Wextra -I main/host_test/stubs -I main main/host_test/test_dc_store.c main/dc_store.c -o "$workspace_test_dir/store"
"$workspace_test_dir/store"
cc -Wall -Wextra -I data main/host_test/test_real_vocab.c main/dc_logic.c data/vocab_data.c -o "$workspace_test_dir/vocab"
"$workspace_test_dir/vocab"
python3 main/host_test/test_mistakes_flow.py
