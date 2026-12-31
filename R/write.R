z5_dtypes <- c("int8", "int16", "int32", "int64", "uint8", "uint16", "uint32",
               "uint64", "float32", "float64", "string")
z5_write_codecs <- c("raw", "zlib", "gzip", "blosc", "zstd", "lz4", "bzip2", "xz")

check_string <- function(x, what) {
  if (!is.character(x) || length(x) != 1L || is.na(x)) {
    stop("'", what, "' must be a single string", call. = FALSE)
  }
}

check_flag <- function(x, what) {
  if (!is.logical(x) || length(x) != 1L || is.na(x)) {
    stop("'", what, "' must be TRUE or FALSE", call. = FALSE)
  }
}

check_zarr_format <- function(zarr_format) {
  if (!is.numeric(zarr_format) || length(zarr_format) != 1L ||
      !(zarr_format %in% c(2, 3))) {
    stop("'zarr_format' must be 2 or 3 (n5 cannot be written)", call. = FALSE)
  }
  as.integer(zarr_format)
}

#' Create a zarr group
#'
#' Creates the group `key` in the zarr store at `path`, with the groups on the
#' way and the store itself. Groups that exist are left as they are, and a
#' plain directory becomes a group. [z5_write()] creates the groups of its
#' arrays, so this is only needed for empty groups or to set attributes.
#'
#' @param path Path of the zarr store (a directory), created if it does not
#'   exist.
#' @param key Path of the group inside the store, e.g. `"obsm"`; `""` for the
#'   store itself.
#' @param zarr_format 2 or 3. A store holds one format: a group of the other
#'   format on the way is an error.
#' @return `path`, invisibly.
#' @seealso [z5_write()], [z5_set_attributes()]
#' @examples
#' store <- tempfile(fileext = ".zarr")
#' z5_create_group(store, "images")
#' @export
z5_create_group <- function(path, key = "", zarr_format = 2L) {
  check_string(path, "path")
  check_string(key, "key")
  .z5_create_group(path, key, check_zarr_format(zarr_format))
  invisible(path)
}

#' Set the attributes of a zarr group or array
#'
#' Adds attributes to an existing group or array. Attributes that are already
#' there are kept, unless `attributes` has one of the same name, which
#' replaces it. (Attributes are stored in `.zattrs` for zarr v2 and in
#' `zarr.json` for zarr v3.)
#'
#' @inheritParams z5_create_group
#' @param key Path of the group or array inside the store; `""` for `path`
#'   itself.
#' @param attributes A named list. Named lists become JSON objects and unnamed
#'   ones arrays. Atomic vectors of length 1 become scalars; longer ones become
#'   arrays, and so does any vector wrapped in [I()], e.g. `I("a")` is `["a"]`.
#'   `NA` is `null`, and whole numbers are written as integers (`3`, not
#'   `3.0`). Factors, arrays with `dim` and infinite numbers are refused.
#' @return `path`, invisibly.
#' @seealso [z5_attributes()] to read them.
#' @examples
#' store <- tempfile(fileext = ".zarr")
#' z5_create_group(store, "images")
#' z5_set_attributes(store, "images", list(units = "um", scale = c(1, 0.5)))
#' z5_attributes(store, "images")
#' @export
z5_set_attributes <- function(path, key = "", attributes) {
  check_string(path, "path")
  check_string(key, "key")
  if (!is.list(attributes)) {
    stop("'attributes' must be a named list", call. = FALSE)
  }
  .z5_set_attributes(path, key, attributes)
  invisible(path)
}

#' Remove the consolidated metadata of a zarr group
#'
#' Consolidated metadata is a copy of the metadata of everything below a group,
#' kept in one place (`.zmetadata` in zarr v2, the `consolidated_metadata` entry
#' of `zarr.json` in zarr v3) so that a reader can open a large or remote store
#' with one request. AnnData and SpatialData write it. The copy is taken when
#' it is made, so once a group or array is added below, a reader that trusts it
#' no longer sees the new node. Remove it after adding to such a store: readers
#' then list the directories, as they do for any store without it. (Python's
#' `zarr.consolidate_metadata()` makes it again.)
#'
#' @inheritParams z5_create_group
#' @param key Path of the group inside the store; `""` for `path` itself. The
#'   consolidated metadata is kept by the group it was made for, usually the
#'   root of the store, so for a node inside a larger store this is called for
#'   the root and for the groups on the way.
#' @return `TRUE` if there was consolidated metadata and it is gone, `FALSE`
#'   if there was none, invisibly.
#' @seealso [z5_create_group()], [z5_set_attributes()]
#' @examples
#' store <- tempfile(fileext = ".zarr")
#' z5_create_group(store)
#' z5_drop_consolidated(store)
#' @export
z5_drop_consolidated <- function(path, key = "") {
  check_string(path, "path")
  check_string(key, "key")
  invisible(.z5_drop_consolidated(path, key))
}

#' Write a zarr array
#'
#' Creates a zarr array and writes `x` to it. The array keeps R's index
#' order: element `x[i, j, k]` is element `(i - 1, j - 1, k - 1)` of the zarr
#' array, as indexed in Python (the inverse of what [z5_read()] does).
#'
#' R types are stored as follows, unless `dtype` says otherwise: integer as
#' `int32` (`NA` as -2147483648), numeric as `float64`, character as variable
#' length UTF-8 `string` (no `NA`), raw as `uint8`. A logical vector needs a
#' `dtype`. Converting to another `dtype` never truncates or wraps: integers
#' must fit, and numbers can only be stored as an integer type if they are
#' whole and fit; an error says which value does not.
#'
#' Chunks are files, and the many small ones that come from small chunk sizes
#' are slow to read; the default is about 2^18 elements per chunk (2 MB of
#' `float64`).
#'
#' @inheritParams z5_info
#' @param x An integer, numeric, character, logical or raw vector or array.
#' @param key Path of the array inside the store, e.g. `"X/data"`. The groups
#'   on the way and the store are created. `""` makes the store itself the
#'   array.
#' @param chunks Chunk size in each dimension; `NULL` for the default.
#' @param dtype Stored type: one of `"int8"`, `"int16"`, `"int32"`, `"int64"`,
#'   `"uint8"`, `"uint16"`, `"uint32"`, `"uint64"`, `"float32"`, `"float64"`
#'   and `"string"`; `NULL` to choose by the type of `x`.
#' @param zarr_format 2 or 3.
#' @param codec Compression: `"raw"` (none), `"zlib"`, `"gzip"`, `"blosc"`,
#'   `"zstd"`, `"bzip2"`, and for zarr v3 only `"lz4"` and `"xz"`; `NULL` for
#'   `"zlib"` (zarr v2) or `"gzip"` (zarr v3), which are always available. The
#'   others only if they were compiled in, see [z5_codecs()]. (zarr v3 stores
#'   `"zlib"` as the numcodecs codec of that name, which only some readers
#'   know, so use `"gzip"` there. In zarr v2 `"gzip"` is stored as `"zlib"`.
#'   For lz4 in zarr v2 use `"blosc"`: z5's own lz4 chunks are not the
#'   numcodecs format that zarr-python reads.)
#' @param level Compression level, in the range of the codec; `NULL` for its
#'   default.
#' @param blosc_cname,blosc_shuffle For `codec = "blosc"`: the compressor
#'   inside blosc (`"lz4"`, `"lz4hc"`, `"blosclz"`, `"zlib"` or `"zstd"`) and
#'   the shuffle (`"none"`, `"byte"` or `"bit"`).
#' @param overwrite If `TRUE`, replace an array that exists at `key`. Groups
#'   and files are never removed.
#' @param dimension_names Names of the dimensions, for zarr v3 only; `NA` for
#'   an unnamed dimension.
#' @param attributes A named list of attributes to set on the array, see
#'   [z5_set_attributes()].
#' @param n_threads Number of threads to write chunks with.
#' @return What [z5_info()] reports about the new array, invisibly.
#' @seealso [z5_read()], [z5_create_group()], [z5_set_attributes()]
#' @examples
#' store <- tempfile(fileext = ".zarr")
#' z5_write(matrix(1:6, 2), store, "counts", chunks = c(2, 2))
#' z5_write(c("a", "b"), store, "names")
#' z5_read(store, "counts")
#' z5_info(store, "counts")$chunks
#' @export
z5_write <- function(x, path, key = "", chunks = NULL, dtype = NULL,
                     zarr_format = 2L, codec = NULL, level = NULL,
                     blosc_cname = "lz4", blosc_shuffle = "byte",
                     overwrite = FALSE, dimension_names = NULL,
                     attributes = NULL, n_threads = 1L) {
  check_string(path, "path")
  check_string(key, "key")
  zarr_format <- check_zarr_format(zarr_format)
  check_flag(overwrite, "overwrite")
  if (!is.null(dtype)) {
    check_string(dtype, "dtype")
    if (!dtype %in% z5_dtypes) {
      stop("'dtype' must be one of ", paste0('"', z5_dtypes, '"', collapse = ", "),
           call. = FALSE)
    }
  }
  if (!is.null(chunks)) {
    d <- if (is.null(dim(x))) length(x) else dim(x)
    if (!is.numeric(chunks) || length(chunks) != length(d)) {
      stop("'chunks' must be NULL or have one entry per dimension of 'x' (",
           length(d), ")", call. = FALSE)
    }
  }
  if (is.null(codec)) {
    codec <- ""
  } else {
    check_string(codec, "codec")
    if (!codec %in% z5_write_codecs) {
      stop("'codec' must be one of ", paste0('"', z5_write_codecs, '"', collapse = ", "),
           call. = FALSE)
    }
  }
  if (is.null(level)) {
    level <- -1L
  } else if (!is.numeric(level) || length(level) != 1L || is.na(level) ||
             level < 0 || level != round(level)) {
    stop("'level' must be NULL or a whole number >= 0", call. = FALSE)
  }
  check_string(blosc_cname, "blosc_cname")
  if (!blosc_cname %in% c("lz4", "lz4hc", "blosclz", "zlib", "zstd")) {
    stop("'blosc_cname' must be one of \"lz4\", \"lz4hc\", \"blosclz\", \"zlib\", \"zstd\"",
         call. = FALSE)
  }
  shuffle <- match(blosc_shuffle, c("none", "byte", "bit")) - 1L
  if (length(shuffle) != 1L || is.na(shuffle)) {
    stop("'blosc_shuffle' must be \"none\", \"byte\" or \"bit\"", call. = FALSE)
  }
  if (!is.null(dimension_names) && !is.character(dimension_names)) {
    stop("'dimension_names' must be NULL or a character vector", call. = FALSE)
  }
  if (!is.null(attributes) && !is.list(attributes)) {
    stop("'attributes' must be NULL or a named list", call. = FALSE)
  }
  if (!is.numeric(n_threads) || length(n_threads) != 1L || is.na(n_threads) ||
      n_threads < 1) {
    stop("'n_threads' must be a whole number >= 1", call. = FALSE)
  }

  info <- .z5_write(x, path, key, chunks, if (is.null(dtype)) "" else dtype,
                    zarr_format, codec, as.integer(level), blosc_cname, shuffle,
                    overwrite, dimension_names, as.integer(n_threads))
  if (length(attributes) > 0L) {
    .z5_set_attributes(path, key, attributes)
  }
  invisible(info)
}
