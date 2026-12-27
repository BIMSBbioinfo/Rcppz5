// Rcppz5/write.hpp: write zarr (v2, v3) groups, attributes and arrays on the
// local file system with z5.
//
// Like <Rcppz5/read.hpp> this header compiles z5 into the including package
// (C++20 and the codec flags of Rcppz5::CxxFlags()). To write from C++ without
// compiling z5, use the C interface in <Rcppz5/c_api.h>, which is built on
// this header.
//
// What is written: zarr v2 and v3, one file per chunk, not sharded; no n5.
// Indices are 0-based. Dense input is row-major (C order) unless element
// strides are given. Values are converted to the stored type as follows:
// integer -> integer is range-checked, anything -> float is allowed (a finite
// value that overflows float32 is an error), float -> integer is only allowed
// for whole numbers in range. Nothing is ever truncated or wrapped silently.
//
// Arrays whose length is not known in advance (the output of a streaming
// writer) go through AppendWriter: the array on disk is a valid empty array
// until finalize() writes the final shape.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "Rcppz5/buffer.hpp"

namespace Rcppz5 {

    // How a new array is stored.
    struct WriteOptions {
        int zarr_format = 2;                 // 2 or 3
        std::string codec;                   // "" is zlib for v2 and gzip for v3; "raw" is none
        int level = -1;                      // -1: the default of the codec
        std::string blosc_cname = "lz4";     // blosc only
        int blosc_shuffle = 1;               // blosc only: 0 none, 1 byte, 2 bit
        std::string dimension_separator;     // "" is "." for v2 and "/" for v3
        double fill_value = 0;
        std::vector<std::optional<std::string>> dimension_names;   // v3 only
    };

    // elements per chunk when the caller does not choose: 2^18, which is 2 MB
    // of float64. (Small chunks are slow to read: one file each.)
    inline constexpr std::size_t default_chunk_elements = std::size_t(1) << 18;

    namespace detail {

        enum class NodeKind {missing, plain, group, array, n5};

        struct Node {
            NodeKind kind;
            int zarr_format;   // 2, 3, or 0 for plain directories and n5
        };

        inline const char * format_name(const int zarr_format) {
            return zarr_format == 2 ? "zarr v2" : zarr_format == 3 ? "zarr v3" : "n5";
        }

        inline void check_format(const int zarr_format) {
            if(zarr_format != 2 && zarr_format != 3) {
                throw std::invalid_argument("z5: 'zarr_format' must be 2 or 3 (n5 cannot be written)");
            }
        }

        // what the directory `p` is: a zarr group or array (of which format), an n5 node, a plain directory, nothing
        inline Node inspect_node(const std::filesystem::path & p) {
            namespace fs = std::filesystem;
            if(!fs::exists(p)) {
                return {NodeKind::missing, 0};
            }
            if(!fs::is_directory(p)) {
                throw std::runtime_error("z5: '" + p.string() + "' is a file, not a directory");
            }
            if(fs::exists(p / ".zarray")) {
                return {NodeKind::array, 2};
            }
            if(fs::exists(p / ".zgroup")) {
                return {NodeKind::group, 2};
            }
            if(fs::exists(p / "zarr.json")) {
                std::ifstream file(p / "zarr.json");
                const auto j = nlohmann::json::parse(file, nullptr, false);
                if(j.is_discarded() || !j.is_object()) {
                    throw std::runtime_error("z5: '" + (p / "zarr.json").string() + "' is not valid JSON");
                }
                const auto type = j.find("node_type");
                if(type != j.end() && type->is_string() && *type == "array") {
                    return {NodeKind::array, 3};
                }
                if(type != j.end() && type->is_string() && *type == "group") {
                    return {NodeKind::group, 3};
                }
                throw std::runtime_error("z5: '" + (p / "zarr.json").string() + "' has no node_type 'array' or 'group'");
            }
            if(fs::exists(p / "attributes.json")) {
                return {NodeKind::n5, 0};
            }
            return {NodeKind::plain, 0};
        }

        // The components of a key such as "obs/_index". Empty components
        // ("a//b", a trailing "/") are dropped; ".", ".." and the names of
        // metadata files are refused, so that a key cannot leave its store or
        // overwrite metadata.
        inline std::vector<std::string> split_key(const std::string & key) {
            std::vector<std::string> parts;
            std::size_t pos = 0;
            while(pos <= key.size()) {
                const std::size_t next = key.find('/', pos);
                const std::size_t end = next == std::string::npos ? key.size() : next;
                const std::string part = key.substr(pos, end - pos);
                if(!part.empty()) {
                    if(part == "." || part == ".." || part == ".zarray" || part == ".zgroup" ||
                       part == ".zattrs" || part == "zarr.json" || part.find('\\') != std::string::npos) {
                        throw std::invalid_argument("z5: the key '" + key + "' has the component '" + part +
                                                    "', which is not allowed");
                    }
                    parts.push_back(part);
                }
                if(next == std::string::npos) {
                    break;
                }
                pos = next + 1;
            }
            return parts;
        }

        // the directory of the node `key` of the store at `path`
        inline std::filesystem::path node_for_write(const std::string & path, const std::string & key) {
            if(path.empty()) {
                throw std::invalid_argument("z5: 'path' must not be empty");
            }
            auto node = node_path(path);
            for(const auto & part : split_key(key)) {
                node /= part;
            }
            return node;
        }

        // make `p` a group of the given format: create it, or add the group
        // metadata to a plain directory; an existing group must be of the same format
        inline void ensure_group(const std::filesystem::path & p, const int zarr_format) {
            const Node node = inspect_node(p);
            switch(node.kind) {
                case NodeKind::array:
                    throw std::runtime_error("z5: '" + p.string() + "' is an array, not a group");
                case NodeKind::n5:
                    throw std::runtime_error("z5: '" + p.string() + "' is an n5 node (n5 cannot be written)");
                case NodeKind::group:
                    if(node.zarr_format != zarr_format) {
                        throw std::runtime_error("z5: '" + p.string() + "' is a " + format_name(node.zarr_format) +
                                                 " group, so a " + format_name(zarr_format) + " node cannot go in it");
                    }
                    return;
                case NodeKind::missing:
                    std::filesystem::create_directories(p);
                    [[fallthrough]];
                case NodeKind::plain: {
                    const z5::filesystem::handle::Group group(p, z5::FileMode::a);
                    z5::filesystem::writeMetadata(group, z5::Metadata(true, zarr_format));
                    return;
                }
            }
        }

        // The directory for a new array: the store and the groups on the way
        // are created, an array that is overwritten is removed. Anything else
        // that exists there is an error.
        inline std::filesystem::path prepare_array_node(const std::string & path, const std::string & key,
                                                        const int zarr_format, const bool overwrite) {
            namespace fs = std::filesystem;
            check_format(zarr_format);
            const auto parts = split_key(key);
            fs::path node = node_for_write(path, "");
            if(!parts.empty()) {
                ensure_group(node, zarr_format);
                for(std::size_t i = 0; i + 1 < parts.size(); ++i) {
                    node /= parts[i];
                    ensure_group(node, zarr_format);
                }
                node /= parts.back();
            }
            const Node existing = inspect_node(node);
            switch(existing.kind) {
                case NodeKind::missing:
                    break;
                case NodeKind::array:
                    if(!overwrite) {
                        throw std::runtime_error("z5: the array '" + node.string() + "' exists already (use overwrite = TRUE)");
                    }
                    fs::remove_all(node);
                    break;
                case NodeKind::plain:
                    // chunk files left in it would be read as chunks of the new array
                    if(!fs::is_empty(node)) {
                        throw std::runtime_error("z5: '" + node.string() + "' exists, is not empty and is not a zarr array");
                    }
                    fs::remove(node);
                    break;
                default:
                    throw std::runtime_error("z5: '" + node.string() + "' is a group (or an n5 node), not an array");
            }
            return node;
        }

        // remove the directory of an array that could not be created (it did
        // not exist before, see prepare_array_node); never throws
        inline void discard_node(const std::filesystem::path & node) noexcept {
            std::error_code ec;
            std::filesystem::remove_all(node, ec);
        }

        inline void check_level(const std::string & codec, const int level) {
            if(level < 0) {
                return;
            }
            int lo = 0, hi = 9;
            if(codec == "zstd") {lo = 1; hi = 22;}
            else if(codec == "bzip2") {lo = 1; hi = 9;}
            else if(codec == "lz4") {lo = 1; hi = 65537;}   // the acceleration
            if(level < lo || level > hi) {
                throw std::invalid_argument("z5: the level of '" + codec + "' must be between " + std::to_string(lo) +
                                            " and " + std::to_string(hi) + ", not " + std::to_string(level));
            }
        }

        // the compressor name for the options, which must be compiled in
        inline std::string resolve_codec(const WriteOptions & o) {
            const std::string codec = o.codec.empty() ? (o.zarr_format == 3 ? "gzip" : "zlib") : o.codec;
            if(codec != "raw") {
                const auto available = z5::getAvailableCodecs();
                const auto it = available.find(codec);
                if(it == available.end()) {
                    throw std::invalid_argument("z5: unknown codec '" + codec +
                                                "' (use raw, zlib, gzip, blosc, zstd, lz4, bzip2 or xz)");
                }
                if(!it->second) {
                    throw std::runtime_error("z5: the codec '" + codec + "' was not compiled into Rcppz5 (see z5_codecs())");
                }
            }
            // zarr v2 has no xz in z5, and z5's lz4 chunks are not the numcodecs
            // lz4 format, so zarr-python cannot read them (tested): blosc does
            // lz4 for v2. Both work for zarr v3.
            if(o.zarr_format == 2 && (codec == "lz4" || codec == "xz")) {
                throw std::invalid_argument("z5: the codec '" + codec + "' can only be written with zarr_format = 3" +
                                            (codec == "lz4" ? " (for zarr v2 use blosc, with cname 'lz4')" : ""));
            }
            check_level(codec, o.level);
            return codec;
        }

        inline z5::DatasetOptions dataset_options(const WriteOptions & o, const std::size_t ndim) {
            check_format(o.zarr_format);
            z5::DatasetOptions opt;
            opt.zarrFormat = o.zarr_format;
            opt.zarrDelimiter = !o.dimension_separator.empty() ? o.dimension_separator
                                : o.zarr_format == 3 ? "/" : ".";
            opt.compressor = resolve_codec(o);
            if(opt.compressor == "blosc") {
                if(o.blosc_shuffle < 0 || o.blosc_shuffle > 2) {
                    throw std::invalid_argument("z5: the blosc shuffle must be 0 (none), 1 (byte) or 2 (bit)");
                }
                opt.compressionOptions["codec"] = o.blosc_cname;
                opt.compressionOptions["shuffle"] = o.blosc_shuffle;
                if(o.level >= 0) {
                    opt.compressionOptions["level"] = o.level;
                }
            } else if(opt.compressor != "raw" && o.level >= 0) {
                opt.compressionOptions["level"] = o.level;
            }
            opt.fillValue = o.fill_value;
            if(!o.dimension_names.empty()) {
                if(o.zarr_format != 3) {
                    throw std::invalid_argument("z5: dimension names need zarr_format = 3");
                }
                if(o.dimension_names.size() != ndim) {
                    throw std::invalid_argument("z5: " + std::to_string(o.dimension_names.size()) +
                                                " dimension names for an array with " + std::to_string(ndim) + " dimensions");
                }
                opt.dimensionNames = o.dimension_names;
            }
            return opt;
        }

        template<class S>
        constexpr const char * type_name() {
            if constexpr(std::is_same_v<S, int8_t>) return "int8";
            else if constexpr(std::is_same_v<S, int16_t>) return "int16";
            else if constexpr(std::is_same_v<S, int32_t>) return "int32";
            else if constexpr(std::is_same_v<S, int64_t>) return "int64";
            else if constexpr(std::is_same_v<S, uint8_t>) return "uint8";
            else if constexpr(std::is_same_v<S, uint16_t>) return "uint16";
            else if constexpr(std::is_same_v<S, uint32_t>) return "uint32";
            else if constexpr(std::is_same_v<S, uint64_t>) return "uint64";
            else if constexpr(std::is_same_v<S, float>) return "float32";
            else return "float64";
        }

        // call f(tag<T>{}) for the C++ type T of an input of the given type
        template<class F>
        inline void dispatch_in(const Rcppz5_type type, F && f) {
            switch(type) {
                case RCPPZ5_INT8:    f(tag<int8_t>{}); break;
                case RCPPZ5_INT16:   f(tag<int16_t>{}); break;
                case RCPPZ5_INT32:   f(tag<int32_t>{}); break;
                case RCPPZ5_INT64:   f(tag<int64_t>{}); break;
                case RCPPZ5_UINT8:   f(tag<uint8_t>{}); break;
                case RCPPZ5_UINT16:  f(tag<uint16_t>{}); break;
                case RCPPZ5_UINT32:  f(tag<uint32_t>{}); break;
                case RCPPZ5_UINT64:  f(tag<uint64_t>{}); break;
                case RCPPZ5_FLOAT32: f(tag<float>{}); break;
                case RCPPZ5_FLOAT64: f(tag<double>{}); break;
                default:
                    throw std::invalid_argument("z5: unsupported element type of the input");
            }
        }

        // in[0, n) to out[0, n) for writing, with the rules at the top of this
        // file. `base` is the position of in[0] in the input, for the message.
        template<class T, class S>
        inline void convert_for_write(const T * in, S * out, const std::size_t n, const std::size_t base = 0) {
            const auto fail = [&](const std::size_t i, const char * why) {
                std::string value;
                if constexpr(std::is_floating_point_v<T>) {
                    char text[40];
                    std::snprintf(text, sizeof text, "%.17g", static_cast<double>(in[i]));
                    value = text;
                } else {
                    value = std::to_string(in[i]);
                }
                throw std::range_error("z5: the value " + value + " at position " + std::to_string(base + i + 1) +
                                       " of the input " + why + " " + type_name<S>());
            };
            if constexpr(std::is_same_v<T, S>) {
                std::copy(in, in + n, out);
            } else if constexpr(std::is_integral_v<T> && std::is_integral_v<S>) {
                for(std::size_t i = 0; i < n; ++i) {
                    if(!std::in_range<S>(in[i])) {
                        fail(i, "does not fit");
                    }
                    out[i] = static_cast<S>(in[i]);
                }
            } else if constexpr(std::is_integral_v<T>) {
                for(std::size_t i = 0; i < n; ++i) {
                    out[i] = static_cast<S>(in[i]);
                }
            } else if constexpr(std::is_floating_point_v<S>) {
                for(std::size_t i = 0; i < n; ++i) {
                    out[i] = static_cast<S>(in[i]);
                    if(std::isfinite(in[i]) && !std::isfinite(out[i])) {
                        fail(i, "does not fit");
                    }
                }
            } else {
                // floating point to integer: whole numbers in range only (NaN fails too)
                const double hi = std::ldexp(1.0, std::numeric_limits<S>::digits);
                const double lo = std::is_signed_v<S> ? -hi : 0.0;
                for(std::size_t i = 0; i < n; ++i) {
                    const double v = static_cast<double>(in[i]);
                    if(!(v >= lo && v < hi) || v != std::floor(v)) {
                        fail(i, "is not a whole number that fits");
                    }
                    out[i] = static_cast<S>(v);
                }
            }
        }

        inline void check_region(const Shape & shape, const Shape & offset, const Shape & count) {
            if(offset.size() != shape.size() || count.size() != shape.size()) {
                throw std::invalid_argument("z5: the region has " + std::to_string(offset.size()) + " / " +
                                            std::to_string(count.size()) + " entries for an array with " +
                                            std::to_string(shape.size()) + " dimensions");
            }
            for(std::size_t d = 0; d < shape.size(); ++d) {
                if(offset[d] > shape[d] || count[d] > shape[d] - offset[d]) {
                    throw std::out_of_range("z5: the region exceeds the array in dimension " + std::to_string(d + 1) +
                                            " (offset " + std::to_string(offset[d]) + ", count " + std::to_string(count[d]) +
                                            ", extent " + std::to_string(shape[d]) + ")");
                }
            }
        }

        template<class S, class T>
        inline void write_typed(const z5::Dataset & ds, const Shape & offset, const Shape & count,
                                const Shape & strides, const T * in, const int n_threads) {
            if constexpr(std::is_same_v<S, T>) {
                const z5::multiarray::ConstArrayView<S> view(in, count, strides);
                z5::multiarray::writeSubarray<S>(ds, view, offset.begin(), n_threads);
            } else {
                // a dense block converts in memory order, whatever its strides
                std::vector<S> buffer(n_elements(count));
                convert_for_write<T, S>(in, buffer.data(), buffer.size());
                const z5::multiarray::ConstArrayView<S> view(buffer.data(), count, strides);
                z5::multiarray::writeSubarray<S>(ds, view, offset.begin(), n_threads);
            }
        }

        // the dtype names of z5 for the element types of c_api.h
        inline std::string dtype_string(const Rcppz5_type type) {
            switch(type) {
                case RCPPZ5_INT8:    return "int8";
                case RCPPZ5_INT16:   return "int16";
                case RCPPZ5_INT32:   return "int32";
                case RCPPZ5_INT64:   return "int64";
                case RCPPZ5_UINT8:   return "uint8";
                case RCPPZ5_UINT16:  return "uint16";
                case RCPPZ5_UINT32:  return "uint32";
                case RCPPZ5_UINT64:  return "uint64";
                case RCPPZ5_FLOAT32: return "float32";
                case RCPPZ5_FLOAT64: return "float64";
                default:
                    throw std::invalid_argument("z5: unsupported element type");
            }
        }

        // the directory handle of a new array, writable
        inline z5::filesystem::handle::Dataset dataset_handle(const std::filesystem::path & node,
                                                              const z5::DatasetMetadata & metadata) {
            const z5::filesystem::handle::File root(node.parent_path(), z5::FileMode::a);
            return z5::filesystem::handle::Dataset(root, node.filename().string(), metadata.zarrDelimiter,
                                                   metadata.zarrFormat, metadata.chunkKeyEncoding);
        }

        inline void check_chunks(const Shape & shape, const Shape & chunks) {
            if(shape.empty()) {
                throw std::invalid_argument("z5: arrays need at least one dimension");
            }
            if(chunks.size() != shape.size()) {
                throw std::invalid_argument("z5: " + std::to_string(chunks.size()) + " chunk sizes for an array with " +
                                            std::to_string(shape.size()) + " dimensions");
            }
            for(const auto c : chunks) {
                if(c < 1) {
                    throw std::invalid_argument("z5: chunk sizes must be at least 1");
                }
            }
        }

    }

    // Chunk sizes for an array of the given shape: the whole array if it has
    // at most `target` elements, otherwise the largest dimension is halved
    // until a chunk does.
    inline Shape default_chunks(const Shape & shape, const std::size_t target = default_chunk_elements) {
        Shape chunks(shape);
        for(auto & c : chunks) {
            c = std::max<std::size_t>(c, 1);
        }
        if(chunks.size() == 1) {
            chunks[0] = std::min(chunks[0], target);
            return chunks;
        }
        while(n_elements(chunks) > target) {
            const auto largest = std::max_element(chunks.begin(), chunks.end());
            *largest = (*largest + 1) / 2;
        }
        return chunks;
    }

    // Create the group `key` (and the groups on the way, and the store) in the
    // store at `path`. Existing groups are kept; a plain directory becomes a
    // group; a group of the other zarr format is an error.
    inline void create_group(const std::string & path, const std::string & key = "", const int zarr_format = 2) {
        detail::check_format(zarr_format);
        auto node = detail::node_for_write(path, "");
        detail::ensure_group(node, zarr_format);
        for(const auto & part : detail::split_key(key)) {
            node /= part;
            detail::ensure_group(node, zarr_format);
        }
    }

    // Add attributes to the group or array `key`: top-level keys of `attributes`
    // replace those of the same name and the others are kept.
    inline void write_attributes(const std::string & path, const std::string & key, const nlohmann::json & attributes) {
        if(!attributes.is_object()) {
            throw std::invalid_argument("z5: attributes must be a JSON object (a named list)");
        }
        const auto node = detail::node_for_write(path, key);
        const detail::Node info = detail::inspect_node(node);
        if(info.kind == detail::NodeKind::n5) {
            throw std::runtime_error("z5: '" + node.string() + "' is an n5 node (n5 cannot be written)");
        }
        if(info.kind != detail::NodeKind::group && info.kind != detail::NodeKind::array) {
            throw std::runtime_error("z5: '" + node.string() + "' is not a zarr group or array");
        }
        if(info.kind == detail::NodeKind::group && info.zarr_format == 2) {
            const z5::filesystem::handle::Group group(node, z5::FileMode::a);
            z5::writeAttributes(group, attributes);
        } else {
            // arrays, and v3 groups: their attributes live in the same metadata file
            const z5::filesystem::handle::Dataset handle(node, z5::FileMode::a);
            z5::writeAttributes(handle, attributes);
        }
    }

    // Remove the consolidated metadata of the group `key`: the `.zmetadata` file
    // (zarr v2) or the `consolidated_metadata` entry of `zarr.json` (zarr v3).
    // It is a copy of the metadata of the nodes below the group, taken when it was
    // made, so it is out of date once a node is added; a reader that trusts it
    // does not see the new node. Returns whether there was any.
    inline bool remove_consolidated_metadata(const std::string & path, const std::string & key = "") {
        namespace fs = std::filesystem;
        const auto node = detail::node_for_write(path, key);
        const detail::Node info = detail::inspect_node(node);
        if(info.kind != detail::NodeKind::group) {
            throw std::runtime_error("z5: '" + node.string() + "' is not a zarr group");
        }
        if(info.zarr_format == 2) {
            const auto file = node / ".zmetadata";
            return fs::exists(file) && fs::remove(file);
        }
        const auto file = node / "zarr.json";
        nlohmann::json j;
        {
            std::ifstream in(file);
            j = nlohmann::json::parse(in, nullptr, false);
        }
        if(j.is_discarded() || !j.is_object()) {
            throw std::runtime_error("z5: '" + file.string() + "' is not valid JSON");
        }
        if(j.erase("consolidated_metadata") == 0) {
            return false;
        }
        const auto temporary = node / "zarr.json.tmp";
        {
            std::ofstream out(temporary);
            out << j.dump(2) << "\n";
            if(!out) {
                fs::remove(temporary);
                throw std::runtime_error("z5: could not write '" + file.string() + "'");
            }
        }
        fs::rename(temporary, file);
        return true;
    }

    // Remove the zarr array `key`. Groups, and anything that is not a zarr
    // array, are refused.
    inline void remove_array(const std::string & path, const std::string & key) {
        const auto node = detail::node_for_write(path, key);
        if(detail::inspect_node(node).kind != detail::NodeKind::array) {
            throw std::runtime_error("z5: '" + node.string() + "' is not a zarr array");
        }
        std::filesystem::remove_all(node);
    }

    // Create the array `key` of the store at `path` with the given z5 dtype
    // name ("float64", "uint32", "string", ...), shape and chunk shape, and open
    // it for writing. Chunks that are never written read as the fill value.
    inline std::unique_ptr<z5::Dataset> create_dataset(const std::string & path, const std::string & key,
                                                       const std::string & dtype, const Shape & shape,
                                                       const Shape & chunks, const WriteOptions & options = WriteOptions(),
                                                       const bool overwrite = false) {
        detail::check_chunks(shape, chunks);
        const auto dataset_options = detail::dataset_options(options, shape.size());
        const auto node = detail::prepare_array_node(path, key, options.zarr_format, overwrite);
        z5::DatasetMetadata metadata;
        z5::createDatasetMetadata(dtype, shape, chunks, true, dataset_options, metadata);
        const auto handle = detail::dataset_handle(node, metadata);
        try {
            handle.create();
            z5::filesystem::writeMetadata(handle, metadata);
        } catch(...) {
            detail::discard_node(node);   // no half-made array
            throw;
        }
        return z5::filesystem::factory_detail::makeDataset(handle, metadata);
    }

    // Write the dense block `in` to the region [offset, offset + count) of a
    // numeric array. The block has one element per entry of `count`, laid out
    // with the given element strides, in the type `in_type`.
    inline void write_region(const z5::Dataset & ds, const Shape & offset, const Shape & count,
                             const Shape & strides, const Rcppz5_type in_type, const void * in,
                             const int n_threads = 1) {
        detail::check_region(ds.shape(), offset, count);
        if(strides.size() != count.size()) {
            throw std::invalid_argument("z5: the strides need one entry per dimension");
        }
        if(n_elements(count) == 0) {
            return;
        }
        detail::dispatch_stored(ds.getDtype(), [&](auto stored) {
            using S = typename decltype(stored)::type;
            detail::dispatch_in(in_type, [&](auto given) {
                using T = typename decltype(given)::type;
                detail::write_typed<S, T>(ds, offset, count, strides, static_cast<const T *>(in), n_threads);
            });
        });
    }

    // `n` values of `in_type` converted to the numeric type `stored`, with the
    // rules at the top of this file. Converting before the array is created
    // finds a value that does not fit while nothing has been touched yet.
    inline std::vector<char> convert_values(const Rcppz5_type in_type, const void * in, const std::size_t n,
                                            const Rcppz5_type stored) {
        std::vector<char> out;
        detail::dispatch_in(stored, [&](auto to) {
            using S = typename decltype(to)::type;
            out.resize(n * sizeof(S));
            detail::dispatch_in(in_type, [&](auto from) {
                using T = typename decltype(from)::type;
                detail::convert_for_write<T, S>(static_cast<const T *>(in), reinterpret_cast<S *>(out.data()), n);
            });
        });
        return out;
    }

    // Write strings to the region of a "string" array, from a block laid out with the given strides.
    inline void write_strings_region(const z5::Dataset & ds, const Shape & offset, const Shape & count,
                                     const Shape & strides, const std::string * in, const int n_threads = 1) {
        if(ds.getDtype() != z5::types::vlen_utf8) {
            throw std::invalid_argument("z5: the array is of type " + dtype_name(ds.getDtype()) + ", not string");
        }
        detail::check_region(ds.shape(), offset, count);
        if(strides.size() != count.size()) {
            throw std::invalid_argument("z5: the strides need one entry per dimension");
        }
        if(n_elements(count) == 0) {
            return;
        }
        const z5::multiarray::ConstArrayView<std::string> view(in, count, strides);
        z5::multiarray::writeSubarray<std::string>(ds, view, offset.begin(), n_threads);
    }

    // Write a 1D array of strings in one go. `chunk` 0: one chunk for up to 2^20 strings.
    inline void write_strings(const std::string & path, const std::string & key,
                              const std::vector<std::string> & values, std::size_t chunk = 0,
                              const WriteOptions & options = WriteOptions(), const bool overwrite = false) {
        const std::size_t n = values.size();
        if(chunk == 0) {
            chunk = std::max<std::size_t>(1, std::min<std::size_t>(n, std::size_t(1) << 20));
        }
        const auto ds = create_dataset(path, key, "string", Shape(1, n), Shape(1, chunk), options, overwrite);
        write_strings_region(*ds, Shape(1, 0), Shape(1, n), Shape(1, 1), values.data());
    }

    // A 1D numeric array that is written front to back in pieces, when its
    // final length is not known in advance. Until finalize() the array on
    // disk is a valid empty array (shape 0) and the chunks written so far
    // are not part of it; finalize() writes the last chunk and the final
    // shape. A writer that is destroyed without finalize() leaves that empty
    // array behind.
    class AppendWriter {
        public:
            virtual ~AppendWriter() = default;
            // add n elements of the type `in_type`, converting them to the stored type
            virtual void append(Rcppz5_type in_type, const void * in, std::uint64_t n) = 0;
            virtual void finalize() = 0;
            // elements appended so far
            virtual std::uint64_t size() const = 0;
    };

    namespace detail {

        template<class S>
        class AppendWriterImpl final : public AppendWriter {
            public:
                AppendWriterImpl(std::unique_ptr<z5::Dataset> ds, z5::filesystem::handle::Dataset handle,
                                 std::string dtype, const std::size_t chunk, z5::DatasetOptions options)
                    : ds_(std::move(ds)), handle_(std::move(handle)), dtype_(std::move(dtype)),
                      chunk_(chunk), options_(std::move(options)), buffer_(chunk) {}

                void append(const Rcppz5_type in_type, const void * in, const std::uint64_t n) override {
                    if(finalized_) {
                        throw std::logic_error("z5: the writer has been finalized");
                    }
                    dispatch_in(in_type, [&](auto given) {
                        using T = typename decltype(given)::type;
                        append_typed<T>(static_cast<const T *>(in), static_cast<std::size_t>(n));
                    });
                }

                void finalize() override {
                    if(finalized_) {
                        return;
                    }
                    if(fill_ > 0) {
                        std::fill(buffer_.begin() + fill_, buffer_.end(), S());   // zarr stores edge chunks in full
                        write_chunk(buffer_.data());
                        fill_ = 0;
                    }
                    z5::DatasetMetadata metadata;
                    z5::createDatasetMetadata(dtype_, Shape(1, total_), Shape(1, chunk_), true, options_, metadata);
                    z5::filesystem::writeMetadata(handle_, metadata);
                    finalized_ = true;
                }

                std::uint64_t size() const override {return total_;}

            private:
                void write_chunk(const S * data) {
                    ds_->writeChunk(Shape(1, next_), data);
                    ++next_;
                }

                template<class T>
                void append_typed(const T * in, std::size_t n) {
                    while(n > 0) {
                        if constexpr(std::is_same_v<T, S>) {
                            // whole chunks go straight from the input
                            if(fill_ == 0 && n >= chunk_) {
                                write_chunk(in);
                                total_ += chunk_;
                                in += chunk_;
                                n -= chunk_;
                                continue;
                            }
                        }
                        const std::size_t take = std::min(chunk_ - fill_, n);
                        convert_for_write<T, S>(in, buffer_.data() + fill_, take, total_);
                        fill_ += take;
                        total_ += take;
                        in += take;
                        n -= take;
                        if(fill_ == chunk_) {
                            write_chunk(buffer_.data());
                            fill_ = 0;
                        }
                    }
                }

                std::unique_ptr<z5::Dataset> ds_;   // opened with a provisional shape: see create_append_writer
                z5::filesystem::handle::Dataset handle_;
                std::string dtype_;
                std::size_t chunk_;
                z5::DatasetOptions options_;
                std::vector<S> buffer_;             // the chunk being filled
                std::size_t fill_ = 0;              // elements in it
                std::size_t next_ = 0;              // index of the next chunk
                std::uint64_t total_ = 0;
                bool finalized_ = false;
        };

    }

    // Create the 1D numeric array `key` of the store at `path` for streaming.
    // `chunk` 0 is the default size. z5 only writes chunks that lie inside the
    // shape in its metadata, so the writer opens the array with a provisional
    // shape that exists only in memory (2^40 elements), while the metadata on
    // disk says that the array is empty until finalize().
    inline std::unique_ptr<AppendWriter> create_append_writer(const std::string & path, const std::string & key,
                                                              const Rcppz5_type dtype, std::uint64_t chunk = 0,
                                                              const WriteOptions & options = WriteOptions(),
                                                              const bool overwrite = false) {
        constexpr std::uint64_t max_chunk = std::uint64_t(1) << 32;
        constexpr std::size_t provisional = std::size_t(1) << 40;
        if(chunk == 0) {
            chunk = default_chunk_elements;
        }
        if(chunk > max_chunk) {
            throw std::invalid_argument("z5: the chunk size must be at most 2^32 elements");
        }
        const std::string dtype_name = detail::dtype_string(dtype);
        const auto dataset_options = detail::dataset_options(options, 1);
        const auto node = detail::prepare_array_node(path, key, options.zarr_format, overwrite);

        z5::DatasetMetadata on_disk, in_memory;
        z5::createDatasetMetadata(dtype_name, Shape(1, 0), Shape(1, chunk), true, dataset_options, on_disk);
        z5::createDatasetMetadata(dtype_name, Shape(1, provisional), Shape(1, chunk), true, dataset_options, in_memory);
        const auto handle = detail::dataset_handle(node, on_disk);
        try {
            handle.create();
            z5::filesystem::writeMetadata(handle, on_disk);
        } catch(...) {
            detail::discard_node(node);   // no half-made array
            throw;
        }
        auto ds = z5::filesystem::factory_detail::makeDataset(handle, in_memory);

        std::unique_ptr<AppendWriter> writer;
        detail::dispatch_in(dtype, [&](auto tagged) {
            using S = typename decltype(tagged)::type;
            writer = std::make_unique<detail::AppendWriterImpl<S>>(std::move(ds), handle, dtype_name,
                                                                   static_cast<std::size_t>(chunk), dataset_options);
        });
        return writer;
    }

    // An R value as JSON, for attributes: NULL is null; a named list is an
    // object, an unnamed one an array; atomic vectors of length 1 are scalars
    // (wrap in I() to get an array) and longer ones arrays; NA is null; numbers
    // that are whole are written as integers. Factors, arrays with dim and
    // infinite numbers are refused.
    inline nlohmann::json r_to_json(SEXP x) {
        using json = nlohmann::json;
        if(Rf_isNull(x)) {
            return json(nullptr);
        }
        if(Rf_isFactor(x) || !Rf_isNull(Rf_getAttrib(x, R_DimSymbol))) {
            throw std::invalid_argument("z5: factors and arrays with dim cannot be stored as attributes");
        }
        const R_xlen_t n = Rf_xlength(x);
        const bool scalar = n == 1 && !Rf_inherits(x, "AsIs");
        const auto collect = [&](auto item) -> json {
            if(scalar) {
                return item(R_xlen_t(0));
            }
            json out = json::array();
            for(R_xlen_t i = 0; i < n; ++i) {
                out.push_back(item(i));
            }
            return out;
        };
        switch(TYPEOF(x)) {
            case LGLSXP:
                return collect([&](const R_xlen_t i) -> json {
                    const int v = LOGICAL(x)[i];
                    return v == NA_LOGICAL ? json(nullptr) : json(v != 0);
                });
            case INTSXP:
                return collect([&](const R_xlen_t i) -> json {
                    const int v = INTEGER(x)[i];
                    return v == NA_INTEGER ? json(nullptr) : json(v);
                });
            case REALSXP:
                return collect([&](const R_xlen_t i) -> json {
                    const double v = REAL(x)[i];
                    if(ISNA(v)) {
                        return json(nullptr);
                    }
                    if(!std::isfinite(v)) {
                        throw std::invalid_argument("z5: NaN and infinite numbers cannot be stored as attributes");
                    }
                    if(v == std::floor(v) && std::fabs(v) < 9007199254740992.0) {
                        return json(static_cast<std::int64_t>(v));
                    }
                    return json(v);
                });
            case STRSXP:
                return collect([&](const R_xlen_t i) -> json {
                    const SEXP s = STRING_ELT(x, i);
                    return s == NA_STRING ? json(nullptr) : json(std::string(Rf_translateCharUTF8(s)));
                });
            case VECSXP: {
                const SEXP names = Rf_getAttrib(x, R_NamesSymbol);
                if(Rf_isNull(names)) {
                    json out = json::array();
                    for(R_xlen_t i = 0; i < n; ++i) {
                        out.push_back(r_to_json(VECTOR_ELT(x, i)));
                    }
                    return out;
                }
                json out = json::object();
                for(R_xlen_t i = 0; i < n; ++i) {
                    const SEXP name = STRING_ELT(names, i);
                    if(name == NA_STRING || *Rf_translateCharUTF8(name) == '\0') {
                        throw std::invalid_argument("z5: every element of a named list of attributes needs a name");
                    }
                    out[Rf_translateCharUTF8(name)] = r_to_json(VECTOR_ELT(x, i));
                }
                return out;
            }
            default:
                throw std::invalid_argument("z5: this type of R object cannot be stored as an attribute");
        }
    }

}
