# Remove the consolidated metadata of a zarr group

Consolidated metadata is a copy of the metadata of everything below a
group, kept in one place (`.zmetadata` in zarr v2, the
`consolidated_metadata` entry of `zarr.json` in zarr v3) so that a
reader can open a large or remote store with one request. AnnData and
SpatialData write it. The copy is taken when it is made, so once a group
or array is added below, a reader that trusts it no longer sees the new
node. Remove it after adding to such a store: readers then list the
directories, as they do for any store without it. (Python's
`zarr.consolidate_metadata()` makes it again.)

## Usage

``` r
z5_drop_consolidated(path, key = "")
```

## Arguments

- path:

  Path of the zarr store (a directory), created if it does not exist.

- key:

  Path of the group inside the store; `""` for `path` itself. The
  consolidated metadata is kept by the group it was made for, usually
  the root of the store, so for a node inside a larger store this is
  called for the root and for the groups on the way.

## Value

`TRUE` if there was consolidated metadata and it is gone, `FALSE` if
there was none, invisibly.

## See also

[`z5_create_group()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_create_group.md),
[`z5_set_attributes()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/z5_set_attributes.md)

## Examples

``` r
store <- tempfile(fileext = ".zarr")
z5_create_group(store)
z5_drop_consolidated(store)
```
