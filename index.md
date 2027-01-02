# Rcppz5

Rcppz5 is an R wrapper for the ‘z5’ C++ library
(<https://github.com/constantinpape/z5>) that

- reads zarr (v2 and v3) and n5 arrays and attributes,
- writes zarr (v2 and v3) arrays, groups and attributes, and
- provides a C interface and serves the z5 headers for the C/C++ code of
  other R packages.

## Install

You can install **Rcppz5** from R-universe:

``` r

install.packages("Rcppz5", repos = c("https://bimsbbioinfo.r-universe.dev",
                                     "https://cloud.r-project.org"))
```

Building from source needs a C++20 compiler and zlib. blosc, zstd, lz4,
bzip2 and xz are compiled in when they are found (through `pkg-config`):

- macOS: `brew install pkgconf c-blosc zstd lz4 xz` (bzip2 comes with
  macOS)
- Windows: blosc, zstd, lz4 and xz is provided by Rtools.
- Debian/Ubuntu:
  `sudo apt install libblosc-dev libzstd-dev liblz4-dev libbz2-dev liblzma-dev`

You can also set `RCPPZ5_CODECS="blosc zstd"` to pick the optional
codecs, or `RCPPZ5_CODECS=none` for zlib only. Chunks that use a codec
that was not compiled in cannot be read;
[`z5_codecs()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_codecs.md)
lists them.

## Usage in R

Rcppz5 has its own interface to read (Zarr and n5) and write (Zarr only)
arrays, groups and attributes from R.

``` r

library(Rcppz5)
z5_write(matrix(rnorm(20), 4), "out.zarr", "x")
z5_read("out.zarr", "x")
```

See [Getting
started](http://bioinformatics.mdc-berlin.de/Rcppz5/vignettes/Rcppz5.Rmd)
for more information.

## Usage in C and Rcpp

Rcppz5 also provides a C interface and serves the z5 headers for the
C/C++ code of other R packages.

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

See the vignettes

- [Using the Rcppz5 C API in other R
  packages](http://bioinformatics.mdc-berlin.de/Rcppz5/vignettes/c_interface.Rmd)
  for more about the C interface,
- [Using z5 in other R
  packages](http://bioinformatics.mdc-berlin.de/Rcppz5/vignettes/z5_interface.Rmd)
  for compiling z5 in your package, and
- [Additional
  utilities](http://bioinformatics.mdc-berlin.de/Rcppz5/vignettes/additional_utilities.Rmd)
  for the generated C++ header `<Rcppz5.h>`, Rcppz5’s C++ helpers and
  reading and writing in pieces.

## Updating z5

The z5 C++ headers are copied from
<https://github.com/constantinpape/z5>, not referenced, so that a source
tarball builds on its own and other packages find them through
`LinkingTo`. After changing z5, copy them again and reinstall. The copy
drops the local changes to the headers listed in
`inst/include/README.md`, so apply them again afterwards:

``` sh
tools/sync-z5.sh            # or: tools/sync-z5.sh /path/to/z5
R CMD INSTALL .
```

## Future work

Rcppz5 works on the local file system: there is no S3 or GCS. Zarr is
written in version 2 and 3, with numeric, raw and string arrays and
without sharding, and n5 can be read but not written.
