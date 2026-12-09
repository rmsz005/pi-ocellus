#!/bin/sh
# Copies the headers and libraries ocellus links against from the Pi into the
# ocellus-sysroot Docker volume. Re-run after upgrading libcamera/libjpeg on the Pi.
#
# usr/lib/linux holds the kernel headers that usr/include/<triplet>/asm links to.
# Uncompressed on purpose: gzip would pin the Zero's single core, and the
# Wi-Fi link, not the byte count, is what limits the copy.
set -eu
PI="${PI:-root@pi}"
docker volume create ocellus-sysroot >/dev/null
ssh "$PI" 'cd / && L=usr/lib/arm-linux-gnueabihf && tar cf - \
    usr/include usr/lib/gcc/arm-linux-gnueabihf usr/lib/linux usr/lib/ld-linux* \
    $L/libcamera* $L/libjpeg* $L/libc.* $L/libc_nonshared.a $L/libm.* $L/libm-* $L/libmvec* \
    $L/libstdc++* $L/libgcc_s* $L/ld-linux* $L/libpthread* $L/libdl* $L/librt* $L/libatomic* \
    $L/crt1.o $L/crti.o $L/crtn.o $L/Scrt1.o $L/pkgconfig/libcamera*.pc $L/pkgconfig/libjpeg.pc \
    2>/dev/null' |
  docker run --rm -i -v ocellus-sysroot:/sysroot debian:trixie-slim sh -c '
    rm -rf /sysroot/* && tar xf - -C /sysroot &&
    ln -sfn usr/lib /sysroot/lib &&   # merged /usr, as on the Pi
    du -sh /sysroot'
