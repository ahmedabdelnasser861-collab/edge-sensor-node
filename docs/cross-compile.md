# Cross-compiling the gateway for the target

The gateway (`gateway/`, Rust) runs on a 64-bit ARM Linux built with
Buildroot (`linux/br2-external`). There are two ways to build it for that
target, and both were run and checked in QEMU. **Everything here is
simulation: the "target" is QEMU's `virt` machine with an emulated
Cortex-A53, no real board.**

| | A. Buildroot package (production) | B. Manual `cargo --target` (developer loop) |
|---|---|---|
| Rust compiler | Buildroot's own `host-rust-bin` **1.88.0** | rustup toolchain **1.100.1** in the `edge-linux` image |
| Linker / C library | Bootlin `aarch64-linux-gcc` 14.3.0, glibc 2.41 | the same Buildroot toolchain and sysroot |
| Output | installed into the rootfs image with the init script | a single binary you copy to the target |
| Rebuild time (measured) | 155 s for host Rust + package + rootfs (first time); seconds later | 13 s |
| Binary size (measured) | 467 KB | 365 KB |

Both use the release profile from `gateway/Cargo.toml` (`opt-level = "s"`,
LTO, one codegen unit, stripped). The sizes differ because the Rust compiler
versions differ.

## Key terms

- **Target triple** `aarch64-unknown-linux-gnu`: CPU architecture, vendor,
  OS, C library (GNU libc). It must match the target's C library: our image
  uses glibc, so `-gnu`, not `-musl`.
- **Cross toolchain**: a compiler and linker that run on x86_64 but produce
  aarch64 code. Rust compiles the Rust code itself, but it needs a C linker
  for the target to link against the target's C library.
- **Sysroot**: the target's headers and libraries as seen at build time
  (`aarch64-linux-gcc -print-sysroot` →
  `/br/output/edge/host/aarch64-buildroot-linux-gnu/sysroot`). Linking
  against it guarantees the binary matches the libraries in the image.
- **MSRV** (minimum supported Rust version): `rust-version = "1.88"` in
  `Cargo.toml`, because the production build (A) uses Buildroot's Rust 1.88
  while development uses a newer one. All 45 tests were verified with
  `cargo +1.88.0 test`.

## A. Through Buildroot (how the image is built)

The package is `linux/br2-external/package/edge-gateway/`. Buildroot's
`cargo-package` infrastructure sets the target triple, the linker and the
sysroot, then runs `cargo build --release --offline --locked` and installs
the binary to `/usr/bin` in the root filesystem.

```bash
scripts/linux-dev.sh bash -c 'export BR2_DL_DIR=/br/dl; \
  make -C /br/buildroot BR2_EXTERNAL=/work/edge-sensor-node/linux/br2-external \
       O=/br/output/edge edge_qemu_aarch64_defconfig && make -C /br/output/edge'
```

To rebuild only the gateway after a code change:

```bash
scripts/linux-dev.sh make -C /br/output/edge edge-gateway-rebuild all
```

**Why there is a `cargo fetch` hook:** the cargo infrastructure downloads
("vendors") crate dependencies in the *download* step. Our package uses
`SITE_METHOD = local` (source taken straight from this repository), and
Buildroot skips the download step for local sources, while the build runs
`--offline`. The hook `EDGE_GATEWAY_FETCH_CRATES` therefore runs
`cargo fetch --locked` first, which downloads exactly the versions in
`Cargo.lock` into Buildroot's cargo home inside `DL_DIR`. For a release,
switch to `SITE_METHOD = git` with a tag and a `.hash` file: then Buildroot
vendors the crates itself and the hash covers all dependency sources.

## B. Manually with cargo (fast developer loop)

Needs a Buildroot build (for the toolchain and sysroot) and the rustup
target `aarch64-unknown-linux-gnu` (installed in the `edge-linux` image).

```bash
scripts/linux-dev.sh bash -c '
  export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=/br/output/edge/host/bin/aarch64-linux-gcc
  cd gateway && cargo build --release --locked --target aarch64-unknown-linux-gnu'
# -> gateway/target/aarch64-unknown-linux-gnu/release/edge-gateway
```

Without the linker variable, cargo uses the host's `cc`, which cannot link
aarch64 objects (`error: linking with cc failed`).

### Check the binary before copying it

```bash
file .../edge-gateway                              # ELF 64-bit LSB pie executable, ARM aarch64
aarch64-linux-readelf -d .../edge-gateway | grep NEEDED   # libgcc_s.so.1, libc.so.6
aarch64-linux-readelf -V .../edge-gateway | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1
```

The last line printed `GLIBC_2.34`: the newest glibc symbol version the
binary needs. The image has glibc 2.41. glibc is backward compatible only,
so a binary linked against a *newer* glibc than the target's would fail at
start with "version `GLIBC_2.xx' not found".

### Deploy to the running target

The QEMU guest reaches the host at `10.0.2.2` (QEMU user networking). Serve
the binary over HTTP and fetch it with BusyBox `wget`:

```bash
# container
cd gateway/target/aarch64-unknown-linux-gnu/release && python3 -m http.server 8000
# guest
wget -O /tmp/edge-gateway http://10.0.2.2:8000/edge-gateway && chmod +x /tmp/edge-gateway
/lib/ld-linux-aarch64.so.1 --list /tmp/edge-gateway   # shows the resolved libraries
/tmp/edge-gateway --device /dev/vport0p1 --listen 0.0.0.0:5001
```

Verified result in the guest: libraries resolved from `/lib64`,
`--version` printed `0.1.0`, and the binary listened on port 5001 next to
the system service on 5000.

On real hardware the same works with `scp` over SSH or NFS; for a product
you would ship a new image (or an A/B update) rather than copying binaries.
