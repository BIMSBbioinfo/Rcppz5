# Set the attributes of a zarr group or array

Adds attributes to an existing group or array. Attributes that are
already there are kept, unless `attributes` has one of the same name,
which replaces it. (Attributes are stored in `.zattrs` for zarr v2 and
in `zarr.json` for zarr v3.)

## Usage

``` r
z5_set_attributes(path, key = "", attributes)
```

## Arguments

- path:

  Path of the zarr store (a directory), created if it does not exist.

- key:

  Path of the group or array inside the store; `""` for `path` itself.

- attributes:

  A named list. Named lists become JSON objects and unnamed ones arrays.
  Atomic vectors of length 1 become scalars; longer ones become arrays,
  and so does any vector wrapped in
  [`I()`](https://rdrr.io/r/base/AsIs.html), e.g. `I("a")` is `["a"]`.
  `NA` is `null`, and whole numbers are written as integers (`3`, not
  `3.0`). Factors, arrays with `dim` and infinite numbers are refused.

## Value

`path`, invisibly.

## See also

[`z5_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_attributes.md)
to read them.

## Examples

``` r
store <- tempfile(fileext = ".zarr")
z5_create_group(store, "images")
z5_set_attributes(store, "images", list(units = "um", scale = c(1, 0.5)))
z5_attributes(store, "images")
#> $scale
#> [1] 1.0 0.5
#> 
#> $units
#> [1] "um"
#> 
```
