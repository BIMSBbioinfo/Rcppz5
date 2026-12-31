#' Compiler and linker flags for packages that compile z5
#'
#' A package that includes the bundled z5 headers, directly or through
#' `<Rcppz5/read.hpp>`, compiles z5 itself and needs the codec defines and
#' libraries Rcppz5 was installed with. Its `src/Makevars` then has
#'
#' ```
#' CXX_STD = CXX20
#' PKG_CPPFLAGS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::CxxFlags()")
#' PKG_LIBS = $(shell "$(R_HOME)/bin/Rscript" -e "Rcppz5::LdFlags()")
#' ```
#'
#' and its `DESCRIPTION` has `LinkingTo: Rcpp, Rcppz5`. A package that only
#' calls the readers compiled into Rcppz5, through `<Rcppz5.h>`, needs none of
#' this: `LinkingTo: Rcpp, Rcppz5` and `Imports: Rcppz5` suffice.
#'
#' @return The flags, invisibly; they are also printed, for use in Makevars.
#' @examples
#' CxxFlags()
#' LdFlags()
#' @export
CxxFlags <- function() {
  flags <- z5_config("CPPFLAGS")
  cat(flags)
  invisible(flags)
}

#' @rdname CxxFlags
#' @export
LdFlags <- function() {
  flags <- z5_config("LIBS")
  cat(flags)
  invisible(flags)
}

# a field of the configuration written by ./configure
z5_config <- function(field) {
  file <- system.file("z5-config.dcf", package = "Rcppz5", mustWork = TRUE)
  value <- read.dcf(file, fields = field)[1, 1]
  if (is.na(value)) "" else unname(value)
}
