# Create a zarr group

Creates the group `key` in the zarr store at `path`, with the groups on
the way and the store itself. Groups that exist are left as they are,
and a plain directory becomes a group.
[`z5_write()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_write.md)
creates the groups of its arrays, so this is only needed for empty
groups or to set attributes.

## Usage

``` r
z5_create_group(path, key = "", zarr_format = 2L)
```

## Arguments

- path:

  Path of the zarr store (a directory), created if it does not exist.

- key:

  Path of the group inside the store, e.g. `"obsm"`; `""` for the store
  itself.

- zarr_format:

  2 or 3. A store holds one format: a group of the other format on the
  way is an error.

## Value

`path`, invisibly.

## See also

[`z5_write()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_write.md),
[`z5_set_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_set_attributes.md)

## Examples

``` r
store <- tempfile(fileext = ".zarr")
z5_create_group(store, "images")
```
