#!/bin/sh
# The SDK's SDL2 is newer than a TV's, so a build can import a function that the
# TV does not have; the app then fails to start. This checks every dynamic
# symbol build/orbitplay imports against tests/tv-symbols.txt, the imports
# proven to exist on a TV.
#   check-symbols.sh            fail on an import that is not in the list
#   check-symbols.sh --update   prove the imports against the TV's own libraries
#                               (.deps/tvlibs, copied by setup.sh) and write the list
set -e
. "$(dirname "$0")/lib.sh"
LIST=tests/tv-symbols.txt
IMPORTS='$CROSS-nm -D --undefined-only build/orbitplay | awk "{print \$2}" | sed "s/@.*//" | grep -v "^__gmon_start__$\|^_ITM\|^__cxa_finalize$\|^_Jv" | sort -u'

if [ "$1" = "--update" ]; then
  [ -f "$ROOT/.deps/tvlibs/libSDL2-2.0.so.0" ] || { echo "no TV libraries: set TV and run setup.sh"; exit 2; }
  in_sdk "
    for lib in .deps/tvlibs/*; do \$CROSS-nm -D --defined-only \"\$lib\" | awk '{print \$3}' | sed 's/@.*//'; done | sort -u > build/tv-have.txt
    $IMPORTS > build/tv-need.txt
    missing=\$(comm -23 build/tv-need.txt build/tv-have.txt)
    if [ -n \"\$missing\" ]; then echo 'MISSING on the TV:'; echo \"\$missing\"; exit 1; fi
    cp build/tv-need.txt $LIST
    echo \"\$(wc -l < $LIST) imports proven on the TV and written to $LIST\""
else
  in_sdk "
    $IMPORTS > build/tv-need.txt
    unknown=\$(comm -23 build/tv-need.txt $LIST)
    if [ -n \"\$unknown\" ]; then
      echo 'Imports that are not proven to exist on a TV:'; echo \"\$unknown\"
      echo 'Run scripts/check-symbols.sh --update with a TV to prove them.'; exit 1
    fi
    echo \"all \$(wc -l < build/tv-need.txt) imported symbols are proven on the TV\""
fi
