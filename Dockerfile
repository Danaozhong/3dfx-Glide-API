FROM ubuntu:26.04

LABEL maintainer="Clemens Zangl" \
      description="Docker file to build 3dfx Glide API" \
      version="0.2" \
      org.opencontainers.image.source="https://github.com/Danaozhong/3dfx-Glide-API"

# set timezone to make sure the install tzdata is successful
ARG DEBIAN_FRONTEND=noninteractive
ENV TZ=Europe/Moscow

# Install GCC, Git (to checkout google test), and other helpful tools. Qt and
# Xvfb are for the window of the chip simulator, which the CI opens on a
# virtual display. In one layer, so the package lists removed at the end are
# not kept in the image.
RUN apt-get update -y && \
    apt-get install -y --no-install-recommends \
    xz-utils \
    build-essential \
    curl \
    cmake \
    git \
    gcc \
    tar \
    nasm \
    bzip2 \
    libfl2 \
    gcc-multilib \
    g++-multilib \
    mingw-w64 \
    qt6-base-dev \
    xvfb \
    xauth \
    ca-certificates && \
    apt-get autoremove -y && \
    apt-get clean && \
    rm -rf /var/lib/apt/lists/*

# The DJGPP cross compiler for DOS (GCC 12.2 for 32 bit protected mode DOS, built
# by https://github.com/andrewwutw/build-djgpp), to build Glide2x for DOS.
# i586-pc-msdosdjgpp-gcc compiles, dxe3gen links the glide2x.dxe module.
ARG DJGPP_VERSION=v3.4
ARG DJGPP_SHA256=8464f17017d6ab1b2bb2df4ed82357b5bf692e6e2b7fee37e315638f3d505f00
RUN curl -fsSL -o /tmp/djgpp.tar.bz2 \
        https://github.com/andrewwutw/build-djgpp/releases/download/${DJGPP_VERSION}/djgpp-linux64-gcc1220.tar.bz2 && \
    echo "${DJGPP_SHA256}  /tmp/djgpp.tar.bz2" | sha256sum -c - && \
    tar -xjf /tmp/djgpp.tar.bz2 -C /opt && \
    rm /tmp/djgpp.tar.bz2 && \
    PATH=/opt/djgpp/bin:$PATH i586-pc-msdosdjgpp-gcc --version && \
    PATH=/opt/djgpp/bin:$PATH i586-pc-msdosdjgpp-ar --version
ENV DJGPP_PREFIX=/opt/djgpp
# Append DJGPP after system PATH: i586-pc-msdosdjgpp/bin contains unprefixed
# ld/as/ar for DOS (i386go32) which would shadow /usr/bin/ld for native gcc if
# placed ahead of /usr/bin.
ENV PATH=${PATH}:${DJGPP_PREFIX}/bin:${DJGPP_PREFIX}/i586-pc-msdosdjgpp/bin
# dxe3gen looks for the DJGPP libraries here when it runs as a cross tool
ENV DXE_LD_LIBRARY_PATH=${DJGPP_PREFIX}/i586-pc-msdosdjgpp/lib

# Sanity-check that native cc still links with /usr/bin/ld (not DJGPP's ld)
# while the DJGPP tools remain reachable on PATH.
RUN echo 'int main(void){return 0;}' | cc -x c - -o /tmp/test_native && \
    rm /tmp/test_native && \
    command -v i586-pc-msdosdjgpp-gcc && \
    command -v dxe3gen

# Start from a Bash prompt
WORKDIR /home/workspace/
CMD ["/bin/bash"]
