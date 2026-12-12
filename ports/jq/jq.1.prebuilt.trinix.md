## DESCRIPTION

jq reads JSON texts from the files named, or from the standard input,
runs the filter on each and writes what it yields as JSON. Upstream's
page puts its overview under SYNOPSIS; the sections that follow are
the language (FILTERS through COMMENTS) and the options (INVOKING
JQ).

## STANDARDS

jq is not in POSIX; its language is jq's own (https://jqlang.org). The
trinix build is jq 1.8.2 without the oniguruma regex library: **test**,
**match**, **capture**, **scan**, **splits**, **split**/2, **sub** and
**gsub** stop with jq's error "jq was compiled without ONIGURUMA regex
library" and exit status 5. It has decNumber, so number literals keep
their digits as this page says. Of the math functions, those trinix's
libm lacks stop with "not found at build time": **drem**, **erf**,
**erfc**, **exp10**, **gamma**, **lgamma**, **lgamma_r**, **tgamma**,
**j0**, **j1**, **jn**, **y0**, **y1**, **yn**, **logb**, **ilogb**,
**nextafter**, **nexttoward**, **scalb**, **scalbln** and
**significand**.

On trivm numbers are the machine's ternary doubles, not IEEE 754
ones: integers are exact up to about 1.4e21, not 2^53, and results
print with the fewest digits that read back as the same number, so
`0.1 + 0.2` is 0.3 there, while a decimal fraction that is not exact
in ternary can print with up to 21 digits (`2.5 | sqrt`). The largest
number, which infinity prints as, is about 1.12e+4695. jq's strings are UTF-8 inside as on any
system; files, the terminal, arguments and file names are trinix text
and are converted on the way in and out. A character no tryte holds
(above U+2671, outside U+10001..U+12671) cannot be printed as itself
on trivm: use **-a** (**--ascii-output**) for such strings. Values of
**$ENV** and **env** are taken as they are, which is right for ASCII.

This page is jq 1.8.2's own jq.1.prebuilt, converted to Markdown by
man/troff2md.py; jq is under the MIT license, decNumber under the ICU
license (/pkg/share/licenses/jq).
