# The writing half of <Rcppz5/c_api.h>, called through the registered
# C-callable the way another package's C++ code (BPCells' writers) uses it:
# streaming a 1D array in pieces, strings, groups, attributes, removal, and
# reading strings and attributes back.

# values through the C interface's writer, `piece` elements per append()
stream <- function(store, key, values, dtype = "float64", in_type = "float64", chunk = 100,
                   piece = 0, codec = "", level = 0L, zarr_format = 2L, overwrite = FALSE,
                   finalize = TRUE, null_options = FALSE) {
  Rcppz5:::.z5_api_stream(store, key, z5_type[[dtype]], chunk, values, z5_type[[in_type]], piece,
                          codec, level, zarr_format, overwrite, finalize, null_options)
}

test_that("a stream in pieces is written with its final length", {
  x <- as.numeric(1:1000) + 0.5
  for (fmt in 2:3) {
    for (piece in c(1, 37, 100, 0)) {
      store <- new_store()
      expect_identical(stream(store, "x", x, piece = piece, zarr_format = fmt), 1000)
      info <- z5_info(store, "x")
      expect_identical(info$shape, 1000)
      expect_identical(info$chunks, 100)
      expect_identical(z5_read(store, "x"), x)
      expect_identical(read_as(store, "x", 0, 1000, "float64"), x)   # and through the C interface
    }
  }
})

test_that("lengths at and around the chunk size are right", {
  for (n in c(0, 1, 99, 100, 101, 199, 200, 201, 1000)) {
    for (piece in c(7, 100, 0)) {
      store <- new_store()
      x <- as.numeric(seq_len(n))
      stream(store, "x", x, piece = piece)
      expect_identical(z5_info(store, "x")$shape, n, info = paste(n, piece))
      expect_identical(z5_read(store, "x"), x, info = paste(n, piece))
    }
  }
})

test_that("pieces are converted to the stored type, and only losslessly", {
  store <- new_store()
  x <- c(0, 7, 4e9, 123456)
  stream(store, "a", x, dtype = "uint32", in_type = "float64", chunk = 3)
  expect_identical(z5_info(store, "a")$dtype, "uint32")
  expect_identical(z5_read(store, "a"), x)
  stream(store, "b", x, dtype = "uint32", in_type = "int64", chunk = 3)
  expect_identical(z5_read(store, "b"), x)
  big <- 2^33 + 0:4
  stream(store, "c", big, dtype = "uint64", in_type = "uint64", chunk = 2)   # idxptr-like, beyond 2^32
  expect_identical(z5_read(store, "c"), big)
  stream(store, "d", c(0.5, 0.25, 1.5), dtype = "float32", in_type = "float64", chunk = 2)
  expect_identical(z5_read(store, "d"), c(0.5, 0.25, 1.5))

  expect_error(stream(store, "e", c(1, 2, -3), dtype = "uint32", in_type = "int32"),
               "value -3 at position 3.*does not fit uint32")
  expect_error(stream(store, "f", c(1, 2.5), dtype = "uint32", in_type = "float64"),
               "position 2.*not a whole number")
  expect_error(stream(store, "g", c(1, 1e300), dtype = "float32", in_type = "float64"),
               "position 2.*does not fit float32")
  # the position counts from the start of the stream, not of the piece
  expect_error(stream(store, "h", c(1, 2, 3, 4, -5), dtype = "uint32", in_type = "int32", piece = 2),
               "position 5")
})

test_that("a writer that is not finalized leaves an empty array", {
  for (fmt in 2:3) {
    store <- new_store()
    stream(store, "x", as.numeric(1:1000), zarr_format = fmt, finalize = FALSE)
    expect_identical(z5_info(store, "x")$shape, 0)
    expect_identical(z5_read(store, "x"), numeric(0))
  }
})

test_that("streams are written with the codec and options asked for", {
  x <- rnorm(500)
  for (fmt in 2:3) {
    for (codec in c("raw", "zlib", "gzip", "zstd", "blosc")) {
      if (codec != "raw" && !has_codec(codec)) next
      store <- new_store()
      stream(store, "x", x, codec = codec, level = 3L, chunk = 64, piece = 50, zarr_format = fmt)
      expect_identical(z5_read(store, "x"), x, info = paste(codec, fmt))
    }
  }
  store <- new_store()
  stream(store, "x", x, null_options = TRUE)   # no options: zarr v2, zlib
  expect_identical(z5_info(store, "x")$zarr_format, 2L)
  expect_identical(z5_info(store, "x")$compressor, "zlib")
  store3 <- new_store()   # a store has one format
  stream(store3, "x2", x, zarr_format = 3, chunk = 128)
  expect_identical(z5_info(store3, "x2")$compressor, "gzip")
  expect_identical(z5_info(store3, "x2")$chunks, 128)
  stream(store, "x3", x, chunk = 0)   # 0: the default size
  expect_identical(z5_info(store, "x3")$chunks, 262144)
})

test_that("a writer will not replace an array unless told to, and creates groups", {
  store <- new_store()
  stream(store, "a/b/x", c(1, 2, 3))
  expect_true(file.exists(file.path(store, "a", "b", ".zgroup")))
  expect_error(stream(store, "a/b/x", c(4, 5)), "exists already")
  expect_identical(z5_read(store, "a/b/x"), c(1, 2, 3))
  stream(store, "a/b/x", c(4, 5), overwrite = TRUE)
  expect_identical(z5_read(store, "a/b/x"), c(4, 5))
  expect_error(stream(store, "../x", 1), "not allowed")
  expect_error(stream(store, "y", 1, codec = "lz4"), "zarr_format = 3")
  expect_false(dir.exists(file.path(store, "y")))
  expect_error(stream(store, "y", 1, level = 99L, codec = "zlib"), "must be between")
})

test_that("strings are written and read through the C interface", {
  for (fmt in 2:3) {
    store <- new_store()
    x <- c("cell_1", "", "\u03b2", "\u65e5\u672c", "a b c")
    Rcppz5:::.z5_api_write_strings(store, "obs/_index", x, 0, fmt, FALSE)
    expect_identical(z5_read(store, "obs/_index"), x)
    expect_identical(z5_info(store, "obs/_index")$chunks, 5)            # one chunk
    expect_identical(Rcppz5:::.z5_api_read_strings(store, "obs/_index"), x)
    bytes <- sum(nchar(x, "bytes") + 1L)
    expect_identical(Rcppz5:::.z5_api_read_strings(store, "obs/_index", bytes), x)   # exact buffer
    expect_error(Rcppz5:::.z5_api_read_strings(store, "obs/_index", bytes - 1), "buffer is too small")
    expect_error(Rcppz5:::.z5_api_write_strings(store, "obs/_index", "x", 0, fmt, FALSE), "exists already")
    Rcppz5:::.z5_api_write_strings(store, "obs/_index", "x", 0, fmt, TRUE)
    expect_identical(Rcppz5:::.z5_api_read_strings(store, "obs/_index"), "x")
    Rcppz5:::.z5_api_write_strings(store, "none", character(), 0, fmt, FALSE)
    expect_identical(Rcppz5:::.z5_api_read_strings(store, "none"), character())
    Rcppz5:::.z5_api_write_strings(store, "chunked", letters, 10, fmt, FALSE)
    expect_identical(z5_info(store, "chunked")$chunks, 10)
    expect_identical(Rcppz5:::.z5_api_read_strings(store, "chunked"), letters)
  }
  store <- new_store()
  z5_write(1:3, store, "numbers")
  expect_error(Rcppz5:::.z5_api_read_strings(store, "numbers"), "not a 1D array of strings")
})

test_that("groups and attributes go through the C interface", {
  for (fmt in 2:3) {
    store <- new_store()
    Rcppz5:::.z5_api_create_group(store, "m/g", fmt)
    z5_write(1, store, "m/g/x", zarr_format = fmt)   # an array can join a group made through the C interface
    expect_identical(z5_info(store, "m/g/x")$zarr_format, fmt)
    Rcppz5:::.z5_api_set_attributes(store, "m/g", '{"version":"matrix-unpacked-uint32-v2","n":3,"s":["a","b"]}')
    Rcppz5:::.z5_api_set_attributes(store, "m/g", '{"n":4}')            # merged, not replaced
    json <- Rcppz5:::.z5_api_get_attributes(store, "m/g")
    expect_identical(z5_attributes(store, "m/g")$version, "matrix-unpacked-uint32-v2")
    expect_identical(z5_attributes(store, "m/g")$n, 4L)
    expect_match(json, '"version":"matrix-unpacked-uint32-v2"', fixed = TRUE)
    expect_identical(json, z5_attributes(store, "m/g", json = TRUE))
    exact <- nchar(json, "bytes") + 1
    expect_identical(Rcppz5:::.z5_api_get_attributes(store, "m/g", exact), json)
    expect_error(Rcppz5:::.z5_api_get_attributes(store, "m/g", exact - 1), "buffer is too small")
    expect_identical(Rcppz5:::.z5_api_get_attributes(store, "m/g/x"), "{}")   # none yet
    expect_error(Rcppz5:::.z5_api_set_attributes(store, "m/g", "{not json"), "not valid JSON")
    expect_error(Rcppz5:::.z5_api_set_attributes(store, "m/g", "[1, 2]"), "JSON object")
    expect_error(Rcppz5:::.z5_api_get_attributes(store, "missing"), "does not exist")
  }
})

test_that("arrays can be removed, groups cannot", {
  store <- new_store()
  z5_write(1:3, store, "g/a")
  expect_error(Rcppz5:::.z5_api_remove(store, "g"), "not a zarr array")
  expect_error(Rcppz5:::.z5_api_remove(store, "g/missing"), "not a zarr array")
  Rcppz5:::.z5_api_remove(store, "g/a")
  expect_false(dir.exists(file.path(store, "g", "a")))
  expect_true(file.exists(file.path(store, "g", ".zgroup")))
  expect_error(Rcppz5:::.z5_api_remove(store, "../g/a"), "not allowed")
})

test_that("what BPCells' matrix layout needs fits together", {
  # a group of 1D arrays, a version attribute and names, as BPCells writes a
  # matrix, written in the order of BPCells' StoredMatrixWriter, read back
  store <- new_store()
  Rcppz5:::.z5_api_create_group(store, "mat", 2L)
  Rcppz5:::.z5_api_set_attributes(store, "mat", '{"version":"unpacked-v2"}')
  index <- c(0, 2, 1, 0, 3, 2)
  idxptr <- c(0, 2, 3, 6)
  stream(store, "mat/index", index, dtype = "uint32", in_type = "uint32", chunk = 4, piece = 4)
  stream(store, "mat/val", c(1, 2, 3, 4, 5, 6), dtype = "float64", chunk = 4, piece = 4)
  stream(store, "mat/idxptr", idxptr, dtype = "uint64", in_type = "uint64", chunk = 4)
  stream(store, "mat/shape", c(4, 3), dtype = "uint32", in_type = "uint32", chunk = 4)
  Rcppz5:::.z5_api_write_strings(store, "mat/row_names", paste0("r", 1:4), 0, 2L, FALSE)
  Rcppz5:::.z5_api_write_strings(store, "mat/col_names", paste0("c", 1:3), 0, 2L, FALSE)
  Rcppz5:::.z5_api_write_strings(store, "mat/storage_order", "col", 0, 2L, FALSE)
  expect_identical(z5_attributes(store, "mat")$version, "unpacked-v2")
  expect_identical(z5_read(store, "mat/index"), index)
  expect_identical(z5_read(store, "mat/idxptr"), idxptr)
  expect_identical(z5_read(store, "mat/shape"), c(4, 3))
  expect_identical(Rcppz5:::.z5_api_read_strings(store, "mat/storage_order"), "col")
  expect_identical(Rcppz5:::.z5_api_read_strings(store, "mat/row_names"), paste0("r", 1:4))
})
