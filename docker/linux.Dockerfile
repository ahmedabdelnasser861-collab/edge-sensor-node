# Build environment for the Linux gateway: Buildroot, QEMU and Rust.
FROM ubuntu:24.04

ARG DEBIAN_FRONTEND=noninteractive
ARG RUST_VERSION=1.100.1

# Buildroot host packages + QEMU for aarch64
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential gcc g++ make binutils patch perl python3 \
        bash sed gawk diffutils findutils debianutils file which \
        tar gzip bzip2 xz-utils unzip cpio rsync bc wget curl ca-certificates \
        git libncurses-dev \
        qemu-system-arm \
        netcat-openbsd \
    && rm -rf /var/lib/apt/lists/*

# Rust with the aarch64 target
ENV RUSTUP_HOME=/opt/rustup \
    CARGO_HOME=/opt/cargo \
    PATH=/opt/cargo/bin:$PATH
RUN curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs \
        | sh -s -- -y --no-modify-path --profile minimal \
             --default-toolchain ${RUST_VERSION} \
             --component clippy,rustfmt \
             --target aarch64-unknown-linux-gnu \
    && chmod -R a+rwX /opt/rustup /opt/cargo

# 32-bit libs so the Zephyr node (native_sim) can run here for the e2e test
RUN apt-get update && apt-get install -y --no-install-recommends libc6-i386 lib32gcc-s1 \
    && rm -rf /var/lib/apt/lists/*

ENV HOME=/tmp/home
RUN mkdir -p /tmp/home && chmod 1777 /tmp/home

WORKDIR /work
