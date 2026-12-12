# Growth probes for shapes t/scaling/run.raku does not hold. One line a shape:
#
#     name @@ n @@ program, with @N@ for the size
#
# scaling.zsh runs the program at n and at 8n and reports the growth of the
# instructions retired above an empty program's. Linear work grows 8x, n log n
# about 9-10x, quadratic 64x.
#
# Only shapes whose work SHOULD be linear are here. A loop that copies its
# whole array each time round, `$x (elem) @a` for each x, a splice into the
# middle: those are quadratic in any implementation and were left out.

match-pos        @@ 2000  @@ my $s = 'ab 12 ' x @N@; my $p = 3; my $t = 0; while $p < $s.chars { $t += $s.match(/\d+/, :pos($p)).to; $p += 6 }; say $t
match-continue   @@ 2000  @@ my $s = 'ab 12 ' x @N@; my $p = 0; my $t = 0; while $s.match(/\d+/, :c($p)) -> $m { $t++; $p = $m.to }; say $t
match-g-unicode  @@ 5000  @@ my $s = 'é 12 ' x @N@; my $t = 0; for $s.match(/\d+/, :g) { $t += .from }; say $t
comb-re-unicode  @@ 5000  @@ my $s = 'é 12 ' x @N@; say $s.comb(/\d+/).elems
split-re-unicode @@ 5000  @@ my $s = 'é 12 ' x @N@; say $s.split(/\s+/).elems
indices          @@ 5000  @@ my $s = 'é 12 ' x @N@; say $s.indices('12').elems
token-loop-sub   @@ 2000  @@ my $s = 'ab 12 ' x @N@; my $t = 0; my $rest = $s; while $rest ~~ /^ \s* (\w+)/ { $t++; $rest = $rest.substr($/.to) }; say $t
bigint-str       @@ 2000  @@ my $b = 7 ** @N@; say $b.Str.chars
bigint-parse     @@ 2000  @@ my $s = '7' x @N@; say (+$s) % 1000
gist-array       @@ 5000  @@ my @a = ^@N@; say @a.gist.chars
raku-nested      @@ 2000  @@ my @a = (^@N@).map: { [$_, "s$_", { a => $_ }] }; say @a.raku.chars
sort-ints        @@ 5000  @@ my @a = (^@N@).map: { ($_ * 7919) % 100_003 }; say @a.sort[0]
sort-strs        @@ 5000  @@ my @a = (^@N@).map: { "k" ~ ($_ * 7919) % 100_003 }; say @a.sort[0]
sort-by-block    @@ 5000  @@ my @a = (^@N@).map: { ($_ * 7919) % 100_003 }; say @a.sort({ -$_ })[0]
hash-sort-values @@ 5000  @@ my %h = (^@N@).map: { "k$_" => ($_ * 7919) % 100_003 }; say %h.sort(*.value)[0].key
unique           @@ 5000  @@ my @a = (^@N@).map: { ($_ * 7919) % 1000 }; say @a.unique.elems
unique-all       @@ 5000  @@ my @a = ^@N@; say @a.unique.elems
array-flat-add   @@ 2000  @@ my @a; @a.append: |($_, $_ + 1) for ^@N@; say @a.elems
str-substr-head  @@ 2000  @@ my $s = 'abcdef' x @N@; my $t = 0; while $s.chars { $t++; $s = $s.substr(6) }; say $t
str-uni-chars    @@ 5000  @@ my $s = 'é' x @N@; my $t = 0; for ^@N@ { $t += $s.chars }; say $t div @N@
str-uni-ord-at   @@ 5000  @@ my $s = 'éa' x @N@; my $t = 0; for ^@N@ { $t += $s.substr($_ * 2, 1).ord }; say $t
str-comb-index   @@ 5000  @@ my $s = 'abcdef' x @N@; my @c = $s.comb; my $t = 0; $t += @c[$_].ord for ^@c.elems; say $t
words-count      @@ 5000  @@ my $s = 'alpha beta gamma ' x @N@; say $s.words.elems
flip-reverse     @@ 5000  @@ my $s = 'abc déf ' x @N@; say $s.flip.chars + $s.comb.reverse.elems
join-nested      @@ 2000  @@ my @a = (^@N@).map: { ($_, $_ + 1).join('-') }; say @a.join(',').chars
interp-growing   @@ 2000  @@ my $s = ''; $s = "$s,$_" for ^@N@; say $s.chars
sprintf-many     @@ 2000  @@ my $s = ''; $s ~= sprintf('%5d|%-8s|%.3f;', $_, "n$_", $_ / 7) for ^@N@; say $s.chars
file-lines       @@ 5000  @@ my $f = $*TMPDIR.add("perf-review-lines-$*PID.txt"); $f.spurt("a line of some text\n" x @N@); my $t = 0; for $f.lines { $t += .chars }; $f.unlink; say $t
file-get         @@ 5000  @@ my $f = $*TMPDIR.add("perf-review-get-$*PID.txt"); $f.spurt("a line of some text\n" x @N@); my $h = $f.open; my $t = 0; while (my $l = $h.get).defined { $t += $l.chars }; $h.close; $f.unlink; say $t
file-print       @@ 5000  @@ my $f = $*TMPDIR.add("perf-review-print-$*PID.txt"); my $h = $f.open(:w); $h.print("a line $_\n") for ^@N@; $h.close; my $n = $f.s; $f.unlink; say $n
slurp-split      @@ 5000  @@ my $f = $*TMPDIR.add("perf-review-slurp-$*PID.txt"); $f.spurt("a,b,c,$_\n" x @N@); my $t = 0; for $f.slurp.lines { $t += .split(',').elems }; $f.unlink; say $t
say-lines        @@ 5000  @@ say "line $_ of output" for ^@N@
grammar-list     @@ 2000  @@ grammar L { token TOP { <item>+ % ',' }; token item { \d+ } }; say L.parse((^@N@).join(',')).<item>.elems
grammar-nested   @@ 300   @@ grammar P { token TOP { <e> }; token e { '(' <e> ')' | 'x' } }; say so P.parse('(' x @N@ ~ 'x' ~ ')' x @N@)
regex-backtrack  @@ 300   @@ my $s = 'a' x @N@ ~ 'b'; say so $s ~~ / a* a* b /
regex-dotstar    @@ 2000  @@ my $s = 'k=v; ' x @N@; say ($s ~~ m:g/ (\w+) '=' (.*?) ';' /).elems
classify         @@ 5000  @@ my @a = ^@N@; say @a.classify(* % 7).elems
hash-of-hash     @@ 2000  @@ my %h; %h{$_ % 50}{$_} = 1 for ^@N@; say %h.elems
object-array-attr @@ 2000 @@ class Q { has @.items; method add($x) { @!items.push: $x } }; my $q = Q.new; $q.add($_) for ^@N@; say $q.items.elems
closure-chain    @@ 500   @@ my &f = { $_ }; for ^@N@ { my &g = &f; &f = { g($_) + 1 } }; say f(0)
start-await      @@ 500   @@ say (await (^@N@).map: { start { $_ + 1 } }).sum
channel-send     @@ 2000  @@ my $c = Channel.new; my $p = start { my $t = 0; for $c.list { $t += $_ }; $t }; $c.send($_) for ^@N@; $c.close; say await $p
str-chop-loop    @@ 250   @@ my $s = 'abcdef' x @N@; my $t = 0; while $s.chars { $t++; $s .= chop }; say $t
hash-churn       @@ 5000  @@ my %h; for ^@N@ { %h{$_} = 1; %h{$_ - 10}:delete }; say %h.elems
stack-peek       @@ 500   @@ my @a = ^@N@; my $t = 0; $t += @a.tail for ^@N@; say $t
queue-head       @@ 500   @@ my @a = ^@N@; my $t = 0; $t += @a.head for ^@N@; say $t
array-first-hit  @@ 500   @@ my @a = ^@N@; my $t = 0; $t += @a.first(* >= 0) for ^@N@; say $t
range-elems      @@ 500   @@ my $r = 1 .. @N@; my $t = 0; $t += $r.elems for ^@N@; say $t
range-index      @@ 500   @@ my $r = 1 .. @N@; my $t = 0; $t += $r[5] for ^@N@; say $t
hash-keys-head   @@ 500   @@ my %h = (^@N@).map: { "k$_" => 1 }; my $t = 0; $t += %h.keys.head.chars for ^@N@; say $t
comb-alt-rare    @@ 5000  @@ say ('ab ' x @N@).comb(/ 'zzz' | 'a' /).elems
x-repeat-unicode @@ 5000  @@ my $n = @N@; say ('é' x $n).chars
join-unicode     @@ 5000  @@ say (('é' xx @N@).join).chars
to-json          @@ 500   @@ use JSON::Fast; my @a = (^@N@).map: { %( id => $_, name => "n$_", tags => [1, 2, 3] ) }; say to-json(@a).chars
from-json        @@ 500   @@ use JSON::Fast; my $j = '[' ~ (^@N@).map({ '{"id":' ~ $_ ~ ',"name":"n' ~ $_ ~ '","tags":[1,2,3]}' }).join(',') ~ ']'; say from-json($j).elems
die-depth        @@ 200   @@ sub r($n) { $n == 0 ?? die('x') !! r($n - 1) + 1 }; my $c = 0; for ^5 { try { r(@N@) }; $c++ }; say $c
