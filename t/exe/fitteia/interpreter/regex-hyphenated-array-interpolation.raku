# rakupp#340: array interpolation in a regex must read a hyphenated name
# before checking for unquoted metacharacters.
grammar CookieString {
    my @same-site-opts = <Strict Lax None>;
    token TOP { <cookie-av> }
    proto token cookie-av {*}
    token cookie-av:sym<samesite> { :i 'SameSite=' @same-site-opts }
}

for <SameSite=Strict samesite=lax SameSite=None> -> $cookie {
    die "expected a match for $cookie" unless CookieString.parse($cookie);
}
die 'unexpected cookie match' if CookieString.parse('SameSite=Other');

my @file-types = <csv txt>;
die 'expected a match in a regex literal' unless 'txt' ~~ /^ @file-types $/;
die 'unexpected match in a regex literal' if 'svg' ~~ /^ @file-types $/;

say 'PASS';
