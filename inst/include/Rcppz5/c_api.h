/* Rcppz5/c_api.h: read zarr / n5 arrays into caller-owned buffers, and write
 * zarr (v2, v3) arrays from them, without R objects and without compiling z5.
 *
 * This header is plain C (C++17 compatible). It does not include z5, so a
 * package that includes it needs neither C++20 nor the codec libraries, and
 * may keep Rcppz5 in `Suggests`: the functions are looked up at run time with
 * R_GetCCallable() after the Rcppz5 namespace is loaded.
 *
 *   // R side, before any C++ call:  requireNamespace("Rcppz5")
 *   const Rcppz5_api *api = Rcppz5_load_api();      // NULL if incompatible
 *   char err[256];
 *   Rcppz5_array *a = api->open("sample.zarr", "X/data", err, sizeof err);
 *   uint64_t offset[1] = {0}, count[1] = {1024};
 *   float buf[1024];
 *   if (api->read(a, offset, count, RCPPZ5_FLOAT32, buf, err, sizeof err)) {
 *       // err holds the message
 *   }
 *   api->close(a);
 *
 * Unlike the Rcpp-generated <Rcppz5.h> interface, nothing here allocates R
 * objects or calls the R API, and the array is opened once, not on every call.
 *
 * Conventions
 *  - Indices are 0-based. `offset` and `count` have one entry per dimension.
 *  - Output is dense and row-major (C order, like numpy). For a 1D array that
 *    is simply `count[0]` consecutive elements.
 *  - Functions return 0 on success and non-zero on failure, with a message in
 *    `err` (NUL-terminated, truncated to `err_len`); `err` may be NULL.
 *  - A handle is not thread-safe: use one handle per thread.
 *
 * Conversions when reading (stored dtype -> requested type)
 *  - integer -> integer: allowed, every value is range-checked, so an int64
 *    index that does not fit in uint32 is an error, never a silent wrap
 *  - integer or float -> float32 / float64: allowed (may round)
 *  - float -> integer: refused
 *  - complex arrays are not supported here, and string arrays only through
 *    read_strings() and write_strings(). (The rules when writing are at
 *    create_writer().)
 *
 * Compatibility: RCPPZ5_C_API_VERSION changes when an existing field of
 * Rcppz5_api changes; new functions are appended and only grow `size`.
 */
#ifndef RCPPZ5_C_API_H
#define RCPPZ5_C_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RCPPZ5_C_API_VERSION 1

/* numeric element types, for the stored dtype and for requested output */
typedef enum Rcppz5_type {
    RCPPZ5_TYPE_UNSUPPORTED = 0,
    RCPPZ5_INT8 = 1,
    RCPPZ5_INT16 = 2,
    RCPPZ5_INT32 = 3,
    RCPPZ5_INT64 = 4,
    RCPPZ5_UINT8 = 5,
    RCPPZ5_UINT16 = 6,
    RCPPZ5_UINT32 = 7,
    RCPPZ5_UINT64 = 8,
    RCPPZ5_FLOAT32 = 9,
    RCPPZ5_FLOAT64 = 10
} Rcppz5_type;

/* opaque handle to an opened array */
typedef struct Rcppz5_array Rcppz5_array;

/* opaque handle to an array that is being written, see create_writer() */
typedef struct Rcppz5_writer Rcppz5_writer;

/* How new arrays are stored. All-zero fields (and a NULL pointer) are the
 * defaults, so a zero-initialised struct with `size` set will do. */
typedef struct Rcppz5_write_options {
    size_t size;         /* sizeof(Rcppz5_write_options) */
    int zarr_format;     /* 2 or 3; 0 is 2 */
    const char *codec;   /* "raw" (none), "zlib", "gzip", "blosc", "zstd", "bzip2";
                          * with zarr v3 also "lz4" and "xz". NULL or "": zlib for
                          * v2 and gzip for v3. Only the codecs compiled into
                          * Rcppz5 are available. */
    int level;           /* compression level; 0 is the default of the codec */
    int overwrite;       /* non-zero: replace an array that exists at the key */
} Rcppz5_write_options;

typedef struct Rcppz5_api {
    size_t size;   /* sizeof(Rcppz5_api) in the Rcppz5 that provides it */
    int version;   /* RCPPZ5_C_API_VERSION of that Rcppz5 */

    /* Open the zarr (v2, v3) or n5 array `key` in the store at `path`
     * (`key` may be ""). Returns NULL on failure. Release with close(). */
    Rcppz5_array *(*open)(const char *path, const char *key, char *err, size_t err_len);
    void (*close)(Rcppz5_array *array);

    /* number of dimensions */
    size_t (*ndim)(const Rcppz5_array *array);
    /* Write up to `cap` entries of the shape / chunk shape into `out` and
     * return the number of dimensions (0 if the array is a scalar). */
    size_t (*shape)(const Rcppz5_array *array, uint64_t *out, size_t cap);
    size_t (*chunks)(const Rcppz5_array *array, uint64_t *out, size_t cap);
    /* stored element type, RCPPZ5_TYPE_UNSUPPORTED for complex / string / bytes */
    Rcppz5_type (*dtype)(const Rcppz5_array *array);

    /* Read the region [offset, offset + count) into `out`, converted to
     * `out_type` (one of INT32, INT64, UINT32, UINT64, FLOAT32, FLOAT64).
     * `out` must hold count[0] * count[1] * ... elements of that type. */
    int (*read)(Rcppz5_array *array, const uint64_t *offset, const uint64_t *count,
                Rcppz5_type out_type, void *out, char *err, size_t err_len);

    /* ---- Writing. Everything below was appended after the readers. A
     * program built with this header gets NULL from Rcppz5_load_api() from
     * an older Rcppz5, so these pointers can be used without a check. ----
     *
     * Only zarr v2 and v3 on the local file system can be written. */

    /* Streaming a 1D numeric array whose length is not known in advance, as
     * a matrix writer does for the index and value arrays. Create the writer,
     * append pieces, then finalize(). Until finalize() the array on disk is a
     * valid empty array: a writer that is closed without it (an interrupted
     * write) leaves an empty array, never one with a wrong length.
     *
     * `chunk` is the number of elements in a chunk (0: 262144; small chunks
     * make reading slow, one file each); `options` may be NULL. Elements are
     * stored as `dtype` (any numeric type). append() converts from `in_type`:
     * integer -> integer is range-checked, anything -> float is allowed,
     * float -> integer only for whole numbers in range; a value that does not
     * fit is an error, never truncated or wrapped. A failed append() leaves
     * the writer usable with the pieces before it. */
    Rcppz5_writer *(*create_writer)(const char *path, const char *key, Rcppz5_type dtype,
                                    uint64_t chunk, const Rcppz5_write_options *options,
                                    char *err, size_t err_len);
    int (*append)(Rcppz5_writer *writer, Rcppz5_type in_type, const void *in, uint64_t n,
                  char *err, size_t err_len);
    /* write the last chunk and the final shape; calling it again does nothing */
    int (*finalize)(Rcppz5_writer *writer, char *err, size_t err_len);
    /* elements appended so far */
    uint64_t (*writer_size)(const Rcppz5_writer *writer);
    /* release the writer; does not finalize */
    void (*close_writer)(Rcppz5_writer *writer);

    /* Write a 1D array of `n` UTF-8 strings (NUL-terminated) in one go.
     * `chunk` 0: all in one chunk, up to 2^20 strings. `options` may be NULL. */
    int (*write_strings)(const char *path, const char *key, const char *const *values,
                         uint64_t n, uint64_t chunk, const Rcppz5_write_options *options,
                         char *err, size_t err_len);

    /* Create the group `key` and the groups on the way (and the store). */
    int (*create_group)(const char *path, const char *key, int zarr_format,
                        char *err, size_t err_len);

    /* Add attributes to the group or array `key`. `json` is a JSON object:
     * its top-level keys replace those of the same name, the others stay. */
    int (*set_attributes)(const char *path, const char *key, const char *json,
                          char *err, size_t err_len);

    /* Remove the zarr array `key`; groups and anything else are refused. */
    int (*remove_array)(const char *path, const char *key, char *err, size_t err_len);

    /* ---- Reading what BPCells' own matrix layout stores besides numbers ---- */

    /* The attributes of the group or array `key` as a JSON object. *needed is
     * set to the length of the text (without the NUL). If `out` is not NULL
     * and out_len > *needed, the text and a NUL are written to it; if `out`
     * is NULL only the length is reported; if `out` is too small the call
     * fails (so a first call with out = NULL sizes the buffer). */
    int (*get_attributes)(const char *path, const char *key, char *out, size_t out_len,
                          size_t *needed, char *err, size_t err_len);

    /* All strings of the 1D string array `key`, each followed by a NUL, one
     * after the other. *count is their number and *needed the length of the
     * whole in bytes (the NULs included). `out` follows the same rules as in
     * get_attributes (`out_len >= *needed`). A string that contains a NUL
     * is an error. */
    int (*read_strings)(const char *path, const char *key, char *out, size_t out_len,
                        size_t *needed, uint64_t *count, char *err, size_t err_len);
} Rcppz5_api;

#ifdef __cplusplus
}   /* extern "C" */

#include <R_ext/Rdynload.h>

/* The API of the installed Rcppz5, or NULL if it is older than this header.
 * The Rcppz5 namespace must be loaded first (R_GetCCallable fails otherwise),
 * e.g. by calling requireNamespace("Rcppz5") from R before the C++ code runs. */
inline const Rcppz5_api *Rcppz5_load_api() {
    typedef const Rcppz5_api *(*getter_t)(void);
    // a plain static pointer, not a function-local static initialised by the
    // call: R_GetCCallable() raises an R error (a longjmp) if Rcppz5 is not
    // loaded, which must not leave a C++ initialisation guard half-set
    static getter_t get = NULL;
    if (get == NULL) {
        get = reinterpret_cast<getter_t>(R_GetCCallable("Rcppz5", "c_api"));
    }
    const Rcppz5_api *api = get();
    if (api == NULL || api->version != RCPPZ5_C_API_VERSION || api->size < sizeof(Rcppz5_api)) {
        return NULL;
    }
    return api;
}
#endif

#endif /* RCPPZ5_C_API_H */
