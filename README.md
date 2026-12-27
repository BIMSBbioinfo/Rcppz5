# Rcppz5

Read zarr (v2, v3) and n5 arrays, and write zarr (v2, v3) arrays, in R with
the header-only [z5](https://github.com/constantinpape/z5) C++ library, and
use z5 from other packages' C++ code.

## Install

```sh
R CMD INSTALL Rcppz5
```

Needs a C++20 compiler and zlib. `configure` adds blosc, zstd, lz4, bzip2
and xz when it finds them (via `pkg-config`); on macOS,
`brew install c-blosc zstd lz4 xz`. Set `RCPPZ5_CODECS="blosc zstd"` to pick
the optional codecs, or `RCPPZ5_CODECS=none` for zlib only. Chunks that use
a codec that was not compiled in cannot be read; `z5_codecs()` lists them.

## Use from R

```r
library(Rcppz5)
z5_info("sample.zarr", "images/raw/0")            # dtype, shape, chunks, codec
img <- z5_read("sample.zarr", "images/raw/0")     # whole array
blk <- z5_read("sample.zarr", "images/raw/0",     # a block, 1-based
               start = c(1, 1001, 1001), count = c(3, 512, 512))
z5_attributes("sample.zarr", "images/raw")        # .zattrs / zarr.json attributes
```

Arrays keep zarr's index order: `img[c, y, x]` in R is `img[c - 1, y - 1, x - 1]`
in Python. See `?z5_read` for how data types map to R.

## Write from R

```r
z5_create_group("out.zarr", "images", zarr_format = 3)        # also makes the store
z5_write(img, "out.zarr", "images/raw", zarr_format = 3,      # a numeric, raw or character array
         chunks = c(1, 256, 256), codec = "zstd", level = 3,
         dimension_names = c("c", "y", "x"))                  # zarr v3 only
z5_write(as.numeric(1:10), "out.zarr", "counts", zarr_format = 3,
         dtype = "uint16", overwrite = TRUE)
z5_set_attributes("out.zarr", "images", list(`encoding-type` = "image", scale = c(1, 0.5)))
```

`z5_drop_consolidated()` removes the consolidated metadata of a group (`.zmetadata`,
or the `consolidated_metadata` entry of a v3 `zarr.json`). AnnData and SpatialData write it
as a copy of everything below the group, so a reader that trusts it does not see a node added
afterwards; drop it after adding to such a store.

`z5_write()` writes into a store on the local file system, in zarr v2
(the default) or v3; a store holds one version, so use the same
`zarr_format` for every call on it. Nothing is truncated or wrapped: a value that does not fit
the stored `dtype` (a fraction going to an integer type, 70000 going to
uint16) is an error, and so is an `NA` that the type cannot hold (an integer
`NA` is stored as the smallest int32). Everything is checked before anything
is created, so a failed call leaves no array behind, and with
`overwrite = TRUE` the old array is kept until the new one is checked. Chunks
default to about 2^18 elements. `?z5_write` has the codecs: the zlib, gzip,
blosc, zstd and bzip2 ones are readable by zarr-python in both formats, and
what depends on the zarr version (v2 `"gzip"` is stored as zlib; v2 `"lz4"`
and `"xz"` are refused, use blosc with `blosc_cname = "lz4"`).

## Use from another package's C++

There are three ways. To stream 1D arrays from or into your own buffers, as
BPCells does, use the first.

**Read into your own buffers with the C interface** (`<Rcppz5/c_api.h>`). It
is plain C, takes no R objects, opens an array once and reads regions of it
repeatedly, converting to the type you ask for. A package that includes it
needs no C++20, no z5 and no codec libraries, and can list Rcppz5 in
`Suggests`: the functions are looked up at run time. Copy the header into your
package, or use `LinkingTo: Rcppz5`.

```cpp
#include <Rcppz5/c_api.h>

// R side, before this runs: requireNamespace("Rcppz5")
const Rcppz5_api *api = Rcppz5_load_api();          // NULL if Rcppz5 is older than the header
char err[256];
Rcppz5_array *a = api->open("sample.zarr", "X/data", err, sizeof err);
uint64_t offset = 0, count = 16384;
std::vector<float> buf(count);
if (api->read(a, &offset, &count, RCPPZ5_FLOAT32, buf.data(), err, sizeof err)) {
    // err holds the message
}
api->close(a);
```

Offsets are 0-based and the output is row-major. Integer to integer
conversions are range-checked (an int64 index that does not fit in uint32 is
an error, not a wrap), anything to float is allowed, float to integer is
refused. A read of less than one chunk from a 1D array goes through the last
decoded chunk, so reading a large-chunked array in small pieces does not
decode each chunk again for every piece (about 50x faster than without, for
16384-element reads of 1M-element chunks). The array must not be modified
while it is open, and a handle is for one thread.

**Write into the same interface.** It also writes zarr v2 and v3 arrays from
your buffers, for a writer that does not know the length in advance and
appends as it goes:

```cpp
Rcppz5_write_options opt = {};                      // zero is the default of every field
opt.size = sizeof opt;
opt.zarr_format = 3;
opt.codec = "zstd";
Rcppz5_writer *w = api->create_writer("out.zarr", "X/data", RCPPZ5_FLOAT32,
                                      262144, &opt, err, sizeof err);   // chunk of 2^18 elements
for (const std::vector<double> &piece : pieces)     // whatever is produced, any length
    api->append(w, RCPPZ5_FLOAT64, piece.data(), piece.size(), err, sizeof err);
api->finalize(w, err, sizeof err);                  // writes the last chunk and the shape
api->close_writer(w);
```

Until `finalize()` the array on disk has shape 0, so a write that is stopped
half way leaves an empty array, not a short one that looks complete. Delete it
with `api->remove_array()`. `append()` converts and checks like `read()` does
(integer to integer in range, anything to float, float to integer only for
whole numbers in range). `write_strings()`, `read_strings()`,
`create_group()`, `set_attributes()` and `get_attributes()` (JSON text) cover
what a matrix on disk keeps besides its numbers.

**Call Rcppz5's R-level readers from C++** (`z5_read`, `z5_info`, `z5_attributes`,
`z5_codecs`). The other package needs no C++20 or codec libraries:

```
# DESCRIPTION
Imports: Rcpp, Rcppz5
LinkingTo: Rcpp, Rcppz5
```

```cpp
#include <Rcppz5.h>

// [[Rcpp::export]]
double first_channel_mean(std::string store, std::string key) {
    Rcpp::List info = Rcppz5::z5_info(store, key);
    Rcpp::NumericVector shape = info["shape"];
    Rcpp::NumericVector start = {1, 1, 1}, count = {1, shape[1], shape[2]};
    Rcpp::NumericVector x = Rcppz5::z5_read(store, key, start, count);
    return Rcpp::mean(x);
}
```

The functions take the same arguments as in R, so `start` is 1-based here
too. Rcppz5 is loaded on the first call.

**Compile z5 itself** through the bundled headers (`<z5/...>`,
`<nlohmann/json.hpp>`), for example to read into your own buffers.
`<Rcppz5/read.hpp>` adds helpers on top of z5 (`open_dataset`,
`read_array`, `read_attributes`, `json_to_r`). The other package then needs
Rcppz5's codec flags:

```
# DESCRIPTION
Imports: Rcpp
LinkingTo: Rcpp, Rcppz5

# src/Makevars
CXX_STD = CXX20
PKG_CPPFLAGS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::CxxFlags()")
PKG_LIBS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::LdFlags()")
```

```cpp
#include <Rcppz5/read.hpp>

// [[Rcpp::export]]
SEXP read_block(std::string store, std::string key,
                std::vector<double> offset, std::vector<double> count) {
    auto ds = Rcppz5::open_dataset(store, key);   // std::unique_ptr<z5::Dataset>
    return Rcppz5::read_array(*ds, Rcppz5::Shape(offset.begin(), offset.end()),
                              Rcppz5::Shape(count.begin(), count.end()));   // 0-based
}
```

## Layout

| Path | What |
| --- | --- |
| `src/z5_read.cpp` | The exported readers (`// [[Rcpp::interfaces(r, cpp)]]`) |
| `inst/include/Rcppz5.h`, `Rcppz5_RcppExports.h` | C++ interface to them, generated by `Rcpp::compileAttributes()` |
| `src/z5_write.cpp`, `R/write.R` | The R writers: `z5_write()`, `z5_create_group()`, `z5_set_attributes()`, `z5_drop_consolidated()` |
| `inst/include/Rcppz5/read.hpp` | Header-only helpers: z5 datasets to R objects |
| `inst/include/Rcppz5/write.hpp` | Header-only helpers to write: creating arrays, conversions with checks, the streaming `AppendWriter`, attributes |
| `inst/include/Rcppz5/c_api.h` | The plain-C buffer interface, for other packages |
| `inst/include/Rcppz5/buffer.hpp`, `src/z5_buffer.cpp` | Its implementation (reading and writing), and its registration as a C-callable |
| `inst/include/z5/` | The z5 headers, an unmodified copy of upstream z5; [`README.md`](inst/include/z5/README.md) there says which version and commit |
| `inst/include/nlohmann/json.hpp` | nlohmann/json 3.12.0, which z5 needs |
| `configure`, `src/Makevars.in` | Codec detection; writes `src/Makevars` and `inst/z5-config.dcf` |
| `src/Makevars.win` | The same on Windows, where R does not run `configure`: finds the codecs with `pkg-config` (Rtools) when make runs, and writes `inst/z5-config.dcf` |

## Updating z5

The z5 headers are copied, not referenced, so that a source tarball builds
on its own and other packages find them through `LinkingTo`. After changing
z5, copy them again and reinstall:

```sh
tools/sync-z5.sh            # or: tools/sync-z5.sh /path/to/z5
R CMD INSTALL .
```

After changing the exported functions in `src/`, run
`Rcpp::compileAttributes()` and `roxygen2::roxygenise()`.

Reading is from the local file system, zarr v2, v3 and n5. Writing is to the
local file system and to zarr v2 and v3 only, numeric, raw and string arrays,
without sharding: no n5 writing, no S3 or GCS.

## Tests

```sh
R CMD INSTALL . && Rscript -e 'testthat::test_local()'
```

The tests check the bytes that are written (layout, chunk order, codecs)
without other software.
