# Write small zarr arrays from R, so the tests need no Python. `x` is an R
# array in zarr index order; chunks are padded with `fill` to full size.

chunk_bytes <- function(x, origin, chunks, fill, size) {
  block <- array(fill, chunks)
  storage.mode(block) <- storage.mode(x)
  idx <- lapply(seq_along(chunks), function(d) {
    seq(origin[d] + 1, min(origin[d] + chunks[d], dim(x)[d]))
  })
  block_idx <- lapply(seq_along(chunks), function(d) seq_along(idx[[d]]))
  block <- do.call(`[<-`, c(list(block), block_idx, list(value = do.call(`[`, c(list(x), idx)))))
  # C order: reverse the dimensions so R's column-major order matches
  values <- as.vector(aperm(block, rev(seq_along(chunks))))
  writeBin(values, raw(), size = size, endian = "little")
}

for_each_chunk <- function(shape, chunks, f) {
  grid <- expand.grid(lapply(ceiling(shape / chunks), function(n) seq_len(n) - 1))
  for (i in seq_len(nrow(grid))) f(unlist(grid[i, ]))
}

json_vec <- function(x) paste0("[", paste(x, collapse = ", "), "]")

write_zarr_v2 <- function(dir, x, chunks, dtype = "<i4", zlib = FALSE,
                          fill = 0, skip = NULL) {
  dir.create(dir, recursive = TRUE)
  writeLines(sprintf(
    '{"zarr_format": 2, "shape": %s, "chunks": %s, "dtype": "%s", "compressor": %s, "fill_value": %s, "order": "C", "filters": null}',
    json_vec(dim(x)), json_vec(chunks), dtype,
    if (zlib) '{"id": "zlib", "level": 1}' else "null", fill
  ), file.path(dir, ".zarray"))
  size <- if (dtype == "<f8") 8 else 4
  for_each_chunk(dim(x), chunks, function(id) {
    key <- paste(id, collapse = ".")
    if (key %in% skip) return()
    bytes <- chunk_bytes(x, id * chunks, chunks, fill, size)
    if (zlib) bytes <- memCompress(bytes, "gzip")
    writeBin(bytes, file.path(dir, key))
  })
}

write_zarr_v3 <- function(dir, x, chunks, attributes = "{}", dimension_names = NULL) {
  dir.create(dir, recursive = TRUE)
  names_json <- if (is.null(dimension_names)) "" else
    sprintf(', "dimension_names": [%s]', paste0('"', dimension_names, '"', collapse = ", "))
  writeLines(sprintf(
    '{"zarr_format": 3, "node_type": "array", "shape": %s, "data_type": "float64", "chunk_grid": {"name": "regular", "configuration": {"chunk_shape": %s}}, "chunk_key_encoding": {"name": "default", "configuration": {"separator": "/"}}, "fill_value": 0, "codecs": [{"name": "bytes", "configuration": {"endian": "little"}}], "attributes": %s%s}',
    json_vec(dim(x)), json_vec(chunks), attributes, names_json
  ), file.path(dir, "zarr.json"))
  for_each_chunk(dim(x), chunks, function(id) {
    path <- file.path(dir, "c", paste(id, collapse = "/"))
    dir.create(dirname(path), recursive = TRUE, showWarnings = FALSE)
    writeBin(chunk_bytes(x, id * chunks, chunks, 0, 8), path)
  })
}

# A 1D zarr v2 array of any dtype from the raw little-endian bytes of all `n`
# elements; chunks are padded with zero bytes, like zarr pads edge chunks.
write_vector_v2 <- function(dir, bytes, n, chunks, dtype, zlib = FALSE) {
  size <- as.integer(sub("^.[a-z]", "", dtype))
  stopifnot(length(bytes) == n * size)
  dir.create(dir, recursive = TRUE)
  writeLines(sprintf(
    '{"zarr_format": 2, "shape": [%d], "chunks": [%d], "dtype": "%s", "compressor": %s, "fill_value": 0, "order": "C", "filters": null}',
    n, chunks, dtype, if (zlib) '{"id": "zlib", "level": 1}' else "null"
  ), file.path(dir, ".zarray"))
  for (k in seq_len(ceiling(n / chunks)) - 1) {
    from <- k * chunks * size + 1
    chunk <- bytes[from:min(from + chunks * size - 1, length(bytes))]
    chunk <- c(chunk, raw(chunks * size - length(chunk)))
    if (zlib) chunk <- memCompress(chunk, "gzip")
    writeBin(chunk, file.path(dir, as.character(k)))
  }
}

# bytes of the 64-bit integers `x` (whole numbers below 2^53)
int64_bytes <- function(x) {
  lo <- x %% 2^32
  hi <- (x - lo) / 2^32
  as_i32 <- function(v) as.integer(ifelse(v >= 2^31, v - 2^32, v))
  writeBin(as.vector(rbind(as_i32(lo), as_i32(hi))), raw(), size = 4)
}
u32_bytes <- function(x) writeBin(as.integer(ifelse(x >= 2^31, x - 2^32, x)), raw(), size = 4)

# the type numbers of <Rcppz5/c_api.h> and decoders for the raw output
z5_type <- c(int32 = 3L, int64 = 4L, uint32 = 7L, uint64 = 8L, float32 = 9L, float64 = 10L)
decode_raw <- function(bytes, type) {
  switch(type,
    int32 = readBin(bytes, "integer", length(bytes) %/% 4, size = 4),
    uint32 = {
      v <- as.numeric(readBin(bytes, "integer", length(bytes) %/% 4, size = 4))
      v + 2^32 * (v < 0)
    },
    int64 = , uint64 = {
      w <- readBin(bytes, "integer", length(bytes) %/% 4, size = 4)
      lo <- as.numeric(w[c(TRUE, FALSE)])
      hi <- as.numeric(w[c(FALSE, TRUE)])
      lo + 2^32 * (lo < 0) + hi * 2^32
    },
    float32 = readBin(bytes, "numeric", length(bytes) %/% 4, size = 4),
    float64 = readBin(bytes, "numeric", length(bytes) %/% 8, size = 8))
}
read_as <- function(path, key, offset, count, type, piece = 0, reverse = FALSE) {
  decode_raw(Rcppz5:::.z5_read_raw(path, key, offset, count, z5_type[[type]], piece, reverse), type)
}
