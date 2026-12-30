# Rcppz5

Rcppz5 is an R wrapper for the ‘z5’ C++ library
(<https://github.com/constantinpape/z5>) that reads zarr (v2 and v3) and
n5 arrays and attributes, and writes zarr (v2 and v3) arrays, groups and
attributes. It also provides a C interface and the z5 headers for C/C++
code of other R packages depending on Rcppz5 (`LinkingTo: Rcppz5`).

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

## Usage in R

``` r

library(Rcppz5)
z5_write(matrix(rnorm(20), 4), "out.zarr", "x")
z5_read("out.zarr", "x")
```

See [Getting
started](http://bioinformatics.mdc-berlin.de/Rcppz5/vignettes/Rcppz5.Rmd)
vignette for more about reading and writing arrays, groups and
attributes from R.

## Usage in C (Rcpp)

``` cpp
#include <Rcppz5/c_api.h>

const Rcppz5_api *api = Rcppz5_load_api();   // after requireNamespace("Rcppz5") in R
char err[256];                               // calls return non-zero on error, message in err

// write
double x[5] = {1, 2, 3, 4, 5};
Rcppz5_writer *w = api->create_writer("out.zarr", "y", RCPPZ5_FLOAT64, 0, NULL, err, sizeof err);
api->append(w, RCPPZ5_FLOAT64, x, 5, err, sizeof err);
api->finalize(w, err, sizeof err);
api->close_writer(w);

// read
double y[5];
uint64_t offset = 0, count = 5;
Rcppz5_array *a = api->open("out.zarr", "y", err, sizeof err);
api->read(a, &offset, &count, RCPPZ5_FLOAT64, y, err, sizeof err);
api->close(a);
```

See the vignettes [The C
interface](http://bioinformatics.mdc-berlin.de/Rcppz5/vignettes/c_interface.Rmd)
for more about this interface and the generated C++ header, [Using the
z5
headers](http://bioinformatics.mdc-berlin.de/Rcppz5/vignettes/z5_interface.Rmd)
for compiling z5 in your package, and [Additional
utilities](http://bioinformatics.mdc-berlin.de/Rcppz5/vignettes/additional_utilities.Rmd)
for Rcppz5’s C++ helpers.

## Updating z5

The z5 C++ headers are copied, not referenced, so that a source tarball
builds on its own and other packages find them through `LinkingTo`.
After changing z5, copy them again and reinstall:

``` sh
tools/sync-z5.sh            # or: tools/sync-z5.sh /path/to/z5
R CMD INSTALL .
```
