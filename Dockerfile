FROM ubuntu:26.04

ENV DEBIAN_FRONTEND=noninteractive \
    XMAKE_ROOT=y \
    CARGO_HOME=/root/.cargo \
    RUSTUP_HOME=/root/.rustup \
    PATH="/root/.cargo/bin:${PATH}" \
    APPIMAGE_EXTRACT_AND_RUN=1

RUN apt-get -o Acquire::Retries=5 update && apt-get -o Acquire::Retries=5 install -y --no-install-recommends \
    build-essential \
    mingw-w64 \
    cmake \
    ninja-build \
    pkg-config \
    file \
    ca-certificates \
    curl \
    git \
    zip \
    libfuse2 \
    libgl-dev \
    libwayland-dev \
    libxkbcommon-dev \
    xorg-dev \
    libfontconfig-dev \
    libssl-dev \
    software-properties-common \
    && rm -rf /var/lib/apt/lists/*

RUN apt-get -o Acquire::Retries=5 update \
    && add-apt-repository -y ppa:xmake-io/xmake \
    && apt-get -o Acquire::Retries=5 update \
    && apt-get -o Acquire::Retries=5 install -y --no-install-recommends xmake \
    && rm -rf /var/lib/apt/lists/*

RUN curl --proto '=https' --tlsv1.2 --retry 5 --retry-delay 3 -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal \
    && rustup target add x86_64-pc-windows-gnu i686-pc-windows-gnu

WORKDIR /app
COPY linuxdeploy-x86_64.AppImage /tmp/linuxdeploy-x86_64.AppImage

RUN chmod +x /tmp/linuxdeploy-x86_64.AppImage \
    && /tmp/linuxdeploy-x86_64.AppImage --appimage-extract \
    && mv squashfs-root /opt/linuxdeploy \
    && ln -sf /opt/linuxdeploy/AppRun /app/linuxdeploy-x86_64.AppImage \
    && rm -f /tmp/linuxdeploy-x86_64.AppImage

COPY . .
RUN chmod +x assets/integrate.sh assets/AppRun 2>/dev/null || true \
    && rm -rf build .xmake \
    && python3 compileAll.py linux release
