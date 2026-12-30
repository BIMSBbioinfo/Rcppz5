# The C interface

`<Rcppz5/c_api.h>` lets other packages read and write zarr arrays from
their own C or C++ code with the z5 that is compiled into Rcppz5. It is
plain C and takes no R objects, so a package that includes it needs no
C++20, no z5 and no codec libraries. This vignette writes and reads a
small store, as
[`vignette("Rcppz5")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/Rcppz5.md)
does from R. The snippets are parts of one C++ function.

    # DESCRIPTION
    LinkingTo: Rcppz5      # or a copy of the header in your package
    Suggests: Rcppz5       # or Imports

## Load the interface

The functions are looked up at run time, so Rcppz5 has to be loaded
first, e.g. with
[`requireNamespace("Rcppz5")`](http://bioinformatics.mdc-berlin.de/Rcppz5/)
in R. `Rcppz5_load_api()` returns them as a table, or `NULL` if the
installed Rcppz5 is older than the header.

``` cpp
#include <Rcppz5/c_api.h>

const Rcppz5_api *api = Rcppz5_load_api();
char err[256];
```

A function that can fail returns 0 on success and non-zero on failure,
with the message in `err`. The checks are left out below.

## Write an array

The C interface writes 1D arrays: create a writer, append values and
finalize. The store and the groups on the way to the array are created.

``` cpp
const char *store = "example.zarr";
double counts[5] = {5, 70, 900, 3, 41};

Rcppz5_writer *w = api->create_writer(store, "counts", RCPPZ5_UINT16, 0, NULL, err, sizeof err);
api->append(w, RCPPZ5_FLOAT64, counts, 5, err, sizeof err);
api->finalize(w, err, sizeof err);          // writes the last chunk and the shape
api->close_writer(w);
```

The values are converted to the stored type, here `uint16`, and nothing
is truncated or wrapped: integer to integer must fit, and float to
integer only works for whole numbers. A chunk size of 0 is the default,
2^18 elements. Arrays with more dimensions are written from R, or with
[`vignette("z5_interface")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/z5_interface.md).

## Read an array

``` cpp
Rcppz5_array *a = api->open(store, "counts", err, sizeof err);
uint64_t shape[1];
size_t ndim = api->shape(a, shape, 1);      // 1, and shape[0] is 5
Rcppz5_type type = api->dtype(a);           // RCPPZ5_UINT16

uint64_t offset = 1, count = 3;
int32_t block[3];
api->read(a, &offset, &count, RCPPZ5_INT32, block, err, sizeof err);   // 70, 900, 3
api->close(a);
```

`offset` and `count` have one entry per dimension and are 0-based, and
the output is row-major: element (i, j) of a 2D block is
`out[i * count[1] + j]`. The values are converted to the type you ask
for: integer to integer is range-checked, anything to float is allowed,
and float to integer is refused. Any zarr v2, v3 or n5 array can be
read, whoever wrote it, but not while it is being modified.

## Groups and attributes

Attributes are JSON text. `set_attributes()` adds to the ones that are
there, and `get_attributes()` reports the length of the text when it
gets no buffer, so a second call can pass one that fits.

``` cpp
api->create_group(store, "images", 2, err, sizeof err);
api->set_attributes(store, "images", "{\"units\": \"um\", \"scale\": [1, 0.5]}",
                    err, sizeof err);

size_t needed;
api->get_attributes(store, "images", NULL, 0, &needed, err, sizeof err);
std::vector<char> json(needed + 1);
api->get_attributes(store, "images", json.data(), json.size(), &needed, err, sizeof err);
```

## Strings

`write_strings()` writes a 1D array of UTF-8 strings in one go.
`read_strings()` reads them back one after the other, each followed by a
NUL, and reports their number and size in the same way as
`get_attributes()`.

``` cpp
const char *names[3] = {"alpha", "bêta", "日本語"};
api->write_strings(store, "names", names, 3, 0, NULL, err, sizeof err);

size_t bytes;
uint64_t n;
api->read_strings(store, "names", NULL, 0, &bytes, &n, err, sizeof err);
std::vector<char> text(bytes);
api->read_strings(store, "names", text.data(), text.size(), &bytes, &n, err, sizeof err);
```

## Zarr version, codecs and overwriting

`Rcppz5_write_options` chooses how a new array is stored. A zeroed
struct, with its `size` set, has the defaults: zarr v2, and zlib for v2
or gzip for v3.

``` cpp
Rcppz5_write_options opt = {};
opt.size = sizeof opt;
opt.zarr_format = 3;
opt.codec = "zstd";                         // only if Rcppz5 has it: z5_codecs() in R
opt.level = 3;
opt.overwrite = 1;                          // replace an array that is there

w = api->create_writer("example3.zarr", "signal", RCPPZ5_FLOAT32, 0, &opt, err, sizeof err);
```

A store holds one zarr version, so give the same `zarr_format` for
everything written to it. `remove_array()` deletes an array. Reading in
small pieces and writing arrays whose length is not known in advance are
in
[`vignette("additional_utilities")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/additional_utilities.md).

## Call the R functions from C++

`<Rcppz5.h>` gives
[`Rcppz5::z5_read()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_read.md),
[`z5_info()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_info.md),
[`z5_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_attributes.md)
and
[`z5_codecs()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_codecs.md)
in C++. It needs no C++20 or codec libraries either:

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
