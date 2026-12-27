# Shared by the writing tests.

# a path for a new store; nothing exists there yet
new_store <- function() tempfile(fileext = ".zarr")

# is the codec compiled into this build of Rcppz5?
has_codec <- function(name) isTRUE(z5_codecs()[[name]])
