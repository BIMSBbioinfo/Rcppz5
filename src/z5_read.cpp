// The readers exported to R and, through the generated inst/include/Rcppz5.h,
// to other packages' C++ code.

// [[Rcpp::interfaces(r, cpp)]]

#include <cmath>

#include <Rcppz5/read.hpp>

namespace {

    // a 1-based R index vector to a z5 shape, with one entry per dimension
    Rcppz5::Shape as_shape(const Rcpp::NumericVector & x, const std::size_t ndim,
                           const char * what, const double min) {
        if(static_cast<std::size_t>(x.size()) != ndim) {
            Rcpp::stop("'%s' has %d entries for an array with %d dimensions",
                       what, static_cast<int>(x.size()), static_cast<int>(ndim));
        }
        Rcppz5::Shape out(ndim);
        for(std::size_t d = 0; d < ndim; ++d) {
            const double v = x[d];
            if(std::isnan(v) || v < min || v != std::floor(v) || v > 9007199254740992.0) {
                Rcpp::stop("'%s' must hold whole numbers >= %d", what, static_cast<int>(min));
            }
            out[d] = static_cast<std::size_t>(v);
        }
        return out;
    }

}

//' Describe a zarr or n5 array
//'
//' @param path Path of a zarr (v2 or v3) or n5 store, or of an array.
//' @param key Path of the array inside the store, e.g. `"images/raw/0"`;
//'   `""` when `path` is the array itself.
//' @return A list with `path`, `format` (`"zarr"` or `"n5"`), `zarr_format`,
//'   `dtype`, `shape`, `chunks`, `shards` (`NULL` unless sharded),
//'   `compressor` and `dimension_names` (`NULL` if the array has none).
//' @examples
//' store <- tempfile(fileext = ".zarr")
//' z5_write(matrix(1:6, 2), store, "x")
//' z5_info(store, "x")
//' @export
// [[Rcpp::export]]
Rcpp::List z5_info(std::string path, std::string key = "") {
    const auto ds = Rcppz5::open_dataset(path, key);
    return Rcppz5::dataset_info(*ds);
}

//' Read a zarr or n5 array
//'
//' Reads the whole array or a block of it. The result keeps zarr's index
//' order: `x[i, j, k]` is element `(i - 1, j - 1, k - 1)` of the array, as
//' indexed in Python.
//'
//' Data types map to R as follows: int8, int16, int32, uint8 and uint16 to
//' integer; uint32, int64, uint64, float32 and float64 to double (64-bit
//' integers beyond 2^53 lose precision); complex to complex; strings to
//' character; variable-length bytes to a list of raw vectors. Missing chunks
//' read as the fill value.
//'
//' @inheritParams z5_info
//' @param start 1-based index of the first element to read in each
//'   dimension; `NULL` for the beginning.
//' @param count Number of elements to read in each dimension; `NULL` for
//'   everything from `start` to the end.
//' @param n_threads Number of threads to read chunks with.
//' @return A vector for arrays with 0 or 1 dimensions, otherwise an array
//'   with `dim` equal to `count`.
//' @examples
//' store <- tempfile(fileext = ".zarr")
//' z5_write(matrix(1:6, 2), store, "x")
//' z5_read(store, "x")
//' z5_read(store, "x", start = c(1, 2), count = c(2, 2))
//' @export
// [[Rcpp::export]]
SEXP z5_read(std::string path, std::string key = "",
             Rcpp::Nullable<Rcpp::NumericVector> start = R_NilValue,
             Rcpp::Nullable<Rcpp::NumericVector> count = R_NilValue,
             int n_threads = 1) {
    const auto ds = Rcppz5::open_dataset(path, key);
    const std::size_t ndim = ds->dimension();
    const Rcppz5::Shape & shape = ds->shape();

    Rcppz5::Shape offset(ndim, 0);
    if(start.isNotNull()) {
        offset = as_shape(Rcpp::NumericVector(start), ndim, "start", 1);
        for(auto & o : offset) {
            --o;
        }
    }
    Rcppz5::Shape size(ndim);
    if(count.isNotNull()) {
        size = as_shape(Rcpp::NumericVector(count), ndim, "count", 0);
    } else {
        for(std::size_t d = 0; d < ndim; ++d) {
            size[d] = offset[d] < shape[d] ? shape[d] - offset[d] : 0;
        }
    }
    return Rcppz5::read_array(*ds, offset, size, n_threads);
}

//' Read the attributes of a zarr or n5 group or array
//'
//' @inheritParams z5_info
//' @param key Path of the group or array inside the store; `""` for `path`
//'   itself.
//' @param json If `TRUE`, return the attributes as a JSON string.
//' @return A named list (JSON arrays of numbers, strings or booleans become
//'   vectors), or a string if `json = TRUE`.
//' @examples
//' store <- tempfile(fileext = ".zarr")
//' z5_write(1:3, store, "x", attributes = list(units = "um"))
//' z5_attributes(store, "x")
//' @export
// [[Rcpp::export]]
SEXP z5_attributes(std::string path, std::string key = "", bool json = false) {
    const nlohmann::json attributes = Rcppz5::read_attributes(path, key);
    if(json) {
        return Rf_ScalarString(Rcppz5::detail::utf8_string(attributes.dump()));
    }
    return Rcppz5::json_to_r(attributes);
}

//' Compression codecs available in this build
//'
//' Chunks compressed with a codec that is not available cannot be read.
//' zlib and gzip are always available; blosc, zstd, lz4, bzip2 and xz when
//' their libraries were found at installation.
//'
//' @return A named logical vector.
//' @examples
//' z5_codecs()
//' @export
// [[Rcpp::export]]
Rcpp::LogicalVector z5_codecs() {
    return Rcpp::wrap(z5::getAvailableCodecs());
}
