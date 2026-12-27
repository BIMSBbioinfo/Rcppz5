// The buffer-based C interface of c_api.h, registered as the C-callable
// "Rcppz5"/"c_api", and internal R functions that go through it, for the tests.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>

#include <Rcppz5/write.hpp>

struct Rcppz5_array {
    Rcppz5::ArrayHandle handle;
    Rcppz5_array(const std::string & path, const std::string & key) : handle(path, key) {}
};

struct Rcppz5_writer {
    std::unique_ptr<Rcppz5::AppendWriter> writer;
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

    // run f(), turning an exception into the error message and a non-zero return
    template<class F>
    int guarded(char * err, const std::size_t err_len, F && f) {
        try {
            f();
            return 0;
        } catch(const std::exception & e) {
            set_error(err, err_len, e.what());
        } catch(...) {
            set_error(err, err_len, "z5: unknown error");
        }
        return 1;
    }

    const char * or_empty(const char * s) {
        return s == nullptr ? "" : s;
    }

    // the options of the C struct (NULL: the defaults)
    Rcppz5::WriteOptions to_options(const Rcppz5_write_options * o, bool & overwrite) {
        Rcppz5::WriteOptions w;
        overwrite = false;
        if(o != nullptr) {
            if(o->size < sizeof(Rcppz5_write_options)) {
                throw std::invalid_argument("z5: the 'size' of the write options must be sizeof(Rcppz5_write_options)");
            }
            w.zarr_format = o->zarr_format == 0 ? 2 : o->zarr_format;
            w.codec = or_empty(o->codec);
            w.level = o->level > 0 ? o->level : -1;   // 0 is the default
            overwrite = o->overwrite != 0;
        }
        return w;
    }

    Rcppz5_writer * api_create_writer(const char * path, const char * key, const Rcppz5_type dtype,
                                      const uint64_t chunk, const Rcppz5_write_options * options,
                                      char * err, const std::size_t err_len) {
        Rcppz5_writer * out = nullptr;
        guarded(err, err_len, [&] {
            bool overwrite;
            const auto w = to_options(options, overwrite);
            out = new Rcppz5_writer{Rcppz5::create_append_writer(or_empty(path), or_empty(key), dtype, chunk, w, overwrite)};
        });
        return out;
    }

    int api_append(Rcppz5_writer * writer, const Rcppz5_type in_type, const void * in, const uint64_t n,
                   char * err, const std::size_t err_len) {
        return guarded(err, err_len, [&] {writer->writer->append(in_type, in, n);});
    }

    int api_finalize(Rcppz5_writer * writer, char * err, const std::size_t err_len) {
        return guarded(err, err_len, [&] {writer->writer->finalize();});
    }

    uint64_t api_writer_size(const Rcppz5_writer * writer) {
        return writer->writer->size();
    }

    void api_close_writer(Rcppz5_writer * writer) {
        delete writer;
    }

    int api_write_strings(const char * path, const char * key, const char * const * values, const uint64_t n,
                          const uint64_t chunk, const Rcppz5_write_options * options,
                          char * err, const std::size_t err_len) {
        return guarded(err, err_len, [&] {
            bool overwrite;
            const auto w = to_options(options, overwrite);
            std::vector<std::string> strings;
            strings.reserve(static_cast<std::size_t>(n));
            for(uint64_t i = 0; i < n; ++i) {
                if(values == nullptr || values[i] == nullptr) {
                    throw std::invalid_argument("z5: string " + std::to_string(i + 1) + " is NULL");
                }
                strings.emplace_back(values[i]);
            }
            Rcppz5::write_strings(or_empty(path), or_empty(key), strings, static_cast<std::size_t>(chunk), w, overwrite);
        });
    }

    int api_create_group(const char * path, const char * key, const int zarr_format,
                         char * err, const std::size_t err_len) {
        return guarded(err, err_len, [&] {
            Rcppz5::create_group(or_empty(path), or_empty(key), zarr_format == 0 ? 2 : zarr_format);
        });
    }

    int api_set_attributes(const char * path, const char * key, const char * json,
                           char * err, const std::size_t err_len) {
        return guarded(err, err_len, [&] {
            const auto j = nlohmann::json::parse(or_empty(json), nullptr, false);
            if(j.is_discarded()) {
                throw std::invalid_argument("z5: the attributes are not valid JSON");
            }
            Rcppz5::write_attributes(or_empty(path), or_empty(key), j);
        });
    }

    int api_remove_array(const char * path, const char * key, char * err, const std::size_t err_len) {
        return guarded(err, err_len, [&] {Rcppz5::remove_array(or_empty(path), or_empty(key));});
    }

    // text to out, if it is there and fits; *needed is always set
    void hand_over(const std::string & text, char * out, const std::size_t out_len, std::size_t * needed,
                   const char * what) {
        if(needed != nullptr) {
            *needed = text.size();
        }
        if(out == nullptr) {
            return;
        }
        if(out_len <= text.size()) {
            throw std::length_error(std::string("z5: the buffer is too small for the ") + what + " (needs " +
                                    std::to_string(text.size() + 1) + " bytes)");
        }
        std::memcpy(out, text.data(), text.size());
        out[text.size()] = '\0';
    }

    int api_get_attributes(const char * path, const char * key, char * out, const std::size_t out_len,
                           std::size_t * needed, char * err, const std::size_t err_len) {
        return guarded(err, err_len, [&] {
            hand_over(Rcppz5::read_attributes(or_empty(path), or_empty(key)).dump(), out, out_len, needed, "attributes");
        });
    }

    int api_read_strings(const char * path, const char * key, char * out, const std::size_t out_len,
                         std::size_t * needed, uint64_t * count, char * err, const std::size_t err_len) {
        return guarded(err, err_len, [&] {
            const auto strings = Rcppz5::read_strings(or_empty(path), or_empty(key));
            std::string joined;
            for(std::size_t i = 0; i < strings.size(); ++i) {
                if(strings[i].find('\0') != std::string::npos) {
                    throw std::runtime_error("z5: string " + std::to_string(i + 1) + " contains a NUL");
                }
                joined += strings[i];
                joined += '\0';
            }
            if(count != nullptr) {
                *count = strings.size();
            }
            // no extra terminator: the NUL after each string ends it
            if(needed != nullptr) {
                *needed = joined.size();
            }
            if(out != nullptr) {
                if(out_len < joined.size()) {
                    throw std::length_error("z5: the buffer is too small for the strings (needs " +
                                            std::to_string(joined.size()) + " bytes)");
                }
                std::memcpy(out, joined.data(), joined.size());
            }
        });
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
        api_read,
        api_create_writer,
        api_append,
        api_finalize,
        api_writer_size,
        api_close_writer,
        api_write_strings,
        api_create_group,
        api_set_attributes,
        api_remove_array,
        api_get_attributes,
        api_read_strings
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

namespace {

    // an R handle that releases a writer when the function leaves, also on an R error
    struct ApiWriter {
        const Rcppz5_api * api;
        Rcppz5_writer * writer;
        ApiWriter(const Rcppz5_api * api, Rcppz5_writer * writer) : api(api), writer(writer) {}
        ~ApiWriter() {api->close_writer(writer);}
        ApiWriter(const ApiWriter &) = delete;
        ApiWriter & operator=(const ApiWriter &) = delete;
    };

    const Rcppz5_api * load_api() {
        const Rcppz5_api * api = Rcppz5_load_api();
        if(api == nullptr) {
            Rcpp::stop("the Rcppz5 C interface is not compatible with this build");
        }
        return api;
    }

    // the values as elements of `type`, converted with static_cast
    std::vector<char> typed_bytes(const Rcpp::NumericVector & x, const Rcppz5_type type) {
        const std::size_t size = type_size(type);
        std::vector<char> bytes(static_cast<std::size_t>(x.size()) * size);
        const auto put = [&](auto sample) {
            using T = decltype(sample);
            for(R_xlen_t i = 0; i < x.size(); ++i) {
                const T v = static_cast<T>(x[i]);
                std::memcpy(bytes.data() + static_cast<std::size_t>(i) * size, &v, size);
            }
        };
        switch(type) {
            case RCPPZ5_INT32:   put(int32_t()); break;
            case RCPPZ5_INT64:   put(int64_t()); break;
            case RCPPZ5_UINT32:  put(uint32_t()); break;
            case RCPPZ5_UINT64:  put(uint64_t()); break;
            case RCPPZ5_FLOAT32: put(float()); break;
            default:             put(double()); break;
        }
        return bytes;
    }

}

// Internal: stream `values` through the C interface's writer, `piece` elements
// per append() (0: all at once), as a matrix writer would. Returns the number
// of elements the writer reports. `finalize = FALSE` closes the writer without
// finalizing, like an interrupted write; `null_options` passes no options.
// [[Rcpp::export(name = ".z5_api_stream")]]
double z5_api_stream(std::string path, std::string key, int dtype, double chunk, Rcpp::NumericVector values,
                     int in_type, double piece, std::string codec, int level, int zarr_format,
                     bool overwrite, bool finalize, bool null_options = false) {
    const Rcppz5_api * api = load_api();
    Rcppz5_write_options options = {};
    options.size = sizeof(options);
    options.zarr_format = zarr_format;
    options.codec = codec.c_str();
    options.level = level;
    options.overwrite = overwrite;

    char err[512];
    Rcppz5_writer * raw = api->create_writer(path.c_str(), key.c_str(), static_cast<Rcppz5_type>(dtype),
                                             static_cast<uint64_t>(chunk), null_options ? nullptr : &options,
                                             err, sizeof err);
    if(raw == nullptr) {
        Rcpp::stop("%s", err);
    }
    const ApiWriter writer(api, raw);

    const auto type = static_cast<Rcppz5_type>(in_type);
    const std::vector<char> bytes = typed_bytes(values, type);
    const std::size_t size = type_size(type), n = static_cast<std::size_t>(values.size());
    const std::size_t step = piece > 0 ? static_cast<std::size_t>(piece) : std::max<std::size_t>(n, 1);
    for(std::size_t done = 0; done < n; done += step) {
        const uint64_t count = std::min(step, n - done);
        if(api->append(raw, type, bytes.data() + done * size, count, err, sizeof err)) {
            Rcpp::stop("%s", err);
        }
    }
    if(finalize && api->finalize(raw, err, sizeof err)) {
        Rcpp::stop("%s", err);
    }
    return static_cast<double>(api->writer_size(raw));
}

// Internal: write_strings() of the C interface; `chunk` 0 for the default.
// [[Rcpp::export(name = ".z5_api_write_strings")]]
void z5_api_write_strings(std::string path, std::string key, Rcpp::CharacterVector values, double chunk,
                          int zarr_format, bool overwrite) {
    const Rcppz5_api * api = load_api();
    std::vector<std::string> strings(values.size());
    std::vector<const char *> pointers(values.size());
    for(R_xlen_t i = 0; i < values.size(); ++i) {
        strings[i] = Rf_translateCharUTF8(STRING_ELT(values, i));
        pointers[i] = strings[i].c_str();
    }
    Rcppz5_write_options options = {};
    options.size = sizeof(options);
    options.zarr_format = zarr_format;
    options.overwrite = overwrite;
    char err[512];
    if(api->write_strings(path.c_str(), key.c_str(), pointers.data(), pointers.size(),
                          static_cast<uint64_t>(chunk), &options, err, sizeof err)) {
        Rcpp::stop("%s", err);
    }
}

// Internal: read_strings() of the C interface, sized with a first call.
// `out_len` >= 0 skips that and gives the buffer exactly that many bytes.
// [[Rcpp::export(name = ".z5_api_read_strings")]]
Rcpp::CharacterVector z5_api_read_strings(std::string path, std::string key, double out_len = -1) {
    const Rcppz5_api * api = load_api();
    char err[512];
    std::size_t needed = 0;
    uint64_t count = 0;
    if(out_len < 0) {
        if(api->read_strings(path.c_str(), key.c_str(), nullptr, 0, &needed, &count, err, sizeof err)) {
            Rcpp::stop("%s", err);
        }
    } else {
        needed = static_cast<std::size_t>(out_len);
    }
    std::vector<char> buffer(needed + 1);
    if(api->read_strings(path.c_str(), key.c_str(), buffer.data(), needed, &needed, &count, err, sizeof err)) {
        Rcpp::stop("%s", err);
    }
    Rcpp::CharacterVector out(count);
    const char * p = buffer.data();
    for(uint64_t i = 0; i < count; ++i) {
        out[i] = Rcpp::String(p, CE_UTF8);
        p += std::strlen(p) + 1;
    }
    return out;
}

// Internal: create_group() of the C interface.
// [[Rcpp::export(name = ".z5_api_create_group")]]
void z5_api_create_group(std::string path, std::string key, int zarr_format) {
    char err[512];
    if(load_api()->create_group(path.c_str(), key.c_str(), zarr_format, err, sizeof err)) {
        Rcpp::stop("%s", err);
    }
}

// Internal: set_attributes() of the C interface; `json` is a JSON object.
// [[Rcpp::export(name = ".z5_api_set_attributes")]]
void z5_api_set_attributes(std::string path, std::string key, std::string json) {
    char err[512];
    if(load_api()->set_attributes(path.c_str(), key.c_str(), json.c_str(), err, sizeof err)) {
        Rcpp::stop("%s", err);
    }
}

// Internal: get_attributes() of the C interface as a JSON string, sized with
// a first call; `out_len` >= 0 skips that and gives the buffer that size.
// [[Rcpp::export(name = ".z5_api_get_attributes")]]
std::string z5_api_get_attributes(std::string path, std::string key, double out_len = -1) {
    const Rcppz5_api * api = load_api();
    char err[512];
    std::size_t needed = 0;
    if(out_len < 0) {
        if(api->get_attributes(path.c_str(), key.c_str(), nullptr, 0, &needed, err, sizeof err)) {
            Rcpp::stop("%s", err);
        }
    } else {
        needed = static_cast<std::size_t>(out_len) > 0 ? static_cast<std::size_t>(out_len) - 1 : 0;
    }
    std::vector<char> buffer(needed + 1);
    if(api->get_attributes(path.c_str(), key.c_str(), buffer.data(), out_len < 0 ? needed + 1 : static_cast<std::size_t>(out_len),
                           &needed, err, sizeof err)) {
        Rcpp::stop("%s", err);
    }
    return std::string(buffer.data());
}

// Internal: remove_array() of the C interface.
// [[Rcpp::export(name = ".z5_api_remove")]]
void z5_api_remove(std::string path, std::string key) {
    char err[512];
    if(load_api()->remove_array(path.c_str(), key.c_str(), err, sizeof err)) {
        Rcpp::stop("%s", err);
    }
}
