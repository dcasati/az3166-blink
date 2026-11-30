FROM python:3.11-slim@sha256:61e01f72680f86a5279ad510818ab7b2ee9f049822589d4e34e33e044360356c

RUN apt-get update && apt-get install -y --no-install-recommends \
    make gcc g++ binutils bison flex patch bzip2 xz-utils unzip texinfo \
    git ca-certificates libgmp-dev libmpfr-dev libmpc-dev \
    && rm -rf /var/lib/apt/lists

WORKDIR /work/rtems-source-builder-6.3/rtems
