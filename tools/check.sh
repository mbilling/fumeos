#!/bin/sh
# make check: every part of the PC and ARM tests, JOBS (6) at a time, each in its own container,
# on a copy of the source in build/snap, so that editing goes on meanwhile.
# usage: check.sh [ARCH-PART...]    e.g. check.sh x86-core arm-wifi; without any, all of them
# The logs are build/test/ARCH-PART.txt.
if [ "$1" = one ]; then
  arch=${2%%-*}; part=${2#*-}; log=build/test/$2.txt; start=$(date +%s)
  a=; [ "$arch" = arm ] && a=arm
  case $part in
    crypto) set -- python3 -B test/crypto.py $a;;
    seal) set -- python3 -B test/seal.py $a;;
    fs) set -- python3 -B test/fs.py $a;;
    fumefs) set -- python3 -B test/fumefs.py;;
    asm) set -- python3 -B test/asm.py;;
    sound) set -- python3 -B test/sound.py;;
    *) grep -q "^if part('$part')" test/run.py || { echo "FAILED: there is no part $part"; exit 1; }
       set -- python3 -B test/run.py "$part";;
  esac
  if docker run --rm -v "$PWD/build/snap":/w -e "ARCH=$a" fumeos-box "$@" > "$log" 2>&1
  then word=passed; code=0; else word=FAILED; code=1; fi
  echo "$word $arch $part $(($(date +%s) - start))s"
  [ $code = 0 ] || grep -a -A 12 '^FAIL\|^Traceback' "$log"
  exit $code
fi
mkdir -p build/snap build/test
rsync -a --delete --exclude /build --exclude /.git ./ build/snap/ || exit 1
docker build -q -t fumeos-box - < Dockerfile > /dev/null || exit 1
if [ $# = 0 ]; then
  parts=$(sed -n "s/^if part('\([a-z]*\)').*/\1/p" test/run.py)
  for p in $parts crypto seal fs; do set -- "$@" "x86-$p" "arm-$p"; done
  set -- "$@" x86-fumefs x86-asm x86-sound # the tool on the development computer: once is enough; the assembler is x86 only
fi
start=$(date +%s)
if printf '%s\n' "$@" | xargs -n 1 -P "${JOBS:-6}" sh tools/check.sh one
then echo "all $# passed in $(($(date +%s) - start))s"; else echo "SOME FAILED, in $(($(date +%s) - start))s"; exit 1; fi
