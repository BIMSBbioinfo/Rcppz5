// Rcppz5/buffer.hpp: read regions of a zarr (v2, v3) or n5 array into plain
// C++ buffers, converting to the element type the caller wants.
//
// This is the implementation behind <Rcppz5/c_api.h>. Like <Rcppz5/read.hpp>
// it compiles z5 into the including package (C++20, codec flags); other
// packages should use the C interface in c_api.h instead.
//
// Output is dense and row-major (C order). Conversions are the ones listed in
// c_api.h: integer -> integer is range-checked, integer or float -> float is
// allowed, float -> integer is refused.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "Rcppz5/read.hpp"
#include "Rcppz5/c_api.h"

namespace Rcppz5 {

    namespace detail {

        template<class T> struct tag { using type = T; };

        // call f(tag<S>{}) for the C++ type S that is stored in an array of dtype `dt`
        template<class F>
        inline void dispatch_stored(const z5::types::Datatype dt, F && f) {
            switch(dt) {
                case z5::types::int8:    f(tag<int8_t>{}); break;
                case z5::types::int16:   f(tag<int16_t>{}); break;
                case z5::types::int32:   f(tag<int32_t>{}); break;
                case z5::types::int64:   f(tag<int64_t>{}); break;
                case z5::types::uint8:   f(tag<uint8_t>{}); break;
                case z5::types::uint16:  f(tag<uint16_t>{}); break;
                case z5::types::uint32:  f(tag<uint32_t>{}); break;
                case z5::types::uint64:  f(tag<uint64_t>{}); break;
                case z5::types::float32: f(tag<float>{}); break;
                case z5::types::float64: f(tag<double>{}); break;
                default:
                    throw std::runtime_error("z5: only integer and floating point arrays can be read into a buffer (this one is " +
                                             dtype_name(dt) + ")");
            }
        }

        // call f(tag<T>{}) for the C++ type T that is requested as output
        template<class F>
        inline void dispatch_out(const Rcppz5_type type, F && f) {
            switch(type) {
                case RCPPZ5_INT32:   f(tag<int32_t>{}); break;
                case RCPPZ5_INT64:   f(tag<int64_t>{}); break;
                case RCPPZ5_UINT32:  f(tag<uint32_t>{}); break;
                case RCPPZ5_UINT64:  f(tag<uint64_t>{}); break;
                case RCPPZ5_FLOAT32: f(tag<float>{}); break;
                case RCPPZ5_FLOAT64: f(tag<double>{}); break;
                default:
                    throw std::invalid_argument("z5: the output type must be one of int32, int64, uint32, uint64, float32, float64");
            }
        }

        // element strides of a dense row-major (C order) array of the given shape
        inline Shape c_strides(const Shape & shape) {
            Shape strides(shape.size(), 1);
            for(std::size_t d = shape.size(); d-- > 1;) {
                strides[d - 1] = strides[d] * shape[d];
            }
            return strides;
        }

        // read the region into `out`, which holds the dataset's own element type S
        template<class S>
        inline void read_stored(const z5::Dataset & ds, const Shape & offset, const Shape & count, S * out) {
            const z5::multiarray::ArrayView<S> view(out, count, c_strides(count));
            z5::multiarray::readSubarray<S>(ds, view, offset.begin(), 1);
        }

        // in[0, n) to out[0, n); integer -> integer values must fit in T.
        // `base` is the position of in[0] in the region, for the error message.
        template<class S, class T>
        inline void convert(const S * in, T * out, const std::size_t n, const std::size_t base = 0) {
            if constexpr(std::is_same_v<S, T>) {
                std::copy(in, in + n, out);
            } else if constexpr(std::is_integral_v<S> && std::is_integral_v<T>) {
                for(std::size_t i = 0; i < n; ++i) {
                    if(!std::in_range<T>(in[i])) {
                        throw std::range_error("z5: value " + std::to_string(in[i]) + " at position " +
                                               std::to_string(base + i) + " of the region does not fit the requested integer type");
                    }
                    out[i] = static_cast<T>(in[i]);
                }
            } else {
                for(std::size_t i = 0; i < n; ++i) {
                    out[i] = static_cast<T>(in[i]);
                }
            }
        }

    }

    // The element type of a z5 dataset in the numbering of c_api.h
    inline Rcppz5_type to_c_type(const z5::types::Datatype dt) {
        switch(dt) {
            case z5::types::int8:    return RCPPZ5_INT8;
            case z5::types::int16:   return RCPPZ5_INT16;
            case z5::types::int32:   return RCPPZ5_INT32;
            case z5::types::int64:   return RCPPZ5_INT64;
            case z5::types::uint8:   return RCPPZ5_UINT8;
            case z5::types::uint16:  return RCPPZ5_UINT16;
            case z5::types::uint32:  return RCPPZ5_UINT32;
            case z5::types::uint64:  return RCPPZ5_UINT64;
            case z5::types::float32: return RCPPZ5_FLOAT32;
            case z5::types::float64: return RCPPZ5_FLOAT64;
            default:                 return RCPPZ5_TYPE_UNSUPPORTED;
        }
    }

    // An opened array that regions can be read from repeatedly, which avoids
    // parsing the metadata on every read. Not thread-safe (it reuses a scratch
    // buffer between reads): use one per thread.
    class ArrayHandle {
        public:
            ArrayHandle(const std::string & path, const std::string & key)
                : ds_(open_dataset(path, key)) {}

            const Shape & shape() const {return ds_->shape();}
            const Shape & chunks() const {return ds_->defaultChunkShape();}
            std::size_t ndim() const {return ds_->dimension();}
            Rcppz5_type dtype() const {return to_c_type(ds_->getDtype());}

            // Read [offset, offset + count) (0-based) into `out`, converted to
            // `out_type`; `out` holds n_elements(count) elements of that type.
            void read(const Shape & offset, const Shape & count, const Rcppz5_type out_type, void * out) {
                const Shape & shape = ds_->shape();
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
                const std::size_t n = n_elements(count);

                if(n == 0) {
                    return;
                }
                detail::dispatch_stored(ds_->getDtype(), [&](auto stored) {
                    using S = typename decltype(stored)::type;
                    detail::dispatch_out(out_type, [&](auto wanted) {
                        using T = typename decltype(wanted)::type;
                        read_typed<S, T>(offset, count, n, static_cast<T *>(out));
                    });
                });
            }

        private:
            // The largest chunk a handle keeps decoded for streaming reads.
            static constexpr std::size_t max_cached_chunk_bytes = std::size_t(1) << 28;

            template<class S, class T>
            void read_typed(const Shape & offset, const Shape & count, const std::size_t n, T * out) {
                if constexpr(std::is_floating_point_v<S> && std::is_integral_v<T>) {
                    throw std::invalid_argument("z5: refusing to convert a floating point array to an integer type");
                } else if(use_cache<S>(n)) {
                    read_cached<S, T>(offset[0], count[0], out);
                } else if constexpr(std::is_same_v<S, T>) {
                    detail::read_stored<S>(*ds_, offset, count, out);
                } else {
                    S * buffer = scratch<S>(n);
                    detail::read_stored<S>(*ds_, offset, count, buffer);
                    detail::convert<S, T>(buffer, out, n);
                }
            }

            // A streaming consumer reads a 1D array in pieces much smaller than
            // a chunk; without a cache every piece would decode the whole chunk
            // again (100x slower in our measurements for 1M-element chunks).
            // So a read of less than one chunk goes through the last decoded
            // chunk. Larger reads, and arrays of other dimensions, read directly.
            template<class S>
            bool use_cache(const std::size_t n) const {
                return ds_->dimension() == 1 && n < ds_->defaultChunkShape()[0] &&
                       ds_->defaultChunkShape()[0] * sizeof(S) <= max_cached_chunk_bytes;
            }

            // Read [from, from + count) of a 1D array through the cached chunk.
            // The chunk is filled with z5's own readSubarray on the chunk-aligned
            // region, so fill values, edge chunks, n5 and sharding behave as in
            // direct reads. Assumes the array is not modified while open.
            template<class S, class T>
            void read_cached(const std::size_t from, const std::size_t count, T * out) {
                const std::size_t chunk = ds_->defaultChunkShape()[0], total = ds_->shape()[0];
                const std::size_t words = (chunk * sizeof(S) + sizeof(uint64_t) - 1) / sizeof(uint64_t);
                if(cache_.size() < words) {
                    cache_.resize(words);
                    cached_chunk_ = no_chunk;
                }
                S * cache = reinterpret_cast<S *>(cache_.data());
                const std::size_t end = from + count;
                for(std::size_t pos = from; pos < end;) {
                    const std::size_t k = pos / chunk, lo = k * chunk, hi = std::min(lo + chunk, total);
                    if(cached_chunk_ != k) {
                        cached_chunk_ = no_chunk;   // stays invalid if the read throws
                        detail::read_stored<S>(*ds_, Shape(1, lo), Shape(1, hi - lo), cache);
                        cached_chunk_ = k;
                    }
                    const std::size_t to = std::min(end, hi);
                    detail::convert<S, T>(cache + (pos - lo), out + (pos - from), to - pos, pos - from);
                    pos = to;
                }
            }

            // room for n elements of S, kept between reads (8-byte aligned,
            // which fits every S used here)
            template<class S>
            S * scratch(const std::size_t n) {
                const std::size_t words = (n * sizeof(S) + sizeof(uint64_t) - 1) / sizeof(uint64_t);
                if(scratch_.size() < words) {
                    scratch_.resize(words);
                }
                return reinterpret_cast<S *>(scratch_.data());
            }

            static constexpr std::size_t no_chunk = std::numeric_limits<std::size_t>::max();

            std::unique_ptr<z5::Dataset> ds_;
            std::vector<uint64_t> scratch_;
            std::vector<uint64_t> cache_;            // the last decoded chunk, in the stored type
            std::size_t cached_chunk_ = no_chunk;    // its index, or no_chunk
    };

    // All strings of the 1D string array `key` of the store at `path`.
    inline std::vector<std::string> read_strings(const std::string & path, const std::string & key) {
        const auto ds = open_dataset(path, key);
        if(ds->getDtype() != z5::types::vlen_utf8 || ds->dimension() != 1) {
            throw std::invalid_argument("z5: '" + node_path(path, key).string() +
                                        "' is not a 1D array of strings (it is " + dtype_name(ds->getDtype()) +
                                        " with " + std::to_string(ds->dimension()) + " dimensions)");
        }
        const std::size_t n = ds->shape()[0];
        std::vector<std::string> out(n);
        if(n > 0) {
            const z5::multiarray::ArrayView<std::string> view(out.data(), Shape(1, n), Shape(1, 1));
            const Shape offset(1, 0);
            z5::multiarray::readSubarray<std::string>(*ds, view, offset.begin(), 1);
        }
        return out;
    }

}
