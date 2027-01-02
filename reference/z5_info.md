# Describe a zarr or n5 array

Describe a zarr or n5 array

## Usage

``` r
z5_info(path, key = "")
```

## Arguments

- path:

  Path of a zarr (v2 or v3) or n5 store, or of an array.

- key:

  Path of the array inside the store, e.g. `"images/raw/0"`; `""` when
  `path` is the array itself.

## Value

A list with `path`, `format` (`"zarr"` or `"n5"`), `zarr_format`,
`dtype`, `shape`, `chunks`, `shards` (`NULL` unless sharded),
`compressor` and `dimension_names` (`NULL` if the array has none).

## Examples

``` r
store <- tempfile(fileext = ".zarr")
z5_write(matrix(1:6, 2), store, "x")
z5_info(store, "x")
#> $path
#> [1] "/tmp/Rtmp8uPHMI/file1bc53c764c3c.zarr/x"
#> 
#> $format
#> [1] "zarr"
#> 
#> $zarr_format
#> [1] 2
#> 
#> $dtype
#> [1] "int32"
#> 
#> $shape
#> [1] 2 3
#> 
#> $chunks
#> [1] 2 3
#> 
#> $shards
#> NULL
#> 
#> $compressor
#> [1] "zlib"
#> 
#> $dimension_names
#> NULL
#> 
```
