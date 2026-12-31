# Read the attributes of a zarr or n5 group or array

Read the attributes of a zarr or n5 group or array

## Usage

``` r
z5_attributes(path, key = "", json = FALSE)
```

## Arguments

- path:

  Path of a zarr (v2 or v3) or n5 store, or of an array.

- key:

  Path of the group or array inside the store; `""` for `path` itself.

- json:

  If `TRUE`, return the attributes as a JSON string.

## Value

A named list (JSON arrays of numbers, strings or booleans become
vectors), or a string if `json = TRUE`.

## Examples

``` r
store <- tempfile(fileext = ".zarr")
z5_write(1:3, store, "x", attributes = list(units = "um"))
z5_attributes(store, "x")
#> $units
#> [1] "um"
#> 
```
