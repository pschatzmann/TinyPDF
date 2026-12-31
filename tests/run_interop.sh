#!/bin/sh
# Checks a generated document with the tools of poppler and with Ghostscript
# usage: run_interop.sh <interop program> <data directory> <work directory>
set -e
program=$1
data=$2
work=$3

fail() {
  echo "failed: $1"
  exit 1
}

# Tools report the problems of a document on stderr
quiet() {
  "$@" 2>"$work/errors.txt" || fail "$*"
  if [ -s "$work/errors.txt" ]; then
    cat "$work/errors.txt"
    fail "$*"
  fi
}

mkdir -p "$work"
rm -f "$work"/image-* "$work"/page-*
pdf=$work/interop.pdf
(cd "$work" && "$program")

quiet pdfinfo "$pdf" >"$work/info.txt"
grep -q "^Title: *TinyPDF Tést €" "$work/info.txt" || fail "title"
grep -q "^Pages: *4" "$work/info.txt" || fail "number of pages"

quiet pdftotext -enc UTF-8 "$pdf" "$work/text.txt"
grep -q "äöü ß é € “quotes” – ™" "$work/text.txt" || fail "characters"
# there is a form feed at the start of each page
[ "$(tr -d '\f' <"$work/text.txt" | grep -c '^Line [0-9]*$')" = 100 ] || fail "lines"

# The images must be the same as the original. BMP files are stored upside down
quiet pdfimages -all "$pdf" "$work/image"
cmp "$work/image-000.jpg" "$data/rgb.jpg"
cmp "$work/image-001.jpg" "$data/progressive.jpg"
cmp "$work/image-002.jpg" "$data/gray.jpg"
rm -f "$work"/image-*
quiet pdfimages "$pdf" "$work/image"
cmp "$work/image-004.ppm" "$data/rgb.ppm"
cmp "$work/image-006.ppm" "$data/palette.ppm"
cmp "$work/image-009.ppm" "$data/rgb.ppm"

quiet pdftoppm -r 72 -png "$pdf" "$work/page"

if command -v gs >/dev/null; then
  gs -q -dNOPAUSE -dBATCH -dPDFSTOPONERROR -sDEVICE=nullpage "$pdf" \
    >"$work/gs.txt" 2>&1 || { cat "$work/gs.txt"; fail "Ghostscript"; }
  [ ! -s "$work/gs.txt" ] || { cat "$work/gs.txt"; fail "Ghostscript"; }
fi
echo "OK"
