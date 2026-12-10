# A rule that only the program's code calls: `self.rule` in a block, an
# assertion, `:my`, an argument, a quantifier's count, a method the code
# calls. No rule names it as `<rule>`, so only the code leads to it, and it
# has code of its own: a block, `:my`, an assertion, parameters, a proto.
my @log;
sub show($label, $m) {
    say "$label: ", $m.defined && $m ?? "{$m.from}..{$m.to} " ~ $m.gist.subst(/\n/, ' / ', :g) !! 'no';
}
class Log {
    method FALLBACK($name, $/) { @log.push: "act:{$name}<" ~ $/ ~ ">" }
}
sub run($label, $g, $text, *%o) {
    @log = ();
    my $m = try $g.parse($text, :actions(Log), |%o);
    my $err = $! ?? $!.message !! '';
    show $label, $m;
    say "$label died: $err" if $err;
    say "$label log: ", @log.join(' ') if @log;
}
sub text($m) { $m ?? $m.Str !! 'none' }

# the callee has a block, and the caller is a block
grammar C1 {
    token num { \d+ { @log.push: 'num' } }
    token TOP { \w+ { @log.push: 'got ' ~ text(self.num) } }
}
run "c1 $_", C1, $_ for <12a a12 7>;

# `:my` in the callee and in the caller: each keeps its own
grammar C2 {
    token num { :my $n = 5; \d+ { $n++; @log.push: "n=$n" } }
    token TOP { :my $k = 1; \w+ <?{ self.num; $k == 1 && text(self.num) eq '12' && self.pos == 0 }> }
}
run "c2 $_", C2, $_ for <12a a12 12>;

# from a negated assertion
grammar C3 {
    token num { \d+ { @log.push: 'num' } }
    token TOP { \w+ <!{ self.num }> }
}
run "c3 $_", C3, $_ for <12a a12>;

# from `:my`, and the Match it answers
grammar C4 {
    token num { \d+ { @log.push: 'num' } }
    token TOP { :my $r = self.num; \w+ { @log.push: "r={text($r)} {$r ?? $r.from ~ '-' ~ $r.to !! ''}" } }
}
run "c4 $_", C4, $_ for <12a a12>;

# from a subrule's argument
grammar C5 {
    token num { \d+ { @log.push: 'num' } }
    token show($s) { { @log.push: "show $s" } }
    token TOP { \w+ <show(text(self.num))> }
}
run "c5 $_", C5, $_ for <12a a12>;

# from a quantifier's count
grammar C6 {
    token num { \d { @log.push: 'num' } }
    token TOP { x ** { self.num.Str.Int } \d+ }
}
run "c6 $_", C6, $_ for <2xx 2x 1x>;

# through a method the block calls, and one called as a subrule
grammar C7 {
    token num { \d+ { @log.push: 'num' } }
    method helper { self.num }
    token TOP { \w+ { @log.push: 'helper ' ~ text(self.helper) } }
    token alt { <helper> \w* }
}
run "c7 $_", C7, $_ for <12a a12>;
run "c7 alt $_", C7, $_, :rule<alt> for <12a a12>;

# the callee calls code in turn, three deep
grammar C8 {
    token inner { \d { @log.push: 'inner' } }
    token num { \d+ { @log.push: 'num sees ' ~ text(self.inner) } }
    token TOP { \w+ { @log.push: 'top sees ' ~ text(self.num) } }
}
run "c8 $_", C8, $_ for <12a a12>;

# a callee with a parameter, and a proto
grammar C9 {
    token rep($n) { \d ** {$n} { @log.push: "rep $n" } }
    proto token val {*}
    token val:sym<n> { \d+ { @log.push: 'val n' } }
    token val:sym<w> { <[a..z]>+ { @log.push: 'val w' } }
    token TOP { \w+ { @log.push: 'rep ' ~ text(self.rep(2)) ~ ' val ' ~ text(self.val) } }
}
run "c9 $_", C9, $_ for <12a ab1 1a>;

# a callee of a parent and of a role
grammar P10 { token num { \d+ { @log.push: 'parent num' } } }
role R10 { token word { <[a..z]>+ { @log.push: 'role word' } } }
grammar C10 is P10 does R10 {
    token TOP { \w+ { @log.push: 'num ' ~ text(self.num) ~ ' word ' ~ text(self.word) } }
}
run "c10 $_", C10, $_ for <12a ab1>;

# the callee's subrules and its dynamic variable
grammar C11 {
    token d { \d { @log.push: 'd' } }
    token num { :my $*seen = 'yes'; <d>+ <tail> }
    token tail { { @log.push: "seen $*seen" } }
    token TOP { \w+ { @log.push: 'num ' ~ text(self.num) } }
}
run "c11 $_", C11, $_ for <12a a12>;

# by a name in a string, from an inner rule, under an alternation and a quantifier
grammar C12 {
    token num { \d+ { @log.push: 'num' } }
    token t { { my $n = 'num'; @log.push: 'by name ' ~ text(self."$n"()) } \w }
    token TOP { [ x | <t>+ ] }
}
run "c12 $_", C12, $_ for <12 x a1>;

# the cursor handed on: to a sub, in a dynamic variable
sub ask($c) { text($c.num) }
grammar C13 {
    token num { \d+ { @log.push: 'num' } }
    token TOP { :my $*c; { $*c = self; @log.push: 'sub ' ~ ask(self) } \w+ <t> }
    token t { { @log.push: 'dyn ' ~ text($*c.num) } }
}
run "c13 $_", C13, $_ for <12a a12>;

# the caller's captures are still its own after the call
grammar C14 {
    token num { (\d) { @log.push: 'num' } }
    token TOP { (\w)(\w) { self.num; @log.push: "caps $0 $1" } \w* }
}
run "c14 $_", C14, $_ for <12a ab>;

# the callee dies: the parse's error
grammar C15 {
    token num { \d+ { die 'in num' } }
    token TOP { \w+ { self.num } }
}
run "c15 $_", C15, $_ for <12a ab>;

# subparse, and another entry rule
grammar C16 {
    token num { \d+ { @log.push: 'num' } }
    token TOP { \w+ { @log.push: 'top ' ~ text(self.num) } }
    token alt { \w { @log.push: 'alt ' ~ text(self.num) } }
}
{
    @log = ();
    show 'c16 subparse', C16.subparse('12a b');
    say 'c16 subparse log: ', @log.join(' ');
    @log = ();
    show 'c16 alt', C16.parse('1', :rule<alt>);
    say 'c16 alt log: ', @log.join(' ');
}
