# The compilers for win98-drivers, win98-apps and win98-setup, in exact versions,
# so that every computer builds the same files. Same parts and order as
# Homebrew's mingw-w64 14.0.0_3, only for i686 and only C and C++.
FROM ubuntu:26.04@sha256:a8417def3fc37c2d8cf513fe69ef871d415a45a27847779fae461c5047710edd AS build
RUN apt-get update -q && apt-get install -y -q --no-install-recommends \
    build-essential ca-certificates curl xz-utils bzip2 texinfo pkgconf file \
    libgmp-dev libmpfr-dev libmpc-dev libisl-dev zlib1g-dev libzstd-dev
WORKDIR /src
RUN set -e; get() { curl -fsSL --retry 4 -o "$1" "$2"; echo "$3  $1" | sha256sum -c -; tar xf "$1"; rm "$1"; }; \
    get binutils.tar.bz2 https://ftp.gnu.org/gnu/binutils/binutils-2.47.tar.bz2 3068128c75cda9f898ccb4211d360246e8e195ffcc9dfb655b23ae23a54800e8; \
    get gcc.tar.xz https://ftp.gnu.org/gnu/gcc/gcc-16.2.0/gcc-16.2.0.tar.xz e6738e29597f733270731aa90600f37ffdc045079dfc27ec7e8192cc81085c3e; \
    get mingw.tar.bz2 https://downloads.sourceforge.net/project/mingw-w64/mingw-w64/mingw-w64-release/mingw-w64-v14.0.0.tar.bz2 6eaf921d9eb987d3820b364ea9775bc19b965ec81490b6fdd716526c28e1995c
ENV T=i686-w64-mingw32 P=/opt/mingw PATH=/opt/mingw/bin:/usr/sbin:/usr/bin:/sbin:/bin
ARG JOBS=8
RUN mkdir b-binutils && cd b-binutils && ../binutils-2.47/configure --target=$T --with-sysroot=$P --prefix=$P \
      --enable-targets=$T --disable-multilib --disable-nls --with-system-zlib --with-zstd >/dev/null \
 && make -j$JOBS >/dev/null && make install >/dev/null
RUN mkdir b-headers && cd b-headers && ../mingw-w64-v14.0.0/mingw-w64-headers/configure --host=$T --prefix=$P/$T >/dev/null \
 && make install >/dev/null && ln -s $P/$T $P/mingw
RUN mkdir b-gcc && cd b-gcc && ../gcc-16.2.0/configure --target=$T --with-sysroot=$P --prefix=$P --enable-languages=c,c++ \
      --with-ld=$P/bin/$T-ld --with-as=$P/bin/$T-as --with-system-zlib --with-zstd \
      --disable-multilib --disable-nls --enable-threads=posix >/dev/null \
 && make -j$JOBS all-gcc >/dev/null && make install-gcc >/dev/null
RUN mkdir b-crt && cd b-crt && ../mingw-w64-v14.0.0/mingw-w64-crt/configure CC=$T-gcc CXX=$T-g++ CPP=$T-cpp --host=$T \
      --with-sysroot=$P/$T --prefix=$P/$T --enable-lib32 --disable-lib64 >/dev/null \
 && make -j$JOBS >/dev/null && make install >/dev/null
RUN mkdir b-pthreads && cd b-pthreads && ../mingw-w64-v14.0.0/mingw-w64-libraries/winpthreads/configure CC=$T-gcc CXX=$T-g++ CPP=$T-cpp \
      --host=$T --with-sysroot=$P/$T --prefix=$P/$T >/dev/null && make -j$JOBS >/dev/null && make install >/dev/null
RUN cd b-gcc && make -j$JOBS >/dev/null && make install-strip >/dev/null && rm -rf $P/share

FROM ubuntu:26.04@sha256:a8417def3fc37c2d8cf513fe69ef871d415a45a27847779fae461c5047710edd
RUN apt-get update -q && apt-get install -y -q --no-install-recommends \
    clang libclang-rt-dev libc6-dev git ca-certificates python3 perl openssl zip libgmp10 libmpfr6 libmpc3 libisl23 libzstd1 zlib1g \
 && rm -rf /var/lib/apt/lists/*
COPY --from=build /opt/mingw /opt/mingw
ENV PATH=/opt/mingw/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
# the source is mounted from outside and belongs to another user
RUN git config --system --add safe.directory '*'
