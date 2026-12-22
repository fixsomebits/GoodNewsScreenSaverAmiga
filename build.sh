#!/bin/sh
# Cross build with vbcc (http://www.compilers.de/vbcc.html), NDK 3.2 and the AmiSSL 6 SDK
# VBCC, NDK and AMISSL_SDK can be set in the environment.
: ${VBCC:=/opt/vbcc} ${NDK:=/opt/ndk32} ${AMISSL_SDK:=/opt/AmiSSL/Developer}
export VBCC; PATH="$VBCC/bin:$PATH"
mkdir -p build/include/inline bin
# The vbcc header of the AmiSSL 6.2 SDK contains one prototype that no compiler accepts; it is replaced.
sed '/^OPENSSL_STACK \* __OPENSSL_sk_set_cmp_thunks/c\
OPENSSL_STACK * __OPENSSL_sk_set_cmp_thunks(__reg("a6") struct Library * , __reg("a0") OPENSSL_STACK * st , __reg("a1") void * c_thunk ) = "\\tjsr\\t-32004(a6)";' "$AMISSL_SDK/include/inline/amissl_protos.h" > build/include/inline/amissl_protos.h
O=""
for f in main util news parse net font view qrcodegen; do
  vc +aos68k -c99 -cpu=68020 -O=895 -DNDEBUG -D__USE_SYSBASE -Ibuild/include -I"$NDK/Include_H" -I"$NDK/SANA+RoadshowTCP-IP/netinclude" -I"$AMISSL_SDK/include" \
     -dontwarn=51 \
     -c src/$f.c -o build/$f.o || exit 1
  O="$O build/$f.o"
done
vc +aos68k -cpu=68020 -s $O -lamiga -o bin/GoodNews && ls -l bin/GoodNews
