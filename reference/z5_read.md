# Read a zarr or n5 array

Reads the whole array or a block of it. The result keeps zarr's index
order: `x[i, j, k]` is element `(i - 1, j - 1, k - 1)` of the array, as
indexed in Python.

## Usage

``` r
z5_read(path, key = "", start = NULL, count = NULL, n_threads = 1L)
```

## Arguments

- path:

  Path of a zarr (v2 or v3) or n5 store, or of an array.

- key:

  Path of the array inside the store, e.g. `"images/raw/0"`; `""` when
  `path` is the array itself.

- start:

  1-based index of the first element to read in each dimension; `NULL`
  for the beginning.

- count:

  Number of elements to read in each dimension; `NULL` for everything
  from `start` to the end.

- n_threads:

  Number of threads to read chunks with.

## Value

A vector for arrays with 0 or 1 dimensions, otherwise an array with
`dim` equal to `count`.

## Details

Data types map to R as follows: int8, int16, int32, uint8 and uint16 to
integer; uint32, int64, uint64, float32 and float64 to double (64-bit
integers beyond 2^53 lose precision); complex to complex; strings to
character; variable-length bytes to a list of raw vectors. Missing
chunks read as the fill value.

## Examples

``` r
store <- tempfile(fileext = ".zarr")
z5_write(matrix(1:6, 2), store, "x")
z5_read(store, "x")
#>      [,1] [,2] [,3]
#> [1,]    1    3    5
#> [2,]    2    4    6
z5_read(store, "x", start = c(1, 2), count = c(2, 2))
#>      [,1] [,2]
#> [1,]    3    5
#> [2,]    4    6
```
