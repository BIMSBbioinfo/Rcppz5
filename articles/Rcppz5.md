# Getting started with Rcppz5

Rcppz5 reads zarr (v2 and v3) and n5 arrays, and writes zarr (v2 and v3)
arrays, groups and attributes, on the local file system. It uses the
header-only [z5](https://github.com/constantinpape/z5) C++ library. This
vignette shows how to read and write arrays from R;
[`vignette("c_interface")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/c_interface.md),
[`vignette("z5_interface")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/z5_interface.md)
and
[`vignette("additional_utilities")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/additional_utilities.md)
are for packages that want to do it from their own C or C++ code.

``` r

library(Rcppz5)
```

## Write an array

[`z5_write()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_write.md)
creates an array and writes a vector or an array to it. The store (a
directory) and the groups on the way to the array are created.

``` r

store <- tempfile(fileext = ".zarr")

img <- array(as.numeric(1:240), c(3, 8, 10))   # channels, y, x
z5_write(img, store, "images/raw", chunks = c(1, 4, 5))
```

## Read an array

[`z5_info()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_info.md)
says what is in an array, without reading it.

``` r

z5_info(store, "images/raw")[c("dtype", "shape", "chunks", "compressor")]
#> $dtype
#> [1] "float64"
#> 
#> $shape
#> [1]  3  8 10
#> 
#> $chunks
#> [1] 1 4 5
#> 
#> $compressor
#> [1] "zlib"
```

[`z5_read()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_read.md)
reads all of it, or a block. `start` is 1-based, as everything in R is,
and `count` is the size of the block.

``` r

all(z5_read(store, "images/raw") == img)
#> [1] TRUE

block <- z5_read(store, "images/raw", start = c(1, 3, 4), count = c(2, 3, 3))
dim(block)
#> [1] 2 3 3
identical(block, img[1:2, 3:5, 4:6])
#> [1] TRUE
```

Arrays keep zarr’s index order: `img[c, y, x]` in R is
`img[c - 1, y - 1, x - 1]` in Python. How the stored types map to R
types is in
[`?z5_read`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_read.md).
A store written by another program reads the same way, whether it is
zarr v2, v3 or n5.

## Groups and attributes

Attributes are the JSON that zarr keeps next to an array or a group
(`.zattrs` in v2, `zarr.json` in v3).
[`z5_set_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_set_attributes.md)
adds to the ones that are there, and
[`z5_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_attributes.md)
reads them.

``` r

z5_create_group(store, "images")   # already there: left as it is
z5_set_attributes(store, "images", list(
  `encoding-type` = "image",
  scale = c(1, 0.5),
  channels = I("dapi")             # I() keeps a length-1 vector an array
))
z5_set_attributes(store, "images", list(units = "um"))

str(z5_attributes(store, "images"))
#> List of 4
#>  $ channels     : chr "dapi"
#>  $ encoding-type: chr "image"
#>  $ scale        : num [1:2] 1 0.5
#>  $ units        : chr "um"
```

Named lists become JSON objects, unnamed ones arrays, `NA` is `null`.
[`z5_create_group()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_create_group.md)
is only needed for empty groups or to set attributes, since
[`z5_write()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_write.md)
makes the groups of its arrays. Attributes can be given to
[`z5_write()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_write.md)
too, for the array it writes.

## Types, strings and overwriting

R’s integer, numeric, raw and character vectors are stored as `int32`,
`float64`, `uint8` and variable-length UTF-8 strings. `dtype` chooses
another stored type, and nothing is truncated or wrapped when it does: a
value that does not fit is an error, and so is an `NA` that the type
cannot hold.

``` r

z5_write(c(5, 70, 900), store, "counts", dtype = "uint16")
z5_read(store, "counts")
#> [1]   5  70 900

tryCatch(
  z5_write(70000, store, "too_big", dtype = "uint16"),
  error = function(e) cat("Error:", conditionMessage(e), "\n")
)
#> Error: z5: the value 70000 at position 1 of the input is not a whole number that fits uint16
file.exists(file.path(store, "too_big"))   # nothing was created
#> [1] FALSE

z5_write(c("alpha", "bêta", "日本語"), store, "names")
z5_read(store, "names")
#> [1] "alpha"  "bêta"   "日本語"
```

An existing array is only replaced with `overwrite = TRUE`; the old one
is kept until the new one has been checked. Groups and files are never
removed.

``` r

z5_write(1:3, store, "counts", overwrite = TRUE)
z5_read(store, "counts")
#> [1] 1 2 3
```

## Zarr version, chunks and codecs

A store holds one zarr version, set by `zarr_format` (2, the default, or
3) the first time something is written to it; give the same
`zarr_format` for every later write. Version 3 arrays can have dimension
names.

``` r

store3 <- tempfile(fileext = ".zarr")
z5_write(img, store3, "images/raw", zarr_format = 3,
         chunks = c(1, 4, 5), dimension_names = c("c", "y", "x"))
z5_info(store3, "images/raw")$dimension_names
#> [1] "c" "y" "x"
```

Chunks are files, so many small ones are slow to read. The default is
about 2^18 elements per chunk; set `chunks` (one entry per dimension)
for another shape.

The `codec` compresses the chunks: `"raw"` (none), `"zlib"`, `"gzip"`,
`"blosc"`, `"zstd"` and `"bzip2"`, and for zarr v3 `"lz4"` and `"xz"`.
The default is zlib for v2 and gzip for v3, which every zarr reader has.
The others are only there if they were compiled in, and a chunk that
uses a codec that is not there cannot be read.
[`z5_codecs()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_codecs.md)
says which are:

``` r

z5_codecs()
#> blosc bzip2  gzip   lz4   raw    xz  zlib  zstd 
#>  TRUE  TRUE  TRUE  TRUE  TRUE  TRUE  TRUE  TRUE
```

``` r

codec <- if (z5_codecs()[["zstd"]]) "zstd" else "gzip"
info <- z5_write(rnorm(1e5), store3, "signal", zarr_format = 3, codec = codec, level = 3)
info$compressor
#> [1] "zstd"
```

The codecs that zarr-python reads in both formats are zlib, gzip, blosc,
zstd and bzip2. In zarr v2 `"gzip"` is stored as zlib, and `"lz4"` and
`"xz"` are refused: use `codec = "blosc"` with `blosc_cname = "lz4"` for
lz4 there. See
[`?z5_write`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_write.md)
for the options of each codec.

## Stores that carry consolidated metadata

AnnData and SpatialData write, along with a store, a copy of the
metadata of everything in it (`.zmetadata` in v2, an entry of
`zarr.json` in v3). The copy is made when the store is written, so a
reader that trusts it does not see an array or group that is added
afterwards.
[`z5_drop_consolidated()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_drop_consolidated.md)
removes it, and the readers then look at the directories instead.
Python’s `zarr.consolidate_metadata()` makes it again.

``` r

dropped <- z5_drop_consolidated(store)
dropped   # FALSE: this store has none
#> [1] FALSE
```

## What it does not do

Rcppz5 works on the local file system: there is no S3 or GCS. Zarr is
written in version 2 and 3, with numeric, raw and string arrays and
without sharding, and n5 can be read but not written.
