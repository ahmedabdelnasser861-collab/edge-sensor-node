# Cross-compiling the gateway

The gateway runs on 64-bit ARM Linux (QEMU `virt`, Cortex-A53), so it must be
built for `aarch64-unknown-linux-gnu`. There are two ways.

## 1. With Buildroot (used for the image)

The package in `linux/br2-external/package/edge-gateway/` builds the gateway
and installs it with its init script:

```bash
scripts/linux-dev.sh scripts/linux-build.sh
```

Buildroot uses its own Rust 1.88, so `Cargo.toml` sets `rust-version = "1.88"`.

## 2. By hand with cargo (faster while developing)

Use the C compiler from the Buildroot build as the linker:

```bash
scripts/linux-dev.sh bash -c '
  export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=/br/output/edge/host/bin/aarch64-linux-gcc
  cd gateway && cargo build --release --target aarch64-unknown-linux-gnu'
```

Check the result:

```bash
file gateway/target/aarch64-unknown-linux-gnu/release/edge-gateway   # ARM aarch64
```

The binary needs glibc 2.34 or newer; the image has glibc 2.41.

To try it in the running QEMU guest, serve it over HTTP from the container
(`python3 -m http.server 8000`) and download it in the guest:

```bash
wget -O /tmp/edge-gateway http://10.0.2.2:8000/edge-gateway
```
