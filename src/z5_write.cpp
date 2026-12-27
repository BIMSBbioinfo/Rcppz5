// The writers behind z5_write(), z5_create_group() and z5_set_attributes().
// They are internal: the exported R functions with the documentation, the
// argument checks and the defaults are in R/write.R.

// [[Rcpp::interfaces(r)]]

#include <cmath>

#include <Rcppz5/write.hpp>

namespace {

    // a numeric vector of whole numbers >= min, as a z5 shape
    Rcppz5::Shape as_whole(const Rcpp::NumericVector & x, const char * what, const double min) {
        Rcppz5::Shape out(x.size());
        for(R_xlen_t i = 0; i < x.size(); ++i) {
            const double v = x[i];
            if(std::isnan(v) || v < min || v != std::floor(v) || v > 9007199254740992.0) {
                Rcpp::stop("'%s' must hold whole numbers >= %d", what, static_cast<int>(min));
            }
            out[i] = static_cast<std::size_t>(v);
        }
        return out;
    }

    // the stored type that an R vector gets if the caller does not choose
    std::string default_dtype(const SEXP x) {
        switch(TYPEOF(x)) {
            case INTSXP:  return "int32";
            case REALSXP: return "float64";
            case RAWSXP:  return "uint8";
            case STRSXP:  return "string";
            case LGLSXP:
                Rcpp::stop("a logical vector has no zarr type: convert it with as.integer(), or give 'dtype' (e.g. \"uint8\")");
            default:
                Rcpp::stop("'x' must be an integer, numeric, character, logical or raw vector or array");
        }
        return "";
    }

}

// Internal: z5_create_group()
// [[Rcpp::export(name = ".z5_create_group")]]
void z5_create_group(std::string path, std::string key = "", int zarr_format = 2) {
    Rcppz5::create_group(path, key, zarr_format);
}

// Internal: z5_set_attributes(). `attributes` is a named list.
// [[Rcpp::export(name = ".z5_set_attributes")]]
void z5_set_attributes(std::string path, std::string key, SEXP attributes) {
    nlohmann::json j = Rcppz5::r_to_json(attributes);
    if(j.is_array() && j.empty()) {
        j = nlohmann::json::object();   // list() is "no attributes"
    }
    Rcppz5::write_attributes(path, key, j);
}

// Internal: z5_drop_consolidated()
// [[Rcpp::export(name = ".z5_drop_consolidated")]]
bool z5_drop_consolidated(std::string path, std::string key = "") {
    return Rcppz5::remove_consolidated_metadata(path, key);
}

// Internal: z5_write(). Creates the array and writes all of `x` to it;
// `chunks` is NULL or a numeric vector, `dtype` "" for the default of the type of `x`.
// [[Rcpp::export(name = ".z5_write")]]
Rcpp::List z5_write_array(SEXP x, std::string path, std::string key, SEXP chunks, std::string dtype,
                          int zarr_format, std::string codec, int level, std::string blosc_cname,
                          int blosc_shuffle, bool overwrite, SEXP dimension_names, int n_threads) {
    if(Rf_isFactor(x)) {
        Rcpp::stop("'x' is a factor: convert it with as.integer() or as.character()");
    }
    // before anything is created: only these types can be written
    if(TYPEOF(x) != LGLSXP && TYPEOF(x) != INTSXP && TYPEOF(x) != REALSXP && TYPEOF(x) != STRSXP &&
       TYPEOF(x) != RAWSXP) {
        Rcpp::stop("'x' must be an integer, numeric, character, logical or raw vector or array");
    }

    Rcppz5::Shape shape;
    const SEXP dim = Rf_getAttrib(x, R_DimSymbol);
    if(Rf_isNull(dim)) {
        shape.push_back(static_cast<std::size_t>(Rf_xlength(x)));
    } else {
        for(R_xlen_t d = 0; d < Rf_xlength(dim); ++d) {
            shape.push_back(static_cast<std::size_t>(INTEGER(dim)[d]));
        }
    }
    const std::string stored = dtype.empty() ? default_dtype(x) : dtype;
    if((TYPEOF(x) == STRSXP) != (stored == "string")) {
        Rcpp::stop(TYPEOF(x) == STRSXP ? "a character vector can only be stored as \"string\""
                                       : "only a character vector can be stored as \"string\"");
    }

    Rcppz5::WriteOptions options;
    options.zarr_format = zarr_format;
    options.codec = codec;
    options.level = level;
    options.blosc_cname = blosc_cname;
    options.blosc_shuffle = blosc_shuffle;
    if(!Rf_isNull(dimension_names)) {
        const Rcpp::CharacterVector names(dimension_names);
        for(R_xlen_t i = 0; i < names.size(); ++i) {
            if(Rcpp::CharacterVector::is_na(names[i])) {
                options.dimension_names.emplace_back(std::nullopt);
            } else {
                options.dimension_names.emplace_back(std::string(Rf_translateCharUTF8(STRING_ELT(names, i))));
            }
        }
    }

    const Rcppz5::Shape chunk_shape = Rf_isNull(chunks)
        ? Rcppz5::default_chunks(shape)
        : as_whole(Rcpp::NumericVector(chunks), "chunks", 1);

    // Check and convert all of `x` before the array is created: a value that
    // does not fit must not leave an empty array behind, nor (with overwrite)
    // take the old array with it.
    const std::size_t n = Rcppz5::n_elements(shape);
    std::vector<std::string> strings;
    Rcppz5_type in_type = RCPPZ5_FLOAT64;
    const void * in = nullptr;
    switch(TYPEOF(x)) {
        case STRSXP:
            strings.resize(n);
            for(std::size_t i = 0; i < n; ++i) {
                const SEXP s = STRING_ELT(x, static_cast<R_xlen_t>(i));
                if(s == NA_STRING) {
                    Rcpp::stop("'x' has a missing value (NA) at position %d, which cannot be stored as a string",
                               static_cast<int>(i + 1));
                }
                strings[i] = Rf_translateCharUTF8(s);
            }
            break;
        case LGLSXP:
            for(std::size_t i = 0; i < n; ++i) {
                if(LOGICAL(x)[i] == NA_LOGICAL) {
                    Rcpp::stop("'x' has a missing value (NA) at position %d", static_cast<int>(i + 1));
                }
            }
            in_type = RCPPZ5_INT32;
            in = LOGICAL(x);
            break;
        case INTSXP:   // NA_integer_ is the integer -2147483648 and is stored as such
            in_type = RCPPZ5_INT32;
            in = INTEGER(x);
            break;
        case REALSXP:
            in_type = RCPPZ5_FLOAT64;
            in = REAL(x);
            break;
        case RAWSXP:
            in_type = RCPPZ5_UINT8;
            in = RAW(x);
            break;
        default:
            break;   // refused above
    }
    std::vector<char> converted;
    if(TYPEOF(x) != STRSXP) {
        const Rcppz5_type stored_type = Rcppz5::to_c_type(z5::types::Datatypes::n5ToDtype().at(stored));
        if(stored_type != in_type) {
            converted = Rcppz5::convert_values(in_type, in, n, stored_type);
            in = converted.data();
            in_type = stored_type;
        }
    }

    const auto ds = Rcppz5::create_dataset(path, key, stored, shape, chunk_shape, options, overwrite);
    try {
        const Rcppz5::Shape origin(shape.size(), 0), strides = Rcppz5::fortran_strides(shape);
        if(TYPEOF(x) == STRSXP) {
            Rcppz5::write_strings_region(*ds, origin, shape, strides, strings.data(), n_threads);
        } else {
            Rcppz5::write_region(*ds, origin, shape, strides, in_type, in, n_threads);
        }
    } catch(...) {
        Rcppz5::detail::discard_node(ds->path());   // no array that has lost part of its data
        throw;
    }
    return Rcppz5::dataset_info(*ds);
}
