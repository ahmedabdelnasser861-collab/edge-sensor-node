#!/usr/bin/env bash
# Check the Rust gateway: formatting, clippy and tests.
#   scripts/linux-dev.sh scripts/ci-gateway.sh
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../gateway"
cargo fmt --check
cargo clippy --locked --all-targets -- -D warnings
cargo test --locked
