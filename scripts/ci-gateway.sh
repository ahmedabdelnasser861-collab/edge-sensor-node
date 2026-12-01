#!/usr/bin/env bash
# Checks for the Rust gateway, as run in CI (edge-linux image):
#
#   scripts/linux-dev.sh scripts/ci-gateway.sh
#
# formatting, clippy with warnings as errors, tests with the development
# toolchain, and tests with the MSRV toolchain that Buildroot uses (1.88.0).
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../gateway"
MSRV="$(sed -n 's/^rust-version = "\([0-9.]*\)".*/\1/p' Cargo.toml)"

section() { printf '\n=== %s ===\n' "$*"; }

section "Toolchains"
rustc --version
cargo "+$MSRV.0" --version

section "rustfmt"
cargo fmt --check

section "clippy (warnings are errors)"
cargo clippy --locked --all-targets -- -D warnings

section "tests (development toolchain)"
cargo test --locked

section "tests (MSRV $MSRV = Buildroot's Rust)"
CARGO_TARGET_DIR=target/msrv cargo "+$MSRV.0" test --locked
