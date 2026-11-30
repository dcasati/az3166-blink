FROM python:3.11-slim@sha256:61e01f72680f86a5279ad510818ab7b2ee9f049822589d4e34e33e044360356c

RUN apt-get update && apt-get install -y --no-install-recommends \
    make gcc g++ binutils bison flex gperf gettext libncurses-dev \
    gcc-arm-none-eabi libnewlib-arm-none-eabi git kconfig-frontends-nox genromfs

COPY requirements.txt /tmp/nuttx-requirements.txt
RUN pip install --no-cache-dir \
    --index-url https://packagefeedproxy.microsoft.io/pypi/simple/ \
    -r /tmp/nuttx-requirements.txt

RUN apt-get update && apt-get install -y --no-install-recommends patch

WORKDIR /work/nuttx
