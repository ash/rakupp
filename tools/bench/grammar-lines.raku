# 5,000 short texts, one `.parse` each: a log read line by line. The text is
# ~50 characters, so what a parse costs before it matches anything (setting up
# the grammar's rules) counts here, where the JSON kernels pay it two or three
# times. It also has the two things they do not: a `rule`, with its implicit
# <.ws>, and lines that fail to parse (one in ten).
grammar LogLine {
    rule  TOP    { <date> <level> <module> ':' <field>+ % ',' }
    token date   { \d ** 4 '-' \d\d '-' \d\d }
    token level  { 'INFO' | 'WARN' | 'ERROR' }
    token module { \w+ [ '.' \w+ ]* }
    token field  { <key=.ident> '=' <value> }
    token value  { \d+ | \w+ }
}

my @lines = (^5_000).map(-> $i {
    $i % 10 == 9
        ?? "2026-12-09 DEBUG net.http: id=$i"
        !! "2026-12-{10 + $i % 20} {<INFO WARN ERROR>[$i % 3]} net.http: id=$i, user=u{$i % 7}, ms={$i % 250}"
});

my %level;
my $ms = 0;
my $bad = 0;
for @lines -> $line {
    with LogLine.parse($line) -> $m {
        %level{~$m<level>}++;
        $ms += +$m<field>[2]<value>;
    }
    else { $bad++ }
}
say %level.sort(*.key).map({ .key ~ '=' ~ .value }).join(' '), " ms=$ms bad=$bad";
