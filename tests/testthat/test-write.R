# z5_write(), z5_create_group() and z5_set_attributes(). Besides reading the
# files back with Rcppz5, the tests check what is in them in plain R, against
# the zarr specs: a bug that is the same in z5's reader and writer would pass
# a round trip, but not that.

file_bytes <- function(path) readBin(path, "raw", file.size(path))
meta_text <- function(path) gsub("\\s+", "", paste(readLines(path, warn = FALSE), collapse = ""))
doubles <- function(path, n) readBin(path, "double", n)

test_that("chunk files of zarr v2 hold C-order bytes, edge chunks padded", {
  store <- new_store()
  x <- matrix(as.numeric(1:12), 3, 4)
  info <- z5_write(x, store, "m", chunks = c(2, 2), codec = "raw")
  expect_identical(info$shape, c(3, 4))
  expect_identical(info$chunks, c(2, 2))
  expect_identical(info$dtype, "float64")
  expect_identical(info$zarr_format, 2L)

  # chunk (i, j) holds rows 2i+1.. and columns 2j+1.., row by row, and a
  # chunk that sticks out of the array is padded with the fill value 0
  chunk <- function(id) doubles(file.path(store, "m", id), 4)
  expect_equal(chunk("0.0"), c(x[1, 1], x[1, 2], x[2, 1], x[2, 2]))
  expect_equal(chunk("0.1"), c(x[1, 3], x[1, 4], x[2, 3], x[2, 4]))
  expect_equal(chunk("1.0"), c(x[3, 1], x[3, 2], 0, 0))
  expect_equal(chunk("1.1"), c(x[3, 3], x[3, 4], 0, 0))
  expect_equal(file.size(file.path(store, "m", "1.1")), 32)   # full size, not trimmed

  meta <- meta_text(file.path(store, "m", ".zarray"))
  for (field in c('"zarr_format":2', '"shape":[3,4]', '"chunks":[2,2]', '"dtype":"<f8"',
                  '"order":"C"', '"compressor":null', '"filters":null', '"dimension_separator":"."')) {
    expect_true(grepl(field, meta, fixed = TRUE), info = field)
  }
  expect_true(file.exists(file.path(store, ".zgroup")))
  expect_equal(z5_read(store, "m"), x)
})

test_that("compressed chunks decompress to the same bytes", {
  x <- as.numeric(1:20)
  raw_store <- new_store(); z_store <- new_store(); g_store <- new_store()
  z5_write(x, raw_store, "x", chunks = 8, codec = "raw")
  z5_write(x, z_store, "x", chunks = 8, codec = "zlib")
  z5_write(x, g_store, "x", chunks = 8, codec = "gzip")
  for (id in c("0", "1", "2")) {
    plain <- file_bytes(file.path(raw_store, "x", id))
    expect_identical(memDecompress(file_bytes(file.path(z_store, "x", id)), "gzip"), plain)
    expect_identical(memDecompress(file_bytes(file.path(g_store, "x", id)), "gzip"), plain)
  }
  expect_true(grepl('"id":"zlib"', meta_text(file.path(z_store, "x", ".zarray")), fixed = TRUE))
  # zarr v2 has no separate gzip in z5: "gzip" is stored as zlib there
  expect_true(grepl('"id":"zlib"', meta_text(file.path(g_store, "x", ".zarray")), fixed = TRUE))
  expect_identical(file_bytes(file.path(g_store, "x", "0"))[1], as.raw(0x78))   # a zlib stream

  # zarr v3 does: a gzip stream (1f 8b), which memDecompress also reads
  v3_store <- new_store()
  z5_write(x, v3_store, "x", chunks = 8, codec = "gzip", zarr_format = 3)
  chunk <- file_bytes(file.path(v3_store, "x", "c", "0"))
  expect_identical(chunk[1:2], as.raw(c(0x1f, 0x8b)))
  expect_identical(memDecompress(chunk, "gzip"), file_bytes(file.path(raw_store, "x", "0")))
})

test_that("zarr v3 arrays have the v3 layout", {
  store <- new_store()
  x <- matrix(as.numeric(1:12), 3, 4)
  info <- z5_write(x, store, "m", chunks = c(2, 2), zarr_format = 3)
  expect_identical(info$zarr_format, 3L)
  expect_true(file.exists(file.path(store, "m", "c", "0", "1")))   # chunk keys c/i/j
  expect_false(file.exists(file.path(store, "m", ".zarray")))
  meta <- meta_text(file.path(store, "m", "zarr.json"))
  for (field in c('"zarr_format":3', '"node_type":"array"', '"data_type":"float64"',
                  '"chunk_shape":[2,2]', '"shape":[3,4]', '"name":"bytes"', '"name":"gzip"')) {
    expect_true(grepl(field, meta, fixed = TRUE), info = field)
  }
  expect_true(grepl('"node_type":"group"', meta_text(file.path(store, "zarr.json")), fixed = TRUE))
  expect_equal(z5_read(store, "m"), x)
})

test_that("arrays of 1, 2 and 3 dimensions keep R's index order", {
  for (fmt in 2:3) {
    store <- new_store()
    v <- as.numeric(1:11)
    a <- array(as.numeric(1:(7 * 5 * 4)), c(7, 5, 4))
    z5_write(v, store, "v", chunks = 4, zarr_format = fmt)
    z5_write(a, store, "a", chunks = c(3, 2, 3), zarr_format = fmt)
    expect_equal(z5_read(store, "v"), v)
    expect_equal(z5_read(store, "a"), a)
    expect_equal(z5_read(store, "a", start = c(2, 3, 2), count = c(4, 2, 3)), a[2:5, 3:4, 2:4])
  }
})

test_that("values are converted to the stored type without truncating", {
  store <- new_store()
  z5_write(c(0, 5, 4e9), store, "u32", dtype = "uint32")
  expect_identical(z5_info(store, "u32")$dtype, "uint32")
  expect_equal(z5_read(store, "u32"), c(0, 5, 4e9))
  z5_write(c(1L, 200L), store, "u8", dtype = "uint8")
  expect_identical(z5_read(store, "u8"), c(1L, 200L))
  z5_write(c(1, 2^40), store, "i64", dtype = "int64")
  expect_equal(z5_read(store, "i64"), c(1, 2^40))
  z5_write(c(0.5, 0.1), store, "f32", dtype = "float32")
  expect_equal(z5_read(store, "f32"), c(0.5, 0.1), tolerance = 1e-7)
  z5_write(1:3, store, "d", dtype = "float64")
  expect_equal(z5_read(store, "d"), c(1, 2, 3))

  expect_error(z5_write(c(1, 2.5), store, "bad", dtype = "uint32"), "position 2.*not a whole number")
  expect_error(z5_write(c(1, -1), store, "bad", dtype = "uint32"), "position 2.*not a whole number")
  expect_error(z5_write(c(1, NA), store, "bad", dtype = "int32"), "not a whole number")
  expect_error(z5_write(c(0L, -1L), store, "bad", dtype = "uint8"), "does not fit uint8")
  expect_error(z5_write(300L, store, "bad", dtype = "uint8"), "does not fit uint8")
  expect_error(z5_write(c(1, 1e300), store, "bad", dtype = "float32"), "does not fit float32")
  # an error is found before anything is created
  expect_false(dir.exists(file.path(store, "bad")))
})

test_that("R types are stored as the right types", {
  store <- new_store()
  expect_identical(z5_write(1:3, store, "i")$dtype, "int32")
  expect_identical(z5_write(c(1.5, 2), store, "d")$dtype, "float64")
  expect_identical(z5_write(as.raw(c(1, 255)), store, "r")$dtype, "uint8")
  expect_identical(z5_read(store, "r"), c(1L, 255L))
  expect_identical(z5_read(store, "i"), 1:3)
  expect_error(z5_write(c(TRUE, FALSE), store, "l"), "no zarr type")
  z5_write(c(TRUE, FALSE, TRUE), store, "l", dtype = "uint8")
  expect_identical(z5_read(store, "l"), c(1L, 0L, 1L))
  expect_error(z5_write(c(TRUE, NA), store, "l2", dtype = "uint8"), "missing value")
  expect_error(z5_write(factor("a"), store, "f"), "factor")
  expect_error(z5_write(list(1), store, "li"), "must be an integer")
  # NA_integer_ is stored as the integer -2147483648, which reads back as NA
  z5_write(c(1L, NA), store, "na")
  expect_identical(z5_read(store, "na"), c(1L, NA))
  # NA, NaN and Inf survive in floating point arrays
  z5_write(c(1, NA, NaN, Inf), store, "nan")
  back <- z5_read(store, "nan")
  expect_identical(is.na(back), c(FALSE, TRUE, TRUE, FALSE))
  expect_identical(is.nan(back), c(FALSE, FALSE, TRUE, FALSE))   # NA stays NA, not NaN
  expect_identical(back[4], Inf)
})

test_that("strings are stored as variable-length UTF-8", {
  for (fmt in 2:3) {
    store <- new_store()
    x <- c("alpha", "", "\u03b2eta", "\u65e5\u672c\u8a9e", "a b")
    info <- z5_write(x, store, "names", chunks = 2, zarr_format = fmt)
    expect_identical(info$dtype, "string")
    expect_identical(z5_read(store, "names"), x)
    m <- matrix(letters[1:6], 2)
    z5_write(m, store, "m", zarr_format = fmt)
    expect_identical(z5_read(store, "m"), m)
  }
  store <- new_store()
  z5_write("a", store, "s")
  expect_true(grepl("vlen-utf8", meta_text(file.path(store, "s", ".zarray")), fixed = TRUE))
  expect_error(z5_write(c("a", NA), store, "na"), "missing value.*position 2")
  expect_error(z5_write("a", store, "x", dtype = "int32"), "only be stored as")
  expect_error(z5_write(1, store, "x", dtype = "string"), "only a character vector")
  expect_false(dir.exists(file.path(store, "na")))
})

test_that("default chunks are about 2^18 elements, and empty arrays work", {
  store <- new_store()
  expect_identical(z5_write(numeric(3e5), store, "long")$chunks, 262144)
  expect_identical(z5_write(numeric(10), store, "short")$chunks, 10)
  info <- z5_write(matrix(0, 2000, 2000), store, "square")
  expect_lte(prod(info$chunks), 2^18)
  expect_gt(prod(info$chunks), 2^16)
  # chunks that are all the fill value are not written, and read back as it
  expect_length(list.files(file.path(store, "long")), 0)
  expect_identical(z5_read(store, "long", start = 262140, count = 10), numeric(10))
  info <- z5_write(numeric(0), store, "empty")
  expect_identical(info$shape, 0)
  expect_identical(z5_read(store, "empty"), numeric(0))
})

test_that("overwrite replaces an array and only an array", {
  store <- new_store()
  z5_write(as.numeric(1:100), store, "a", chunks = 10, codec = "raw")
  expect_error(z5_write(1, store, "a"), "exists already")
  expect_equal(z5_read(store, "a"), as.numeric(1:100))   # not touched by the failed call
  z5_write(c(1, 2, 3), store, "a", chunks = 10, overwrite = TRUE)
  expect_equal(z5_read(store, "a"), c(1, 2, 3))
  expect_identical(list.files(file.path(store, "a")), "0")   # no chunks of the old array left
  # a value that does not fit is found before the old array is removed
  expect_error(z5_write(0.5, store, "a", dtype = "uint8", overwrite = TRUE), "whole number")
  expect_equal(z5_read(store, "a"), c(1, 2, 3))

  z5_create_group(store, "g")
  expect_error(z5_write(1, store, "g", overwrite = TRUE), "group")
  dir.create(file.path(store, "plain"))
  file.create(file.path(store, "plain", "stale"))
  expect_error(z5_write(1, store, "plain", overwrite = TRUE), "not empty")
  expect_true(file.exists(file.path(store, "plain", "stale")))
  dir.create(file.path(store, "empty"))   # an empty directory is taken over
  z5_write(1, store, "empty")
  expect_equal(z5_read(store, "empty"), 1)
})

test_that("the store and the groups on the way are created", {
  store <- new_store()
  z5_write(1:3, store, "a/b/c")
  for (g in c("", "a", "a/b")) {
    expect_true(file.exists(file.path(store, g, ".zgroup")), info = g)
  }
  expect_identical(z5_info(store, "a/b/c")$zarr_format, 2L)

  store3 <- new_store()
  z5_write(1:3, store3, "a/b/c", zarr_format = 3)
  for (g in c("", "a", "a/b")) {
    expect_true(grepl('"node_type":"group"', meta_text(file.path(store3, g, "zarr.json")), fixed = TRUE), info = g)
  }

  # a store has one format; arrays and files are not groups
  expect_error(z5_write(1:3, store, "x", zarr_format = 3), "zarr v2 group")
  expect_error(z5_create_group(store3, "y", 2L), "zarr v3 group")
  expect_error(z5_create_group(store, "a/b/c/d"), "is an array")
  file.create(file.path(store, "afile"))
  expect_error(z5_write(1, store, "afile/x"), "file, not a directory")

  # the array can be the store itself
  alone <- new_store()
  z5_write(1:4, alone)
  expect_identical(z5_read(alone), 1:4)
})

test_that("keys cannot leave the store", {
  store <- new_store()
  expect_error(z5_write(1, store, "../out"), "not allowed")
  expect_error(z5_write(1, store, "a/../../out"), "not allowed")
  expect_error(z5_write(1, store, "a/.zarray"), "not allowed")
  expect_error(z5_write(1, store, "a\\b"), "not allowed")
  expect_error(z5_create_group(store, "./x"), "not allowed")
  expect_error(z5_write(1, "", "a"), "must not be empty")
  expect_false(dir.exists(file.path(dirname(store), "out")))
  # empty components are ignored
  z5_write(1, store, "a//b/")
  expect_true(dir.exists(file.path(store, "a", "b")))
})

test_that("groups can be created and kept", {
  store <- new_store()
  expect_identical(z5_create_group(store, "g/h"), store)
  z5_set_attributes(store, "g", list(keep = 1L))
  z5_create_group(store, "g/h2")
  expect_identical(z5_attributes(store, "g")$keep, 1L)   # existing groups are left alone
  # a plain directory becomes a group
  dir.create(file.path(store, "plain"))
  z5_create_group(store, "plain")
  expect_true(file.exists(file.path(store, "plain", ".zgroup")))
  expect_error(z5_create_group(store, "g", zarr_format = 4), "must be 2 or 3")
})

test_that("consolidated metadata is removed, and only that", {
  # zarr v2: the .zmetadata file
  store <- new_store()
  z5_write(1:3, store, "g/a")
  z5_set_attributes(store, "", list(keep = "me"))
  expect_false(z5_drop_consolidated(store))
  writeLines('{"zarr_consolidated_format": 1, "metadata": {}}', file.path(store, ".zmetadata"))
  expect_true(z5_drop_consolidated(store))
  expect_false(file.exists(file.path(store, ".zmetadata")))
  expect_false(z5_drop_consolidated(store))
  expect_identical(z5_attributes(store)$keep, "me")
  expect_identical(z5_read(store, "g/a"), 1:3)

  # zarr v3: the entry of zarr.json, with everything else kept
  store <- new_store()
  z5_write(1:3, store, "g/a", zarr_format = 3)
  z5_set_attributes(store, "", list(keep = "me", `encoding-type` = "anndata"))
  file <- file.path(store, "zarr.json")
  json <- paste(readLines(file), collapse = "\n")
  expect_false(grepl("consolidated_metadata", json))
  expect_false(z5_drop_consolidated(store))
  # what zarr-python writes: the metadata of the nodes below, inline
  consolidated <- paste0(
    '"consolidated_metadata": {"kind": "inline", "must_understand": false, "metadata": ',
    '{"g": {"node_type": "group", "zarr_format": 3, "attributes": {"text": "a } brace, a \\" quote"}}}}'
  )
  closing <- max(gregexpr("}", json, fixed = TRUE)[[1]])   # the end of the root object
  writeLines(paste0(substr(json, 1, closing - 1), ", ", consolidated, "}"), file)
  expect_true(grepl("consolidated_metadata", paste(readLines(file), collapse = "")))
  expect_true(z5_drop_consolidated(store))
  expect_false(grepl("consolidated_metadata", paste(readLines(file), collapse = "")))
  expect_false(file.exists(file.path(store, "zarr.json.tmp")))
  expect_false(z5_drop_consolidated(store))
  at <- z5_attributes(store)
  expect_identical(at$keep, "me")
  expect_identical(at$`encoding-type`, "anndata")
  expect_identical(z5_read(store, "g/a"), 1:3)

  # a group inside the store
  z5_create_group(store, "sub", zarr_format = 3)
  expect_false(z5_drop_consolidated(store, "sub"))
  # only groups have any
  expect_error(z5_drop_consolidated(store, "g/a"), "not a zarr group")
  expect_error(z5_drop_consolidated(store, "missing"), "not a zarr group")
  expect_error(z5_drop_consolidated(1), "path")
})

test_that("attributes are merged and read back", {
  store <- new_store()
  z5_create_group(store, "g")
  z5_set_attributes(store, "g", list(
    a = 1L, b = "text", c = c(1.5, 2), d = list(x = TRUE, y = NULL), e = I("one"),
    f = NA, shape = c(5, 7), flag = FALSE, nested = list(list(p = 1), list(p = 2))))
  at <- z5_attributes(store, "g")
  expect_identical(at$a, 1L)
  expect_identical(at$b, "text")
  expect_identical(at$c, c(1.5, 2))
  expect_identical(at$d$x, TRUE)
  expect_null(at$d$y)
  expect_null(at$f)
  expect_identical(at$flag, FALSE)
  expect_identical(at$nested[[2]]$p, 2L)
  json <- gsub("\\s", "", z5_attributes(store, "g", json = TRUE))
  expect_true(grepl('"e":["one"]', json, fixed = TRUE))       # I() keeps the array
  expect_true(grepl('"shape":[5,7]', json, fixed = TRUE))     # whole numbers are integers
  expect_true(grepl('"c":[1.5,2]', json, fixed = TRUE))

  z5_set_attributes(store, "g", list(b = "new", z = 3L))
  at <- z5_attributes(store, "g")
  expect_identical(at$b, "new")
  expect_identical(at$z, 3L)
  expect_identical(at$a, 1L)                                  # kept
  z5_set_attributes(store, "g", list())                       # nothing to add
  expect_identical(z5_attributes(store, "g")$a, 1L)

  expect_error(z5_set_attributes(store, "g", "x"), "named list")
  expect_error(z5_set_attributes(store, "g", list(1, 2)), "JSON object")
  expect_error(z5_set_attributes(store, "g", list(m = matrix(1:4, 2))), "dim")
  expect_error(z5_set_attributes(store, "g", list(f = factor("a"))), "factor")
  expect_error(z5_set_attributes(store, "g", list(i = Inf)), "infinite")
  expect_error(z5_set_attributes(store, "g", list(1)), "JSON object")
  expect_error(z5_set_attributes(store, "nothing", list(a = 1)), "not a zarr group or array")
})

test_that("attributes of arrays are in .zattrs (v2) and zarr.json (v3)", {
  store <- new_store()
  z5_write(1:3, store, "a", attributes = list(unit = "um", scale = c(0.5, 2)))
  at <- z5_attributes(store, "a")
  expect_identical(at$unit, "um")
  expect_identical(at$scale, c(0.5, 2))
  expect_true(grepl('"unit":"um"', meta_text(file.path(store, "a", ".zattrs")), fixed = TRUE))
  z5_set_attributes(store, "a", list(unit = "mm"))
  expect_identical(z5_attributes(store, "a")$unit, "mm")

  store3 <- new_store()
  z5_write(1:3, store3, "a", zarr_format = 3, attributes = list(unit = "um"))
  z5_create_group(store3, "g", 3)
  z5_set_attributes(store3, "g", list(kind = "group"))
  expect_true(grepl('"unit":"um"', meta_text(file.path(store3, "a", "zarr.json")), fixed = TRUE))
  expect_true(grepl('"kind":"group"', meta_text(file.path(store3, "g", "zarr.json")), fixed = TRUE))
  expect_identical(z5_attributes(store3, "a")$unit, "um")
  expect_identical(z5_attributes(store3, "g")$kind, "group")
  expect_identical(z5_read(store3, "a"), 1:3)   # the array is still intact
})

test_that("codec options are checked and written", {
  store <- new_store()
  expect_error(z5_write(1, store, "l", level = 99), "level of 'zlib' must be between 0 and 9")
  expect_error(z5_write(1, store, "l", codec = "zstd", level = 0), "between 1 and 22")
  expect_error(z5_write(1, store, "l", codec = "snappy"), "'codec' must be one of")
  expect_error(z5_write(1, store, "l", level = -1), "'level'")
  expect_false(dir.exists(store))
  z5_write(1, store, "z", level = 1)
  expect_true(grepl('"level":1', meta_text(file.path(store, "z", ".zarray")), fixed = TRUE))
  skip_if_not(has_codec("blosc"))
  z5_write(rnorm(100), store, "b", codec = "blosc", blosc_cname = "zstd", blosc_shuffle = "bit", level = 7)
  meta <- meta_text(file.path(store, "b", ".zarray"))
  for (field in c('"cname":"zstd"', '"clevel":7', '"shuffle":2')) {
    expect_true(grepl(field, meta, fixed = TRUE), info = field)
  }
  expect_error(z5_write(1, store, "x", codec = "blosc", blosc_shuffle = "x"), "blosc_shuffle")
  expect_error(z5_write(1, store, "x", codec = "blosc", blosc_cname = "x"), "blosc_cname")
})

test_that("dimension names are for zarr v3", {
  store <- new_store()
  info <- z5_write(matrix(1:6, 2), store, "d", zarr_format = 3, dimension_names = c("cell", NA))
  expect_identical(info$dimension_names, c("cell", NA))
  expect_identical(z5_info(store, "d")$dimension_names, c("cell", NA))
  expect_error(z5_write(matrix(1:6, 2), new_store(), "d", dimension_names = c("a", "b")), "need zarr_format = 3")
  expect_error(z5_write(matrix(1:6, 2), new_store(), "d", zarr_format = 3, dimension_names = "a"),
               "1 dimension names for an array with 2 dimensions")
})

test_that("arguments are checked", {
  store <- new_store()
  expect_error(z5_write(1, 1, "a"), "'path' must be a single string")
  expect_error(z5_write(1, store, c("a", "b")), "'key' must be a single string")
  expect_error(z5_write(1, store, "a", zarr_format = 4), "must be 2 or 3")
  expect_error(z5_write(1, store, "a", overwrite = NA), "'overwrite' must be TRUE or FALSE")
  expect_error(z5_write(1, store, "a", dtype = "bool"), "'dtype' must be one of")
  expect_error(z5_write(matrix(1:4, 2), store, "a", chunks = 2), "one entry per dimension")
  expect_error(z5_write(1:4, store, "a", chunks = 0), "whole numbers >= 1")
  expect_error(z5_write(1, store, "a", n_threads = 0), "'n_threads'")
  expect_error(z5_write(1, store, "a", attributes = 1), "'attributes'")
  expect_error(z5_set_attributes(store, "", 1), "named list")
  expect_false(dir.exists(store))   # none of them created anything
})
