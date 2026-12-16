// The buffer-based C interface of c_api.h, registered as the C-callable
// "Rcppz5"/"c_api", and two internal R functions that go through it.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>

#include <Rcppz5/buffer.hpp>

struct Rcppz5_array {
    Rcppz5::ArrayHandle handle;
    Rcppz5_array(const std::string & path, const std::string & key) : handle(path, key) {}
};

namespace {

    void set_error(char * err, const std::size_t err_len, const char * message) {
        if(err != nullptr && err_len > 0) {
            std::snprintf(err, err_len, "%s", message);
        }
    }

    Rcppz5_array * api_open(const char * path, const char * key, char * err, const std::size_t err_len) {
        try {
            return new Rcppz5_array(path == nullptr ? "" : path, key == nullptr ? "" : key);
        } catch(const std::exception & e) {
            set_error(err, err_len, e.what());
        } catch(...) {
            set_error(err, err_len, "z5: unknown error");
        }
        return nullptr;
    }

    void api_close(Rcppz5_array * array) {
        delete array;
    }

    std::size_t api_ndim(const Rcppz5_array * array) {
        return array->handle.ndim();
    }

    std::size_t copy_shape(const Rcppz5::Shape & shape, uint64_t * out, const std::size_t cap) {
        for(std::size_t d = 0; d < shape.size() && d < cap; ++d) {
            out[d] = static_cast<uint64_t>(shape[d]);
        }
        return shape.size();
    }

    std::size_t api_shape(const Rcppz5_array * array, uint64_t * out, const std::size_t cap) {
        return copy_shape(array->handle.shape(), out, cap);
    }

    std::size_t api_chunks(const Rcppz5_array * array, uint64_t * out, const std::size_t cap) {
        return copy_shape(array->handle.chunks(), out, cap);
    }

    Rcppz5_type api_dtype(const Rcppz5_array * array) {
        return array->handle.dtype();
    }

    int api_read(Rcppz5_array * array, const uint64_t * offset, const uint64_t * count,
                 const Rcppz5_type out_type, void * out, char * err, const std::size_t err_len) {
        try {
            const std::size_t ndim = array->handle.ndim();
            const Rcppz5::Shape o(offset, offset + ndim);
            const Rcppz5::Shape c(count, count + ndim);
            array->handle.read(o, c, out_type, out);
            return 0;
        } catch(const std::exception & e) {
            set_error(err, err_len, e.what());
        } catch(...) {
            set_error(err, err_len, "z5: unknown error");
        }
        return 1;
    }

    const Rcppz5_api api = {
        sizeof(Rcppz5_api),
        RCPPZ5_C_API_VERSION,
        api_open,
        api_close,
        api_ndim,
        api_shape,
        api_chunks,
        api_dtype,
        api_read
    };

    const Rcppz5_api * api_get() {
        return &api;
    }

    // closes the array when an R-level function that opened it leaves, also on an R error
    struct ApiArray {
        const Rcppz5_api * api;
        Rcppz5_array * array;
        ApiArray(const std::string & path, const std::string & key) : api(Rcppz5_load_api()), array(nullptr) {
            if(api == nullptr) {
                Rcpp::stop("the Rcppz5 C interface is not compatible with this build");
            }
            char err[512];
            array = api->open(path.c_str(), key.c_str(), err, sizeof err);
            if(array == nullptr) {
                Rcpp::stop("%s", err);
            }
        }
        ~ApiArray() {api->close(array);}
        ApiArray(const ApiArray &) = delete;
        ApiArray & operator=(const ApiArray &) = delete;
    };

    std::vector<uint64_t> as_u64(const Rcpp::NumericVector & x, const char * what) {
        std::vector<uint64_t> out(x.size());
        for(R_xlen_t i = 0; i < x.size(); ++i) {
            if(std::isnan(x[i]) || x[i] < 0 || x[i] != std::floor(x[i]) || x[i] > 9007199254740992.0) {
                Rcpp::stop("'%s' must hold whole numbers >= 0", what);
            }
            out[i] = static_cast<uint64_t>(x[i]);
        }
        return out;
    }

    std::size_t type_size(const Rcppz5_type type) {
        switch(type) {
            case RCPPZ5_INT32: case RCPPZ5_UINT32: case RCPPZ5_FLOAT32: return 4;
            case RCPPZ5_INT64: case RCPPZ5_UINT64: case RCPPZ5_FLOAT64: return 8;
            default: Rcpp::stop("unsupported output type %d", static_cast<int>(type));
        }
        return 0;
    }

}

// registered with R in R_init_Rcppz5, which Rcpp generates and which calls this
// [[Rcpp::init]]
void Rcppz5_register_c_api(DllInfo * dll) {
    R_RegisterCCallable("Rcppz5", "c_api", reinterpret_cast<DL_FUNC>(&api_get));
}

// Internal: what the C interface reports about an array, for the tests.
// [[Rcpp::export(name = ".z5_api_info")]]
Rcpp::List z5_api_info(std::string path, std::string key = "") {
    ApiArray a(path, key);
    const std::size_t ndim = a.api->ndim(a.array);
    std::vector<uint64_t> shape(ndim), chunks(ndim);
    a.api->shape(a.array, shape.data(), ndim);
    a.api->chunks(a.array, chunks.data(), ndim);
    return Rcpp::List::create(
        Rcpp::Named("version") = a.api->version,
        Rcpp::Named("ndim") = static_cast<double>(ndim),
        Rcpp::Named("shape") = Rcpp::NumericVector(shape.begin(), shape.end()),
        Rcpp::Named("chunks") = Rcpp::NumericVector(chunks.begin(), chunks.end()),
        Rcpp::Named("dtype") = static_cast<int>(a.api->dtype(a.array))
    );
}

// Internal: read a region through the C interface into a raw vector holding
// the elements of `out_type` (an Rcppz5_type number) in C order, for the
// tests. For a 1D array, `piece > 0` reads it that many elements at a time
// into consecutive parts of the buffer, as a streaming consumer would; with
// `reverse` the pieces are read last to first.
// [[Rcpp::export(name = ".z5_read_raw")]]
Rcpp::RawVector z5_read_raw(std::string path, std::string key, Rcpp::NumericVector offset,
                            Rcpp::NumericVector count, int out_type, double piece = 0,
                            bool reverse = false) {
    ApiArray a(path, key);
    const auto type = static_cast<Rcppz5_type>(out_type);
    const std::vector<uint64_t> o = as_u64(offset, "offset"), c = as_u64(count, "count");
    std::size_t n = 1;
    for(const auto x : c) {
        n *= static_cast<std::size_t>(x);
    }
    const std::size_t ndim = a.api->ndim(a.array);
    if(o.size() != ndim || c.size() != ndim) {
        Rcpp::stop("'offset' and 'count' must have one entry per dimension (the array has %d)", static_cast<int>(ndim));
    }
    const std::size_t size = type_size(type);
    Rcpp::RawVector out(n * size);
    char err[512];
    if(piece <= 0 || c.size() != 1) {
        if(a.api->read(a.array, o.data(), c.data(), type, out.begin(), err, sizeof err)) {
            Rcpp::stop("%s", err);
        }
        return out;
    }
    const uint64_t step = static_cast<uint64_t>(piece);
    const uint64_t pieces = (c[0] + step - 1) / step;
    for(uint64_t i = 0; i < pieces; ++i) {
        const uint64_t done = (reverse ? pieces - 1 - i : i) * step;
        const uint64_t off = o[0] + done, cnt = std::min<uint64_t>(step, c[0] - done);
        if(a.api->read(a.array, &off, &cnt, type, out.begin() + done * size, err, sizeof err)) {
            Rcpp::stop("%s", err);
        }
    }
    return out;
}
