# Using Rcppz5 C++ headers from other packages

Another packages can read and write zarr arrays from their own C++ code
through Rcppz5, in one of three ways:

|  | For | In `DESCRIPTION` | C++20, z5 and codec libraries |
|----|----|----|----|
| The C interface, `<Rcppz5/c_api.h>` | reading and writing regions of arrays from and into your own buffers, streaming | `LinkingTo: Rcppz5` (or a copy of the header), Rcppz5 in `Imports` or `Suggests` | not needed |
| The generated header, `<Rcppz5.h>` | calling [`z5_read()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_read.md), [`z5_info()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_info.md), [`z5_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_attributes.md) and [`z5_codecs()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_codecs.md) from C++ | `Imports: Rcpp, Rcppz5`, `LinkingTo: Rcpp, Rcppz5` | not needed |
| The bundled z5 headers, `<z5/...>` | anything z5 can do | `LinkingTo: Rcpp, Rcppz5`, and Rcppz5’s flags in `src/Makevars` | needed |

To stream 1D arrays from or into your own buffers, as BPCells does, use
the first.

## The C interface: read into your own buffers

`<Rcppz5/c_api.h>` is plain C. It takes no R objects, opens an array
once and reads regions of it repeatedly, converting to the type you ask
for. A package that includes it needs no C++20, no z5 and no codec
libraries, and can list Rcppz5 in `Suggests`: the functions are looked
up at run time.

``` cpp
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
conversions are range-checked (an int64 index that does not fit in
uint32 is an error, not a wrap), anything to float is allowed, and float
to integer is refused. A read of less than one chunk from a 1D array
goes through the last decoded chunk, so reading an array with large
chunks in small pieces does not decode each chunk again for every piece.
The array must not be modified while it is open, and a handle is for one
thread.

## The C interface: write from your own buffers

The same interface writes zarr v2 and v3 arrays, also for a writer that
does not know the length in advance and appends as it goes:

``` cpp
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

Until `finalize()` the array on disk has shape 0, so a write that is
stopped half way leaves an empty array, not a short one that looks
complete; delete it with `api->remove_array()`.
[`append()`](https://rdrr.io/r/base/append.html) converts and checks
like `read()` does (integer to integer in range, anything to float,
float to integer only for whole numbers in range). `write_strings()`,
`read_strings()`, `create_group()`, `set_attributes()` and
`get_attributes()` (JSON text) cover what a matrix on disk keeps besides
its numbers.

## The generated header: call the R functions from C++

`<Rcppz5.h>` gives
[`Rcppz5::z5_read()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_read.md),
[`z5_info()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_info.md),
[`z5_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_attributes.md)
and
[`z5_codecs()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_codecs.md)
in C++. The other package needs no C++20 or codec libraries:

    # DESCRIPTION
    Imports: Rcpp, Rcppz5
    LinkingTo: Rcpp, Rcppz5

``` cpp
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

The functions take the same arguments as in R, so `start` is 1-based
here too. Rcppz5 is loaded on the first call.

## The bundled z5 headers: compile z5 itself

The z5 headers (`<z5/...>`) and `<nlohmann/json.hpp>` come with Rcppz5.
`<Rcppz5/read.hpp>` adds helpers on top of z5 (`open_dataset()`,
`read_array()`, `read_attributes()`, `json_to_r()`), and
`<Rcppz5/write.hpp>` the ones Rcppz5 writes with (creating arrays,
checked conversions, the streaming `AppendWriter`, attributes). The
other package compiles z5, so it needs C++20 and the codec flags Rcppz5
was built with:

    # DESCRIPTION
    Imports: Rcpp
    LinkingTo: Rcpp, Rcppz5

    # src/Makevars
    CXX_STD = CXX20
    PKG_CPPFLAGS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::CxxFlags()")
    PKG_LIBS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::LdFlags()")

``` cpp
#include <Rcppz5/read.hpp>

// [[Rcpp::export]]
SEXP read_block(std::string store, std::string key,
                std::vector<double> offset, std::vector<double> count) {
    auto ds = Rcppz5::open_dataset(store, key);   // std::unique_ptr<z5::Dataset>
    return Rcppz5::read_array(*ds, Rcppz5::Shape(offset.begin(), offset.end()),
                              Rcppz5::Shape(count.begin(), count.end()));   // 0-based
}
```

[`Rcppz5::CxxFlags()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/CxxFlags.md)
and
[`Rcppz5::LdFlags()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/CxxFlags.md)
print the flags the installed Rcppz5 was built with: a `-DWITH_...`
define for each codec it found, and where the codec headers and
libraries are. Both packages then agree on which codecs exist.

## Package Layout

| Path | What |
|----|----|
| `src/z5_read.cpp` | The exported readers (`// [[Rcpp::interfaces(r, cpp)]]`) |
| `inst/include/Rcppz5.h`, `Rcppz5_RcppExports.h` | C++ interface to them, generated by [`Rcpp::compileAttributes()`](https://rdrr.io/pkg/Rcpp/man/compileAttributes.html) |
| `src/z5_write.cpp`, `R/write.R` | The R writers: [`z5_write()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_write.md), [`z5_create_group()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_create_group.md), [`z5_set_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_set_attributes.md), [`z5_drop_consolidated()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_drop_consolidated.md) |
| `inst/include/Rcppz5/read.hpp` | Header-only helpers: z5 datasets to R objects |
| `inst/include/Rcppz5/write.hpp` | Header-only helpers to write: creating arrays, conversions with checks, the streaming `AppendWriter`, attributes |
| `inst/include/Rcppz5/c_api.h` | The plain-C buffer interface, for other packages |
| `inst/include/Rcppz5/buffer.hpp`, `src/z5_buffer.cpp` | Its implementation (reading and writing), and its registration as a C-callable |
| `inst/include/z5/` | The z5 headers, an unmodified copy of upstream z5; [`README.md`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/inst/include/z5/README.md) there says which version and commit |
| `inst/include/nlohmann/json.hpp` | nlohmann/json 3.12.0, which z5 needs |
| `configure`, `src/Makevars.in` | Codec detection; writes `src/Makevars` and `inst/z5-config.dcf` |
| `src/Makevars.win` | The same on Windows, where R does not run `configure`: finds the codecs with `pkg-config` (Rtools) when make runs, and writes `inst/z5-config.dcf` |
