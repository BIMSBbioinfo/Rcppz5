store <- file.path(tempdir(), "test.zarr")
unlink(store, recursive = TRUE)
dir.create(store)
writeLines('{"zarr_format": 2}', file.path(store, ".zgroup"))
writeLines('{"name": "test", "scale": [1, 0.5], "axes": ["y", "x"], "nested": {"ok": true}}',
           file.path(store, ".zattrs"))

int_data <- array(seq_len(5 * 7 * 3), c(5, 7, 3))
write_zarr_v2(file.path(store, "ints"), int_data, chunks = c(2, 3, 2))
write_zarr_v2(file.path(store, "zlib"), int_data, chunks = c(3, 3, 3), zlib = TRUE)
dbl_data <- matrix(seq(0.5, by = 0.25, length.out = 30), 6, 5)
write_zarr_v2(file.path(store, "sparse"), dbl_data, chunks = c(3, 5), dtype = "<f8",
              fill = -1, skip = "1.0")
write_zarr_v2(file.path(store, "vector"), array(1:10, 10), chunks = 4)
write_zarr_v3(file.path(store, "v3"), dbl_data, chunks = c(4, 2),
              attributes = '{"unit": "µm"}', dimension_names = c("y", "x"))

test_that("whole arrays read in zarr index order", {
  expect_identical(z5_read(store, "ints"), int_data)
  expect_identical(z5_read(store, "zlib"), int_data)
  expect_identical(z5_read(store, "v3"), dbl_data)
  expect_identical(z5_read(file.path(store, "ints")), int_data)
  expect_identical(z5_read(store, "vector"), 1:10)
})

test_that("blocks read with 1-based start and count", {
  expect_identical(z5_read(store, "ints", start = c(2, 3, 1), count = c(3, 4, 2)),
                   int_data[2:4, 3:6, 1:2, drop = FALSE])
  expect_identical(z5_read(store, "ints", start = c(5, 7, 3)), int_data[5, 7, 3, drop = FALSE])
  expect_identical(z5_read(store, "v3", start = c(3, 2), count = c(4, 3), n_threads = 2),
                   dbl_data[3:6, 2:4])
  expect_identical(z5_read(store, "vector", start = 4, count = 5), 4:8)
})

test_that("missing chunks read as the fill value", {
  expected <- dbl_data
  expected[4:6, ] <- -1
  expect_identical(z5_read(store, "sparse"), expected)
})

test_that("info describes the array", {
  info <- z5_info(store, "ints")
  expect_identical(info$format, "zarr")
  expect_identical(info$zarr_format, 2L)
  expect_identical(info$dtype, "int32")
  expect_identical(info$shape, c(5, 7, 3))
  expect_identical(info$chunks, c(2, 3, 2))
  expect_identical(z5_info(store, "zlib")$compressor, "zlib")
  v3 <- z5_info(store, "v3")
  expect_identical(v3$zarr_format, 3L)
  expect_identical(v3$dtype, "float64")
  expect_identical(v3$dimension_names, c("y", "x"))
  expect_null(v3$shards)
})

test_that("attributes read as lists or JSON", {
  attrs <- z5_attributes(store)
  expect_identical(attrs$name, "test")
  expect_identical(attrs$scale, c(1, 0.5))
  expect_identical(attrs$axes, c("y", "x"))
  expect_identical(attrs$nested, list(ok = TRUE))
  expect_identical(z5_attributes(store, "v3"), list(unit = "µm"))
  expect_identical(z5_attributes(store, "ints"), setNames(list(), character()))
  expect_match(z5_attributes(store, json = TRUE), '"name":"test"', fixed = TRUE)
})

test_that("bad requests fail with a message", {
  expect_error(z5_read(store, "nope"), "does not exist")
  expect_error(z5_read(store), "not a zarr or n5 array")
  expect_error(z5_read(store, "ints", start = c(1, 1)), "3 dimensions")
  expect_error(z5_read(store, "ints", start = c(0, 1, 1)), "whole numbers")
  expect_error(z5_read(store, "ints", count = c(6, 1, 1)), "exceeds the array")
})

test_that("codecs and flags are reported", {
  codecs <- z5_codecs()
  expect_true(codecs[["zlib"]])
  expect_true(codecs[["raw"]])
  expect_match(capture.output(CxxFlags()), "-DWITH_ZLIB", fixed = TRUE)
  expect_match(capture.output(LdFlags()), "-lz", fixed = TRUE)
})
