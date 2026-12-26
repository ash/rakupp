#!/bin/sh
# The gate for tools/install.sh -- install, upgrade, uninstall.
#
#   sh t/unix/install.sh rakupp-macos-universal.tar.gz
#
# Drives the POSIX engine installer end to end against a local release archive
# and asserts what it did, in TAP. The POSIX sibling of t/windows/install.ps1,
# and it checks the same properties that one does:
#
#   * the engine it unpacked RUNS (6 * 7, not a file-exists check)
#   * `raku++` is there with no question asked, a RELATIVE link that runs, and
#     an archive from before it carried one still gets it -- and where no
#     symlink can be made there is no raku++ at all, never a copy
#   * --no-raku-alias leaves no `raku`, --raku-alias makes one that runs -- and
#     that is a COMPLETE engine, so `raku --exe` compiles through it
#   * the `raku` link is RELATIVE, which is what lets the prefix be moved
#   * a re-run keeps the name the install had, and adds no second startup line
#   * a startup file gains exactly one line, and every other byte of it comes
#     back unchanged -- the property the whole env-file design exists for
#   * the env file actually puts bin/ on PATH when a shell sources it
#   * so does the line the summary prints for the terminal that ran it
#   * the piped form works: under `curl ... | sh` the script IS standard input,
#     so a question that reads stdin would eat the rest of the installer
#   * --uninstall removes the prefix and restores the startup file byte for byte
#   * a binary that does not start fails the install with the loader's reason,
#     and a glibc too old for the archive is named as the cause
#   * an unsupported platform prints the source build and fails, rather than
#     downloading something that cannot run
#   * a release without this machine's archive is named, with the newest one
#     that has it; a version that does not exist is called that; and a network
#     that does not answer is not blamed on the release
#   * a musl Linux (Alpine) is sent the musl archive and a glibc one the glibc
#     archive -- each build fails to start on the other libc
#
# Everything happens inside a temporary HOME, so unlike the Windows gate -- which
# really does edit HKCU while it runs -- this touches nothing on the machine.

set -eu

ARCHIVE=${1-}
INSTALLER=${2-}

HERE=$(cd "$(dirname "$0")" && pwd)
[ -n "$INSTALLER" ] || INSTALLER="$HERE/../../tools/install.sh"
[ -f "$INSTALLER" ] || { echo "no installer at $INSTALLER" >&2; exit 2; }
[ -n "$ARCHIVE" ] || { echo "usage: sh t/unix/install.sh <archive> [installer]" >&2; exit 2; }
[ -f "$ARCHIVE" ] || { echo "no archive at $ARCHIVE" >&2; exit 2; }
ARCHIVE=$(cd "$(dirname "$ARCHIVE")" && pwd)/$(basename "$ARCHIVE")

N=0
BAD=0
ok() { # <0|1> <what> [detail]
    N=$((N + 1))
    if [ "$1" = 1 ]; then
        echo "ok $N - $2"
    else
        BAD=$((BAD + 1))
        echo "not ok $N - $2"
        [ $# -gt 2 ] && [ -n "$3" ] && echo "# $3" || true
    fi
}
is() { # <got> <want> <what>
    if [ "$1" = "$2" ]; then ok 1 "$3"; else ok 0 "$3" "want [$2] got [$1]"; fi
}

ROOT=$(mktemp -d "${TMPDIR:-/tmp}/rakupp-gate.XXXXXX")
cleanup() { chmod -R u+w "$ROOT" 2>/dev/null || true; rm -rf "$ROOT"; }
trap cleanup EXIT INT TERM

HOME_DIR="$ROOT/home"
PREFIX="$ROOT/home/.rakupp"
PREFIX2="$ROOT/home/.rakupp2"
BIN="$PREFIX/bin"
EXE="$BIN/rakupp"
PLUS="$BIN/raku++"
ALIAS="$BIN/raku"
mkdir -p "$HOME_DIR"
echo "# prefix $PREFIX"

# A startup file with content of its own on BOTH sides of where the installer
# will write, so a run that rewrites the file rather than appending one line is
# caught, and so is an uninstall that takes a neighbour with it.
PROFILE="$HOME_DIR/.profile"
printf '# gate: line before\nexport RAKUPP_GATE_BEFORE=1\n' >  "$PROFILE"
printf '# gate: line after\nexport RAKUPP_GATE_AFTER=1\n'   >> "$PROFILE"
cp "$PROFILE" "$ROOT/profile.orig"

# SHELL decides which startup files the installer writes to; pin it so the
# gate asserts against a known set rather than whatever runs CI.
run_installer() { # args...
    env -i HOME="$HOME_DIR" PATH="$PATH" SHELL=/bin/sh TMPDIR="$ROOT" \
        sh "$INSTALLER" "$@" > "$ROOT/out" 2>&1 && RC=0 || RC=$?
    sed 's/^/# /' < "$ROOT/out"
    return 0
}

answer() { # exe -> what it says for 6 * 7
    "$1" -e 'print 6 * 7' 2>/dev/null || true
}

lines_matching() { # file pattern -> count
    # `grep -c` prints the count AND exits 1 when the count is zero, so a
    # `|| echo 0` fallback appends a SECOND zero and every comparison against
    # an expected 0 fails. Take the output and let the status go.
    [ -f "$1" ] || { echo 0; return; }
    _c=$(grep -cF "$2" "$1" 2>/dev/null || true)
    [ -n "$_c" ] || _c=0
    echo "$_c"
}

# ---- install, without the second name --------------------------------------
run_installer --archive "$ARCHIVE" --dir "$PREFIX" --no-raku-alias --yes
is "$RC" 0 'installer exits 0'
[ -x "$EXE" ] && ok 1 'bin/rakupp is there' || ok 0 'bin/rakupp is there'
is "$(answer "$EXE")" 42 'the installed rakupp runs'
is "$(answer "$PLUS")" 42 'raku++ is there with no question asked, and runs'
is "$(readlink "$PLUS" 2>/dev/null || echo '(not a symlink)')" rakupp 'raku++ is a relative symlink to rakupp'
[ -e "$ALIAS" ] && ok 0 '--no-raku-alias leaves no raku' || ok 1 '--no-raku-alias leaves no raku'
[ -f "$PREFIX/rakupp-install.json" ] && ok 1 'the install left a receipt' || ok 0 'the install left a receipt'
is "$(lines_matching "$PROFILE" '# rakupp')" 1 'the startup file gained exactly one line'

# The env file has to WORK, not merely exist: sourcing it is what a new shell
# does, and it is the only thing standing between the install and a PATH that
# never mentions it.
SOURCED=$(env -i HOME="$HOME_DIR" PATH=/usr/bin:/bin sh -c '. "$HOME/.rakupp/env"; command -v rakupp' 2>/dev/null || true)
is "$SOURCED" "$EXE" 'sourcing the env file puts bin/ on PATH'

# The summary names a line for the terminal that ran the one-liner, which keeps
# the PATH it had. Run it exactly as printed -- that text is what gets pasted.
PRINTED=$(sed -n 's/^        \(\. ".*"\)$/\1/p' "$ROOT/out")
NOW=$(env -i HOME="$HOME_DIR" PATH=/usr/bin:/bin sh -c "$PRINTED; command -v rakupp" 2>/dev/null || true)
is "$NOW" "$EXE" 'the line the summary prints puts bin/ on PATH'

# ---- upgrade, asking for the second name -----------------------------------
run_installer --archive "$ARCHIVE" --dir "$PREFIX" --raku-alias --yes
is "$RC" 0 'a re-run over an existing install exits 0'
is "$(answer "$ALIAS")" 42 'raku runs, and finds the runtime beside it'
is "$(lines_matching "$PROFILE" '# rakupp')" 1 'the re-run did not add a second line'

# A RELATIVE link, so the prefix can be moved afterwards. An absolute one works
# until someone renames a directory above it, and then silently runs whatever
# is at the old path -- or nothing.
LINK=$(readlink "$ALIAS" 2>/dev/null || echo '(not a symlink)')
is "$LINK" rakupp 'the raku name is a relative symlink to rakupp'

# A second name is a complete engine, not a stub: --exe has to find the runtime
# through it. This is the check that would fail if rakupp ever resolved its
# home from argv[0] instead of from its real executable path.
( cd "$ROOT" && echo 'say "gate-exe-ok"' > g.raku && "$ALIAS" --exe g.raku -o g >/dev/null 2>&1 ) || true
is "$( [ -x "$ROOT/g" ] && "$ROOT/g" 2>/dev/null || echo FAILED)" gate-exe-ok 'raku --exe compiles and the binary runs'

# Moving the prefix must not break the name -- that is what relative buys.
mv "$PREFIX" "$ROOT/moved"
is "$(answer "$ROOT/moved/bin/raku")" 42 'the raku name survives a moved prefix'
is "$(answer "$ROOT/moved/bin/raku++")" 42 'so does raku++'
mv "$ROOT/moved" "$PREFIX"

# ---- a run with no say either way keeps the name it had ---------------------
run_installer --archive "$ARCHIVE" --dir "$PREFIX" --yes
is "$RC" 0 'a third run exits 0'
is "$(answer "$ALIAS")" 42 'an upgrade keeps the raku name it had'
is "$(answer "$PLUS")" 42 'and raku++'

# ---- the piped form, which is how the one-liner actually arrives ------------
# `curl ... | sh` makes the SCRIPT standard input. A prompt that read stdin
# would consume the rest of the installer and run half a program.
cat "$INSTALLER" | env -i HOME="$HOME_DIR" PATH="$PATH" SHELL=/bin/sh TMPDIR="$ROOT" \
    sh -s -- --archive "$ARCHIVE" --dir "$PREFIX2" --raku-alias --no-path --yes \
    > "$ROOT/out2" 2>&1 && RC=0 || RC=$?
sed 's/^/# /' < "$ROOT/out2"
is "$RC" 0 'the piped form exits 0'
is "$(answer "$PREFIX2/bin/raku")" 42 'the piped form installs a working raku'
is "$(lines_matching "$PROFILE" '# rakupp')" 1 '--no-path left the startup file alone'

# ---- uninstall, through the copy the install left in the prefix -------------
# Someone who installed through `curl | sh` has no file of their own, so that
# copy IS the documented undo command -- run it, do not merely look for it.
COPY="$PREFIX/install.sh"
[ -f "$COPY" ] && ok 1 'the install left a copy of itself in the prefix' \
               || ok 0 'the install left a copy of itself in the prefix'
UNDO=$INSTALLER
[ -f "$COPY" ] && UNDO=$COPY
env -i HOME="$HOME_DIR" PATH="$PATH" SHELL=/bin/sh sh "$UNDO" --dir "$PREFIX" --uninstall --yes \
    > "$ROOT/out3" 2>&1 && RC=0 || RC=$?
sed 's/^/# /' < "$ROOT/out3"
is "$RC" 0 'uninstall exits 0'
[ -e "$PREFIX" ] && ok 0 'uninstall removed the prefix' || ok 1 'uninstall removed the prefix'
is "$(lines_matching "$PROFILE" '# rakupp')" 0 'uninstall removed the startup line'
if diff -q "$ROOT/profile.orig" "$PROFILE" >/dev/null 2>&1
    then ok 1 'the startup file came back byte for byte'
    else ok 0 'the startup file came back byte for byte' "$(diff "$ROOT/profile.orig" "$PROFILE" | head -5)"
fi

# ---- an archive from before raku++ was in it -------------------------------
# --version still fetches those, and the installer makes the same relative link
# the CMake install rule puts in the newer ones.
mkdir -p "$ROOT/old"
tar -xzf "$ARCHIVE" -C "$ROOT/old"
rm -f "$ROOT"/old/*/bin/raku++
(cd "$ROOT/old" && tar -czf "$ROOT/old.tar.gz" *)
run_installer --archive "$ROOT/old.tar.gz" --dir "$ROOT/old-prefix" --no-raku-alias --no-path --yes
is "$RC" 0 'an archive without raku++ installs'
is "$(readlink "$ROOT/old-prefix/bin/raku++" 2>/dev/null || echo '(not a symlink)')" rakupp \
   'and the installer makes raku++ itself, relative'
is "$(answer "$ROOT/old-prefix/bin/raku++")" 42 'and that raku++ runs'

# ...and where no symlink can be made, no raku++ at all: a copy would be a
# second engine file. An `ln` that always fails stands in for a filesystem
# that has no symlinks.
mkdir -p "$ROOT/noln"
printf '#!/bin/sh\nexit 1\n' > "$ROOT/noln/ln"
chmod +x "$ROOT/noln/ln"
env -i HOME="$HOME_DIR" PATH="$ROOT/noln:$PATH" SHELL=/bin/sh TMPDIR="$ROOT" sh "$INSTALLER" \
    --archive "$ROOT/old.tar.gz" --dir "$ROOT/noln-prefix" --no-raku-alias --no-path --yes \
    > "$ROOT/out8" 2>&1 && RC=0 || RC=$?
sed 's/^/# /' < "$ROOT/out8"
is "$RC" 0 'with no symlink to be had, the install still succeeds'
if [ -e "$ROOT/noln-prefix/bin/raku++" ] || [ -L "$ROOT/noln-prefix/bin/raku++" ]
    then ok 0 'and makes no raku++, no copy in its place'
    else ok 1 'and makes no raku++, no copy in its place'
fi
if grep -q 'could not make the symlink' "$ROOT/out8" && grep -q 'commands  rakupp$' "$ROOT/out8"
    then ok 1 'and says so'
    else ok 0 'and says so' "$(grep -E 'symlink|commands' "$ROOT/out8")"
fi

# ---- a binary that will not start ------------------------------------------
# The loader says why on stderr, and the installer has to pass that on: a bare
# "does not run" sent the user off to run the binary by hand to find out. A
# glibc older than the archive's floor is the cause with a remedy to name. An
# archive whose rakupp prints the loader's own line and fails is the fixture.
mkdir -p "$ROOT/norun/rakupp/bin"
cat > "$ROOT/norun/rakupp/bin/rakupp" <<'EOT'
#!/bin/sh
echo "$0: /lib/x86_64-linux-gnu/libc.so.6: version \`GLIBC_2.99' not found (required by $0)" >&2
exit 1
EOT
chmod +x "$ROOT/norun/rakupp/bin/rakupp"
(cd "$ROOT/norun" && tar -czf "$ROOT/norun.tar.gz" rakupp)
env -i HOME="$ROOT/home6" PATH="$PATH" SHELL=/bin/sh TMPDIR="$ROOT" sh "$INSTALLER" \
    --archive "$ROOT/norun.tar.gz" --dir "$ROOT/home6/.rakupp" --no-raku-alias --yes \
    > "$ROOT/out6" 2>&1 && RC=0 || RC=$?
sed 's/^/# /' < "$ROOT/out6"
[ "$RC" != 0 ] && ok 1 'a binary that does not start fails the install' \
               || ok 0 'a binary that does not start fails the install' "exit $RC"
if grep -qF "GLIBC_2.99' not found" "$ROOT/out6"
    then ok 1 "and the loader's reason is passed on"
    else ok 0 "and the loader's reason is passed on" "$(head -3 "$ROOT/out6")"
fi
if grep -q 'glibc is older' "$ROOT/out6" && grep -q 'cmake' "$ROOT/out6"
    then ok 1 'and an old glibc is named, with the source build'
    else ok 0 'and an old glibc is named, with the source build' "$(head -3 "$ROOT/out6")"
fi
# The other shape, CentOS 7's: a symbol bound lazily lets --version through and
# fails on first use, so it is the 6 * 7 check that hears about it.
cat > "$ROOT/norun/rakupp/bin/rakupp" <<'EOT'
#!/bin/sh
[ "$1" = --version ] && { echo 'Raku++ 9.9.9'; exit 0; }
echo "$0: relocation error: $0: symbol __cxa_thread_atexit_impl, version GLIBC_2.18 not defined in file libc.so.6 with link time reference" >&2
exit 127
EOT
(cd "$ROOT/norun" && tar -czf "$ROOT/norun.tar.gz" rakupp)
env -i HOME="$ROOT/home7" PATH="$PATH" SHELL=/bin/sh TMPDIR="$ROOT" sh "$INSTALLER" \
    --archive "$ROOT/norun.tar.gz" --dir "$ROOT/home7/.rakupp" --no-raku-alias --yes \
    > "$ROOT/out7" 2>&1 && RC=0 || RC=$?
sed 's/^/# /' < "$ROOT/out7"
[ "$RC" != 0 ] && ok 1 'a binary that fails on first use fails the install' \
               || ok 0 'a binary that fails on first use fails the install' "exit $RC"
if grep -q 'GLIBC_2.18 not defined' "$ROOT/out7" && grep -q 'glibc is older' "$ROOT/out7"
    then ok 1 'and that old glibc is named too'
    else ok 0 'and that old glibc is named too' "$(head -3 "$ROOT/out7")"
fi

# ---- a platform with no archive --------------------------------------------
# It must say so and fail, not download something that cannot run. A uname of
# our own on PATH is the whole fixture.
mkdir -p "$ROOT/fakebin"
printf '#!/bin/sh\ncase "$1" in -s) echo Plan9 ;; -m) echo vax ;; esac\n' > "$ROOT/fakebin/uname"
chmod +x "$ROOT/fakebin/uname"
env -i HOME="$ROOT/home3" PATH="$ROOT/fakebin:/usr/bin:/bin" sh "$INSTALLER" --yes \
    > "$ROOT/out4" 2>&1 && RC=0 || RC=$?
sed 's/^/# /' < "$ROOT/out4"
[ "$RC" != 0 ] && ok 1 'an unsupported platform fails' || ok 0 'an unsupported platform fails' "exit $RC"
if grep -q 'cmake' "$ROOT/out4"
    then ok 1 'and it prints the source build instead'
    else ok 0 'and it prints the source build instead' "$(head -3 "$ROOT/out4")"
fi

# ---- each Linux gets the archive for its libc ------------------------------
# The glibc build does not start on Alpine, and the musl one does not start on
# Debian, so the installer has to tell them apart before it downloads. It asks
# ldd, which says "musl libc" on stderr on musl and "GNU libc" on glibc; a fake
# uname and ldd make the machine, and a curl that only fails keeps it offline --
# the installer names the archive in its "downloading" line before it fetches.
picks() { # os arch <what ldd --version says> -> the archive it reaches for
    _fb="$ROOT/fake-$N"
    mkdir -p "$_fb"
    printf '#!/bin/sh\ncase "$1" in -s) echo %s ;; -m) echo %s ;; esac\n' "$1" "$2" > "$_fb/uname"
    printf '#!/bin/sh\necho "%s" >&2\nexit 1\n' "$3" > "$_fb/ldd"
    printf '#!/bin/sh\nexit 22\n' > "$_fb/curl"
    chmod +x "$_fb/uname" "$_fb/ldd" "$_fb/curl"
    env -i HOME="$ROOT/home5" PATH="$_fb:/usr/bin:/bin" TMPDIR="$ROOT" sh "$INSTALLER" --yes \
        > "$ROOT/out5" 2>&1 || true
    sed 's/^/# /' < "$ROOT/out5" >&2      # stdout is the answer
    sed -n 's|^==> downloading .*/||p' "$ROOT/out5"
}
is "$(picks Linux x86_64 'musl libc (x86_64)')" rakupp-linux-x86_64-musl.tar.gz \
   'musl x86-64 (Alpine) gets the musl archive'
is "$(picks Linux aarch64 'musl libc (aarch64)')" rakupp-linux-aarch64-musl.tar.gz \
   'musl ARM64 gets the musl archive'
is "$(picks Linux x86_64 'ldd (GNU libc) 2.39')" rakupp-linux-x86_64.tar.gz \
   'glibc x86-64 gets the glibc archive'
is "$(picks Linux aarch64 'ldd (Ubuntu GLIBC 2.39-0ubuntu8) 2.39')" rakupp-linux-aarch64.tar.gz \
   'glibc ARM64 gets the glibc archive'
# riscv64 has a glibc archive and no musl one: the musl machine must not be
# handed the glibc build, and the message has to say which libc it was about.
is "$(picks Linux riscv64 'musl libc (riscv64)')" '' 'musl riscv64 is offered nothing to download'
if grep -q 'riscv64 (musl)' "$ROOT/out5" && grep -q 'cmake' "$ROOT/out5"
    then ok 1 'and is told it is the musl build that is missing'
    else ok 0 'and is told it is the musl build that is missing' "$(head -3 "$ROOT/out5")"
fi

# ---- a release that lacks the archive --------------------------------------
# A curl of our own plays GitHub: it knows the addresses in $ROOT/web, answers
# 404 (exit 22) to every other, and says where /releases/latest leads. An
# empty web is a machine with no network.
GH=https://github.com/ash/rakupp/releases
mkdir -p "$ROOT/webbin"
cat > "$ROOT/webbin/uname" <<'EOT'
#!/bin/sh
case "$1" in -s) echo Darwin ;; -m) echo arm64 ;; esac
EOT
cat > "$ROOT/webbin/curl" <<EOT
#!/bin/sh
out= fmt=
while [ \$# -gt 0 ]; do
    case \$1 in
        -o) out=\$2; shift ;;
        -w) fmt=\$2; shift ;;
        --proto|--max-time) shift ;;
        https://*) url=\$1 ;;
    esac
    shift
done
grep -qxF "\$url" "$ROOT/web" || exit 22
case \$url in *.atom) cat "$ROOT/feed" > "\$out" ;; esac
[ -z "\$fmt" ] || printf '%s' "$GH/tag/v9.2.0"
EOT
chmod +x "$ROOT/webbin/uname" "$ROOT/webbin/curl"
printf '<link href="%s"/>\n' "$GH/tag/v9.2.0" "$GH/tag/v9.2.0-rc1" "$GH/tag/v9.1.0" "$GH/tag/v9.0.0" > "$ROOT/feed"
from_web() { # args... -> $ROOT/out9, RC
    env -i HOME="$ROOT/home9" PATH="$ROOT/webbin:/usr/bin:/bin" TMPDIR="$ROOT" sh "$INSTALLER" \
        --yes --no-path --dir "$ROOT/home9/.rakupp" "$@" > "$ROOT/out9" 2>&1 && RC=0 || RC=$?
    sed 's/^/# /' < "$ROOT/out9"
}
says() { # text what
    if [ "$RC" != 0 ] && grep -qF -- "$1" "$ROOT/out9"; then ok 1 "$2"; else ok 0 "$2" "exit $RC"; fi
}
MAC=rakupp-macos-universal.tar.gz
printf '%s\n' "$GH" "$GH/latest" "$GH.atom" "$GH/tag/v9.2.0" "$GH/download/v9.0.0/$MAC" > "$ROOT/web"
from_web
says "v9.2.0 has no $MAC" 'a latest release without the archive is named'
says 'sh -s -- --version v9.0.0' 'with the newest release that has it'
[ -e "$ROOT/home9/.rakupp" ] && ok 0 'and nothing is installed' || ok 1 'and nothing is installed'
from_web --version 9.2.0
says "v9.2.0 has no $MAC" 'so is one asked for by name'
from_web --version v99.0.0
says 'there is no release v99.0.0' 'a version that does not exist is called that'
: > "$ROOT/web"
from_web
says "download failed: $GH/latest/download/$MAC" 'no network is a failed download, not a missing archive'

echo "1..$N"
if [ "$BAD" -gt 0 ]; then echo "# $BAD of $N checks failed"; exit 1; fi
echo "# all $N checks passed"
exit 0
