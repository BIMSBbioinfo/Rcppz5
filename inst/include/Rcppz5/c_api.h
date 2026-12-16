/* Rcppz5/c_api.h: read zarr / n5 arrays into caller-owned buffers, without R
 * objects and without compiling z5.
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
 * Conversions (stored dtype -> requested type)
 *  - integer -> integer: allowed, every value is range-checked, so an int64
 *    index that does not fit in uint32 is an error, never a silent wrap
 *  - integer or float -> float32 / float64: allowed (may round)
 *  - float -> integer: refused
 *  - complex and string arrays are not supported here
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
