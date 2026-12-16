# The buffer interface of <Rcppz5/c_api.h>, called through the registered
# C-callable, the way another package's C++ code uses it.

store <- file.path(tempdir(), "buffer.zarr")
unlink(store, recursive = TRUE)
dir.create(store)

n <- 10
data_f4 <- c(0.5, 1.5, 2.5, 3.5, 4.5, 5.5, 6.5, 7.5, 8.5, 9.5)    # exact in float32
indices_i4 <- c(3L, 1L, 4L, 1L, 5L, 9L, 2L, 6L, 5L, 3L)
indptr_i8 <- c(0, 2, 5, 5, 9, 2^33 + 3, 2^33 + 7, 2^40, 2^40 + 1, 2^40 + 2)   # > 2^32 from index 5
small_i8 <- c(0, 2, 5, 5, 9, 10, 11, 12, 13, 14)
counts_u1 <- c(0L, 1L, 2L, 3L, 4L, 5L, 6L, 255L, 128L, 7L)

write_vector_v2(file.path(store, "data"), writeBin(data_f4, raw(), size = 4), n, 4, "<f4", zlib = TRUE)
write_vector_v2(file.path(store, "indices"), writeBin(indices_i4, raw(), size = 4), n, 3, "<i4")
write_vector_v2(file.path(store, "indptr"), int64_bytes(indptr_i8), n, 4, "<i8", zlib = TRUE)
write_vector_v2(file.path(store, "small"), int64_bytes(small_i8), n, 4, "<i8")
write_vector_v2(file.path(store, "counts"), writeBin(counts_u1, raw(), size = 1), n, 4, "|u1")
write_vector_v2(file.path(store, "big_u4"), u32_bytes(c(0, 1, 4294967295, 7, 8, 9, 10, 11, 12, 13)), n, 4, "<u4")

test_that("the C interface reports shape, chunks and dtype", {
  info <- Rcppz5:::.z5_api_info(store, "data")
  expect_identical(info$version, 1L)
  expect_identical(info$ndim, 1)
  expect_identical(info$shape, 10)
  expect_identical(info$chunks, 4)
  expect_identical(info$dtype, 9L)   # float32
  expect_identical(Rcppz5:::.z5_api_info(store, "indptr")$dtype, 4L)   # int64
  expect_identical(Rcppz5:::.z5_api_info(store, "counts")$dtype, 5L)   # uint8
  expect_identical(Rcppz5:::.z5_api_info(file.path(store, "indices"))$chunks, 3)
})

test_that("1D reads convert to the requested type", {
  expect_identical(read_as(store, "data", 0, n, "float32"), data_f4)
  expect_identical(read_as(store, "data", 0, n, "float64"), data_f4)
  expect_identical(read_as(store, "indices", 0, n, "uint32"), as.numeric(indices_i4))
  expect_identical(read_as(store, "indices", 0, n, "int32"), indices_i4)
  expect_identical(read_as(store, "indices", 0, n, "int64"), as.numeric(indices_i4))
  expect_identical(read_as(store, "indptr", 0, n, "uint64"), indptr_i8)
  expect_identical(read_as(store, "small", 0, n, "uint32"), small_i8)
  expect_identical(read_as(store, "counts", 0, n, "uint32"), as.numeric(counts_u1))
  expect_identical(read_as(store, "counts", 0, n, "float32"), as.numeric(counts_u1))
})

test_that("slices that cross chunk boundaries read correctly", {
  for (start in c(0, 1, 3, 4, 7)) {
    for (len in c(1, 2, 4, 5)) {
      if (start + len > n) next
      sel <- (start + 1):(start + len)
      expect_identical(read_as(store, "data", start, len, "float64"), data_f4[sel])
      expect_identical(read_as(store, "indptr", start, len, "uint64"), indptr_i8[sel])
    }
  }
  expect_length(Rcppz5:::.z5_read_raw(store, "data", 3, 0, 10L), 0)
})

test_that("reading piece by piece equals reading at once", {
  for (piece in c(1, 3, 4, 7)) {
    expect_identical(read_as(store, "data", 0, n, "float32", piece), data_f4)
    expect_identical(read_as(store, "indices", 0, n, "uint32", piece), as.numeric(indices_i4))
    expect_identical(read_as(store, "indptr", 2, 8, "uint64", piece), indptr_i8[3:10])
  }
})

test_that("reading pieces in any order gives the same data (chunk cache)", {
  for (piece in c(1, 2, 3)) {
    expect_identical(read_as(store, "data", 0, n, "float64", piece, reverse = TRUE), data_f4)
    expect_identical(read_as(store, "indptr", 1, 9, "uint64", piece, reverse = TRUE), indptr_i8[2:10])
  }
})

test_that("a chunk larger than the array, and missing chunks, read correctly in pieces", {
  # one chunk of 16 for 10 elements: z5 pads the edge chunk
  write_vector_v2(file.path(store, "wide"), writeBin(data_f4, raw(), size = 8 / 2), n, 16, "<f4")
  expect_identical(read_as(store, "wide", 0, n, "float64", 3), data_f4)
  expect_identical(read_as(store, "wide", 4, 5, "float32", 2, reverse = TRUE), data_f4[5:9])
  # chunks 0 and 2 exist, chunk 1 (elements 4-7) is absent and reads as the fill value 0
  write_vector_v2(file.path(store, "holes"), writeBin(data_f4, raw(), size = 4), n, 4, "<f4")
  file.remove(file.path(store, "holes", "1"))
  expected <- data_f4
  expected[5:8] <- 0
  expect_identical(read_as(store, "holes", 0, n, "float64"), expected)
  expect_identical(read_as(store, "holes", 0, n, "float64", 3), expected)
  expect_identical(read_as(store, "holes", 0, n, "float64", 3, reverse = TRUE), expected)
})

test_that("a range error names the position within the region that was read", {
  # the first value that does not fit is element 5 of the array ...
  expect_error(read_as(store, "indptr", 0, n, "uint32"), "position 5 of the region")
  # ... which is position 2 of the second 3-element piece
  expect_error(read_as(store, "indptr", 0, n, "uint32", 3), "position 2 of the region")
})

test_that("integer conversions are range-checked, never wrapped", {
  # the 64-bit values above 2^32 do not fit in 32 bits
  expect_error(read_as(store, "indptr", 0, n, "uint32"), "does not fit")
  expect_identical(read_as(store, "indptr", 0, 5, "uint32"), indptr_i8[1:5])
  # 4294967295 is a valid uint32 but not an int32
  expect_identical(read_as(store, "big_u4", 0, n, "uint32")[3], 4294967295)
  expect_error(read_as(store, "big_u4", 0, n, "int32"), "does not fit")
  expect_identical(read_as(store, "big_u4", 3, 7, "int32"), c(7L, 8L, 9L, 10L, 11L, 12L, 13L))
})

test_that("floating point arrays are not converted to integers", {
  expect_error(read_as(store, "data", 0, n, "uint32"), "refusing")
  expect_error(read_as(store, "data", 0, n, "int64"), "refusing")
})

test_that("bad requests are errors, not crashes", {
  expect_error(read_as(store, "data", 8, 5, "float32"), "exceeds the array")
  expect_error(read_as(store, "data", c(0, 0), c(1, 1), "float32"), "one entry per dimension")
  expect_error(read_as(store, "nothing", 0, 1, "float32"), "not exist")
  expect_error(Rcppz5:::.z5_read_raw(store, "data", 0, 1, 99L), "unsupported output type")
  expect_error(Rcppz5:::.z5_read_raw(store, "data", -1, 1, 9L), "whole numbers")
})

test_that("N-dimensional reads come out in C (row-major) order", {
  x <- matrix(as.integer(seq_len(12) * 10), 3, 4)
  write_zarr_v2(file.path(store, "matrix"), x, chunks = c(2, 3))
  block <- x[2:3, 2:4]
  expect_identical(read_as(store, "matrix", c(1, 1), c(2, 3), "int32"), as.vector(t(block)))
  expect_identical(read_as(store, "matrix", c(0, 0), c(3, 4), "float64"), as.numeric(as.vector(t(x))))
  expect_identical(Rcppz5:::.z5_api_info(store, "matrix")$shape, c(3, 4))
})

test_that("zarr v3 arrays read through the buffer interface", {
  y <- matrix(seq(0.5, by = 0.25, length.out = 30), 6, 5)
  write_zarr_v3(file.path(store, "v3"), y, chunks = c(4, 2))
  expect_identical(read_as(store, "v3", c(1, 1), c(4, 3), "float64"), as.vector(t(y[2:5, 2:4])))
})
