# Rcppz5

Read zarr (v2, v3) and n5 arrays, and write zarr (v2, v3) arrays, in R
with the header-only [z5](https://github.com/constantinpape/z5) C++
library, and use z5 from other packages’ C++ code.

## Install

``` r

install.packages("Rcppz5", repos = c("https://bimsbbioinfo.r-universe.dev",
                                     "https://cloud.r-project.org"))
```

Building from source needs a C++20 compiler and zlib. `configure` adds
blosc, zstd, lz4, bzip2 and xz when it finds them (via `pkg-config`); on
macOS, `brew install c-blosc zstd lz4 xz`. Set
`RCPPZ5_CODECS="blosc zstd"` to pick the optional codecs, or
`RCPPZ5_CODECS=none` for zlib only. Chunks that use a codec that was not
compiled in cannot be read;
[`z5_codecs()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_codecs.md)
lists them.

## Use

``` r

library(Rcppz5)
z5_write(matrix(rnorm(20), 4), "out.zarr", "x")
z5_read("out.zarr", "x")
```

- [Getting
  started](http://bioinformatics.mdc-berlin.de/Rcppz5/vignettes/Rcppz5.Rmd)
  ([`vignette("Rcppz5")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/Rcppz5.md)):
  reading and writing arrays, groups and attributes from R.
- [Using Rcppz5 from other
  packages](http://bioinformatics.mdc-berlin.de/Rcppz5/vignettes/using-from-other-packages.Rmd)
  ([`vignette("using-from-other-packages")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/using-from-other-packages.md)):
  the C interface, the generated C++ header and the bundled z5 headers.

## Updating z5

The z5 C++ headers are copied, not referenced, so that a source tarball
builds on its own and other packages find them through `LinkingTo`.
After changing z5, copy them again and reinstall:

``` sh
tools/sync-z5.sh            # or: tools/sync-z5.sh /path/to/z5
R CMD INSTALL .
```

After changing the exported functions in `src/`, run
[`Rcpp::compileAttributes()`](https://rdrr.io/pkg/Rcpp/man/compileAttributes.html)
and `roxygen2::roxygenise()`.
