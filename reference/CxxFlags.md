# Compiler and linker flags for packages that compile z5

A package that includes the bundled z5 headers, directly or through
`<Rcppz5/read.hpp>`, compiles z5 itself and needs the codec defines and
libraries Rcppz5 was installed with. Its `src/Makevars` then has

## Usage

``` r
CxxFlags()

LdFlags()
```

## Value

The flags, invisibly; they are also printed, for use in Makevars.

## Details

    CXX_STD = CXX20
    PKG_CPPFLAGS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::CxxFlags()")
    PKG_LIBS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::LdFlags()")

and its `DESCRIPTION` has `LinkingTo: Rcpp, Rcppz5`. A package that only
calls the readers compiled into Rcppz5, through `<Rcppz5.h>`, needs none
of this: `LinkingTo: Rcpp, Rcppz5` and `Imports: Rcppz5` suffice.

## Examples

``` r
CxxFlags()
#> -DWITH_ZLIB -DWITH_BLOSC -DWITH_ZSTD -DWITH_LZ4 -DWITH_BZIP2 -DWITH_XZ
LdFlags()
#> -lz -lblosc -lzstd -llz4 -lxxhash -lbz2 -llzma
```
