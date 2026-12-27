# Write a zarr array

Creates a zarr array and writes `x` to it. The array keeps R's index
order: element `x[i, j, k]` is element `(i - 1, j - 1, k - 1)` of the
zarr array, as indexed in Python (the inverse of what
[`z5_read()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_read.md)
does).

## Usage

``` r
z5_write(
  x,
  path,
  key = "",
  chunks = NULL,
  dtype = NULL,
  zarr_format = 2L,
  codec = NULL,
  level = NULL,
  blosc_cname = "lz4",
  blosc_shuffle = "byte",
  overwrite = FALSE,
  dimension_names = NULL,
  attributes = NULL,
  n_threads = 1L
)
```

## Arguments

- x:

  An integer, numeric, character, logical or raw vector or array.

- path:

  Path of a zarr (v2 or v3) or n5 store, or of an array.

- key:

  Path of the array inside the store, e.g. `"X/data"`. The groups on the
  way and the store are created. `""` makes the store itself the array.

- chunks:

  Chunk size in each dimension; `NULL` for the default.

- dtype:

  Stored type: one of `"int8"`, `"int16"`, `"int32"`, `"int64"`,
  `"uint8"`, `"uint16"`, `"uint32"`, `"uint64"`, `"float32"`,
  `"float64"` and `"string"`; `NULL` to choose by the type of `x`.

- zarr_format:

  2 or 3.

- codec:

  Compression: `"raw"` (none), `"zlib"`, `"gzip"`, `"blosc"`, `"zstd"`,
  `"bzip2"`, and for zarr v3 only `"lz4"` and `"xz"`; `NULL` for
  `"zlib"` (zarr v2) or `"gzip"` (zarr v3), which are always available.
  The others only if they were compiled in, see
  [`z5_codecs()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_codecs.md).
  (zarr v3 stores `"zlib"` as the numcodecs codec of that name, which
  only some readers know, so use `"gzip"` there. In zarr v2 `"gzip"` is
  stored as `"zlib"`. For lz4 in zarr v2 use `"blosc"`: z5's own lz4
  chunks are not the numcodecs format that zarr-python reads.)

- level:

  Compression level, in the range of the codec; `NULL` for its default.

- blosc_cname, blosc_shuffle:

  For `codec = "blosc"`: the compressor inside blosc (`"lz4"`,
  `"lz4hc"`, `"blosclz"`, `"zlib"` or `"zstd"`) and the shuffle
  (`"none"`, `"byte"` or `"bit"`).

- overwrite:

  If `TRUE`, replace an array that exists at `key`. Groups and files are
  never removed.

- dimension_names:

  Names of the dimensions, for zarr v3 only; `NA` for an unnamed
  dimension.

- attributes:

  A named list of attributes to set on the array, see
  [`z5_set_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_set_attributes.md).

- n_threads:

  Number of threads to write chunks with.

## Value

What
[`z5_info()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_info.md)
reports about the new array, invisibly.

## Details

R types are stored as follows, unless `dtype` says otherwise: integer as
`int32` (`NA` as -2147483648), numeric as `float64`, character as
variable length UTF-8 `string` (no `NA`), raw as `uint8`. A logical
vector needs a `dtype`. Converting to another `dtype` never truncates or
wraps: integers must fit, and numbers can only be stored as an integer
type if they are whole and fit; an error says which value does not.

Chunks are files, and the many small ones that come from small chunk
sizes are slow to read; the default is about 2^18 elements per chunk (2
MB of `float64`).

## See also

[`z5_read()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_read.md),
[`z5_create_group()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_create_group.md),
[`z5_set_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_set_attributes.md)

## Examples

``` r
store <- tempfile(fileext = ".zarr")
z5_write(matrix(1:6, 2), store, "counts", chunks = c(2, 2))
z5_write(c("a", "b"), store, "names")
z5_read(store, "counts")
#>      [,1] [,2] [,3]
#> [1,]    1    3    5
#> [2,]    2    4    6
z5_info(store, "counts")$chunks
#> [1] 2 2
```
