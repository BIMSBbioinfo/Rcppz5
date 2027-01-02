# Using z5 (C++) in other R packages

Rcppz5 also provides the headers of
[z5](https://github.com/constantinpape/z5), so other R packages can
compile z5 themselves and use its original C++ API.

This vignette shows how to set up z5 in an R package and the basics. In
order to use z5 directly, the package that depends on Rcppz5 needs C++20
and the codec libraries Rcppz5 was built with. If you need other C++
versions, see
[`vignette("c_interface")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/c_interface.md)
instead.

See the [README](https://github.com/constantinpape/z5#c) of z5 for more
information.

## Setup

    # DESCRIPTION
    Imports: Rcpp
    LinkingTo: Rcpp, Rcppz5

    # src/Makevars
    CXX_STD = CXX20
    PKG_CPPFLAGS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::CxxFlags()")
    PKG_LIBS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::LdFlags()")

[`Rcppz5::CxxFlags()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/CxxFlags.md)
and
[`Rcppz5::LdFlags()`](http://bioinformatics.mdc-berlin.de/Rcppz5/reference/CxxFlags.md)
print the codecs and the paths of their libraries that the installed
Rcppz5 was built with, so both packages agree on which codecs exist.

## Write an array

``` cpp
#include <z5/factory.hxx>                   // z5 before Rcpp.h, as Rcppz5 does
#include <z5/attributes.hxx>
#include <z5/multiarray/array_access.hxx>
#include <Rcpp.h>

z5::filesystem::handle::File file("example.zarr");
z5::createFile(file, true);                 // true: zarr, false: n5
auto ds = z5::createDataset(file, "x", "float64", {4, 5}, {2, 5});   // shape, chunks

std::vector<double> values(20, 1.5);
z5::types::ShapeType shape = {4, 5}, at = {0, 0};
z5::multiarray::ConstArrayView<double> in(values.data(), shape, z5::multiarray::cOrderStrides(shape));
z5::multiarray::writeSubarray<double>(*ds, in, at.begin());
```

## Read an array

``` cpp
auto opened = z5::openDataset(file, "x");
z5::types::ShapeType count = {2, 3}, from = {1, 2};       // 0-based
std::vector<double> block(6);
z5::multiarray::ArrayView<double> out(block.data(), count, z5::multiarray::cOrderStrides(count));
z5::multiarray::readSubarray<double>(*opened, out, from.begin());
```

## Attributes

``` cpp
nlohmann::json attributes = {{"units", "um"}, {"scale", {1, 0.5}}};
z5::writeAttributes(z5::filesystem::handle::Dataset(file, "x"), attributes);
```

## Zarr version and codecs

z5 writes chunks uncompressed unless told otherwise.
`z5::DatasetOptions` sets the compressor, the zarr version and more; for
a zarr v3 array, also create the store with
`z5::createFile(file, true, 3)`.

``` cpp
z5::DatasetOptions options;
options.compressor = "zstd";                // and options.zarrFormat = 3 for zarr v3
auto compressed = z5::createDataset(file, "y", "float64", {4, 5}, {2, 5}, options);
```

z5 throws C++ exceptions, which Rcpp turns into R errors. Buffers that
are not row-major, such as R matrices, and the C++ helpers Rcppz5 builds
on z5 are in
[`vignette("additional_utilities")`](http://bioinformatics.mdc-berlin.de/Rcppz5/articles/additional_utilities.md).
