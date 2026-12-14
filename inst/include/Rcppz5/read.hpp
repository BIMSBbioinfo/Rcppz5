// Rcppz5/read.hpp: read zarr (v2, v3) and n5 arrays with z5 into R objects.
//
// This header compiles z5 into the package that includes it. That package
// needs C++20 and the same codec flags as Rcppz5, so its src/Makevars has
//
//   CXX_STD = CXX20
//   PKG_CPPFLAGS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::CxxFlags()")
//   PKG_LIBS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::LdFlags()")
//
// To call the readers compiled into Rcppz5 instead, with no C++20 or codec
// libraries needed, include <Rcppz5.h>.
//
// Indices: the R objects keep zarr's index order, so x[i, j, k] in R is
// element (i - 1, j - 1, k - 1) of the array. The arguments of the functions
// here are 0-based, as in z5.
#pragma once

#include <algorithm>
#include <climits>
#include <complex>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>   // z5/common.hxx uses std::map without including <map>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

// z5 before Rcpp, so that no R macros are defined while z5 is parsed
#include "z5/common.hxx"
#include "z5/factory.hxx"
#include "z5/attributes.hxx"
#include "z5/multiarray/array_access.hxx"

#include <Rcpp.h>

namespace Rcppz5 {

    using Shape = z5::types::ShapeType;

    inline std::size_t n_elements(const Shape & shape) {
        return std::accumulate(shape.begin(), shape.end(), std::size_t(1), std::multiplies<std::size_t>());
    }

    // absolute path of the node `key` in the store at `path` (`~` expanded);
    // an empty key is the store itself
    inline std::filesystem::path node_path(const std::string & path, const std::string & key = "") {
        std::filesystem::path p(R_ExpandFileName(path.c_str()));
        if(!key.empty()) {
            p /= key;
        }
        p = std::filesystem::absolute(p).lexically_normal();
        // "a/b/" has an empty file name: drop the trailing separator
        if(!p.has_filename() && p.has_relative_path()) {
            p = p.parent_path();
        }
        return p;
    }

    // open the array `key` in the store at `path`, read-only
    inline std::unique_ptr<z5::Dataset> open_dataset(const std::string & path, const std::string & key = "") {
        const auto p = node_path(path, key);
        if(!std::filesystem::is_directory(p)) {
            throw std::runtime_error("z5: '" + p.string() + "' does not exist or is not a directory");
        }
        // (z5 itself rejects zarr v3 groups, whose zarr.json says node_type "group")
        bool isArray = std::filesystem::exists(p / ".zarray") || std::filesystem::exists(p / "zarr.json");
        if(!isArray && std::filesystem::exists(p / "attributes.json")) {
            // n5 arrays have the array metadata in attributes.json, groups don't
            std::ifstream file(p / "attributes.json");
            const auto attributes = nlohmann::json::parse(file, nullptr, false);
            isArray = !attributes.is_discarded() && attributes.contains("dimensions");
        }
        if(!isArray) {
            throw std::runtime_error("z5: '" + p.string() + "' is not a zarr or n5 array");
        }
        // as z5::openDataset, but the parent need not be a zarr group: read
        // the chunk key layout from the array's own metadata
        const auto parent = p.parent_path();
        const auto name = p.filename().string();
        std::string delimiter = ".";
        int zarrFormat = 2;
        std::string chunkKeyEncoding = "default";
        z5::factory_detail::getZarrChunkConfig(parent, name, delimiter, zarrFormat, chunkKeyEncoding);
        const z5::filesystem::handle::File root(parent, z5::FileMode::r);
        const z5::filesystem::handle::Dataset handle(root, name, delimiter, zarrFormat, chunkKeyEncoding);
        return z5::filesystem::openDataset(handle);
    }

    inline std::string dtype_name(const z5::types::Datatype dtype) {
        switch(dtype) {
            case z5::types::int8: return "int8";
            case z5::types::int16: return "int16";
            case z5::types::int32: return "int32";
            case z5::types::int64: return "int64";
            case z5::types::uint8: return "uint8";
            case z5::types::uint16: return "uint16";
            case z5::types::uint32: return "uint32";
            case z5::types::uint64: return "uint64";
            case z5::types::float32: return "float32";
            case z5::types::float64: return "float64";
            case z5::types::complex64: return "complex64";
            case z5::types::complex128: return "complex128";
            case z5::types::complex256: return "complex256";
            case z5::types::vlen_utf8: return "string";
            case z5::types::vlen_bytes: return "bytes";
        }
        return "unknown";
    }

    // element strides of an R array (column-major) of the given shape: reading
    // into it with these strides keeps zarr's index order without a transpose
    inline Shape fortran_strides(const Shape & shape) {
        Shape strides(shape.size(), 1);
        for(std::size_t d = 1; d < shape.size(); ++d) {
            strides[d] = strides[d - 1] * shape[d - 1];
        }
        return strides;
    }

    namespace detail {

        inline SEXP utf8_string(const std::string & s) {
            if(s.find('\0') != std::string::npos) {
                throw std::runtime_error("z5: string with an embedded nul");
            }
            if(s.size() > INT_MAX) {
                throw std::runtime_error("z5: string too long for R");
            }
            return Rf_mkCharLenCE(s.data(), static_cast<int>(s.size()), CE_UTF8);
        }

        inline Rcpp::NumericVector shape_to_r(const Shape & shape) {
            return Rcpp::NumericVector(shape.begin(), shape.end());
        }

        // read into an R vector of type RTYPE from a dataset of element type T;
        // without a copy when the two have the same layout (int32, float64)
        template<int RTYPE, class T>
        inline SEXP read_numeric(const z5::Dataset & ds, const Shape & offset,
                                 const Shape & count, const int n_threads) {
            using S = typename Rcpp::traits::storage_type<RTYPE>::type;
            const std::size_t n = n_elements(count);
            Rcpp::Vector<RTYPE> out(Rcpp::no_init(static_cast<R_xlen_t>(n)));
            if(n == 0) {
                return out;
            }
            S * dst = out.begin();
            const Shape strides = fortran_strides(count);
            if constexpr(std::is_same_v<S, T>) {
                const z5::multiarray::ArrayView<T> view(dst, count, strides);
                z5::multiarray::readSubarray<T>(ds, view, offset.begin(), n_threads);
            } else {
                std::vector<T> buffer(n);
                const z5::multiarray::ArrayView<T> view(buffer.data(), count, strides);
                z5::multiarray::readSubarray<T>(ds, view, offset.begin(), n_threads);
                for(std::size_t i = 0; i < n; ++i) {
                    if constexpr(RTYPE == CPLXSXP) {
                        dst[i].r = static_cast<double>(buffer[i].real());
                        dst[i].i = static_cast<double>(buffer[i].imag());
                    } else {
                        dst[i] = static_cast<S>(buffer[i]);
                    }
                }
            }
            return out;
        }

        // variable-length strings to a character vector, bytes to a list of raw vectors
        inline SEXP read_vlen(const z5::Dataset & ds, const Shape & offset,
                              const Shape & count, const int n_threads, const bool bytes) {
            const std::size_t n = n_elements(count);
            std::vector<std::string> buffer(n);
            if(n > 0) {
                const z5::multiarray::ArrayView<std::string> view(buffer.data(), count, fortran_strides(count));
                z5::multiarray::readSubarray<std::string>(ds, view, offset.begin(), n_threads);
            }
            if(bytes) {
                Rcpp::List out(n);
                for(std::size_t i = 0; i < n; ++i) {
                    out[i] = Rcpp::RawVector(buffer[i].begin(), buffer[i].end());
                }
                return out;
            }
            Rcpp::CharacterVector out(n);
            for(std::size_t i = 0; i < n; ++i) {
                SET_STRING_ELT(out, i, utf8_string(buffer[i]));
            }
            return out;
        }

    }

    // Read the region [offset, offset + count) of a dataset (0-based, one entry
    // per dimension) into an R vector (0 or 1 dimensions) or array. R types:
    // int8, int16, int32, uint8, uint16 -> integer; uint32, int64, uint64,
    // float32, float64 -> double (64-bit integers beyond 2^53 lose precision);
    // complex -> complex; string -> character; bytes -> list of raw vectors.
    inline SEXP read_array(const z5::Dataset & ds, const Shape & offset,
                           const Shape & count, const int n_threads = 1) {
        const Shape & shape = ds.shape();
        if(offset.size() != shape.size() || count.size() != shape.size()) {
            throw std::invalid_argument("z5: the region has " + std::to_string(offset.size()) + " / " +
                                        std::to_string(count.size()) + " entries for an array with " +
                                        std::to_string(shape.size()) + " dimensions");
        }
        for(std::size_t d = 0; d < shape.size(); ++d) {
            if(offset[d] > shape[d] || count[d] > shape[d] - offset[d]) {
                throw std::out_of_range("z5: the region exceeds the array in dimension " +
                                        std::to_string(d + 1) + " (offset " + std::to_string(offset[d]) +
                                        ", count " + std::to_string(count[d]) + ", extent " +
                                        std::to_string(shape[d]) + ")");
            }
        }

        Rcpp::RObject out;
        switch(ds.getDtype()) {
            case z5::types::int8:       out = detail::read_numeric<INTSXP, int8_t>(ds, offset, count, n_threads); break;
            case z5::types::int16:      out = detail::read_numeric<INTSXP, int16_t>(ds, offset, count, n_threads); break;
            case z5::types::int32:      out = detail::read_numeric<INTSXP, int32_t>(ds, offset, count, n_threads); break;
            case z5::types::int64:      out = detail::read_numeric<REALSXP, int64_t>(ds, offset, count, n_threads); break;
            case z5::types::uint8:      out = detail::read_numeric<INTSXP, uint8_t>(ds, offset, count, n_threads); break;
            case z5::types::uint16:     out = detail::read_numeric<INTSXP, uint16_t>(ds, offset, count, n_threads); break;
            case z5::types::uint32:     out = detail::read_numeric<REALSXP, uint32_t>(ds, offset, count, n_threads); break;
            case z5::types::uint64:     out = detail::read_numeric<REALSXP, uint64_t>(ds, offset, count, n_threads); break;
            case z5::types::float32:    out = detail::read_numeric<REALSXP, float>(ds, offset, count, n_threads); break;
            case z5::types::float64:    out = detail::read_numeric<REALSXP, double>(ds, offset, count, n_threads); break;
            case z5::types::complex64:  out = detail::read_numeric<CPLXSXP, std::complex<float>>(ds, offset, count, n_threads); break;
            case z5::types::complex128: out = detail::read_numeric<CPLXSXP, std::complex<double>>(ds, offset, count, n_threads); break;
            case z5::types::complex256: out = detail::read_numeric<CPLXSXP, std::complex<long double>>(ds, offset, count, n_threads); break;
            case z5::types::vlen_utf8:  out = detail::read_vlen(ds, offset, count, n_threads, false); break;
            case z5::types::vlen_bytes: out = detail::read_vlen(ds, offset, count, n_threads, true); break;
            default: throw std::runtime_error("z5: unsupported data type");
        }

        if(count.size() > 1) {
            Rcpp::IntegerVector dim(count.size());
            for(std::size_t d = 0; d < count.size(); ++d) {
                if(count[d] > static_cast<std::size_t>(INT_MAX)) {
                    throw std::runtime_error("z5: the region is too large for an R array");
                }
                dim[d] = static_cast<int>(count[d]);
            }
            out.attr("dim") = dim;
        }
        return out;
    }

    // read a whole dataset
    inline SEXP read_array(const z5::Dataset & ds, const int n_threads = 1) {
        return read_array(ds, Shape(ds.dimension(), 0), ds.shape(), n_threads);
    }

    // shape, chunking, data type and codec of a dataset, as an R list
    inline Rcpp::List dataset_info(const z5::Dataset & ds) {
        const auto & p = ds.path();
        const int zarrFormat = std::filesystem::exists(p / "zarr.json") ? 3
                             : ds.isZarr() ? 2 : NA_INTEGER;
        std::string compressor;
        ds.getCompressor(compressor);

        Rcpp::RObject shards;
        if(ds.isSharded()) {
            shards = detail::shape_to_r(ds.shardShape());
        }

        Rcpp::RObject dimensionNames;
        const auto & names = ds.dimensionNames();
        if(!names.empty()) {
            Rcpp::CharacterVector out(names.size());
            for(std::size_t d = 0; d < names.size(); ++d) {
                if(names[d]) {
                    SET_STRING_ELT(out, d, detail::utf8_string(*names[d]));
                } else {
                    SET_STRING_ELT(out, d, NA_STRING);
                }
            }
            dimensionNames = out;
        }

        return Rcpp::List::create(
            Rcpp::Named("path") = p.string(),
            Rcpp::Named("format") = ds.isZarr() ? "zarr" : "n5",
            Rcpp::Named("zarr_format") = Rcpp::IntegerVector::create(zarrFormat),
            Rcpp::Named("dtype") = dtype_name(ds.getDtype()),
            Rcpp::Named("shape") = detail::shape_to_r(ds.shape()),
            Rcpp::Named("chunks") = detail::shape_to_r(ds.defaultChunkShape()),
            Rcpp::Named("shards") = shards,
            Rcpp::Named("compressor") = compressor,
            Rcpp::Named("dimension_names") = dimensionNames
        );
    }

    // the user attributes of the group or array `key` in the store at `path`
    inline nlohmann::json read_attributes(const std::string & path, const std::string & key = "") {
        const auto p = node_path(path, key);
        if(!std::filesystem::is_directory(p)) {
            throw std::runtime_error("z5: '" + p.string() + "' does not exist or is not a directory");
        }
        nlohmann::json j;
        if(std::filesystem::exists(p / ".zgroup")) {
            // zarr v2 group: the dataset handle would not recognise it as zarr
            const z5::filesystem::handle::Group group(p, z5::FileMode::r);
            z5::readAttributes(group, j);
        } else {
            // zarr v2 / v3 arrays, zarr v3 groups and n5: the dataset handle also
            // drops the n5 array metadata (dimensions, blockSize, ...)
            const z5::filesystem::handle::Dataset handle(p, z5::FileMode::r);
            z5::readAttributes(handle, j);
        }
        if(j.is_null()) {
            j = nlohmann::json::object();
        }
        return j;
    }

    // JSON to R: objects become named lists, arrays of only numbers, strings or
    // booleans become vectors, other arrays lists, null NULL
    inline SEXP json_to_r(const nlohmann::json & j) {
        using json = nlohmann::json;
        const auto isInt = [](const json & x) {
            if(x.is_number_integer() && !x.is_number_unsigned()) {
                const auto v = x.get<std::int64_t>();
                return v > INT_MIN && v <= INT_MAX;   // INT_MIN is NA_integer_
            }
            return x.is_number_unsigned() && x.get<std::uint64_t>() <= static_cast<std::uint64_t>(INT_MAX);
        };
        switch(j.type()) {
            case json::value_t::boolean:
                return Rf_ScalarLogical(j.get<bool>());
            case json::value_t::number_integer:
            case json::value_t::number_unsigned:
                return isInt(j) ? Rf_ScalarInteger(static_cast<int>(j.get<std::int64_t>()))
                                : Rf_ScalarReal(j.get<double>());
            case json::value_t::number_float:
                return Rf_ScalarReal(j.get<double>());
            case json::value_t::string:
                return Rf_ScalarString(detail::utf8_string(j.get_ref<const std::string &>()));
            case json::value_t::object: {
                Rcpp::List out(j.size());
                Rcpp::CharacterVector names(j.size());
                R_xlen_t i = 0;
                for(const auto & [name, value] : j.items()) {
                    SET_STRING_ELT(names, i, detail::utf8_string(name));
                    out[i++] = json_to_r(value);
                }
                out.attr("names") = names;
                return out;
            }
            case json::value_t::array: {
                const auto all = [&](auto pred) {
                    return !j.empty() && std::all_of(j.begin(), j.end(), pred);
                };
                if(all([](const json & x) {return x.is_boolean();})) {
                    Rcpp::LogicalVector out(j.size());
                    for(std::size_t i = 0; i < j.size(); ++i) out[i] = j[i].get<bool>();
                    return out;
                }
                if(all(isInt)) {
                    Rcpp::IntegerVector out(j.size());
                    for(std::size_t i = 0; i < j.size(); ++i) out[i] = static_cast<int>(j[i].get<std::int64_t>());
                    return out;
                }
                if(all([](const json & x) {return x.is_number();})) {
                    Rcpp::NumericVector out(j.size());
                    for(std::size_t i = 0; i < j.size(); ++i) out[i] = j[i].get<double>();
                    return out;
                }
                if(all([](const json & x) {return x.is_string();})) {
                    Rcpp::CharacterVector out(j.size());
                    for(std::size_t i = 0; i < j.size(); ++i) {
                        SET_STRING_ELT(out, i, detail::utf8_string(j[i].get_ref<const std::string &>()));
                    }
                    return out;
                }
                Rcpp::List out(j.size());
                for(std::size_t i = 0; i < j.size(); ++i) out[i] = json_to_r(j[i]);
                return out;
            }
            default:  // null, binary, discarded
                return R_NilValue;
        }
    }

}
