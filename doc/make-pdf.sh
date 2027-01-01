#!/usr/bin/env bash
####
# Make PDFs of AsciiDoc manuals, any warning fails
#   doc/make-pdf.sh OUTPUT_DIR [NAME...]
# NAME is a file name without .adoc, default is every manual.
# Files included by another file get no PDF.
####
set -euo pipefail
die() { echo "error: $*" >&2; exit 1; }
[ $# -ge 1 ] || die "usage: $0 OUTPUT_DIR [NAME...]"
command -v asciidoctor-pdf >/dev/null || die "asciidoctor-pdf not found"
mkdir -p "$1"
out=$(cd "$1" && pwd)
shift
cd "$(dirname "${BASH_SOURCE[0]}")"
if [ $# -eq 0 ]; then
  for f in *.adoc; do
    grep -q -F "include::${f}[" -- *.adoc || set -- "$@" "${f%.adoc}"
  done
fi
for name in "$@"; do
  [ -f "$name.adoc" ] || die "no manual $name.adoc"
  # License icons come from the web, retry a failed download
  for try in 1 2 3; do
    if asciidoctor-pdf --failure-level=WARN -a allow-uri-read -o "$out/$name.pdf" "$name.adoc"; then
      echo "made $name.pdf"
      continue 2
    fi
    [ "$try" -eq 3 ] || sleep 15
  done
  die "failed on $name.adoc"
done
