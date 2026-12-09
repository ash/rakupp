unit module ReqUser;
my sub never-called() { require ReqLoud; ReqLoud }
sub hi() is export { "hi" }
sub later() is export { require ReqLoud; ReqLoud::x() }
sub later-import() is export { require ReqLoud <&ex>; ex() }
sub by-string() is export { require ::("ReqLoud"); ::("&ReqLoud::x")() }
sub need-it() is export { 1 }
