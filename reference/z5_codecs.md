# Compression codecs available in this build

Chunks compressed with a codec that is not available cannot be read.
zlib and gzip are always available; blosc, zstd, lz4, bzip2 and xz when
their libraries were found at installation.

## Usage

``` r
z5_codecs()
```

## Value

A named logical vector.

## Examples

``` r
z5_codecs()
#> blosc bzip2  gzip   lz4   raw    xz  zlib  zstd 
#>  TRUE  TRUE  TRUE  TRUE  TRUE  TRUE  TRUE  TRUE 
```
