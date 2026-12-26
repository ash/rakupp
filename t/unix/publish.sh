#!/bin/sh
# The gate for tools/ci-publish.sh -- what a release must hold before it is
# made, and how it is made.
#
#   sh t/unix/publish.sh
#
# In TAP, against small made-up files and a `gh` of its own, so it reaches no
# network and no release:
#
#   * the full set of tools/release-files.txt passes
#   * a missing archive, a missing or wrong checksum and a file nobody listed
#     each fail, and are named
#   * the Windows checksum (upper case, bare, CRLF) is read like the others
#   * a new release is created with every file in ONE `gh release create`
#   * a release that exists already is filled first and marked latest last
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
TOOL="$HERE/../../tools/ci-publish.sh"
LIST="$HERE/../../tools/release-files.txt"
ROOT=$(mktemp -d "${TMPDIR:-/tmp}/rakupp-publish.XXXXXX")
trap 'rm -rf "$ROOT"' EXIT INT TERM

N=0 BAD=0
ok() { # <command's status> <what>
    N=$((N + 1))
    if [ "$1" = 0 ]; then echo "ok $N - $2"; else
        BAD=$((BAD + 1)); echo "not ok $N - $2"; sed 's/^/# /' "$ROOT/out"; fi
}
sha() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }

# One file for each line of the list, the `*` of a wheel's platform filled in.
fill() {
    rm -rf "$ROOT/f"; mkdir -p "$ROOT/f"
    ( cd "$ROOT/f"
      grep -v '^#' "$LIST" | grep . | sed -e 's/@V@/9.8.7/' -e 's/@TAG@/v9.8.7/' -e 's/\*/2_17/' |
      while read -r f; do
          echo "this is $f" > "$f"
          case $f in
              *.whl) ;;
              *windows*) sha "$f" | cut -c1-64 | tr 'a-f' 'A-F' | sed 's/$/\r/' > "$f.sha256" ;;
              *) sha "$f" > "$f.sha256" ;;
          esac
      done )
}
check() { sh "$TOOL" check v9.8.7 9.8.7 "$ROOT/f" > "$ROOT/out" 2>&1 && RC=0 || RC=$?; }
refuses() { # <what it must say> <description>
    check
    { [ "$RC" != 0 ] && grep -qF -- "$1" "$ROOT/out"; } && ok 0 "$2" || ok 1 "$2"
}

fill; check; ok "$RC" 'the full set passes'
fill; rm "$ROOT/f/rakupp-macos-universal.tar.gz" "$ROOT/f/rakupp-macos-universal.tar.gz.sha256"
refuses 'missing: rakupp-macos-universal.tar.gz' 'a missing archive is refused, and named'
fill; rm "$ROOT/f/rakupp-linux-x86_64.tar.gz.sha256"
refuses 'no checksum: rakupp-linux-x86_64.tar.gz.sha256' 'a missing checksum is refused'
fill; echo more >> "$ROOT/f/rakupp-windows-x64.zip"
refuses 'checksum mismatch: rakupp-windows-x64.zip' 'a file that is not what its checksum says is refused'
fill; echo x > "$ROOT/f/rakupp-plan9-vax.tar.gz"
refuses 'not in release-files.txt: rakupp-plan9-vax.tar.gz' 'a file nobody listed is refused'
fill; echo x > "$ROOT/f/rakulang-9.8.7-py3-none-manylinux_2_28_x86_64.whl"
refuses '2 files match' 'two wheels for one platform are refused'
fill; mv "$ROOT/f/rakulang-9.8.7-py3-none-win_amd64.whl" "$ROOT/f/rakulang-9.8.6-py3-none-win_amd64.whl"
refuses 'missing: rakulang-9.8.7-py3-none-win_amd64.whl' "another version's wheel is refused"

# ---- making it -------------------------------------------------------------
mkdir -p "$ROOT/bin"
cat > "$ROOT/bin/gh" <<'EOT'
#!/bin/sh
[ "$2" = view ] && exit "$GH_VIEW"
echo "$*" >> "$GH_LOG"
EOT
chmod +x "$ROOT/bin/gh"
release() { # <what `gh release view` exits with> <latest>
    fill; : > "$ROOT/log"
    PATH="$ROOT/bin:$PATH" GH_VIEW=$1 GH_LOG="$ROOT/log" \
        sh "$TOOL" release v9.8.7 "$2" "$ROOT/f" > "$ROOT/out" 2>&1 && RC=0 || RC=$?
    cat "$ROOT/log" >> "$ROOT/out"
}
has() { grep -q -- "$1" "$ROOT/log" && ok 0 "$2" || ok 1 "$2"; }

release 1 true
ok "$RC" 'a new release is made'
[ "$(grep -c . "$ROOT/log")" = 1 ] && ok 0 'by one gh command' || ok 1 'by one gh command'
has '^release create v9.8.7 .*--latest=true ' 'which makes it latest'
want=$(($(ls "$ROOT/f" | grep -vc '^versioned$') + $(ls "$ROOT/f/versioned" | wc -l)))
got=$(tr ' ' '\n' < "$ROOT/log" | grep -c "^$ROOT/f/")
[ "$want" = "$got" ] && ok 0 "with all $want files" || ok 1 "with all $want files, not $got"
has '/versioned/rakupp-9.8.7-linux-x86_64.tar.gz.sha256' 'the versioned copies among them'

release 1 false
has '^release create v9.8.7 .*--latest=false ' 'a patch of an older minor is not made latest'

release 0 true
ok "$RC" 'a release that exists already is filled'
[ "$(cut -d' ' -f2 "$ROOT/log" | tr '\n' ' ')" = 'upload edit ' ] \
    && ok 0 'first its files, then its mark' || ok 1 'first its files, then its mark'

echo "1..$N"
if [ "$BAD" -gt 0 ]; then echo "# $BAD of $N checks failed"; exit 1; fi
echo "# all $N checks passed"
