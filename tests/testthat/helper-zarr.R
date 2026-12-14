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
