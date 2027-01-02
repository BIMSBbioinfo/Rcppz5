# Additional utilities

This vignette shows:

- calling Rcppz5’s R functions from C++,
- the C++ helpers that Rcppz5 is built on, and
- reading and writing large arrays in pieces with the C interface.

## Call the R functions from C++

`<Rcppz5.h>` serves
[`Rcppz5::z5_read()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_read.md),
[`z5_info()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_info.md),
[`z5_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_attributes.md)
and
[`z5_codecs()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_codecs.md)
in C++. Like the C interface, it does not need C++20 or the codec
libraries:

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

## Rcppz5’s C++ helpers

Rcppz5’s R functions and its C interface are built on a few C++ helpers
around z5, which other packages can use too:

- `<Rcppz5/read.hpp>`
- `<Rcppz5/buffer.hpp>`
- `<Rcppz5/write.hpp>` (includes the other two)

They compile z5 into the package that includes them, so it needs the
setup of
[`vignette("z5_interface")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/z5_interface.md):
C++20 and Rcppz5’s flags in `src/Makevars`.

Everything is in the namespace `Rcppz5`, indices are 0-based, and errors
are C++ exceptions, which Rcpp turns into R errors.

### Read into R objects

``` cpp
#include <Rcppz5/read.hpp>

// [[Rcpp::export]]
SEXP read_block(std::string path, std::string key,
                std::vector<double> offset, std::vector<double> count) {
    auto ds = Rcppz5::open_dataset(path, key);   // std::unique_ptr<z5::Dataset>
    return Rcppz5::read_array(*ds, Rcppz5::Shape(offset.begin(), offset.end()),
                              Rcppz5::Shape(count.begin(), count.end()));
}

// [[Rcpp::export]]
SEXP read_attrs(std::string path, std::string key) {
    return Rcppz5::json_to_r(Rcppz5::read_attributes(path, key));
}
```

The R objects keep zarr’s index order and get the R types of
[`z5_read()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_read.md).

### Read into your own buffer

`ArrayHandle` is what the C interface reads with, so it has the same
conversions and the same chunk cache, as described in [Read in small
pieces](#read-in-small-pieces) below, but in C++ and with exceptions:

``` cpp
#include <Rcppz5/buffer.hpp>

// [[Rcpp::export]]
double stream_sum(std::string path, std::string key, double piece) {
    Rcppz5::ArrayHandle a(path, key);
    const uint64_t n = a.shape()[0], p = piece;
    std::vector<double> buf(p);
    double sum = 0;
    for (uint64_t i = 0; i < n; i += p) {
        const uint64_t k = std::min(p, n - i);
        a.read(Rcppz5::Shape{i}, Rcppz5::Shape{k}, RCPPZ5_FLOAT64, buf.data());
        for (uint64_t j = 0; j < k; ++j) sum += buf[j];
    }
    return sum;
}
```

### Write

``` cpp
#include <Rcppz5/write.hpp>

// [[Rcpp::export]]
void write_example(std::string path, Rcpp::List attributes) {
    Rcppz5::WriteOptions opt;          // zarr v2 with zlib by default
    opt.zarr_format = 3;
    opt.codec = "zstd";

    // an array of known shape, written by region: rows 2-3 of a 4 x 5 array
    auto ds = Rcppz5::create_dataset(path, "m", "float32", {4, 5}, {2, 5}, opt);
    std::vector<double> block(10, 1.5);                       // 2 x 5, row-major
    Rcppz5::write_region(*ds, {2, 0}, {2, 5}, {5, 1}, RCPPZ5_FLOAT64, block.data());

    // a 1D array whose length is not known in advance
    auto w = Rcppz5::create_append_writer(path, "v", RCPPZ5_INT32, 0, opt);
    for (int piece = 0; piece < 3; ++piece) {
        std::vector<int> values(1000, piece);
        w->append(RCPPZ5_INT32, values.data(), values.size());
    }
    w->finalize();

    Rcppz5::write_strings(path, "names", {"a", "b", "c"}, 0, opt);
    Rcppz5::write_attributes(path, "m", Rcppz5::r_to_json(attributes));
}
```

Values are converted to the stored type with checks, as
[`z5_write()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_write.md)
does: integer to integer must fit, float to integer only for whole
numbers, and nothing is truncated or wrapped. `WriteOptions` also sets
the codec level, the blosc compressor and shuffle, the fill value and,
for zarr v3, the dimension names.

The append writer is the one behind the writer of the C interface, so
its array has shape 0 until `finalize()`, as described in [Write arrays
whose length is not known in
advance](#write-arrays-whose-length-is-not-known-in-advance) below.

### Buffers that are not row-major

`write_region()` takes the stride of each dimension of your buffer, in
elements, so the buffer can have any layout: `{5, 1}` above is row-major
for a 2 x 5 block. z5’s own `ArrayView` takes strides the same way, and
`cOrderStrides(shape)` gives row-major ones. An R matrix `x` is
column-major:

``` cpp
const std::size_t nrow = x.nrow(), ncol = x.ncol();
Rcppz5::write_region(*ds, {0, 0}, {nrow, ncol}, {1, nrow}, RCPPZ5_FLOAT64, REAL(x));
z5::multiarray::ConstArrayView<double> in(REAL(x), {nrow, ncol}, {1, nrow});   // with z5
```

`ArrayHandle` and the C interface read into row-major buffers only.

### API

| Header | Helper | Description |
|----|----|----|
| `read.hpp` | `open_dataset(path, key)` | Opens an array, read-only |
|  | `read_array(ds, offset, count, n_threads)` | Reads a region into an R vector or array, like [`z5_read()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_read.md) |
|  | `dataset_info(ds)` | Shape, chunks, type and codec as an R list, like [`z5_info()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_info.md) |
|  | `read_attributes(path, key)`, `json_to_r(j)` | Attributes as `nlohmann::json`; JSON to R |
| `buffer.hpp` | `ArrayHandle(path, key)` | An opened array that reads regions into your buffer, in the type you ask for |
|  | `read_strings(path, key)` | A 1D string array as `std::vector<std::string>` |
| `write.hpp` | `create_group(path, key, zarr_format)` | A group, and the groups on the way |
|  | `create_dataset(path, key, dtype, shape, chunks, options)` | A new array, opened for writing |
|  | `write_region(ds, offset, count, strides, in_type, in)` | Writes a block from your buffer |
|  | `create_append_writer(path, key, dtype, chunk, options)` | A 1D array written in pieces, its length not known in advance |
|  | `write_strings(path, key, values)` | A 1D string array |
|  | `write_attributes(path, key, j)`, `r_to_json(x)` | Adds attributes; R to JSON |
|  | `remove_consolidated_metadata(path, key)`, `remove_array(path, key)` | Like [`z5_drop_consolidated()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_drop_consolidated.md); removes an array |

## Read and write in pieces with the C interface

The snippets use `api`, `err` and `opt` from
[`vignette("c_interface")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/c_interface.md).

### Read in small pieces

A streaming reader, such as a matrix that is read row by row, asks for
much less than a chunk at a time. With the C interface, a read of less
than one chunk from a 1D array goes through the last chunk the handle
decoded, so a loop over small pieces decodes each chunk once instead of
once per piece:

``` cpp
Rcppz5_array *a = api->open("example.zarr", "counts", err, sizeof err);
uint64_t n;
api->shape(a, &n, 1);
std::vector<uint32_t> buf(16384);
for (uint64_t i = 0; i < n; i += buf.size()) {
    uint64_t k = std::min<uint64_t>(buf.size(), n - i);
    api->read(a, &i, &k, RCPPZ5_UINT32, buf.data(), err, sizeof err);
    // use buf[0, k)
}
api->close(a);
```

The handle keeps chunks of up to 256 MB this way. It is for one thread:
open one per thread to read in parallel.

### Write arrays whose length is not known in advance

The writer of the C interface takes the values in pieces of any length,
as they are produced, and cuts them into chunks:

``` cpp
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

A failed [`append()`](https://rdrr.io/r/base/append.html) leaves the
writer usable with the pieces before it, and `writer_size()` says how
many elements it has taken.
